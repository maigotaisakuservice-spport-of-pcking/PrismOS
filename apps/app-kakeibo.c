/* PrismOS — 家計簿 (分離ゲスト)
 *
 * 110 本プログラム第 54 弾 (101/110)。収入・支出の
 * 記録、分類、月次集計と分類別グラフ、検索、CSV
 * 書き出し。kakeibo.txt (TSV) に保存し、CSV は
 * kakeibo.csv へ書き出す。金額は円単位の整数。
 *
 * 操作: a=登録、/=検索、e=CSV 書き出し、d=削除、
 * [/]=表示月切替、上下=選択。登録中は Tab=項目移動、
 * 左右=収支/分類切替、Enter=保存 (F9=日本語入力)。
 */
#include "guilib.h"
#include "imecommon.h"
#include "../kernel/kakeibocore.h"
#include "../kernel/kakeibocore.c"

static kakeibo_list list;
static int selected;
static int mode; /* 0 一覧 1 登録 2 検索 */
static int field; /* 0 収支 1 分類 2 金額 3 メモ */
static int f_kind;
static int f_cat;
static char f_amount[12];
static char f_memo[KAKEIBO_MEMO_MAX];
static char query[48];
static int view_yyyymm;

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

static void save_list(void) {
    static char buf[16384];
    int n = kakeibo_serialize(&list, buf, sizeof(buf));
    if (n >= 0) {
        (void)gui_file_write("kakeibo.txt", buf, (size_t)n);
    }
}

static void load_list(void) {
    static char buf[16384];
    kakeibo_init(&list);
    long n = gui_file_read("kakeibo.txt", buf,
                           sizeof(buf) - 1);
    if (n > 0) {
        kakeibo_parse(&list, buf, (size_t)n);
    }
    if (list.count == 0) {
        kakeibo_add(&list, 20261201, KAKEIBO_EXPENSE, 0,
                    50000, "groceries");
        kakeibo_add(&list, 20261205, KAKEIBO_EXPENSE, 1,
                    80000, "rent");
        kakeibo_add(&list, 20261225, KAKEIBO_INCOME, 7,
                    300000, "salary");
        save_list();
    }
    selected = list.count > 0 ? 0 : -1;
    view_yyyymm = list.count > 0
                      ? list.entries[list.count - 1].date / 100
                      : 202612;
}

