/* PrismOS — 透かし入れ (分離ゲスト)
 *
 * 110 本プログラム第 47 弾 (74/110)。BMP/PNG/PPM 画像へ
 * テキスト透かし (英数字 5x7、文言切替) または別画像の
 * 透かしを、位置 (四隅+中央)・濃さ・大きさ指定で
 * 合成し、watermarked.bmp へ保存する。合成は元画像
 * から毎回計算するので劣化は累積しない。変更された
 * ピクセル数を表示・記録する。上限 320x200・256KB、
 * 画像透かしは最大 160x100 へ縮小する。
 *
 * 操作: Tab=画像一覧、M=テキスト/画像切替、E=文言、
 * I=透かし画像切替、P=位置、左右=濃さ、Z=大きさ、
 * C=色、S=保存。
 */
#include "imgcommon.h"
#include "../kernel/wmcore.h"
#include "../kernel/wmcore.c"

static int sel;
static int list_mode;
static int mode_image; /* 0=テキスト 1=画像 */
static int text_idx;
static int stamp_idx;
static int pos;
static int opacity = 60;
static int scale_idx; /* 0..2 -> 1..3 */
static int color_idx;
static int orig_w, orig_h;
static char cur_name[64];
static int last_changed;
static const char *const TEXTS[4] = {"PRISM", "(C) PRISM",
                                     "SAMPLE", "PRISMOS"};
static const uint32_t COLORS[4] = {0xFFFFFF, 0x000000,
                                   0xE5484D, 0xFFD60A};
/* 画像透かしの保管 (最大 160x100)。 */
static uint8_t stamp_rgb[160 * 100 * 3];
static int stamp_w, stamp_h;
static char stamp_name[64];

static const char *pos_name(int p) {
    static const char *const en[5] = {
        "Bottom right", "Bottom left", "Top right",
        "Top left", "Center"};
    static const char *const ja[5] = {"右下", "左下", "右上",
                                      "左上", "中央"};
    return LANG_JA ? ja[p] : en[p];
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
    last_changed = 0;
    if (mode_image) {
        if (stamp_w <= 0) {
            return;
        }
        int dw = stamp_w * (scale_idx + 1) / 2;
        int dh = stamp_h * (scale_idx + 1) / 2;
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        if (dw > orig_w) dw = orig_w;
        if (dh > orig_h) dh = orig_h;
        /* img_scratch へ拡縮してから合成。 */
        img_resize(stamp_rgb, stamp_w, stamp_h, img_scratch,
                   dw, dh);
        int x, y;
        wm_position(orig_w, orig_h, dw, dh, pos, &x, &y);
        last_changed = wm_apply_image(img_rgb, orig_w, orig_h,
                                      img_scratch, dw, dh, x,
                                      y, opacity);
    } else {
        /* テキストマスクを img_scratch へ描く。 */
        int scale = scale_idx + 1;
        const char *text = TEXTS[text_idx];
        int mw = (int)g_strlen(text) * 6 * scale;
        int mh = 7 * scale;
        if (mw > orig_w) mw = orig_w;
        if (mh > orig_h) mh = orig_h;
        /* 黒地に白文字を描き、輝度をマスクにする。 */
        static uint8_t mask_rgb[320 * 24 * 3];
        for (size_t i = 0; i < sizeof(mask_rgb); i++) {
            mask_rgb[i] = 0;
        }
        img_draw_text(mask_rgb, mw, mh, 0, 0, text, 0xFFFFFF,
                      scale);
        uint8_t *mask = img_scratch;
        for (int i = 0; i < mw * mh; i++) {
            mask[i] = mask_rgb[i * 3];
        }
        int x, y;
        wm_position(orig_w, orig_h, mw, mh, pos, &x, &y);
        last_changed = wm_apply_mask(img_rgb, orig_w, orig_h,
                                     mask, mw, mh, x, y,
                                     COLORS[color_idx],
                                     opacity);
    }
}

static void log_state(const char *what) {
    char buf[224];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "watermark: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " loaded ");
    img_cat_num(buf, sizeof(buf), img_loaded);
    img_cat(buf, sizeof(buf), " size ");
    img_cat_num(buf, sizeof(buf), img_w);
    img_cat(buf, sizeof(buf), "x");
    img_cat_num(buf, sizeof(buf), img_h);
    img_cat(buf, sizeof(buf), " mode ");
    img_cat_num(buf, sizeof(buf), mode_image);
    img_cat(buf, sizeof(buf), " opacity ");
    img_cat_num(buf, sizeof(buf), opacity);
    img_cat(buf, sizeof(buf), " changed ");
    img_cat_num(buf, sizeof(buf), last_changed);
    img_cat(buf, sizeof(buf), " mean ");
    img_cat_num(buf, sizeof(buf),
                img_loaded ? img_mean(img_rgb,
                                      (size_t)img_w *
                                          (size_t)img_h,
                                      0)
                           : 0);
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
    gui_log("watermark: opened image");
    log_state("state");
    return 0;
}

