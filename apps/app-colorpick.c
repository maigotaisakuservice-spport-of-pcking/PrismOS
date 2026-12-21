/* PrismOS — カラーピッカー (分離ゲスト)
 *
 * 110 本プログラム第 49 弾 (80/110)。画像ファイル
 * (BMP/PNG/PPM、上限 320x200) を開くか、画面を
 * 320x200 に縮小キャプチャして、カーソル位置や
 * クリック位置の色を取得する。RGB/HSV/16進を表示し、
 * 色コードをクリップボードへコピーできる。取得履歴
 * は最大 12 件。起動直後は色見本のグラデーションを
 * 表示する。
 *
 * 操作: Tab=ファイル選択、Enter=開く、C=画面取込、
 * 矢印=カーソル (WASD=16px)、Space=色取得、
 * クリック=その位置の色取得、Y/F6=色コードコピー。
 */
#include "imgcommon.h"
#include "../kernel/pickcore.h"
#include "../kernel/pickcore.c"

static int sel;
static int cx, cy; /* 画像座標のカーソル */
static uint32_t picked;
static int has_picked;
static uint32_t hist[PICK_HIST_MAX];
static int hist_count;
static gui_shotedit_io io;
static int prev_x, prev_y, prev_w, prev_h;

static uint32_t pixel_at(int x, int y) {
    const uint8_t *p =
        img_rgb + ((size_t)y * (size_t)img_w + (size_t)x) * 3u;
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) |
           p[2];
}

static void log_picked(const char *what) {
    char hex[8];
    pick_format_hex(picked, hex);
    int h, s, v;
    pick_rgb_to_hsv(picked, &h, &s, &v);
    char buf[256];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "colorpick: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " hex ");
    img_cat(buf, sizeof(buf), hex);
    img_cat(buf, sizeof(buf), " rgb ");
    img_cat_num(buf, sizeof(buf), (int)(picked >> 16) & 0xFF);
    img_cat(buf, sizeof(buf), " ");
    img_cat_num(buf, sizeof(buf), (int)(picked >> 8) & 0xFF);
    img_cat(buf, sizeof(buf), " ");
    img_cat_num(buf, sizeof(buf), (int)picked & 0xFF);
    img_cat(buf, sizeof(buf), " hsv ");
    img_cat_num(buf, sizeof(buf), h);
    img_cat(buf, sizeof(buf), " ");
    img_cat_num(buf, sizeof(buf), s);
    img_cat(buf, sizeof(buf), " ");
    img_cat_num(buf, sizeof(buf), v);
    img_cat(buf, sizeof(buf), " x ");
    img_cat_num(buf, sizeof(buf), cx);
    img_cat(buf, sizeof(buf), " y ");
    img_cat_num(buf, sizeof(buf), cy);
    img_cat(buf, sizeof(buf), " hist ");
    img_cat_num(buf, sizeof(buf), hist_count);
    gui_log(buf);
}

static void pick_here(void) {
    if (!img_loaded) {
        return;
    }
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx >= img_w) cx = img_w - 1;
    if (cy >= img_h) cy = img_h - 1;
    picked = pixel_at(cx, cy);
    has_picked = 1;
    hist_count = pick_hist_push(hist, hist_count, picked);
    log_picked("picked");
}

static void make_sample(void) {
    img_w = 320;
    img_h = 200;
    for (int y = 0; y < img_h; y++) {
        for (int x = 0; x < img_w; x++) {
            uint8_t *p = img_rgb +
                         ((size_t)y * (size_t)img_w + x) * 3u;
            p[0] = (uint8_t)(x * 255 / 319);
            p[1] = (uint8_t)(y * 255 / 199);
            p[2] = 128;
        }
    }
    img_loaded = 1;
    cx = 160;
    cy = 100;
}

static void capture(void) {
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_SHOTEDIT_CAPTURE;
    if (gui_shotedit(&io) != 0 || io.result != GUI_SHOTEDIT_OK) {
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
        char buf[128];
        buf[0] = '\0';
        img_cat(buf, sizeof(buf), "colorpick: captured w ");
        img_cat_num(buf, sizeof(buf), img_w);
        img_cat(buf, sizeof(buf), " h ");
        img_cat_num(buf, sizeof(buf), img_h);
        gui_log(buf);
    }
}

