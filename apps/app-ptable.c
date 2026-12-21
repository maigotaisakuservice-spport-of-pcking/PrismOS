/* PrismOS — 周期表 (分離ゲスト)
 *
 * 110 本プログラム第 50 弾 (86/110)。全 118 元素を
 * 分類で色分けして表示し、選択で詳細 (記号・名前・
 * 原子量・分類・族・周期) を出す。原子量は標準原子量の
 * 概数で、安定同位体の無い元素は代表質量数。
 *
 * 操作: 矢印=選択移動、英字入力+Enter=記号で検索、
 * Backspace=検索文字消去。
 */
#include "guilib.h"
#include "../kernel/ptablecore.h"
#include "../kernel/ptablecore.c"

static int selected; /* 原子番号 */
static char query[8];

static const uint32_t CAT_COLORS[PTABLE_CAT_COUNT] = {
    0xFF9E9E, /* アルカリ金属 */
    0xFFCC99, /* アルカリ土類 */
    0xFFEB99, /* 遷移金属 */
    0xC2E699, /* 卑金属 */
    0x99E6C8, /* 半金属 */
    0x99D6FF, /* 非金属 */
    0xC299FF, /* ハロゲン */
    0xF2C2FF, /* 希ガス */
    0xFFC2D6, /* ランタノイド */
    0xFF99B3, /* アクチノイド */
    0xD9D9D9, /* 不明 */
};

static void cat_str(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}

static void log_selected(const char *what) {
    const ptable_element *e = ptable_get(selected);
    char buf[256];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "ptable: ");
    cat_str(buf, sizeof(buf), what);
    cat_str(buf, sizeof(buf), " ");
    cat_num(buf, sizeof(buf), selected);
    cat_str(buf, sizeof(buf), " ");
    cat_str(buf, sizeof(buf), e->symbol);
    cat_str(buf, sizeof(buf), " ");
    cat_str(buf, sizeof(buf), e->name_en);
    cat_str(buf, sizeof(buf), " mass ");
    char tmp[24];
    ptable_format_mass(e->mass_milli, tmp, sizeof(tmp));
    cat_str(buf, sizeof(buf), tmp);
    cat_str(buf, sizeof(buf), " group ");
    cat_num(buf, sizeof(buf), e->group);
    cat_str(buf, sizeof(buf), " period ");
    cat_num(buf, sizeof(buf), e->period);
    gui_log(buf);
}

#define CELL_W 40
#define CELL_H 34
#define GRID_X 12
#define GRID_Y 34

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(
        GRID_X, 8,
        L("Periodic Table (118 elements)",
          "周期表 (全118元素)"),
        th->accent, (int32_t)th->window_bg);
    for (int z = 1; z <= PTABLE_COUNT; z++) {
        const ptable_element *e = ptable_get(z);
        int x = GRID_X + (e->col - 1) * (CELL_W + 2);
        int y = GRID_Y + (e->row - 1) * (CELL_H + 2);
        if (e->row >= 8) {
            y += 10;
        }
        uint32_t color = CAT_COLORS[e->category];
        gui_fill_round((uint32_t)x, (uint32_t)y, CELL_W,
                       CELL_H, 4, color);
        if (z == selected) {
            gui_stroke_round((uint32_t)(x - 2),
                             (uint32_t)(y - 2), CELL_W + 4,
                             CELL_H + 4, 5, th->accent);
            gui_stroke_round((uint32_t)(x - 1),
                             (uint32_t)(y - 1), CELL_W + 2,
                             CELL_H + 2, 5, th->accent);
        }
        char num[8];
        num[0] = '\0';
        cat_num(num, sizeof(num), z);
        gui_text_small((uint32_t)(x + 3), (uint32_t)(y + 1),
                       num, 0x333333, (int32_t)color);
        gui_text_aa((uint32_t)(x + 5), (uint32_t)(y + 12),
                    e->symbol, 0x1A1A1A, (int32_t)color, 17);
    }
    int dy = GRID_Y + 9 * (CELL_H + 2) + 18;
    const ptable_element *e = ptable_get(selected);
    char line[256];
    line[0] = '\0';
    cat_num(line, sizeof(line), selected);
    cat_str(line, sizeof(line), " ");
    cat_str(line, sizeof(line), e->symbol);
    cat_str(line, sizeof(line), "  ");
    cat_str(line, sizeof(line),
            LANG_JA ? e->name_ja : e->name_en);
    cat_str(line, sizeof(line), "  ");
    char tmp[24];
    ptable_format_mass(e->mass_milli, tmp, sizeof(tmp));
    cat_str(line, sizeof(line), tmp);
    gui_text_aa(GRID_X, (uint32_t)dy, line, th->text,
                (int32_t)th->window_bg, 26);
    dy += 34;
    line[0] = '\0';
    cat_str(line, sizeof(line),
            ptable_category_name(e->category, LANG_JA));
    if (e->group > 0) {
        cat_str(line, sizeof(line), "  ");
        cat_str(line, sizeof(line), L("group ", "族 "));
        cat_num(line, sizeof(line), e->group);
    }
    cat_str(line, sizeof(line), "  ");
    cat_str(line, sizeof(line), L("period ", "周期 "));
    cat_num(line, sizeof(line), e->period);
    if (query[0] != '\0') {
        cat_str(line, sizeof(line), "    ");
        cat_str(line, sizeof(line), L("search: ", "検索: "));
        cat_str(line, sizeof(line), query);
    }
    gui_text_small(GRID_X, (uint32_t)dy, line, th->dim,
                   (int32_t)th->window_bg);
    gui_text_small(
        GRID_X, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Arrows move, type symbol + Enter to search",
          "矢印で移動、記号入力+Enterで検索"),
        th->dim, (int32_t)th->window_bg);
}

static void move(int dc, int dr) {
    const ptable_element *e = ptable_get(selected);
    int col = e->col;
    int row = e->row;
    for (int step = 0; step < 18; step++) {
        col += dc;
        row += dr;
        if (col < 1 || col > 18 || row < 1 || row > 9) {
            return;
        }
        int z = ptable_at(col, row);
        if (z > 0) {
            selected = z;
            log_selected("selected");
            return;
        }
    }
}

static void on_key(int c) {
    if (c == KEY_LEFT) {
        move(-1, 0);
    } else if (c == KEY_RIGHT) {
        move(1, 0);
    } else if (c == KEY_UP) {
        move(0, -1);
    } else if (c == KEY_DOWN) {
        move(0, 1);
    } else if (c == 0x08 || c == 0x7F) {
        size_t n = g_strlen(query);
        if (n > 0) {
            query[n - 1] = '\0';
        }
    } else if (c == '\r' || c == '\n') {
        int z = ptable_find_symbol(query);
        if (z > 0) {
            selected = z;
            log_selected("found");
        } else {
            char buf[64];
            buf[0] = '\0';
            cat_str(buf, sizeof(buf), "ptable: notfound ");
            cat_str(buf, sizeof(buf), query);
            gui_log(buf);
        }
        query[0] = '\0';
    } else if ((c >= 'a' && c <= 'z') ||
               (c >= 'A' && c <= 'Z')) {
        size_t n = g_strlen(query);
        if (n + 1 < sizeof(query)) {
            query[n] = (char)c;
            query[n + 1] = '\0';
        }
    }
}

void app_main(void) {
    gui_log("ptable: isolated app started");
    selected = 1;
    query[0] = '\0';
    log_selected("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("ptable: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
