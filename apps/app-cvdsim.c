/* PrismOS — 色覚シミュレーション (分離ゲスト)
 *
 * 110 本プログラム第 53 弾 (96/110)。BMP/PNG/PPM 画像
 * (上限 320x200・256KB) または画面キャプチャを、色覚
 * タイプ別 (1 型/1 型弱/2 型/2 型弱/3 型/3 型弱/
 * 1 色覚) の近似変換行列で変換し、元画像と並べて
 * 比較表示する。変換は Vienot/Brettel 系の簡略近似
 * であり、個人の見え方を正確に再現するものではない
 * (画面にも明記)。起動時は色帯サンプルを表示する。
 * 結果は cvdsim.bmp / cvdsim.png へ保存できる
 * (保護ファイルへの書き込みは委譲側で拒否)。
 *
 * 操作: Tab=画像一覧、Enter=開く、C=画面取込、
 * T/左右=タイプ切替、V=表示切替 (並置/結果のみ/
 * 元のみ)、S=BMP保存、P=PNG保存。
 */
#include "imgcommon.h"
#include "../kernel/cvdcore.h"
#include "../kernel/cvdcore.c"

static int sel;
static int list_mode;
static int cvd_type; /* 0..6、既定は 1 型 */
static int view_mode; /* 0=並置 1=結果のみ 2=元のみ */
static int orig_w, orig_h;
static char cur_name[64]; /* 空 = サンプル */
static int last_changed;
static gui_shotedit_io io;

static const char *type_label(int t) {
    static const char *const en[CVD_TYPE_COUNT] = {
        "Protanopia (type 1)", "Protanomaly (type 1 weak)",
        "Deuteranopia (type 2)",
        "Deuteranomaly (type 2 weak)",
        "Tritanopia (type 3)", "Tritanomaly (type 3 weak)",
        "Achromatopsia (monochrome)"};
    static const char *const ja[CVD_TYPE_COUNT] = {
        "1型 (赤錐体なし)", "1型弱", "2型 (緑錐体なし)",
        "2型弱", "3型 (青錐体なし)", "3型弱",
        "1色覚 (全色盲)"};
    return LANG_JA ? ja[t] : en[t];
}

static void recompute(void) {
    if (!img_loaded) {
        return;
    }
    img_w = orig_w;
    img_h = orig_h;
    last_changed = cvd_convert_image(
        cvd_type, img_rgb, img_orig,
        (size_t)orig_w * (size_t)orig_h);
    if (last_changed < 0) {
        last_changed = 0;
    }
}

static void log_probe(char *buf, size_t cap, const char *name,
                      int r, int g, int b) {
    uint8_t orr, og, ob;
    cvd_convert_pixel(cvd_type, (uint8_t)r, (uint8_t)g,
                      (uint8_t)b, &orr, &og, &ob);
    img_cat(buf, cap, " ");
    img_cat(buf, cap, name);
    img_cat(buf, cap, " ");
    img_cat_num(buf, cap, r);
    img_cat(buf, cap, " ");
    img_cat_num(buf, cap, g);
    img_cat(buf, cap, " ");
    img_cat_num(buf, cap, b);
    img_cat(buf, cap, " -> ");
    img_cat_num(buf, cap, orr);
    img_cat(buf, cap, " ");
    img_cat_num(buf, cap, og);
    img_cat(buf, cap, " ");
    img_cat_num(buf, cap, ob);
}

static void log_state(const char *what) {
    char buf[384];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "cvdsim: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " type ");
    img_cat_num(buf, sizeof(buf), cvd_type);
    img_cat(buf, sizeof(buf), " ");
    img_cat(buf, sizeof(buf), cvd_type_name(cvd_type));
    img_cat(buf, sizeof(buf), " size ");
    img_cat_num(buf, sizeof(buf), img_w);
    img_cat(buf, sizeof(buf), "x");
    img_cat_num(buf, sizeof(buf), img_h);
    img_cat(buf, sizeof(buf), " changed ");
    img_cat_num(buf, sizeof(buf), last_changed);
    log_probe(buf, sizeof(buf), "red", 255, 0, 0);
    log_probe(buf, sizeof(buf), "green", 0, 255, 0);
    log_probe(buf, sizeof(buf), "blue", 0, 0, 255);
    log_probe(buf, sizeof(buf), "white", 255, 255, 255);
    gui_log(buf);
}