static void copy_hex(void) {
    if (!has_picked) {
        img_set_status("Pick a color first (Space).",
                       "先にSpaceで色を取得してください", 1);
        return;
    }
    char hex[8];
    pick_format_hex(picked, hex);
    if (gui_textclip_set(hex, 7, 0) == 0) {
        img_set_status("Color code copied.",
                       "色コードをコピーしました", 0);
        log_picked("copied");
    } else {
        img_set_status("Copy failed.", "コピーできませんでした",
                       1);
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Color Picker (BMP/PNG/PPM, max 320x200)",
                     "カラーピッカー (BMP/PNG/PPM、上限320x200)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    char line[320];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("File: ", "ファイル: "));
    if (img_count > 0) {
        img_cat(line, sizeof(line), img_names[sel]);
        img_cat(line, sizeof(line), " (");
        img_cat_num(line, sizeof(line), sel + 1);
        img_cat(line, sizeof(line), "/");
        img_cat_num(line, sizeof(line), img_count);
        img_cat(line, sizeof(line), ")");
    } else {
        img_cat(line, sizeof(line),
                L("(none - sample gradient)",
                  "(なし。色見本を表示中)"));
    }
    img_cat(line, sizeof(line), L("  Cursor ", "  カーソル "));
    img_cat_num(line, sizeof(line), cx);
    img_cat(line, sizeof(line), ",");
    img_cat_num(line, sizeof(line), cy);
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 6;
    int max_w = (int)th->surf_w - 24;
    int max_h = (int)th->surf_h - y - 4 * cell_h - 30;
    if (max_h < 60) max_h = 60;
    prev_x = x;
    prev_y = y;
    img_preview(x, y, max_w, max_h, &prev_w, &prev_h);
    /* カーソル十字。 */
    if (img_loaded && prev_w > 0) {
        int sx = prev_x + cx * prev_w / img_w;
        int sy = prev_y + cy * prev_h / img_h;
        gui_line(sx - 8, sy, sx + 8, sy, 0xFFFFFF);
        gui_line(sx, sy - 8, sx, sy + 8, 0xFFFFFF);
        gui_line(sx - 8, sy, sx + 8, sy, 0x000000);
    }
    y = prev_y + prev_h + 8;
    if (has_picked) {
        char hex[8];
        pick_format_hex(picked, hex);
        int h, s, v;
        pick_rgb_to_hsv(picked, &h, &s, &v);
        gui_fill((uint32_t)x, (uint32_t)y, 48, (uint32_t)cell_h,
                 picked);
        line[0] = '\0';
        img_cat(line, sizeof(line), "  ");
        img_cat(line, sizeof(line), hex);
        img_cat(line, sizeof(line), "  RGB ");
        img_cat_num(line, sizeof(line),
                    (int)(picked >> 16) & 0xFF);
        img_cat(line, sizeof(line), ",");
        img_cat_num(line, sizeof(line),
                    (int)(picked >> 8) & 0xFF);
        img_cat(line, sizeof(line), ",");
        img_cat_num(line, sizeof(line), (int)picked & 0xFF);
        img_cat(line, sizeof(line), "  HSV ");
        img_cat_num(line, sizeof(line), h);
        img_cat(line, sizeof(line), ",");
        img_cat_num(line, sizeof(line), s);
        img_cat(line, sizeof(line), ",");
        img_cat_num(line, sizeof(line), v);
        gui_text_small((uint32_t)(x + 54), (uint32_t)y, line,
                       th->text, (int32_t)th->window_bg);
    } else {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("Space picks the color under the cursor.",
                         "Spaceでカーソル位置の色を取得"),
                       th->dim, (int32_t)th->window_bg);
    }
    y += cell_h + 6;
    /* 履歴の色見本。 */
    for (int i = 0; i < hist_count; i++) {
        gui_fill((uint32_t)(x + i * 34), (uint32_t)y, 30,
                 (uint32_t)cell_h, hist[i]);
    }
    img_draw_footer(
        "Tab file, Enter open, C capture, arrows/WASD cursor, "
        "Space pick, click pick, Y copy hex",
        "Tabファイル、Enter開く、C画面取込、矢印/WASD移動、"
        "Space取得、クリック取得、Yコピー");
}

static void on_key(int c) {
    if (c == '\t') {
        if (img_count > 0) {
            sel = (sel + 1) % img_count;
        }
    } else if (c == '\n' || c == '\r') {
        if (img_count > 0 && img_load(img_names[sel]) == 0) {
            cx = img_w / 2;
            cy = img_h / 2;
            img_set_status("Image opened.", "画像を開きました",
                           0);
            char buf[160];
            buf[0] = '\0';
            img_cat(buf, sizeof(buf), "colorpick: opened ");
            img_cat(buf, sizeof(buf), img_names[sel]);
            img_cat(buf, sizeof(buf), " w ");
            img_cat_num(buf, sizeof(buf), img_w);
            img_cat(buf, sizeof(buf), " h ");
            img_cat_num(buf, sizeof(buf), img_h);
            gui_log(buf);
        }
    } else if (c == 'c' || c == 'C') {
        capture();
    } else if (c == ' ') {
        pick_here();
    } else if (c == 'y' || c == 'Y' || c == KEY_F6) {
        copy_hex();
    } else if (c == KEY_LEFT) {
        cx--;
    } else if (c == KEY_RIGHT) {
        cx++;
    } else if (c == KEY_UP) {
        cy--;
    } else if (c == KEY_DOWN) {
        cy++;
    } else if (c == 'a' || c == 'A') {
        cx -= 16;
    } else if (c == 'd' || c == 'D') {
        cx += 16;
    } else if (c == 'w' || c == 'W') {
        cy -= 16;
    } else if (c == 's' || c == 'S') {
        cy += 16;
    }
    if (img_loaded) {
        if (cx < 0) cx = 0;
        if (cy < 0) cy = 0;
        if (cx >= img_w) cx = img_w - 1;
        if (cy >= img_h) cy = img_h - 1;
    }
}

void app_main(void) {
    gui_log("colorpick: isolated app started");
    img_scan();
    make_sample();
    img_set_status("Sample gradient. Space picks, C captures "
                   "the screen, Tab+Enter opens a file.",
                   "色見本表示中。Space取得、C画面取込、"
                   "Tab+Enterでファイルを開く",
                   0);
    gui_log("colorpick: ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("colorpick: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        } else if (ev.type == GUI_EV_CLICK && img_loaded &&
                   prev_w > 0 && ev.x >= prev_x &&
                   ev.x < prev_x + prev_w && ev.y >= prev_y &&
                   ev.y < prev_y + prev_h) {
            cx = (ev.x - prev_x) * img_w / prev_w;
            cy = (ev.y - prev_y) * img_h / prev_h;
            pick_here();
        }
        draw();
    }
}
