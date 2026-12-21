/* PrismOS — 拡大鏡 (分離ゲスト)
 *
 * 110 本プログラム第 52 弾 (92/110)。画面を 320x200
 * に縮小キャプチャして、その一部を 2〜8 倍で拡大
 * 表示する。追従モードではマウス位置を中心にする。
 * 反転表示もできる。元画面そのものではなく縮小
 * キャプチャの拡大である点は画面に明記する。
 *
 * 操作: 矢印=中心移動、+/-=倍率、f=追従、i=反転、
 * c=再キャプチャ。
 */
#include "imgcommon.h"
#include "../kernel/magcore.h"
#include "../kernel/magcore.c"

static int cx, cy;
static int zoom;
static int follow;
static int invert;
static gui_shotedit_io io;

#define DST_X 80
#define DST_Y 56
#define DST_W 640
#define DST_H 400

static uint32_t pixel_at(int x, int y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= img_w) x = img_w - 1;
    if (y >= img_h) y = img_h - 1;
    const uint8_t *p =
        img_rgb + ((size_t)y * (size_t)img_w + (size_t)x) * 3u;
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) |
           p[2];
}

static void log_state(const char *what) {
    int ox, oy;
    mag_source_origin(img_w, img_h, cx, cy, zoom,
                      DST_W, DST_H, &ox, &oy);
    uint32_t sum = 0;
    int vw = DST_W / zoom, vh = DST_H / zoom;
    for (int y = 0; y < vh; y++) {
        for (int x = 0; x < vw; x++) {
            sum = sum * 33u + pixel_at(ox + x, oy + y);
        }
    }
    char buf[256];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "magnify: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " zoom ");
    img_cat_num(buf, sizeof(buf), zoom);
    img_cat(buf, sizeof(buf), " center ");
    img_cat_num(buf, sizeof(buf), cx);
    img_cat(buf, sizeof(buf), ",");
    img_cat_num(buf, sizeof(buf), cy);
    img_cat(buf, sizeof(buf), " follow ");
    img_cat_num(buf, sizeof(buf), follow);
    img_cat(buf, sizeof(buf), " invert ");
    img_cat_num(buf, sizeof(buf), invert);
    img_cat(buf, sizeof(buf), " sum ");
    img_cat_num(buf, sizeof(buf), (int)(sum & 0x7FFFFFFFu));
    gui_log(buf);
}

static void capture(void) {
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_SHOTEDIT_CAPTURE;
    if (gui_shotedit(&io) != 0 ||
        io.result != GUI_SHOTEDIT_OK) {
        img_set_status("Capture failed.",
                       "キャプチャに失敗しました", 1);
        return;
    }
    img_scan();
    if (img_load("shot-src.bmp") == 0) {
        cx = img_w / 2;
        cy = img_h / 2;
        img_set_status("Captured the screen (320x200).",
                       "画面を取り込みました (320x200)", 0);
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Magnifier", "拡大鏡"),
                   th->accent, (int32_t)th->window_bg);
    if (img_loaded) {
        int ox, oy;
        mag_source_origin(img_w, img_h, cx, cy, zoom,
                          DST_W, DST_H, &ox, &oy);
        int vw = DST_W / zoom, vh = DST_H / zoom;
        for (int y = 0; y < vh; y++) {
            int run_x = 0;
            uint32_t run_c = pixel_at(ox, oy + y);
            if (invert) run_c = mag_invert(run_c);
            for (int x = 1; x <= vw; x++) {
                uint32_t c = run_c;
                if (x < vw) {
                    c = pixel_at(ox + x, oy + y);
                    if (invert) c = mag_invert(c);
                }
                if (x == vw || c != run_c) {
                    gui_fill((uint32_t)(DST_X + run_x * zoom),
                             (uint32_t)(DST_Y + y * zoom),
                             (uint32_t)((x - run_x) * zoom),
                             (uint32_t)zoom, run_c);
                    run_x = x;
                    run_c = c;
                }
            }
        }
        /* 中心の十字。 */
        gui_fill(DST_X + DST_W / 2 - 1, DST_Y, 2, DST_H,
                 th->accent);
        gui_fill(DST_X, DST_Y + DST_H / 2 - 1, DST_W, 2,
                 th->accent);
    }
    char status[192];
    status[0] = '\0';
    img_cat(status, sizeof(status), L("Zoom ", "倍率 "));
    img_cat_num(status, sizeof(status), zoom);
    img_cat(status, sizeof(status),
            L("x  Follow ", "倍  追従 "));
    img_cat(status, sizeof(status),
            follow ? L("on", "入") : L("off", "切"));
    img_cat(status, sizeof(status),
            L("  Invert ", "  反転 "));
    img_cat(status, sizeof(status),
            invert ? L("on", "入") : L("off", "切"));
    img_cat(status, sizeof(status), "  ");
    img_cat(status, sizeof(status), img_status);
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - 2 * cell_h - 6),
                   status, th->dim,
                   (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Arrows move, +/- zoom, f follow mouse, i invert, c recapture. Magnifies a 320x200 capture.",
          "矢印=移動、+/-=倍率、f=マウス追従、i=反転、c=再取込。320x200取込の拡大です。"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (c == KEY_LEFT) {
        cx -= 8;
    } else if (c == KEY_RIGHT) {
        cx += 8;
    } else if (c == KEY_UP) {
        cy -= 8;
    } else if (c == KEY_DOWN) {
        cy += 8;
    } else if (c == '+' || c == '=') {
        zoom = mag_clamp_zoom(zoom + 1);
    } else if (c == '-') {
        zoom = mag_clamp_zoom(zoom - 1);
    } else if (c == 'f' || c == 'F') {
        follow = !follow;
    } else if (c == 'i' || c == 'I') {
        invert = !invert;
    } else if (c == 'c' || c == 'C') {
        capture();
    } else {
        return;
    }
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx >= img_w) cx = img_w - 1;
    if (cy >= img_h) cy = img_h - 1;
    log_state("state");
}

void app_main(void) {
    gui_log("magnify: isolated app started");
    zoom = 4;
    follow = 0;
    invert = 0;
    capture();
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("magnify: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        } else if (ev.type == GUI_EV_MOVE && follow &&
                   img_loaded) {
            gui_theme_refresh();
            int mx = g_theme.mouse_x;
            int my = g_theme.mouse_y;
            if (mx >= DST_X && mx < DST_X + DST_W &&
                my >= DST_Y && my < DST_Y + DST_H) {
                int ox, oy, sx, sy;
                mag_source_origin(img_w, img_h, cx, cy,
                                  zoom, DST_W, DST_H,
                                  &ox, &oy);
                mag_map(ox, oy, zoom, mx - DST_X,
                        my - DST_Y, &sx, &sy);
                cx = sx;
                cy = sy;
                log_state("followed");
            }
        }
        draw();
    }
}
