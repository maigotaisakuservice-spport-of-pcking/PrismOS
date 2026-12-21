/* PrismOS — オフライン地図ビューアー (分離ゲスト)
 *
 * 110 本プログラム第 55 弾 (105/110)。同梱の簡略化
 * した輪郭と都市地点を描く。測量データではなく、
 * 航行・案内には使えない (UI に明記)。map.txt が
 * あれば自前形式 (P=地点、L=折れ線) で読み替える。
 * 外部地図データは使わない。
 *
 * 操作: 矢印=パン、+/-=拡大縮小、Tab=地点巡回、
 * s=地点検索、0=全体表示、r=再読込。
 */
#include "guilib.h"
#include "../kernel/offmapcore.h"
#include "../kernel/offmapcore.c"

static offmap_data data;
static int center_lat, center_lon;
static int scale; /* px per degree x100 */
static int selected;
static int mode; /* 0 表示 1 検索 */
static char query[48];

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

static void load_data(void) {
    static char buf[16384];
    long n = gui_file_read("map.txt", buf, sizeof(buf) - 1);
    if (n > 0 && offmap_parse(&data, buf, (size_t)n) > 0) {
        /* map.txt を使う */
    } else {
        offmap_bundled(&data);
    }
    selected = 0;
    for (int i = 0; i < data.place_count; i++) {
        if (data.places[i].lat100 == 3568) selected = i;
    }
}

static void reset_view(void) {
    center_lat = 3700;
    center_lon = 13800;
    scale = 2200;
}

