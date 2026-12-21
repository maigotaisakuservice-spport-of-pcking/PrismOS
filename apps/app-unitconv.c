/* PrismOS — 単位変換 (分離ゲスト)
 *
 * 110 本プログラム第 50 弾 (85/110)。長さ・重さ・
 * 温度・面積・体積・速度・時間・データ量の 8 分類を
 * 換算する。係数は有理数で正確に持ち、値は小数第 6 位
 * まで表示する (unitcore、整数演算のみ)。
 *
 * 操作: 上下=項目選択 (分類/変換元/変換先/値)、
 * 左右=分類・単位の切替、数字と . と -=値の入力、
 * Backspace=消去、S=変換元と変換先を入替。
 */
#include "guilib.h"
#include "../kernel/unitcore.h"
#include "../kernel/unitcore.c"

static int cat;
static int from_idx;
static int to_idx;
static int field; /* 0=分類 1=変換元 2=変換先 3=値 */
static char value_text[32];

static void cat_str(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (v < 0) {
        cat_str(buf, cap, "-");
        v = -v;
        p = g_strlen(buf);
    }
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}

static int64_t result_micro(int *ok) {
    int64_t v, out;
    *ok = 0;
    if (unit_parse(value_text, &v) != 0) {
        return 0;
    }
    if (unit_convert(cat, from_idx, to_idx, v, &out) != 0) {
        return 0;
    }
    *ok = 1;
    return out;
}

static void log_state(const char *what) {
    char buf[384];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "unitconv: ");
    cat_str(buf, sizeof(buf), what);
    cat_str(buf, sizeof(buf), " cat ");
    cat_str(buf, sizeof(buf), unit_category_name(cat, 0));
    cat_str(buf, sizeof(buf), " from ");
    cat_str(buf, sizeof(buf), unit_get(cat, from_idx)->symbol);
    cat_str(buf, sizeof(buf), " to ");
    cat_str(buf, sizeof(buf), unit_get(cat, to_idx)->symbol);
    cat_str(buf, sizeof(buf), " value ");
    cat_str(buf, sizeof(buf), value_text);
    cat_str(buf, sizeof(buf), " result ");
    int ok;
    int64_t r = result_micro(&ok);
    if (ok) {
        char tmp[40];
        unit_format(r, tmp, sizeof(tmp));
        cat_str(buf, sizeof(buf), tmp);
    } else {
        cat_str(buf, sizeof(buf), "err");
    }
    cat_str(buf, sizeof(buf), " field ");
    cat_num(buf, sizeof(buf), field);
    gui_log(buf);
}

static void draw_row(const gui_theme *th, int x, int y,
                     int selected, const char *label,
                     const char *value, uint32_t value_color) {
    int w = (int)th->surf_w - 2 * x;
    if (w > 720) w = 720;
    int h = (int)th->cell_h + 14;
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                   (uint32_t)h, 8,
                   selected ? th->hover : th->card);
    gui_text_small((uint32_t)(x + 14), (uint32_t)(y + 7),
                   label, th->dim, -1);
    gui_text_aa((uint32_t)(x + 190), (uint32_t)(y + 4), value,
                value_color, -1, 22);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Unit Converter (8 categories, "
                     "6 decimal places)",
                     "単位変換 (8分類、小数第6位まで)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 10;
    char line[192];
    line[0] = '\0';
    cat_str(line, sizeof(line), unit_category_name(cat, LANG_JA));
    draw_row(th, x, y, field == 0,
             L("Category", "分類"), line, th->text);
    y += cell_h + 22;
    const unit_def *f = unit_get(cat, from_idx);
    line[0] = '\0';
    cat_str(line, sizeof(line), f->symbol);
    cat_str(line, sizeof(line), "  ");
    cat_str(line, sizeof(line),
            LANG_JA ? f->name_ja : f->name_en);
    draw_row(th, x, y, field == 1, L("From", "変換元"),
             line, th->text);
    y += cell_h + 22;
    const unit_def *t = unit_get(cat, to_idx);
    line[0] = '\0';
    cat_str(line, sizeof(line), t->symbol);
    cat_str(line, sizeof(line), "  ");
    cat_str(line, sizeof(line),
            LANG_JA ? t->name_ja : t->name_en);
    draw_row(th, x, y, field == 2, L("To", "変換先"), line,
             th->text);
    y += cell_h + 22;
    line[0] = '\0';
    cat_str(line, sizeof(line), value_text);
    cat_str(line, sizeof(line), " ");
    cat_str(line, sizeof(line), f->symbol);
    if (field == 3) {
        cat_str(line, sizeof(line), "_");
    }
    draw_row(th, x, y, field == 3, L("Value", "値"), line,
             th->text);
    y += cell_h + 30;
    int ok;
    int64_t r = result_micro(&ok);
    line[0] = '\0';
    cat_str(line, sizeof(line), "= ");
    if (ok) {
        char tmp[40];
        unit_format(r, tmp, sizeof(tmp));
        cat_str(line, sizeof(line), tmp);
    } else {
        cat_str(line, sizeof(line), "-");
    }
    cat_str(line, sizeof(line), " ");
    cat_str(line, sizeof(line), t->symbol);
    gui_text_aa((uint32_t)x, (uint32_t)y, line, th->accent,
                (int32_t)th->window_bg, 36);
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Up/Down select, Left/Right change, type value, "
          "S swap",
          "上下で選択、左右で切替、値を入力、S入替"),
        th->dim, (int32_t)th->window_bg);
}

static void clamp_units(void) {
    int n = unit_count(cat);
    if (from_idx >= n) from_idx = n - 1;
    if (to_idx >= n) to_idx = n - 1;
    if (from_idx < 0) from_idx = 0;
    if (to_idx < 0) to_idx = 0;
}

static void on_key(int c) {
    if (c == KEY_UP) {
        field = (field + 3) % 4;
        log_state("field");
    } else if (c == KEY_DOWN) {
        field = (field + 1) % 4;
        log_state("field");
    } else if (c == KEY_LEFT || c == KEY_RIGHT) {
        int dir = c == KEY_RIGHT ? 1 : -1;
        if (field == 0) {
            cat = (cat + dir + UNIT_CAT_COUNT) %
                  UNIT_CAT_COUNT;
            clamp_units();
        } else if (field == 1) {
            int n = unit_count(cat);
            from_idx = (from_idx + dir + n) % n;
        } else if (field == 2) {
            int n = unit_count(cat);
            to_idx = (to_idx + dir + n) % n;
        }
        log_state("change");
    } else if (c == 's' || c == 'S') {
        int tmp = from_idx;
        from_idx = to_idx;
        to_idx = tmp;
        log_state("swap");
    } else if (c == 0x08 || c == 0x7F) {
        size_t n = g_strlen(value_text);
        if (n > 0) {
            value_text[n - 1] = '\0';
        }
        log_state("edit");
    } else if ((c >= '0' && c <= '9') || c == '.' ||
               c == '-') {
        size_t n = g_strlen(value_text);
        if (n + 1 < sizeof(value_text)) {
            value_text[n] = (char)c;
            value_text[n + 1] = '\0';
        }
        log_state("edit");
    }
}

void app_main(void) {
    gui_log("unitconv: isolated app started");
    cat = UNIT_CAT_LENGTH;
    from_idx = 3; /* km */
    to_idx = 7;   /* mi */
    field = 3;
    value_text[0] = '1';
    value_text[1] = '\0';
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("unitconv: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
