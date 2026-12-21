/* PrismOS — 写真調整 (分離ゲスト)
 *
 * 110 本プログラム第 45 弾 (67/110)。BMP/PNG/PPM の
 * 写真を開き、明るさ・コントラスト・彩度・色温度、
 * 白黒/セピア/反転フィルター、回転・反転・中央
 * 切り抜きをプレビューしながら調整し、
 * adjusted.bmp に保存する (写真アプリで開ける)。
 * 調整は元画像から毎回計算するので劣化は累積しない。
 * 上限 320x200・256KB。
 *
 * 操作: Tab=画像一覧、1..4=調整項目、左右=値変更、
 * F=フィルター、T=回転、H/V=反転、C=切り抜き
 * (75%→50%→元)、0=リセット、S=保存。
 */
#include "imgcommon.h"

static int sel;
static int list_mode;
static int param; /* 0明るさ 1コントラスト 2彩度 3色温度 */
static int values[4];
static int filter; /* 0なし 1白黒 2セピア 3反転 */
static int orig_w, orig_h;
static int crop_idx; /* 0=100 1=75 2=50 */
static const int CROPS[3] = {100, 75, 50};
static char cur_name[64];

static const char *param_name(int p) {
    static const char *const en[4] = {"Brightness", "Contrast",
                                      "Saturation", "Temperature"};
    static const char *const ja[4] = {"明るさ", "コントラスト",
                                      "彩度", "色温度"};
    return LANG_JA ? ja[p] : en[p];
}
static const char *filter_name(int f) {
    static const char *const en[4] = {"None", "Gray", "Sepia",
                                      "Invert"};
    static const char *const ja[4] = {"なし", "白黒", "セピア",
                                      "反転"};
    return LANG_JA ? ja[f] : en[f];
}

/* 元画像 (img_orig) から現在の設定で img_rgb を作る。 */
static void recompute(void) {
    if (!img_loaded) {
        return;
    }
    img_w = orig_w;
    img_h = orig_h;
    img_adjust(img_rgb, img_orig,
               (size_t)orig_w * (size_t)orig_h, values[0],
               values[1], values[2], values[3], filter);
    if (crop_idx != 0) {
        img_crop_center(img_rgb, &img_w, &img_h, CROPS[crop_idx]);
    }
}

static void log_state(void) {
    char buf[192];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "photoedit: state loaded ");
    img_cat_num(buf, sizeof(buf), img_loaded);
    img_cat(buf, sizeof(buf), " size ");
    img_cat_num(buf, sizeof(buf), img_w);
    img_cat(buf, sizeof(buf), "x");
    img_cat_num(buf, sizeof(buf), img_h);
    img_cat(buf, sizeof(buf), " mean ");
    img_cat_num(buf, sizeof(buf),
                img_loaded ? img_mean(img_rgb,
                                      (size_t)img_w *
                                          (size_t)img_h,
                                      0)
                           : 0);
    img_cat(buf, sizeof(buf), ",");
    img_cat_num(buf, sizeof(buf),
                img_loaded ? img_mean(img_rgb,
                                      (size_t)img_w *
                                          (size_t)img_h,
                                      1)
                           : 0);
    img_cat(buf, sizeof(buf), ",");
    img_cat_num(buf, sizeof(buf),
                img_loaded ? img_mean(img_rgb,
                                      (size_t)img_w *
                                          (size_t)img_h,
                                      2)
                           : 0);
    img_cat(buf, sizeof(buf), " bright ");
    img_cat_num(buf, sizeof(buf), values[0]);
    img_cat(buf, sizeof(buf), " filter ");
    img_cat_num(buf, sizeof(buf), filter);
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
    values[0] = values[1] = values[2] = values[3] = 0;
    filter = 0;
    crop_idx = 0;
    recompute();
    gui_log("photoedit: opened image");
    log_state();
    return 0;
}

