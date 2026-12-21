/* PrismOS — 関数グラフ電卓 (分離ゲスト)
 *
 * 110 本プログラム第 50 弾 (84/110)。数式 y=f(x) を
 * 最大 3 本まで重ねて描く。評価は Q16.16 固定小数点
 * (graphcore) で、対応は四則・累乗・括弧・pi/e・
 * sin cos tan asin acos atan log ln sqrt exp abs
 * (三角関数はラジアン、精度は小数第 3 位程度)。
 *
 * 操作: 文字入力で式を編集 (Backspace で消去)、
 * Tab=次の式、PgUp/PgDn=拡大/縮小、矢印=表示範囲
 * 移動、==値の表の表示切替、Enter=値をログへ出す。
 */
#include "guilib.h"
#include "../kernel/graphcore.h"
#include "../kernel/graphcore.c"

#define SLOTS 3
#define EXPR_MAX 96

static char exprs[SLOTS][EXPR_MAX];
static int slot;
static int32_t center_x;
static int32_t center_y;
static int32_t half_range;
static int show_table;

static const uint32_t SLOT_COLORS[SLOTS] = {
    0xE5484D, 0x2F9E44, 0x1971C2
};

static void cat(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (v < 0) {
        cat(buf, cap, "-");
        v = -v;
        p = g_strlen(buf);
    }
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}
static void cat_q(char *buf, size_t cap, int32_t v) {
    char tmp[32];
    graph_format(v, tmp, sizeof(tmp));
    cat(buf, cap, tmp);
}

static void log_state(const char *what) {
    char buf[384];
    buf[0] = '\0';
    cat(buf, sizeof(buf), "funcgraph: ");
    cat(buf, sizeof(buf), what);
    cat(buf, sizeof(buf), " slot ");
    cat_num(buf, sizeof(buf), slot);
    cat(buf, sizeof(buf), " expr ");
    cat(buf, sizeof(buf), exprs[slot]);
    cat(buf, sizeof(buf), " range ");
    cat_q(buf, sizeof(buf), half_range);
    cat(buf, sizeof(buf), " center ");
    cat_q(buf, sizeof(buf), center_x);
    cat(buf, sizeof(buf), ",");
    cat_q(buf, sizeof(buf), center_y);
    gui_log(buf);
}

