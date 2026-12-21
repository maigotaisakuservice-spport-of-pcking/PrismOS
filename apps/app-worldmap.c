/* PrismOS — 世界地図 (分離ゲスト)
 *
 * 110 本プログラム第 51 弾 (87/110)。主要 51 か国の
 * 首都位置と、大陸の簡略化した輪郭 (自前作成の概形で、
 * 国境の正確な描画ではない) を表示する。
 *
 * 操作: 矢印=パン、+/-=拡大縮小、Tab=次の国、
 * 英字入力+Enter=国名検索、Backspace=検索文字消去。
 */
#include "guilib.h"
#include "../kernel/worldcore.h"
#include "../kernel/worldcore.c"

static int selected;
static int clon10, clat10;
static int zoom; /* 0..4 */
static char query[24];
static const int SCALES[5] = {21, 32, 48, 72, 108};

static void cat_str(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (v < 0 && p + 1 < cap) {
        buf[p++] = '-';
        buf[p] = '\0';
        v = -v;
    }
    p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}

static void log_selected(const char *what) {
    const world_country *c = world_get(selected);
    char buf[256], la[16], lo[16];
    world_format_deg(c->lat10, la, sizeof(la));
    world_format_deg(c->lon10, lo, sizeof(lo));
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "worldmap: ");
    cat_str(buf, sizeof(buf), what);
    cat_str(buf, sizeof(buf), " ");
    cat_str(buf, sizeof(buf), c->name_en);
    cat_str(buf, sizeof(buf), " ");
    cat_str(buf, sizeof(buf), c->capital_en);
    cat_str(buf, sizeof(buf), " lat ");
    cat_str(buf, sizeof(buf), la);
    cat_str(buf, sizeof(buf), " lon ");
    cat_str(buf, sizeof(buf), lo);
    cat_str(buf, sizeof(buf), " zoom ");
    cat_num(buf, sizeof(buf), zoom);
    gui_log(buf);
}

#define MAP_X 12
#define MAP_Y 36
#define MAP_W 780
#define MAP_H 400

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(MAP_X, 8,
                   L("World Map (51 countries, simplified outlines)",
                     "世界地図 (51か国・輪郭は簡略化した概形)"),
                   th->accent, (int32_t)th->window_bg);
    gui_fill(MAP_X, MAP_Y, MAP_W, MAP_H, 0x1D4E79);
    int scale = SCALES[zoom];
    /* 陸地を 4px 格子で塗る。 */
    for (int py = 0; py < MAP_H; py += 4) {
        int lat10 = clat10 + (MAP_H / 2 - py) * 100 / scale;
        if (lat10 < -900 || lat10 > 900) {
            continue;
        }
        for (int px = 0; px < MAP_W; px += 4) {
            int lon10 = clon10 + (px - MAP_W / 2) * 100 / scale;
            lon10 = world_lon_wrap(lon10);
            if (world_is_land(lon10, lat10)) {
                gui_fill((uint32_t)(MAP_X + px),
                         (uint32_t)(MAP_Y + py), 4, 4, 0x7FB069);
            }
        }
    }
    /* 首都マーカー。 */
    for (int i = 0; i < world_count(); i++) {
        const world_country *c = world_get(i);
        int x, y;
        world_project(c->lon10, c->lat10, clon10, clat10, scale,
                      &x, &y);
        x += MAP_X + MAP_W / 2;
        y += MAP_Y + MAP_H / 2;
        if (x < MAP_X || x >= MAP_X + MAP_W || y < MAP_Y ||
            y >= MAP_Y + MAP_H) {
            continue;
        }
        if (i == selected) {
            gui_fill_round((uint32_t)(x - 5), (uint32_t)(y - 5),
                           11, 11, 5, 0xFFD60A);
            gui_fill_round((uint32_t)(x - 2), (uint32_t)(y - 2),
                           5, 5, 2, 0xD00000);
        } else {
            gui_fill((uint32_t)(x - 1), (uint32_t)(y - 1), 3, 3,
                     0xFFFFFF);
        }
    }
    const world_country *c = world_get(selected);
    char la[16], lo[16], line[256];
    world_format_deg(c->lat10, la, sizeof(la));
    world_format_deg(c->lon10, lo, sizeof(lo));
    line[0] = '\0';
    cat_str(line, sizeof(line), LANG_JA ? c->name_ja : c->name_en);
    cat_str(line, sizeof(line), "  ");
    cat_str(line, sizeof(line),
            LANG_JA ? c->capital_ja : c->capital_en);
    cat_str(line, sizeof(line), "  ");
    cat_str(line, sizeof(line), L("lat ", "緯度 "));
    cat_str(line, sizeof(line), la);
    cat_str(line, sizeof(line), "  ");
    cat_str(line, sizeof(line), L("lon ", "経度 "));
    cat_str(line, sizeof(line), lo);
    if (query[0] != '\0') {
        cat_str(line, sizeof(line), "    ");
        cat_str(line, sizeof(line), L("search: ", "検索: "));
        cat_str(line, sizeof(line), query);
    }
    gui_text_aa(MAP_X, MAP_Y + MAP_H + 10, line, th->text,
                (int32_t)th->window_bg, 24);
    gui_text_small(MAP_X,
                   (uint32_t)((int)th->surf_h - cell_h - 4),
                   L("Arrows pan, +/- zoom, Tab next, type name + Enter",
                     "矢印=パン、+/-=拡大縮小、Tab=次の国、国名+Enter=検索"),
                   th->dim, (int32_t)th->window_bg);
}

static void center_on_selected(void) {
    const world_country *c = world_get(selected);
    clon10 = c->lon10;
    clat10 = c->lat10;
}

static void on_key(int c) {
    int step = 300 / (zoom + 1);
    if (c == KEY_LEFT) {
        clon10 = world_lon_wrap(clon10 - step);
    } else if (c == KEY_RIGHT) {
        clon10 = world_lon_wrap(clon10 + step);
    } else if (c == KEY_UP) {
        clat10 += step / 2;
        if (clat10 > 800) clat10 = 800;
    } else if (c == KEY_DOWN) {
        clat10 -= step / 2;
        if (clat10 < -700) clat10 = -700;
    } else if (c == '+' || c == '=') {
        if (zoom < 4) zoom++;
        log_selected("zoom");
    } else if (c == '-' || c == '_') {
        if (zoom > 0) zoom--;
        log_selected("zoom");
    } else if (c == '\t') {
        selected = (selected + 1) % world_count();
        center_on_selected();
        log_selected("selected");
    } else if (c == 0x08 || c == 0x7F) {
        size_t n = g_strlen(query);
        if (n > 0) query[n - 1] = '\0';
    } else if (c == '\r' || c == '\n') {
        int i = world_find(query);
        if (i >= 0) {
            selected = i;
            center_on_selected();
            log_selected("found");
        } else {
            char buf[64];
            buf[0] = '\0';
            cat_str(buf, sizeof(buf), "worldmap: notfound ");
            cat_str(buf, sizeof(buf), query);
            gui_log(buf);
        }
        query[0] = '\0';
    } else if ((c >= 'a' && c <= 'z') ||
               (c >= 'A' && c <= 'Z') || c == ' ') {
        size_t n = g_strlen(query);
        if (n + 1 < sizeof(query)) {
            query[n] = (char)c;
            query[n + 1] = '\0';
        }
    }
}

void app_main(void) {
    gui_log("worldmap: isolated app started");
    selected = 0;
    zoom = 0;
    query[0] = '\0';
    clon10 = 100;
    clat10 = 200;
    log_selected("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("worldmap: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