static void save(void) {
    if (!img_loaded) {
        img_set_status("Open a photo first (Tab).",
                       "先に写真を開いてください (Tab)", 1);
        return;
    }
    recompute();
    int n = img_save("adjusted.bmp", IMG_FMT_BMP);
    if (n > 0) {
        char buf[160];
        buf[0] = '\0';
        img_cat(buf, sizeof(buf),
                L("Saved adjusted.bmp (",
                  "adjusted.bmp に保存 ("));
        img_cat_num(buf, sizeof(buf), n);
        img_cat(buf, sizeof(buf),
                L(" B). Open it in Photos.",
                  " B)。写真アプリで開けます"));
        size_t i = 0;
        while (buf[i] != '\0' && i + 1 < sizeof(img_status)) {
            img_status[i] = buf[i];
            i++;
        }
        img_status[i] = '\0';
        img_status_err = 0;
        gui_log("photoedit: saved adjusted.bmp");
        log_state();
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
                   L("Photo Adjust (BMP/PNG/PPM, max 320x200)",
                     "写真調整 (BMP/PNG/PPM、上限320x200)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    if (list_mode) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("Open a photo: Up/Down + Enter, "
                         "Tab = back",
                         "写真を開く: 上下+Enter、Tab=戻る"),
                       th->text, (int32_t)th->window_bg);
        y += cell_h + 4;
        img_draw_list(x, y, sel, NULL, 16);
        img_draw_footer("Up/Down select, Enter open, Tab back",
                        "上下=選択、Enter=開く、Tab=戻る");
        return;
    }
    char line[256];
    line[0] = '\0';
    for (int p = 0; p < 4; p++) {
        img_cat(line, sizeof(line), p == param ? "[" : " ");
        img_cat(line, sizeof(line), param_name(p));
        img_cat(line, sizeof(line), " ");
        img_cat_num(line, sizeof(line), values[p]);
        img_cat(line, sizeof(line), p == param ? "] " : "  ");
    }
    img_cat(line, sizeof(line), L("Filter: ", "フィルター: "));
    img_cat(line, sizeof(line), filter_name(filter));
    img_cat(line, sizeof(line), L("  Crop: ", "  切り抜き: "));
    img_cat_num(line, sizeof(line), CROPS[crop_idx]);
    img_cat(line, sizeof(line), "%");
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
        gui_text_small((uint32_t)x, (uint32_t)y, line2, th->dim,
                       (int32_t)th->window_bg);
        y += cell_h + 4;
    }
    img_preview(x, y, 480, 300, NULL, NULL);
    img_draw_footer(
        "Tab open, 1-4 param, Left/Right adjust, F filter, "
        "T rotate, H/V flip, C crop, 0 reset, S save",
        "Tab=開く、1-4=項目、左右=調整、F=フィルター、"
        "T=回転、H/V=反転、C=切り抜き、0=リセット、S=保存");
}

static void on_key(int c) {
    if (list_mode) {
        if (c == '\t') {
            list_mode = 0;
        } else if (c == KEY_UP && sel > 0) {
            sel--;
        } else if (c == KEY_DOWN && sel + 1 < img_count) {
            sel++;
        } else if ((c == '\n' || c == '\r')) {
            if (open_selected() == 0) {
                list_mode = 0;
                img_set_status("Adjust with Left/Right, "
                               "then S to save.",
                               "左右で調整し、Sで保存します",
                               0);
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
    } else if (c >= '1' && c <= '4') {
        param = c - '1';
    } else if (c == KEY_LEFT || c == KEY_RIGHT) {
        values[param] += c == KEY_RIGHT ? 10 : -10;
        if (values[param] > 100) values[param] = 100;
        if (values[param] < -100) values[param] = -100;
        recompute();
        log_state();
    } else if (c == 'f' || c == 'F') {
        filter = (filter + 1) % 4;
        recompute();
        log_state();
    } else if (c == 't' || c == 'T') {
        if (img_loaded) {
            /* 元画像自体を回す (作業領域は img_rgb)。 */
            int w = orig_w, h = orig_h;
            img_rotate90(img_orig, &w, &h, img_rgb);
            orig_w = w;
            orig_h = h;
            recompute();
            gui_log("photoedit: rotated");
            log_state();
        }
    } else if (c == 'h' || c == 'H') {
        if (img_loaded) {
            img_flip_h(img_orig, orig_w, orig_h);
            recompute();
            log_state();
        }
    } else if (c == 'v' || c == 'V') {
        if (img_loaded) {
            img_flip_v(img_orig, orig_w, orig_h);
            recompute();
            log_state();
        }
    } else if (c == 'c' || c == 'C') {
        crop_idx = (crop_idx + 1) % 3;
        recompute();
        log_state();
    } else if (c == '0') {
        values[0] = values[1] = values[2] = values[3] = 0;
        filter = 0;
        crop_idx = 0;
        recompute();
        log_state();
    } else if (c == 's' || c == 'S') {
        save();
    }
}

void app_main(void) {
    gui_log("photoedit: isolated app started");
    img_scan();
    /* 最初の画像を自動で開く (あれば)。 */
    if (img_count > 0) {
        sel = 0;
        (void)open_selected();
    }
    img_set_status("Tab opens a photo. Left/Right adjusts, "
                   "S saves adjusted.bmp.",
                   "Tabで写真を開き、左右で調整、Sで"
                   "adjusted.bmpに保存します",
                   0);
    log_state();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("photoedit: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