static void log_state(const char *what) {
    int inc, exp, bal;
    kakeibo_month(&list, view_yyyymm, &inc, &exp, &bal);
    char b[320];
    b[0] = '\0';
    cat_str(b, sizeof(b), "kakeibo: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " count ");
    cat_num(b, sizeof(b), list.count);
    cat_str(b, sizeof(b), " month ");
    cat_num(b, sizeof(b), view_yyyymm);
    cat_str(b, sizeof(b), " income ");
    cat_num(b, sizeof(b), inc);
    cat_str(b, sizeof(b), " expense ");
    cat_num(b, sizeof(b), exp);
    cat_str(b, sizeof(b), " balance ");
    cat_num(b, sizeof(b), bal);
    gui_log(b);
}

static int visible_indices(int *out) {
    if (mode == 2 || query[0] != '\0') {
        return kakeibo_search(&list, query, out,
                              KAKEIBO_MAX);
    }
    int n = 0;
    for (int i = 0; i < list.count; i++) {
        if (list.entries[i].date / 100 == view_yyyymm) {
            out[n++] = i;
        }
    }
    return n;
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Household Ledger", "家計簿"),
                   th->accent, (int32_t)th->window_bg);
    if (mode == 1) {
        char line[224];
        int y = 60;
        const char *labels[4] = {
            L("Kind", "収支"), L("Category", "分類"),
            L("Amount (yen)", "金額 (円)"), L("Memo", "メモ")};
        for (int i = 0; i < 4; i++) {
            line[0] = '\0';
            cat_str(line, sizeof(line),
                    i == field ? "> " : "  ");
            cat_str(line, sizeof(line), labels[i]);
            cat_str(line, sizeof(line), ": ");
            if (i == 0) {
                cat_str(line, sizeof(line),
                        f_kind == KAKEIBO_INCOME
                            ? L("income", "収入")
                            : L("expense", "支出"));
            } else if (i == 1) {
                cat_str(line, sizeof(line),
                        LANG_JA ? KAKEIBO_CAT_JA[f_cat]
                                : KAKEIBO_CAT_EN[f_cat]);
            } else if (i == 2) {
                cat_str(line, sizeof(line), f_amount);
            } else {
                cat_str(line, sizeof(line), f_memo);
            }
            if (i == field) cat_str(line, sizeof(line), "_");
            gui_text_aa(24, (uint32_t)y, line,
                        i == field ? th->text : th->dim,
                        (int32_t)th->window_bg, 22);
            y += 36;
        }
        gui_text_small(
            12, (uint32_t)((int)th->surf_h - cell_h - 4),
            L("Tab: field, Left/Right: change, Enter: save, Esc: cancel (F9: Japanese)",
              "Tab=項目、左右=切替、Enter=保存、Esc=取消 (F9=日本語)"),
            th->dim, (int32_t)th->window_bg);
        ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
        return;
    }
    int inc, exp, bal;
    kakeibo_month(&list, view_yyyymm, &inc, &exp, &bal);
    char head[256];
    head[0] = '\0';
    cat_num(head, sizeof(head), view_yyyymm / 100);
    cat_str(head, sizeof(head), "-");
    int mm = view_yyyymm % 100;
    if (mm < 10) cat_str(head, sizeof(head), "0");
    cat_num(head, sizeof(head), mm);
    cat_str(head, sizeof(head), L("  income ", "  収入 "));
    cat_num(head, sizeof(head), inc);
    cat_str(head, sizeof(head), L("  expense ", "  支出 "));
    cat_num(head, sizeof(head), exp);
    cat_str(head, sizeof(head), L("  balance ", "  残高 "));
    cat_num(head, sizeof(head), bal);
    gui_text_small(12, 36, head, th->text,
                   (int32_t)th->window_bg);
    /* 分類別支出グラフ (上位の分類だけ)。 */
    int y = 36 + cell_h + 8;
    int max_cat = 1;
    for (int c = 0; c < KAKEIBO_CATS; c++) {
        int v = kakeibo_category_month(&list, view_yyyymm, c,
                                       KAKEIBO_EXPENSE);
        if (v > max_cat) max_cat = v;
    }
    for (int c = 0; c < KAKEIBO_CATS; c++) {
        int v = kakeibo_category_month(&list, view_yyyymm, c,
                                       KAKEIBO_EXPENSE);
        if (v <= 0) {
            continue;
        }
        gui_text_small(12, (uint32_t)y,
                       LANG_JA ? KAKEIBO_CAT_JA[c]
                               : KAKEIBO_CAT_EN[c],
                       th->dim, (int32_t)th->window_bg);
        gui_fill(140, (uint32_t)(y + 2),
                 (uint32_t)(v * 420 / max_cat), 10,
                 th->accent);
        char num[32];
        num[0] = '\0';
        cat_num(num, sizeof(num), v);
        gui_text_small(575, (uint32_t)y, num, th->dim,
                       (int32_t)th->window_bg);
        y += cell_h + 6;
    }
    y += 8;
    if (mode == 2 || query[0] != '\0') {
        char line[128];
        line[0] = '\0';
        cat_str(line, sizeof(line), L("Search: ", "検索: "));
        cat_str(line, sizeof(line), query);
        cat_str(line, sizeof(line), "_");
        gui_text_small(12, (uint32_t)y, line, th->text,
                       (int32_t)th->window_bg);
        y += cell_h + 6;
    }
    int idx[KAKEIBO_MAX];
    int n = visible_indices(idx);
    for (int r = 0; r < n && y < (int)th->surf_h - 3 * cell_h;
         r++) {
        const kakeibo_entry *e = &list.entries[idx[r]];
        int sel = idx[r] == selected;
        if (sel) {
            gui_fill_round(8, (uint32_t)(y - 2), 764,
                           (uint32_t)(cell_h + 6), 5, th->card);
        }
        char line[256];
        line[0] = '\0';
        cat_num(line, sizeof(line), e->date);
        cat_str(line, sizeof(line),
                e->kind == KAKEIBO_INCOME ? " + " : " - ");
        cat_num(line, sizeof(line), e->amount);
        cat_str(line, sizeof(line), "  ");
        cat_str(line, sizeof(line),
                LANG_JA ? KAKEIBO_CAT_JA[e->category]
                        : KAKEIBO_CAT_EN[e->category]);
        cat_str(line, sizeof(line), "  ");
        cat_str(line, sizeof(line), e->memo);
        gui_text_small(16, (uint32_t)y, line,
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        y += cell_h + 8;
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        mode == 2
            ? L("Type to search, Enter: done",
                "入力で検索、Enter=確定")
            : L("a add, / search, e CSV export, d delete, [ ] month",
                "a=登録、/=検索、e=CSV書き出し、d=削除、[ ]=月切替"),
        th->dim, (int32_t)th->window_bg);
    ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
}

static int atoi_small(const char *s) {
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

static void on_key(int c) {
    if (mode == 1) {
        if (c == '\t') {
            field = (field + 1) % 4;
            return;
        }
        if (c == KEY_LEFT || c == KEY_RIGHT) {
            int d = c == KEY_RIGHT ? 1 : -1;
            if (field == 0) {
                f_kind = f_kind == KAKEIBO_INCOME
                             ? KAKEIBO_EXPENSE
                             : KAKEIBO_INCOME;
            } else if (field == 1) {
                f_cat = (f_cat + d + KAKEIBO_CATS) %
                        KAKEIBO_CATS;
            }
            return;
        }
        if (c == '\r' || c == '\n') {
            int i = kakeibo_add(&list, today_yyyymmdd(),
                                f_kind, f_cat,
                                atoi_small(f_amount), f_memo);
            if (i >= 0) {
                selected = i;
                view_yyyymm = list.entries[i].date / 100;
                save_list();
                log_state("added");
            } else {
                gui_log("kakeibo: add failed");
            }
            mode = 0;
            return;
        }
        if (c == 0x1B) {
            mode = 0;
            return;
        }
        if (c == '\b' || c == 0x7F) {
            if (field == 2) {
                size_t n = g_strlen(f_amount);
                if (n > 0) f_amount[n - 1] = '\0';
            } else if (field == 3) {
                ime_backspace(f_memo);
            }
            return;
        }
        if (field == 2) {
            if (c >= '0' && c <= '9') {
                size_t n = g_strlen(f_amount);
                if (n + 1 < sizeof(f_amount)) {
                    f_amount[n] = (char)c;
                    f_amount[n + 1] = '\0';
                }
            }
            return;
        }
        if (field == 3) {
            if (ime_feed_into(c, f_memo, sizeof(f_memo))) {
                return;
            }
            if (c >= 0x20 && c < 0x7F) {
                char tmp[2] = {(char)c, '\0'};
                ime_append(f_memo, sizeof(f_memo), tmp);
            }
        }
        return;
    }
    if (mode == 2) {
        if (c == '\r' || c == '\n' || c == 0x1B) {
            mode = 0;
            log_state("search");
            return;
        }
        if (c == '\b' || c == 0x7F) {
            ime_backspace(query);
            return;
        }
        if (ime_feed_into(c, query, sizeof(query))) {
            return;
        }
        if (c >= 0x20 && c < 0x7F) {
            char tmp[2] = {(char)c, '\0'};
            ime_append(query, sizeof(query), tmp);
        }
        return;
    }
    if (c == KEY_DOWN) {
        int idx[KAKEIBO_MAX];
        int n = visible_indices(idx);
        for (int i = 0; i + 1 < n; i++) {
            if (idx[i] == selected) {
                selected = idx[i + 1];
                break;
            }
        }
        log_state("selected");
    } else if (c == KEY_UP) {
        int idx[KAKEIBO_MAX];
        int n = visible_indices(idx);
        for (int i = 1; i < n; i++) {
            if (idx[i] == selected) {
                selected = idx[i - 1];
                break;
            }
        }
        log_state("selected");
    } else if (c == 'a' || c == 'A') {
        mode = 1;
        field = 0;
        f_kind = KAKEIBO_EXPENSE;
        f_cat = 0;
        f_amount[0] = '\0';
        f_memo[0] = '\0';
        gui_log("kakeibo: add mode");
    } else if (c == '/') {
        mode = 2;
        query[0] = '\0';
        gui_log("kakeibo: search mode");
    } else if (c == 'e' || c == 'E') {
        static char buf[16384];
        int n = kakeibo_csv(&list, buf, sizeof(buf));
        if (n >= 0) {
            (void)gui_file_write("kakeibo.csv", buf,
                                 (size_t)n);
        }
        log_state("csv-exported");
    } else if (c == 'd' || c == 'D') {
        if (kakeibo_remove(&list, selected) == 0) {
            if (selected >= list.count) {
                selected = list.count - 1;
            }
            save_list();
            log_state("deleted");
        }
    } else if (c == '[' || c == ']') {
        int y = view_yyyymm / 100;
        int m = view_yyyymm % 100 + (c == ']' ? 1 : -1);
        if (m > 12) {
            m = 1;
            y++;
        }
        if (m < 1) {
            m = 12;
            y--;
        }
        view_yyyymm = y * 100 + m;
        log_state("month");
    }
}

void app_main(void) {
    gui_log("kakeibo: isolated app started");
    mode = 0;
    query[0] = '\0';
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
            gui_log("kakeibo: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
