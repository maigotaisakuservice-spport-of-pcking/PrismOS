/* PrismOS — モザイク/ぼかし (分離ゲスト)
 *
 * 110 本プログラム第 48 弾 (75/110)。BMP/PNG/PPM 画像の
 * 指定範囲だけにモザイク (ブロック平均) またはぼかし
 * (ボックス平均) を適用し、mosaic.bmp へ保存する。
 * 範囲外のピクセルは変更しない (変更数を表示・記録)。
 * 合成は元画像から毎回計算するので劣化は累積しない。
 * 上限 320x200・256KB。
 *
 * 操作: Tab=画像一覧、M=モザイク/ぼかし切替、P=範囲、
 * 左右=強さ、S=保存。
 */
#include "imgcommon.h"
#include "../kernel/mosaiccore.h"
#include "../kernel/mosaiccore.c"

static int sel;
static int list_mode;
static int mode_blur; /* 0=モザイク 1=ぼかし */
static int region;    /* 0..4 */
static int strength = 8; /* モザイク=ブロック幅、ぼかし=半径 */
static int orig_w, orig_h;
static char cur_name[64];
static int last_changed;
static int last_outside;

static const char *region_name(int r) {
    static const char *const en[5] = {
        "Center half", "Top-left", "Bottom-right",
        "Center quarter", "Whole image"};
    static const char *const ja[5] = {
        "中央半分", "左上", "右下", "中央1/4", "全体"};
    return LANG_JA ? ja[r] : en[r];
}

static void region_rect(int *x0, int *y0, int *x1, int *y1) {
    int w = orig_w, h = orig_h;
    switch (region) {
    case 1:
        *x0 = 0; *y0 = 0; *x1 = w / 2 - 1; *y1 = h / 2 - 1;
        break;
    case 2:
        *x0 = w / 2; *y0 = h / 2; *x1 = w - 1; *y1 = h - 1;
        break;
    case 3:
        *x0 = w * 3 / 8; *y0 = h * 3 / 8;
        *x1 = w * 5 / 8 - 1; *y1 = h * 5 / 8 - 1;
        break;
    case 4:
        *x0 = 0; *y0 = 0; *x1 = w - 1; *y1 = h - 1;
        break;
    default:
        *x0 = w / 4; *y0 = h / 4;
        *x1 = w * 3 / 4 - 1; *y1 = h * 3 / 4 - 1;
        break;
    }
    if (*x1 < *x0) *x1 = *x0;
    if (*y1 < *y0) *y1 = *y0;
}

/* 元画像 (img_orig) から現在の設定で img_rgb を作る。 */
static void recompute(void) {
    if (!img_loaded) {
        return;
    }
    img_w = orig_w;
    img_h = orig_h;
    g_memcpy(img_rgb, img_orig,
             (size_t)orig_w * (size_t)orig_h * 3u);
    int x0, y0, x1, y1;
    region_rect(&x0, &y0, &x1, &y1);
    if (mode_blur) {
        last_changed = blur_apply(img_rgb, orig_w, orig_h, x0,
                                  y0, x1, y1, strength,
                                  img_scratch);
    } else {
        last_changed = mosaic_apply(img_rgb, orig_w, orig_h,
                                    x0, y0, x1, y1,
                                    strength < 2 ? 2
                                                 : strength);
    }
    last_outside = mosaic_outside_changed(img_rgb, img_orig,
                                          orig_w, orig_h, x0,
                                          y0, x1, y1);
}

static void log_state(const char *what) {
    char buf[224];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "mosaic: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " loaded ");
    img_cat_num(buf, sizeof(buf), img_loaded);
    img_cat(buf, sizeof(buf), " size ");
    img_cat_num(buf, sizeof(buf), img_w);
    img_cat(buf, sizeof(buf), "x");
    img_cat_num(buf, sizeof(buf), img_h);
    img_cat(buf, sizeof(buf), " blur ");
    img_cat_num(buf, sizeof(buf), mode_blur);
    img_cat(buf, sizeof(buf), " region ");
    img_cat_num(buf, sizeof(buf), region);
    img_cat(buf, sizeof(buf), " strength ");
    img_cat_num(buf, sizeof(buf), strength);
    img_cat(buf, sizeof(buf), " changed ");
    img_cat_num(buf, sizeof(buf), last_changed);
    img_cat(buf, sizeof(buf), " outside ");
    img_cat_num(buf, sizeof(buf), last_outside);
    gui_log(buf);
}

static int open_selected(void) {
    if (img_count == 0) {
        return -1;
    }
    if (img_load(img_names[sel]) != 0) {
        return -1;
    }
    g_strcpy(cur_name, img_names[sel]);
    orig_w = img_w;
    orig_h = img_h;
    g_memcpy(img_orig, img_rgb,
             (size_t)orig_w * (size_t)orig_h * 3u);
    recompute();
    gui_log("mosaic: opened image");
    log_state("state");
    return 0;
}