static void make_sample(void) {
    static const uint8_t bands[8][3] = {
        {255, 0, 0},   {0, 255, 0},   {0, 0, 255},
        {255, 255, 0}, {0, 255, 255}, {255, 0, 255},
        {255, 255, 255}, {128, 128, 128}};
    orig_w = 320;
    orig_h = 200;
    for (int y = 0; y < orig_h; y++) {
        for (int x = 0; x < orig_w; x++) {
            const uint8_t *c = bands[x / 40];
            uint8_t *p = img_orig +
                         ((size_t)y * (size_t)orig_w + x) * 3u;
            p[0] = c[0];
            p[1] = c[1];
            p[2] = c[2];
        }
    }
    cur_name[0] = '\0';
    img_loaded = 1;
    recompute();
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
    gui_log("cvdsim: opened image");
    log_state("state");
    return 0;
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
        g_strcpy(cur_name, "shot-src.bmp");
        orig_w = img_w;
        orig_h = img_h;
        g_memcpy(img_orig, img_rgb,
                 (size_t)orig_w * (size_t)orig_h * 3u);
        recompute();
        img_set_status("Captured the screen (320x200).",
                       "画面を取り込みました (320x200)", 0);
        log_state("captured");
    }
}

static void save(int fmt) {
    if (!img_loaded) {
        img_set_status("Open an image first (Tab).",
                       "先に画像を開いてください (Tab)", 1);
        return;
    }
    recompute();
    const char *name = fmt == IMG_FMT_PNG ? "cvdsim.png"
                                          : "cvdsim.bmp";
    int n = img_save(name, fmt);
    if (n <= 0) {
        return;
    }
    img_set_status(fmt == IMG_FMT_PNG ? "Saved cvdsim.png."
                                      : "Saved cvdsim.bmp.",
                   fmt == IMG_FMT_PNG
                       ? "cvdsim.png に保存しました"
                       : "cvdsim.bmp に保存しました",
                   0);
    log_state("saved");
    /* img_save の作業領域は img_orig と共用体なので、
     * 元画像を読み直して復元する。 */
    if (cur_name[0] != '\0') {
        char keep[64];
        g_strcpy(keep, cur_name);
        if (img_load(keep) == 0) {
            orig_w = img_w;
            orig_h = img_h;
            g_memcpy(img_orig, img_rgb,
                     (size_t)orig_w * (size_t)orig_h * 3u);
        }
    } else {
        make_sample();
    }
    recompute();
    img_scan();
}