static void log_values(void) {
    char buf[384];
    buf[0] = '\0';
    cat(buf, sizeof(buf), "funcgraph: values slot ");
    cat_num(buf, sizeof(buf), slot);
    cat(buf, sizeof(buf), " expr ");
    cat(buf, sizeof(buf), exprs[slot]);
    for (int i = 0; i <= 2; i++) {
        int32_t v;
        int rc = graph_eval(exprs[slot], i * GRAPH_ONE, &v);
        cat(buf, sizeof(buf), " f(");
        cat_num(buf, sizeof(buf), i);
        cat(buf, sizeof(buf), ")=");
        if (rc == GRAPH_OK) {
            cat_q(buf, sizeof(buf), v);
        } else {
            cat(buf, sizeof(buf), "err");
            cat_num(buf, sizeof(buf), rc);
        }
    }
    gui_log(buf);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Function Graph (3 functions, radians)",
                     "関数グラフ (3本まで、ラジアン)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 2;
    for (int i = 0; i < SLOTS; i++) {
        char line[160];
        line[0] = '\0';
        cat(line, sizeof(line), i == slot ? "> y" : "  y");
        cat_num(line, sizeof(line), i + 1);
        cat(line, sizeof(line), " = ");
        cat(line, sizeof(line), exprs[i]);
        if (i == slot) {
            cat(line, sizeof(line), "_");
        }
        int rc = exprs[i][0] ? graph_check(exprs[i])
                             : GRAPH_OK;
        if (exprs[i][0] && rc == GRAPH_ERR_SYNTAX) {
            cat(line, sizeof(line),
                L("  (syntax error)", "  (構文エラー)"));
        }
        gui_text_small((uint32_t)x, (uint32_t)y, line,
                       i == slot ? SLOT_COLORS[i] : th->dim,
                       (int32_t)th->window_bg);
        y += cell_h;
    }
    y += 4;
    int gx = x;
    int gy = y;
    int gw = (int)th->surf_w - 2 * x;
    int gh = (int)th->surf_h - gy - 2 * cell_h - 12;
    if (show_table) {
        gw = gw * 62 / 100;
    }
    if (gw < 100) gw = 100;
    if (gh < 80) gh = 80;
    gui_fill((uint32_t)gx, (uint32_t)gy, (uint32_t)gw,
             (uint32_t)gh, th->card);
    int32_t half_y = (int32_t)((int64_t)half_range * gh / gw);
    int32_t step = GRAPH_ONE;
    while (half_range / step > 20) {
        step *= 2;
    }
    int32_t x0 = center_x - half_range;
    int32_t x1 = center_x + half_range;
    int32_t y0 = center_y - half_y;
    int32_t y1 = center_y + half_y;
    for (int32_t gxq = (x0 / step) * step; gxq <= x1;
         gxq += step) {
        int px = gx + (int)((int64_t)(gxq - x0) * gw /
                            (2LL * half_range));
        gui_line(px, gy, px, gy + gh - 1,
                 gxq == 0 ? th->dim : th->border);
    }
    for (int32_t gyq = (y0 / step) * step; gyq <= y1;
         gyq += step) {
        int py = gy + gh - 1 -
                 (int)((int64_t)(gyq - y0) * gh /
                       (2LL * half_y));
        gui_line(gx, py, gx + gw - 1, py,
                 gyq == 0 ? th->dim : th->border);
    }
    for (int s = 0; s < SLOTS; s++) {
        if (exprs[s][0] == '\0') {
            continue;
        }
        int prev_py = 0;
        int have_prev = 0;
        for (int px = 0; px < gw; px++) {
            int32_t xq = x0 + (int32_t)((int64_t)px *
                                        2 * half_range / gw);
            int32_t v;
            if (graph_eval(exprs[s], xq, &v) != GRAPH_OK ||
                v < y0 - half_y || v > y1 + half_y) {
                have_prev = 0;
                continue;
            }
            int py = gy + gh - 1 -
                     (int)((int64_t)(v - y0) * gh /
                           (2LL * half_y));
            if (py < gy - gh || py > gy + 2 * gh) {
                have_prev = 0;
                continue;
            }
            if (have_prev) {
                int a = prev_py, b = py;
                if (a < gy) a = gy;
                if (a > gy + gh - 1) a = gy + gh - 1;
                if (b < gy) b = gy;
                if (b > gy + gh - 1) b = gy + gh - 1;
                gui_line(gx + px - 1, a, gx + px, b,
                         SLOT_COLORS[s]);
            }
            prev_py = py;
            have_prev = 1;
        }
    }
    char line[192];
    line[0] = '\0';
    cat(line, sizeof(line), "x: ");
    cat_q(line, sizeof(line), x0);
    cat(line, sizeof(line), " .. ");
    cat_q(line, sizeof(line), x1);
    cat(line, sizeof(line), "  y: ");
    cat_q(line, sizeof(line), y0);
    cat(line, sizeof(line), " .. ");
    cat_q(line, sizeof(line), y1);
    gui_text_small((uint32_t)gx, (uint32_t)(gy + gh + 2),
                   line, th->dim, (int32_t)th->window_bg);
    if (show_table) {
        int tx = gx + gw + 16;
        int ty = gy;
        char head[96];
        head[0] = '\0';
        cat(head, sizeof(head), "x      y");
        cat_num(head, sizeof(head), slot + 1);
        gui_text_small((uint32_t)tx, (uint32_t)ty, head,
                       SLOT_COLORS[slot],
                       (int32_t)th->window_bg);
        ty += cell_h;
        for (int i = -5; i <= 5; i++) {
            int32_t v;
            int rc = graph_eval(exprs[slot],
                                i * GRAPH_ONE, &v);
            line[0] = '\0';
            cat_num(line, sizeof(line), i);
            cat(line, sizeof(line), "  ");
            if (rc == GRAPH_OK) {
                cat_q(line, sizeof(line), v);
            } else {
                cat(line, sizeof(line), "-");
            }
            gui_text_small((uint32_t)tx, (uint32_t)ty, line,
                           th->text,
                           (int32_t)th->window_bg);
            ty += cell_h;
            if (ty > gy + gh - cell_h) {
                break;
            }
        }
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Type formula, Tab next, PgUp/PgDn zoom, "
          "arrows pan, = table, Enter values",
          "式を入力、Tab次へ、PgUp/PgDn拡大縮小、"
          "矢印移動、=値の表、Enter値表示"),
        th->dim, (int32_t)th->window_bg);
}

static void set_expr(int s, const char *text) {
    size_t i = 0;
    while (text[i] != '\0' && i + 1 < EXPR_MAX) {
        exprs[s][i] = text[i];
        i++;
    }
    exprs[s][i] = '\0';
}

static void on_key(int c) {
    if (c == '\t') {
        slot = (slot + 1) % SLOTS;
        log_state("slot");
    } else if (c == KEY_PGUP) {
        if (half_range > GRAPH_ONE / 4) {
            half_range /= 2;
        }
        log_state("zoom-in");
    } else if (c == KEY_PGDN) {
        if (half_range < 1000 * GRAPH_ONE) {
            half_range *= 2;
        }
        log_state("zoom-out");
    } else if (c == KEY_LEFT) {
        center_x -= half_range / 4;
        log_state("pan");
    } else if (c == KEY_RIGHT) {
        center_x += half_range / 4;
        log_state("pan");
    } else if (c == KEY_UP) {
        center_y += half_range / 4;
        log_state("pan");
    } else if (c == KEY_DOWN) {
        center_y -= half_range / 4;
        log_state("pan");
    } else if (c == '=') {
        show_table = !show_table;
        log_state(show_table ? "table-on" : "table-off");
        if (show_table) {
            log_values();
        }
    } else if (c == '\n' || c == '\r') {
        log_values();
    } else if (c == 0x08 || c == 0x7F) {
        size_t n = g_strlen(exprs[slot]);
        if (n > 0) {
            exprs[slot][n - 1] = '\0';
        }
        log_state("edit");
    } else if (c >= 0x20 && c < 0x7F) {
        size_t n = g_strlen(exprs[slot]);
        if (n + 1 < EXPR_MAX) {
            exprs[slot][n] = (char)c;
            exprs[slot][n + 1] = '\0';
        }
        log_state("edit");
    }
}

void app_main(void) {
    gui_log("funcgraph: isolated app started");
    set_expr(0, "x^2/4-2");
    set_expr(1, "sin(x)*3");
    exprs[2][0] = '\0';
    slot = 0;
    center_x = 0;
    center_y = 0;
    half_range = 10 * GRAPH_ONE;
    show_table = 0;
    log_state("ready");
    log_values();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("funcgraph: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