static void save(void) {
    if (!img_loaded) {
        img_set_status("Open an image first (Tab).",
                       "先に画像を開いてください (Tab)", 1);
        return;
    }
    recompute();
    int n = img_save("mosaic.bmp", IMG_FMT_BMP);
    if (n > 0) {
        img_set_status("Saved mosaic.bmp.",
                       "mosaic.bmp に保存しました", 0);
        log_state("saved");
        img_scan();
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Mosaic / Blur (BMP/PNG/PPM, "
                     "max 320x200)",
                     "モザイク/ぼかし (BMP/PNG/PPM、"
                     "上限320x200)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    if (list_mode) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("Open an image: Up/Down + Enter, "
                         "Tab = back",
                         "画像を開く: 上下+Enter、Tab=戻る"),
                       th->text, (int32_t)th->window_bg);
        y += cell_h + 4;
        img_draw_list(x, y, sel, NULL, 16);
        img_draw_footer("Up/Down select, Enter open, Tab back",
                        "上下=選択、Enter=開く、Tab=戻る");
        return;
    }
    char line[320];
    line[0] = '\0';
    img_cat(line, sizeof(line),
            mode_blur ? L("Mode: Blur ", "方式: ぼかし ")
                      : L("Mode: Mosaic ", "方式: モザイク "));
    img_cat(line, sizeof(line), L(" Region: ", " 範囲: "));
    img_cat(line, sizeof(line), region_name(region));
    img_cat(line, sizeof(line), L("  Strength: ", "  強さ: "));
    img_cat_num(line, sizeof(line), strength);
    img_cat(line, sizeof(line), L("  Changed: ", "  変更: "));
    img_cat_num(line, sizeof(line), last_changed);
    img_cat(line, sizeof(line), " px");
    img_cat(line, sizeof(line),
            L("  Outside: ", "  範囲外: "));
    img_cat_num(line, sizeof(line), last_outside);
    img_cat(line, sizeof(line), " px");
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    if (cur_name[0] != '\0') {
        char line2[128];
        line2[0] = '\0';
        img_cat(line2, sizeof(line2), cur_name);
        img_cat(line2, sizeof(line2), "  ");
        img_cat_num(line2, sizeof(line2), img_w);
        img_cat(line2, sizeof(line2), "x");
        img_cat_num(line2, sizeof(line2), img_h);
        gui_text_small((uint32_t)x, (uint32_t)y, line2,
                       th->dim, (int32_t)th->window_bg);
        y += cell_h + 4;
    }
    int pw = 0, ph = 0;
    img_preview(x, y, 480, 300, &pw, &ph);
    if (img_loaded && pw > 0 && ph > 0) {
        /* 範囲の枠を重ねる。 */
        int x0, y0, x1, y1;
        region_rect(&x0, &y0, &x1, &y1);
        int rx = x + x0 * pw / orig_w;
        int ry = y + y0 * ph / orig_h;
        int rw = (x1 - x0 + 1) * pw / orig_w;
        int rh = (y1 - y0 + 1) * ph / orig_h;
        if (rw < 2) rw = 2;
        if (rh < 2) rh = 2;
        gui_fill((uint32_t)rx, (uint32_t)ry, (uint32_t)rw, 2,
                 0xE5484D);
        gui_fill((uint32_t)rx, (uint32_t)(ry + rh - 2),
                 (uint32_t)rw, 2, 0xE5484D);
        gui_fill((uint32_t)rx, (uint32_t)ry, 2, (uint32_t)rh,
                 0xE5484D);
        gui_fill((uint32_t)(rx + rw - 2), (uint32_t)ry, 2,
                 (uint32_t)rh, 0xE5484D);
    }
    img_draw_footer(
        "Tab open, M mosaic/blur, P region, "
        "Left/Right strength, S save",
        "Tab=開く、M=モザイク/ぼかし、P=範囲、"
        "左右=強さ、S=保存");
}

static void on_key(int c) {
    if (list_mode) {
        if (c == '\t') {
            list_mode = 0;
        } else if (c == KEY_UP && sel > 0) {
            sel--;
        } else if (c == KEY_DOWN && sel + 1 < img_count) {
            sel++;
        } else if (c == '\n' || c == '\r') {
            if (open_selected() == 0) {
                list_mode = 0;
            }
        }
        return;
    }
    if (c == '\t') {
        img_scan();
        list_mode = 1;
        if (sel >= img_count) {
            sel = img_count > 0 ? img_count - 1 : 0;
        }
    } else if (c == 'm' || c == 'M') {
        mode_blur = !mode_blur;
        recompute();
        log_state("mode");
    } else if (c == 'p' || c == 'P') {
        region = (region + 1) % 5;
        recompute();
        log_state("region");
    } else if (c == KEY_LEFT) {
        strength--;
        if (strength < 1) strength = 1;
        recompute();
        log_state("strength");
    } else if (c == KEY_RIGHT) {
        strength++;
        if (strength > 16) strength = 16;
        recompute();
        log_state("strength");
    } else if (c == 's' || c == 'S') {
        save();
    }
}

void app_main(void) {
    gui_log("mosaic: isolated app started");
    img_scan();
    if (img_count > 0) {
        sel = 0;
        (void)open_selected();
    }
    img_set_status("M switches mosaic/blur. S saves "
                   "mosaic.bmp.",
                   "Mでモザイク/ぼかし切替。Sでmosaic.bmp保存",
                   0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("mosaic: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