/* 透かし画像を読み込む (160x100 へ縮小)。 */
static void load_stamp(void) {
    if (img_count == 0) {
        return;
    }
    if (stamp_idx >= img_count) {
        stamp_idx = 0;
    }
    /* 現在の画像を退避してから読む。 */
    int keep_w = orig_w, keep_h = orig_h;
    if (img_load(img_names[stamp_idx]) != 0) {
        return;
    }
    g_strcpy(stamp_name, img_names[stamp_idx]);
    int dw = img_w, dh = img_h;
    if (dw > 160) {
        dh = dh * 160 / dw;
        dw = 160;
    }
    if (dh > 100) {
        dw = dw * 100 / dh;
        dh = 100;
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    img_resize(img_rgb, img_w, img_h, stamp_rgb, dw, dh);
    stamp_w = dw;
    stamp_h = dh;
    /* 元画像へ戻す。 */
    orig_w = keep_w;
    orig_h = keep_h;
    recompute();
    log_state("stamp");
}

static void save(void) {
    if (!img_loaded) {
        img_set_status("Open an image first (Tab).",
                       "先に画像を開いてください (Tab)", 1);
        return;
    }
    recompute();
    int n = img_save("watermarked.bmp", IMG_FMT_BMP);
    if (n > 0) {
        img_set_status("Saved watermarked.bmp.",
                       "watermarked.bmp に保存しました", 0);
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
                   L("Watermark (text/image, BMP/PNG/PPM, "
                     "max 320x200)",
                     "透かし入れ (テキスト/画像、"
                     "BMP/PNG/PPM、上限320x200)"),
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
            mode_image ? L("Mode: Image ", "方式: 画像 ")
                       : L("Mode: Text ", "方式: テキスト "));
    if (mode_image) {
        img_cat(line, sizeof(line),
                stamp_name[0] ? stamp_name : "(none)");
    } else {
        img_cat(line, sizeof(line), "\"");
        img_cat(line, sizeof(line), TEXTS[text_idx]);
        img_cat(line, sizeof(line), "\"");
    }
    img_cat(line, sizeof(line), L("  Pos: ", "  位置: "));
    img_cat(line, sizeof(line), pos_name(pos));
    img_cat(line, sizeof(line), L("  Opacity: ", "  濃さ: "));
    img_cat_num(line, sizeof(line), opacity);
    img_cat(line, sizeof(line), "%");
    img_cat(line, sizeof(line), L("  Size: ", "  大きさ: "));
    img_cat_num(line, sizeof(line), scale_idx + 1);
    img_cat(line, sizeof(line), L("  Changed: ", "  変更: "));
    img_cat_num(line, sizeof(line), last_changed);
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
    img_preview(x, y, 480, 300, NULL, NULL);
    img_draw_footer(
        "Tab open, M mode, E text, I stamp image, "
        "P position, Left/Right opacity, Z size, "
        "C color, S save",
        "Tab=開く、M=方式、E=文言、I=透かし画像、"
        "P=位置、左右=濃さ、Z=大きさ、C=色、S=保存");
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
        mode_image = !mode_image;
        if (mode_image && stamp_w == 0) {
            load_stamp();
        }
        recompute();
        log_state("mode");
    } else if (c == 'e' || c == 'E') {
        text_idx = (text_idx + 1) % 4;
        recompute();
        log_state("text");
    } else if (c == 'i' || c == 'I') {
        stamp_idx++;
        load_stamp();
        recompute();
        log_state("stamp");
    } else if (c == 'p' || c == 'P') {
        pos = (pos + 1) % 5;
        recompute();
        log_state("position");
    } else if (c == KEY_LEFT) {
        opacity -= 10;
        if (opacity < 0) opacity = 0;
        recompute();
        log_state("opacity");
    } else if (c == KEY_RIGHT) {
        opacity += 10;
        if (opacity > 100) opacity = 100;
        recompute();
        log_state("opacity");
    } else if (c == 'z' || c == 'Z') {
        scale_idx = (scale_idx + 1) % 3;
        recompute();
        log_state("size");
    } else if (c == 'c' || c == 'C') {
        color_idx = (color_idx + 1) % 4;
        recompute();
        log_state("color");
    } else if (c == 's' || c == 'S') {
        save();
    }
}

void app_main(void) {
    gui_log("watermark: isolated app started");
    img_scan();
    if (img_count > 0) {
        sel = 0;
        (void)open_selected();
    }
    img_set_status("Left/Right sets opacity. S saves "
                   "watermarked.bmp.",
                   "左右で濃さ調整。Sでwatermarked.bmp保存",
                   0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("watermark: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
