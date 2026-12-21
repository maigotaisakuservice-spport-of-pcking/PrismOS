/* PrismOS — 健康記録 (分離ゲスト)
 *
 * 110 本プログラム第 54 弾 (102/110)。体重・血圧・
 * 体温・歩数の日次記録、推移グラフ、平均、目標体重
 * との差。health.txt (TSV) に保存する。記録と集計
 * のみで、医療上の判定はしない (UI に明記)。
 *
 * 操作: a=今日の記録を登録、g=目標体重設定、
 * d=削除、上下=選択。登録中は Tab=項目移動、
 * Enter=保存。体重は 62.5 のように小数 1 桁まで
 * 入力できる (内部は x10 の整数)。
 */
#include "guilib.h"
#include "../kernel/healthcore.h"
#include "../kernel/healthcore.c"

static health_list list;
static int selected;
static int mode; /* 0 一覧 1 登録 2 目標 */
static int field; /* 0 体重 1 収縮期 2 拡張期 3 体温 4 歩数 */
static char f_text[5][12];
static char goal_text[12];

static void cat_str(char *b, size_t cap, const char *s) {
    size_t p = g_strlen(b);
    while (*s != '\0' && p + 1 < cap) b[p++] = *s++;
    b[p] = '\0';
}
static void cat_num(char *b, size_t cap, int v) {
    size_t p = g_strlen(b);
    if (v < 0 && p + 13 < cap) {
        b[p++] = '-';
        b[p] = '\0';
        v = -v;
    }
    if (p + 12 < cap) {
        char *e = g_append_u32(b + p, (uint32_t)v);
        *e = '\0';
    }
}
/* x10 値を "62.5" 形式で追加する。 */
static void cat_x10(char *b, size_t cap, int v) {
    if (v < 0) {
        cat_str(b, cap, "-");
        v = -v;
    }
    cat_num(b, cap, v / 10);
    cat_str(b, cap, ".");
    cat_num(b, cap, v % 10);
}

static void save_list(void) {
    static char buf[8192];
    int n = health_serialize(&list, buf, sizeof(buf));
    if (n >= 0) {
        (void)gui_file_write("health.txt", buf, (size_t)n);
    }
}

static void load_list(void) {
    static char buf[8192];
    health_init(&list);
    long n = gui_file_read("health.txt", buf,
                           sizeof(buf) - 1);
    if (n > 0) {
        health_parse(&list, buf, (size_t)n);
    }
    if (list.count == 0) {
        health_put(&list, 20261218, 625, 118, 76, 365,
                   8000);
        health_put(&list, 20261219, 620, 120, 78, 366,
                   10000);
        health_put(&list, 20261220, 610, 122, 80, 364,
                   12000);
        list.goal_weight10 = 600;
        save_list();
    }
    selected = list.count > 0 ? list.count - 1 : -1;
}