/* 任意バッファのプレビュー (img_preview と同じ方式)。 */
static void preview_buf(const uint8_t *buf, int x, int y,
                        int max_w, int max_h, int *out_w,
                        int *out_h) {
    int dw = max_w;
    int dh = dw * orig_h / orig_w;
    if (dh > max_h) {
        dh = max_h;
        dw = dh * orig_w / orig_h;
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int step_x = dw > 160 ? 4 : dw > 96 ? 3 : dw > 48 ? 2 : 1;
    int step_y = dh > 120 ? 4 : dh > 72 ? 3 : dh > 36 ? 2 : 1;
    for (int dy = 0; dy < dh; dy += step_y) {
        int sy = dy * orig_h / dh;
        int run_x = 0;
        uint32_t run_c = 0;
        for (int dx = 0; dx <= dw; dx += step_x) {
            uint32_t c = 0;
            if (dx < dw) {
                int sx = dx * orig_w / dw;
                const uint8_t *p =
                    buf + ((size_t)sy * (size_t)orig_w +
                           (size_t)sx) * 3u;
                c = ((uint32_t)(p[0] & 0xF0) << 16) |
                    ((uint32_t)(p[1] & 0xF0) << 8) |
                    (uint32_t)(p[2] & 0xF0);
            }
            if (dx == 0) {
                run_c = c;
                run_x = 0;
            } else if (c != run_c || dx >= dw) {
                int run_w = dx - run_x;
                if (run_x + run_w > dw) {
                    run_w = dw - run_x;
                }
                int run_h = step_y;
                if (dy + run_h > dh) {
                    run_h = dh - dy;
                }
                if (run_w > 0) {
                    gui_fill((uint32_t)(x + run_x),
                             (uint32_t)(y + dy),
                             (uint32_t)run_w, (uint32_t)run_h,
                             run_c);
                }
                run_c = c;
                run_x = dx;
            }
        }
    }
    if (out_w != NULL) *out_w = dw;
    if (out_h != NULL) *out_h = dh;
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Color Vision Simulator (BMP/PNG/PPM, "
                     "max 320x200)",
                     "色覚シミュレーション (BMP/PNG/PPM、"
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
    img_cat(line, sizeof(line), L("Type: ", "タイプ: "));
    img_cat(line, sizeof(line), type_label(cvd_type));
    img_cat(line, sizeof(line), "  (");
    img_cat_num(line, sizeof(line), cvd_type + 1);
    img_cat(line, sizeof(line), "/");
    img_cat_num(line, sizeof(line), CVD_TYPE_COUNT);
    img_cat(line, sizeof(line), ")");
    img_cat(line, sizeof(line), L("  Changed: ", "  変更: "));
    img_cat_num(line, sizeof(line), last_changed);
    img_cat(line, sizeof(line), " px  ");
    img_cat(line, sizeof(line),
            cur_name[0] != '\0'
                ? cur_name
                : L("(sample color bands)", "(サンプル色帯)"));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    gui_text_small(
        (uint32_t)x, (uint32_t)y,
        L("Approximate matrix simulation only; actual "
          "perception varies by person.",
          "近似行列による目安です。実際の見え方は個人差が"
          "あります"),
        th->dim, (int32_t)th->window_bg);
    y += cell_h + 6;
    int avail_w = (int)th->surf_w - 24;
    int avail_h = (int)th->surf_h - y - 3 * cell_h - 16;
    if (avail_h < 60) avail_h = 60;
    int pw = 0, ph = 0;
    if (view_mode == 0) {
        int half = (avail_w - 16) / 2;
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("Original", "元画像"), th->text,
                       (int32_t)th->window_bg);
        gui_text_small((uint32_t)(x + half + 16), (uint32_t)y,
                       L("Simulated", "シミュレーション結果"),
                       th->text, (int32_t)th->window_bg);
        preview_buf(img_orig, x, y + cell_h + 2, half,
                    avail_h - cell_h - 2, &pw, &ph);
        preview_buf(img_rgb, x + half + 16, y + cell_h + 2,
                    half, avail_h - cell_h - 2, &pw, &ph);
    } else {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       view_mode == 1
                           ? L("Simulated", "シミュレーション結果")
                           : L("Original", "元画像"),
                       th->text, (int32_t)th->window_bg);
        preview_buf(view_mode == 1 ? img_rgb : img_orig, x,
                    y + cell_h + 2, avail_w,
                    avail_h - cell_h - 2, &pw, &ph);
    }
    img_draw_footer(
        "Tab open, C capture, T/Left/Right type, V view, "
        "S save BMP, P save PNG",
        "Tab=開く、C=画面取込、T/左右=タイプ、V=表示、"
        "S=BMP保存、P=PNG保存");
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
    } else if (c == 't' || c == 'T' || c == KEY_RIGHT) {
        cvd_type = (cvd_type + 1) % CVD_TYPE_COUNT;
        recompute();
        log_state("type");
    } else if (c == KEY_LEFT) {
        cvd_type = (cvd_type + CVD_TYPE_COUNT - 1) %
                   CVD_TYPE_COUNT;
        recompute();
        log_state("type");
    } else if (c == 'v' || c == 'V') {
        view_mode = (view_mode + 1) % 3;
        log_state("view");
    } else if (c == 'c' || c == 'C') {
        capture();
    } else if (c == 's' || c == 'S') {
        save(IMG_FMT_BMP);
    } else if (c == 'p' || c == 'P') {
        save(IMG_FMT_PNG);
    }
}

void app_main(void) {
    gui_log("cvdsim: isolated app started");
    img_scan();
    make_sample();
    img_set_status("Sample color bands. T switches type, "
                   "Tab+Enter opens a file, C captures.",
                   "サンプル色帯表示中。Tでタイプ切替、"
                   "Tab+Enterでファイル、Cで画面取込",
                   0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("cvdsim: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
