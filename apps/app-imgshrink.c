/* PrismOS — 画像圧縮 (分離ゲスト)
 *
 * 110 本プログラム第 45 弾 (66/110)。BMP/PNG/PPM の
 * 画像を PNG (行フィルタ + DEFLATE の可逆圧縮) へ
 * 変換して小さくする。品質指定は色深度の量子化
 * (8/6/5/4/3 ビット/成分) と縮小率 (100/75/50/25%)
 * の組み合わせで、元サイズ・圧縮後サイズ・削減率を
 * 実測して表示する。出力は「基名-small.png」。
 * JPEG 品質のような非可逆符号化はコーデックが無い
 * ため行わず、画面にも明記する。上限 320x200。
 *
 * 操作: 上下=選択、Q=品質、Z=縮小率、Enter=圧縮、
 * R=再走査。
 */
#include "imgcommon.h"

static int sel;
static int quality_idx; /* 0..4 */
static const int QBITS[5] = {8, 6, 5, 4, 3};
static int scale_idx;
static const int SCALES[4] = {100, 75, 50, 25};
static char last_line[192];

static void log_state(void) {
    char buf[128];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "imgshrink: state files ");
    img_cat_num(buf, sizeof(buf), img_count);
    img_cat(buf, sizeof(buf), " bits ");
    img_cat_num(buf, sizeof(buf), QBITS[quality_idx]);
    img_cat(buf, sizeof(buf), " scale ");
    img_cat_num(buf, sizeof(buf), SCALES[scale_idx]);
    gui_log(buf);
}

static void shrink(void) {
    if (img_count == 0) {
        img_set_status("No image to compress.",
                       "圧縮する画像がありません", 1);
        return;
    }
    gui_log("imgshrink: shrink start");
    const char *name = img_names[sel];
    uint32_t orig_size = img_sizes[sel];
    if (img_load(name) != 0) {
        return;
    }
    int scale = SCALES[scale_idx];
    int ow = img_w * scale / 100;
    int oh = img_h * scale / 100;
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    if (scale != 100) {
        img_resize(img_rgb, img_w, img_h, img_scratch, ow, oh);
        g_memcpy(img_rgb, img_scratch,
                 (size_t)ow * (size_t)oh * 3u);
        img_w = ow;
        img_h = oh;
    }
    img_quantize(img_rgb, (size_t)img_w * (size_t)img_h,
                 QBITS[quality_idx]);
    char out_name[32];
    img_out_name(out_name, sizeof(out_name), name, "-small",
                 IMG_FMT_PNG);
    int n = img_save(out_name, IMG_FMT_PNG);
    if (n <= 0) {
        return;
    }
    int pct = orig_size > 0
                  ? (int)((int64_t)(orig_size - (uint32_t)n) *
                          100 / (int64_t)orig_size)
                  : 0;
    last_line[0] = '\0';
    img_cat(last_line, sizeof(last_line), name);
    img_cat(last_line, sizeof(last_line), " ");
    img_cat_num(last_line, sizeof(last_line), (int)orig_size);
    img_cat(last_line, sizeof(last_line), " B -> ");
    img_cat(last_line, sizeof(last_line), out_name);
    img_cat(last_line, sizeof(last_line), " ");
    img_cat_num(last_line, sizeof(last_line), n);
    img_cat(last_line, sizeof(last_line), " B (");
    img_cat_num(last_line, sizeof(last_line), pct);
    img_cat(last_line, sizeof(last_line),
            L("% smaller)", "% 削減)"));
    char buf[160];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "imgshrink: shrunk ");
    img_cat(buf, sizeof(buf), name);
    img_cat(buf, sizeof(buf), " ");
    img_cat_num(buf, sizeof(buf), (int)orig_size);
    img_cat(buf, sizeof(buf), " -> ");
    img_cat_num(buf, sizeof(buf), n);
    img_cat(buf, sizeof(buf), " pct ");
    img_cat_num(buf, sizeof(buf), pct);
    gui_log(buf);
    img_set_status("Compressed. The measured sizes are "
                   "shown above.",
                   "圧縮しました。実測サイズは上に表示"
                   "しています",
                   0);
    img_scan();
    if (sel >= img_count) {
        sel = img_count > 0 ? img_count - 1 : 0;
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Image Compressor (to PNG, max 320x200)",
                     "画像圧縮 (PNG化、上限320x200)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Lossless PNG (filter + DEFLATE). "
                     "Quality = color depth, plus scaling. "
                     "No JPEG-style lossy coding.",
                     "可逆PNG (フィルタ+DEFLATE)。品質は"
                     "色深度と縮小率。JPEG式の非可逆符号化は"
                     "ありません"),
                   th->dim, (int32_t)th->window_bg);
    y += cell_h + 4;
    char line[160];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Quality: ", "品質: "));
    img_cat_num(line, sizeof(line), QBITS[quality_idx]);
    img_cat(line, sizeof(line),
            L(" bits/channel  scale ", " ビット/成分  縮小率 "));
    img_cat_num(line, sizeof(line), SCALES[scale_idx]);
    img_cat(line, sizeof(line), "%");
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    int list_bottom = img_draw_list(x, y, sel, NULL, 12);
    y = list_bottom + 8;
    if (last_line[0] != '\0') {
        gui_text_small((uint32_t)x, (uint32_t)y, last_line,
                       th->accent, (int32_t)th->window_bg);
        y += cell_h;
    }
    if (img_loaded) {
        /* 小さいプレビューだけ出す (描画負荷を抑える)。 */
        img_preview(x, y, 64, 48, NULL, NULL);
    }
    img_draw_footer(
        "Up/Down select, Q quality, Z scale, Enter compress, "
        "R rescan",
        "上下=選択、Q=品質、Z=縮小率、Enter=圧縮、R=再走査");
}

static void on_key(int c) {
    if (c == KEY_UP && sel > 0) {
        sel--;
    } else if (c == KEY_DOWN && sel + 1 < img_count) {
        sel++;
    } else if (c == 'q' || c == 'Q') {
        quality_idx = (quality_idx + 1) % 5;
        log_state();
    } else if (c == 'z' || c == 'Z') {
        scale_idx = (scale_idx + 1) % 4;
        log_state();
    } else if (c == '\n' || c == '\r') {
        shrink();
    } else if (c == 'r' || c == 'R') {
        img_scan();
        if (sel >= img_count) {
            sel = img_count > 0 ? img_count - 1 : 0;
        }
        log_state();
    }
}

static void on_click(int x, int y) {
    (void)x;
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    int list_y = 10 + 3 * (cell_h + 4);
    if (y >= list_y) {
        int idx = (y - list_y) / cell_h;
        if (idx >= 0 && idx < img_count && idx < 12) {
            sel = idx;
        }
    }
}

void app_main(void) {
    gui_log("imgshrink: isolated app started");
    img_scan();
    img_set_status("Select an image, set quality/scale, "
                   "then Enter.",
                   "画像を選び、品質と縮小率を設定して"
                   "Enterで圧縮します",
                   0);
    log_state();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("imgshrink: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        } else if (ev.type == GUI_EV_CLICK) {
            on_click(ev.x, ev.y);
        }
        draw();
    }
}