static void log_state(const char *what) {
    int w, sys, dia, temp, steps;
    health_averages(&list, &w, &sys, &dia, &temp, &steps);
    const health_entry *latest = health_latest(&list);
    char b[384];
    b[0] = '\0';
    cat_str(b, sizeof(b), "health: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " count ");
    cat_num(b, sizeof(b), list.count);
    cat_str(b, sizeof(b), " latest-weight10 ");
    cat_num(b, sizeof(b), latest ? latest->weight10 : 0);
    cat_str(b, sizeof(b), " avg-weight10 ");
    cat_num(b, sizeof(b), w);
    cat_str(b, sizeof(b), " avg-sys ");
    cat_num(b, sizeof(b), sys);
    cat_str(b, sizeof(b), " avg-dia ");
    cat_num(b, sizeof(b), dia);
    cat_str(b, sizeof(b), " avg-temp10 ");
    cat_num(b, sizeof(b), temp);
    cat_str(b, sizeof(b), " avg-steps ");
    cat_num(b, sizeof(b), steps);
    cat_str(b, sizeof(b), " goal10 ");
    cat_num(b, sizeof(b), list.goal_weight10);
    cat_str(b, sizeof(b), " goal-diff10 ");
    cat_num(b, sizeof(b), health_goal_diff(&list));
    gui_log(b);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Health Log", "健康記録"),
                   th->accent, (int32_t)th->window_bg);
    gui_text_small(
        12, 36,
        L("Records and averages only; no medical judgement.",
          "記録と平均のみで、医療上の判定はしません。"),
        th->dim, (int32_t)th->window_bg);
    if (mode == 1) {
        const char *labels[5] = {
            L("Weight (kg)", "体重 (kg)"),
            L("Systolic", "収縮期血圧"),
            L("Diastolic", "拡張期血圧"),
            L("Temperature (degC)", "体温"),
            L("Steps", "歩数")};
        int y = 80;
        for (int i = 0; i < 5; i++) {
            char line[224];
            line[0] = '\0';
            cat_str(line, sizeof(line),
                    i == field ? "> " : "  ");
            cat_str(line, sizeof(line), labels[i]);
            cat_str(line, sizeof(line), ": ");
            cat_str(line, sizeof(line), f_text[i]);
            if (i == field) cat_str(line, sizeof(line), "_");
            gui_text_aa(24, (uint32_t)y, line,
                        i == field ? th->text : th->dim,
                        (int32_t)th->window_bg, 22);
            y += 36;
        }
        gui_text_small(
            12, (uint32_t)((int)th->surf_h - cell_h - 4),
            L("Tab: field, Enter: save today, Esc: cancel (empty = not recorded)",
              "Tab=項目、Enter=今日の記録として保存、Esc=取消 (空欄=未記録)"),
            th->dim, (int32_t)th->window_bg);
        return;
    }
    if (mode == 2) {
        char line[224];
        line[0] = '\0';
        cat_str(line, sizeof(line),
                L("Goal weight (kg): ", "目標体重 (kg): "));
        cat_str(line, sizeof(line), goal_text);
        cat_str(line, sizeof(line), "_");
        gui_text_aa(24, 80, line, th->text,
                    (int32_t)th->window_bg, 22);
        gui_text_small(
            12, (uint32_t)((int)th->surf_h - cell_h - 4),
            L("Enter: save goal, Esc: cancel",
              "Enter=目標を保存、Esc=取消"),
            th->dim, (int32_t)th->window_bg);
        return;
    }
    int w, sys, dia, temp, steps;
    health_averages(&list, &w, &sys, &dia, &temp, &steps);
    char head[320];
    head[0] = '\0';
    cat_str(head, sizeof(head), L("Average weight ",
                                  "平均体重 "));
    cat_x10(head, sizeof(head), w);
    cat_str(head, sizeof(head), L(" kg, BP ", " kg、血圧 "));
    cat_num(head, sizeof(head), sys);
    cat_str(head, sizeof(head), "/");
    cat_num(head, sizeof(head), dia);
    cat_str(head, sizeof(head), L(", temp ", "、体温 "));
    cat_x10(head, sizeof(head), temp);
    cat_str(head, sizeof(head), L(", steps ", "、歩数 "));
    cat_num(head, sizeof(head), steps);
    gui_text_small(12, 36 + cell_h + 6, head, th->text,
                   (int32_t)th->window_bg);
    char goal[224];
    goal[0] = '\0';
    if (list.goal_weight10 > 0) {
        cat_str(goal, sizeof(goal),
                L("Goal ", "目標 "));
        cat_x10(goal, sizeof(goal), list.goal_weight10);
        cat_str(goal, sizeof(goal),
                L(" kg, latest difference ",
                  " kg、最新との差 "));
        cat_x10(goal, sizeof(goal), health_goal_diff(&list));
        cat_str(goal, sizeof(goal), " kg");
    } else {
        cat_str(goal, sizeof(goal),
                L("No goal set (g to set)",
                  "目標未設定 (g で設定)"));
    }
    gui_text_small(12, 36 + 2 * (cell_h + 6), goal, th->dim,
                   (int32_t)th->window_bg);
    /* 体重の推移グラフ (棒)。 */
    int gy = 36 + 3 * (cell_h + 6) + 10;
    int min_w = 0, max_w = 0;
    for (int i = 0; i < list.count; i++) {
        int v = list.entries[i].weight10;
        if (v <= 0) continue;
        if (min_w == 0 || v < min_w) min_w = v;
        if (v > max_w) max_w = v;
    }
    if (max_w > 0) {
        int span = max_w - min_w;
        if (span < 10) span = 10;
        int shown = list.count < 28 ? list.count : 28;
        for (int i = 0; i < shown; i++) {
            const health_entry *e =
                &list.entries[list.count - shown + i];
            if (e->weight10 <= 0) continue;
            int h = 8 + (e->weight10 - min_w) * 56 / span;
            gui_fill((uint32_t)(16 + i * 26),
                     (uint32_t)(gy + 64 - h), 18,
                     (uint32_t)h, th->accent);
        }
        if (list.goal_weight10 >= min_w &&
            list.goal_weight10 <= max_w) {
            int h = 8 + (list.goal_weight10 - min_w) * 56 /
                            span;
            gui_fill(12, (uint32_t)(gy + 64 - h), 740, 2,
                     th->text);
        }
    }
    int y = gy + 76;
    for (int i = list.count - 1;
         i >= 0 && y < (int)th->surf_h - 3 * cell_h; i--) {
        const health_entry *e = &list.entries[i];
        int sel = i == selected;
        if (sel) {
            gui_fill_round(8, (uint32_t)(y - 2), 764,
                           (uint32_t)(cell_h + 6), 5, th->card);
        }
        char line[320];
        line[0] = '\0';
        cat_num(line, sizeof(line), e->date);
        cat_str(line, sizeof(line), "  ");
        cat_x10(line, sizeof(line), e->weight10);
        cat_str(line, sizeof(line), " kg  ");
        cat_num(line, sizeof(line), e->systolic);
        cat_str(line, sizeof(line), "/");
        cat_num(line, sizeof(line), e->diastolic);
        cat_str(line, sizeof(line), "  ");
        cat_x10(line, sizeof(line), e->temp10);
        cat_str(line, sizeof(line),
                L(" degC  ", " 度  "));
        cat_num(line, sizeof(line), e->steps);
        cat_str(line, sizeof(line), L(" steps", " 歩"));
        gui_text_small(16, (uint32_t)y, line,
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        y += cell_h + 8;
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("a add today, g goal, d delete, Up/Down select",
          "a=今日の記録、g=目標、d=削除、上下=選択"),
        th->dim, (int32_t)th->window_bg);
}

/* "62.5" / "62" を x10 整数へ。空は 0。 */
static int parse_x10(const char *s) {
    int v = 0;
    int frac = -1;
    while (*s != '\0') {
        if (*s == '.') {
            frac = 0;
        } else if (*s >= '0' && *s <= '9') {
            if (frac < 0) {
                v = v * 10 + (*s - '0');
            } else if (frac == 0) {
                frac = *s - '0';
            }
        }
        s++;
    }
    return v * 10 + (frac > 0 ? frac : 0);
}
static int parse_int(const char *s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v;
}
static int today_yyyymmdd(void) {
    gui_time t;
    gui_now(&t);
    if (t.year < 1900) {
        return 20261220;
    }
    return (int)t.year * 10000 + (int)t.month * 100 +
           (int)t.day;
}

static void text_key(char *buf, size_t cap, int c,
                     int allow_dot) {
    if (c == '\b' || c == 0x7F) {
        size_t n = g_strlen(buf);
        if (n > 0) buf[n - 1] = '\0';
        return;
    }
    if ((c >= '0' && c <= '9') ||
        (allow_dot && c == '.')) {
        size_t n = g_strlen(buf);
        if (n + 1 < cap) {
            buf[n] = (char)c;
            buf[n + 1] = '\0';
        }
    }
}

static void on_key(int c) {
    if (mode == 1) {
        if (c == '\t') {
            field = (field + 1) % 5;
        } else if (c == '\r' || c == '\n') {
            int i = health_put(
                &list, today_yyyymmdd(),
                parse_x10(f_text[0]), parse_int(f_text[1]),
                parse_int(f_text[2]), parse_x10(f_text[3]),
                parse_int(f_text[4]));
            if (i >= 0) {
                selected = i;
                save_list();
                log_state("added");
            } else {
                gui_log("health: add failed");
            }
            mode = 0;
        } else if (c == 0x1B) {
            mode = 0;
        } else {
            text_key(f_text[field], sizeof(f_text[field]), c,
                     field == 0 || field == 3);
        }
        return;
    }
    if (mode == 2) {
        if (c == '\r' || c == '\n') {
            list.goal_weight10 = parse_x10(goal_text);
            save_list();
            log_state("goal-set");
            mode = 0;
        } else if (c == 0x1B) {
            mode = 0;
        } else {
            text_key(goal_text, sizeof(goal_text), c, 1);
        }
        return;
    }
    if (c == KEY_DOWN) {
        if (selected + 1 < list.count) selected++;
        log_state("selected");
    } else if (c == KEY_UP) {
        if (selected > 0) selected--;
        log_state("selected");
    } else if (c == 'a' || c == 'A') {
        mode = 1;
        field = 0;
        for (int i = 0; i < 5; i++) f_text[i][0] = '\0';
        gui_log("health: add mode");
    } else if (c == 'g' || c == 'G') {
        mode = 2;
        goal_text[0] = '\0';
        gui_log("health: goal mode");
    } else if (c == 'd' || c == 'D') {
        if (health_remove(&list, selected) == 0) {
            if (selected >= list.count) {
                selected = list.count - 1;
            }
            save_list();
            log_state("deleted");
        }
    }
}

void app_main(void) {
    gui_log("health: isolated app started");
    mode = 0;
    load_list();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("health: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