static void log_state(const char *what) {
    char b[320];
    b[0] = '\0';
    cat_str(b, sizeof(b), "offmap: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " places ");
    cat_num(b, sizeof(b), data.place_count);
    cat_str(b, sizeof(b), " lines ");
    cat_num(b, sizeof(b), data.line_count);
    cat_str(b, sizeof(b), " bundled ");
    cat_num(b, sizeof(b), data.bundled);
    cat_str(b, sizeof(b), " center ");
    cat_num(b, sizeof(b), center_lat);
    cat_str(b, sizeof(b), ",");
    cat_num(b, sizeof(b), center_lon);
    cat_str(b, sizeof(b), " scale ");
    cat_num(b, sizeof(b), scale);
    if (selected >= 0 && selected < data.place_count) {
        cat_str(b, sizeof(b), " selected ");
        cat_str(b, sizeof(b), data.places[selected].name);
    }
    gui_log(b);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Offline Map", "オフライン地図"),
                   th->accent, (int32_t)th->window_bg);
    gui_text_small(
        12, 36,
        data.bundled
            ? L("Simplified bundled outlines; not survey data, not for navigation.",
                "同梱の簡略化した輪郭です。測量データではなく案内には使えません。")
            : L("Showing map.txt (own format).",
                "map.txt (自前形式) を表示しています。"),
        th->dim, (int32_t)th->window_bg);
    int map_y = 36 + cell_h + 6;
    int map_h = (int)th->surf_h - map_y - 2 * cell_h - 12;
    int map_w = (int)th->surf_w - 16;
    if (map_h < 80) map_h = 80;
    gui_fill_round(8, (uint32_t)map_y, (uint32_t)map_w,
                   (uint32_t)map_h, 6, th->card);
    for (int li = 0; li < data.line_count; li++) {
        const offmap_line *l = &data.lines[li];
        int n = l->count;
        int segs = l->closed ? n : n - 1;
        for (int i = 0; i < segs; i++) {
            int j = (i + 1) % n;
            int x0, y0, x1, y1;
            offmap_project(l->lat100[i], l->lon100[i],
                           center_lat, center_lon, scale,
                           map_w, map_h, &x0, &y0);
            offmap_project(l->lat100[j], l->lon100[j],
                           center_lat, center_lon, scale,
                           map_w, map_h, &x1, &y1);
            gui_line(8 + x0, map_y + y0, 8 + x1, map_y + y1,
                     th->accent);
        }
    }
    for (int i = 0; i < data.place_count; i++) {
        const offmap_place *p = &data.places[i];
        int x, y;
        offmap_project(p->lat100, p->lon100, center_lat,
                       center_lon, scale, map_w, map_h, &x,
                       &y);
        if (x < 0 || x >= map_w || y < 0 || y >= map_h) {
            continue;
        }
        int sel = i == selected;
        gui_fill((uint32_t)(8 + x - (sel ? 4 : 2)),
                 (uint32_t)(map_y + y - (sel ? 4 : 2)),
                 sel ? 9 : 5, sel ? 9 : 5,
                 sel ? th->text : th->accent);
        if (sel || scale >= 4000) {
            gui_text_small((uint32_t)(8 + x + 7),
                           (uint32_t)(map_y + y - 6),
                           L(p->name, p->name_ja),
                           sel ? th->text : th->dim,
                           (int32_t)th->card);
        }
    }
    char line[256];
    line[0] = '\0';
    if (mode == 1) {
        cat_str(line, sizeof(line), L("Search: ", "検索: "));
        cat_str(line, sizeof(line), query);
        cat_str(line, sizeof(line), "_");
    } else if (selected >= 0 &&
               selected < data.place_count) {
        const offmap_place *p = &data.places[selected];
        cat_str(line, sizeof(line), L(p->name, p->name_ja));
        cat_str(line, sizeof(line), "  ");
        cat_num(line, sizeof(line), p->lat100 / 100);
        cat_str(line, sizeof(line), ".");
        int frac = p->lat100 % 100;
        if (frac < 0) frac = -frac;
        if (frac < 10) cat_str(line, sizeof(line), "0");
        cat_num(line, sizeof(line), frac);
        cat_str(line, sizeof(line), ", ");
        cat_num(line, sizeof(line), p->lon100 / 100);
        cat_str(line, sizeof(line), ".");
        frac = p->lon100 % 100;
        if (frac < 0) frac = -frac;
        if (frac < 10) cat_str(line, sizeof(line), "0");
        cat_num(line, sizeof(line), frac);
    }
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - 2 * cell_h - 8),
                   line, th->text, (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        mode == 1
            ? L("Enter: search place, Esc: cancel",
                "Enter=地点検索、Esc=取消")
            : L("Arrows pan, +/- zoom, Tab place, s search, 0 reset, r reload",
                "矢印=パン、+/-=拡大縮小、Tab=地点、s=検索、0=全体、r=再読込"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (mode == 1) {
        if (c == '\r' || c == '\n') {
            int out[OFFMAP_PLACES_MAX];
            int hits = offmap_search(&data, query, out,
                                     OFFMAP_PLACES_MAX);
            if (hits > 0) {
                selected = out[0];
                center_lat = data.places[selected].lat100;
                center_lon = data.places[selected].lon100;
                if (scale < 4000) scale = 4000;
            }
            log_state("searched");
            mode = 0;
        } else if (c == 0x1B) {
            mode = 0;
        } else if (c == '\b' || c == 0x7F) {
            size_t n = g_strlen(query);
            if (n > 0) query[n - 1] = '\0';
        } else if (c >= 0x20 && c < 0x7F) {
            size_t n = g_strlen(query);
            if (n + 1 < sizeof(query)) {
                query[n] = (char)c;
                query[n + 1] = '\0';
            }
        }
        return;
    }
    int step = 20000 / (scale / 100 + 1);
    if (step < 10) step = 10;
    if (c == KEY_LEFT) {
        center_lon -= step;
        log_state("panned");
    } else if (c == KEY_RIGHT) {
        center_lon += step;
        log_state("panned");
    } else if (c == KEY_UP) {
        center_lat += step;
        log_state("panned");
    } else if (c == KEY_DOWN) {
        center_lat -= step;
        log_state("panned");
    } else if (c == '+' || c == '=') {
        scale = scale * 3 / 2;
        if (scale > 40000) scale = 40000;
        log_state("zoomed");
    } else if (c == '-') {
        scale = scale * 2 / 3;
        if (scale < 400) scale = 400;
        log_state("zoomed");
    } else if (c == '\t') {
        if (data.place_count > 0) {
            selected = (selected + 1) % data.place_count;
            center_lat = data.places[selected].lat100;
            center_lon = data.places[selected].lon100;
        }
        log_state("selected");
    } else if (c == 's' || c == 'S') {
        mode = 1;
        query[0] = '\0';
        gui_log("offmap: search mode");
    } else if (c == '0') {
        reset_view();
        log_state("reset");
    } else if (c == 'r' || c == 'R') {
        load_data();
        log_state("reloaded");
    }
}

void app_main(void) {
    gui_log("offmap: isolated app started");
    mode = 0;
    query[0] = '\0';
    load_data();
    reset_view();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("offmap: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
