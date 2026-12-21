/* PrismOS — 画像一括変換 (分離ゲスト)
 *
 * 110 本プログラム第 45 弾 (65/110)。BMP/PNG/PPM の
 * 画像を複数選択し、形式変換 (BMP/PNG/PPM の相互変換)
 * とリサイズ (100/75/50/25%) を一括実行する。結果は
 * ファイルごとに成功/失敗と理由を一覧表示する。
 * 出力名は「基名-conv.拡張子」。JPEG 等はコーデックが
 * 無いため一覧にも出さず画面に明記する。
 * 上限 320x200・256KB。
 *
 * 操作: 上下=選択、Space=選択切替、A=全選択/解除、
 * F=出力形式、Z=縮小率、Enter=一括変換、R=再走査。
 */
#include "imgcommon.h"

static int sel;
static uint8_t marked[IMG_MAX_FILES];
static int out_fmt = IMG_FMT_PNG;
static int scale_idx; /* 0=100 1=75 2=50 3=25 */
static const int SCALES[4] = {100, 75, 50, 25};
static char results[IMG_MAX_FILES][96];
static int result_count;
static int done_ok, done_ng;

static void log_state(void) {
    char buf[128];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "imgconv: state files ");
    img_cat_num(buf, sizeof(buf), img_count);
    img_cat(buf, sizeof(buf), " marked ");
    int m = 0;
    for (int i = 0; i < img_count; i++) {
        m += marked[i] ? 1 : 0;
    }
    img_cat_num(buf, sizeof(buf), m);
    img_cat(buf, sizeof(buf), " fmt ");
    img_cat(buf, sizeof(buf), img_fmt_ext(out_fmt));
    img_cat(buf, sizeof(buf), " scale ");
    img_cat_num(buf, sizeof(buf), SCALES[scale_idx]);
    gui_log(buf);
}

static void add_result(const char *name, const char *msg) {
    if (result_count >= IMG_MAX_FILES) {
        return;
    }
    char *r = results[result_count++];
    r[0] = '\0';
    img_cat(r, 96, name);
    img_cat(r, 96, ": ");
    img_cat(r, 96, msg);
}

static void convert_one(const char *name) {
    long len = gui_file_read(name, img_file, sizeof(img_file));
    if (len <= 0) {
        add_result(name, L("FAILED read error",
                           "失敗 読み取りエラー"));
        done_ng++;
        return;
    }
    int rc = img_decode(img_file, (size_t)len, img_rgb,
                        IMG_RGB_CAP, &img_w, &img_h, img_scratch,
                        sizeof(img_work.scratch));
    if (rc != IMG_OK) {
        add_result(name,
                   rc == IMG_ERR_TOO_BIG
                       ? L("FAILED too large (max 320x200)",
                           "失敗 大きすぎます (上限320x200)")
                   : rc == IMG_ERR_BROKEN
                       ? L("FAILED broken file",
                           "失敗 ファイルが壊れています")
                       : L("FAILED unsupported format",
                           "失敗 未対応の形式"));
        done_ng++;
        return;
    }
    int scale = SCALES[scale_idx];
    int ow = img_w * scale / 100;
    int oh = img_h * scale / 100;
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    const uint8_t *pixels = img_rgb;
    if (scale != 100) {
        img_resize(img_rgb, img_w, img_h, img_scratch, ow, oh);
        pixels = img_scratch;
    }
    /* PNG 符号化は作業領域を使うため、縮小結果が作業
     * 領域にある場合は img_rgb へ戻してから符号化する。 */
    if (pixels == img_scratch && out_fmt == IMG_FMT_PNG) {
        g_memcpy(img_rgb, img_scratch, (size_t)ow * (size_t)oh * 3u);
        pixels = img_rgb;
    }
    int saved_w = img_w, saved_h = img_h;
    img_w = ow;
    img_h = oh;
    /* img_save は img_rgb を見るため、縮小結果が作業
     * 領域にある場合は先に戻す。 */
    if (pixels != img_rgb) {
        g_memcpy(img_rgb, pixels, (size_t)ow * (size_t)oh * 3u);
    }
    char out_name[32];
    img_out_name(out_name, sizeof(out_name), name, "-conv",
                 out_fmt);
    int n = img_save(out_name, out_fmt);
    img_w = saved_w;
    img_h = saved_h;
    if (n <= 0) {
        add_result(name, L("FAILED write error (protected or "
                           "full)",
                           "失敗 書き込みエラー"));
        done_ng++;
        return;
    }
    char msg[96];
    msg[0] = '\0';
    img_cat(msg, sizeof(msg), L("OK -> ", "成功 -> "));
    img_cat(msg, sizeof(msg), out_name);
    img_cat(msg, sizeof(msg), " ");
    img_cat_num(msg, sizeof(msg), ow);
    img_cat(msg, sizeof(msg), "x");
    img_cat_num(msg, sizeof(msg), oh);
    img_cat(msg, sizeof(msg), " ");
    img_cat_num(msg, sizeof(msg), n);
    img_cat(msg, sizeof(msg), " B");
    add_result(name, msg);
    char buf[128];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "imgconv: converted ");
    img_cat(buf, sizeof(buf), name);
    img_cat(buf, sizeof(buf), " -> ");
    img_cat(buf, sizeof(buf), out_name);
    img_cat(buf, sizeof(buf), " ");
    img_cat_num(buf, sizeof(buf), ow);
    img_cat(buf, sizeof(buf), "x");
    img_cat_num(buf, sizeof(buf), oh);
    img_cat(buf, sizeof(buf), " ");
    img_cat_num(buf, sizeof(buf), n);
    gui_log(buf);
    done_ok++;
}

static void convert_all(void) {
    result_count = 0;
    done_ok = done_ng = 0;
    int any = 0;
    /* 変換で一覧が変わるため、名前を写してから回す。 */
    static char todo[IMG_MAX_FILES][64];
    int todo_n = 0;
    for (int i = 0; i < img_count; i++) {
        if (marked[i]) {
            g_strcpy(todo[todo_n++], img_names[i]);
            any = 1;
        }
    }
    if (!any) {
        img_set_status("Select images with Space first.",
                       "先にSpaceで画像を選択してください", 1);
        return;
    }
    for (int i = 0; i < todo_n; i++) {
        convert_one(todo[i]);
    }
    char buf[160];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), L("Done: ", "完了: "));
    img_cat_num(buf, sizeof(buf), done_ok);
    img_cat(buf, sizeof(buf), L(" converted, ", " 件変換、"));
    img_cat_num(buf, sizeof(buf), done_ng);
    img_cat(buf, sizeof(buf), L(" failed.", " 件失敗"));
    size_t i = 0;
    while (buf[i] != '\0' && i + 1 < sizeof(img_status)) {
        img_status[i] = buf[i];
        i++;
    }
    img_status[i] = '\0';
    img_status_err = done_ng > 0;
    char logbuf[96];
    logbuf[0] = '\0';
    img_cat(logbuf, sizeof(logbuf), "imgconv: done ok ");
    img_cat_num(logbuf, sizeof(logbuf), done_ok);
    img_cat(logbuf, sizeof(logbuf), " ng ");
    img_cat_num(logbuf, sizeof(logbuf), done_ng);
    gui_log(logbuf);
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
                   L("Image Batch Convert (BMP/PNG/PPM, "
                     "max 320x200)",
                     "画像一括変換 (BMP/PNG/PPM、上限320x200)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    char line[160];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Output: ", "出力: "));
    img_cat(line, sizeof(line),
            out_fmt == IMG_FMT_PNG ? "PNG"
            : out_fmt == IMG_FMT_PPM ? "PPM"
                                     : "BMP");
    img_cat(line, sizeof(line), L("  scale ", "  縮小率 "));
    img_cat_num(line, sizeof(line), SCALES[scale_idx]);
    img_cat(line, sizeof(line), "%");
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    int list_bottom = img_draw_list(x, y, sel, marked, 12);
    y = list_bottom + 8;
    if (result_count > 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("Results:", "結果:"), th->accent,
                       (int32_t)th->window_bg);
        y += cell_h;
        int maxr = ((int)th->surf_h - y - 3 * cell_h) / cell_h;
        for (int i = 0; i < result_count && i < maxr; i++) {
            gui_text_small((uint32_t)x, (uint32_t)(y + i * cell_h),
                           results[i], th->text,
                           (int32_t)th->window_bg);
        }
    }
    img_draw_footer(
        "Up/Down, Space mark, A all, F format, Z scale, "
        "Enter convert, R rescan",
        "上下、Space=選択、A=全選択、F=形式、Z=縮小率、"
        "Enter=変換、R=再走査");
}

static void on_key(int c) {
    if (c == KEY_UP && sel > 0) {
        sel--;
    } else if (c == KEY_DOWN && sel + 1 < img_count) {
        sel++;
    } else if (c == ' ' && img_count > 0) {
        marked[sel] = !marked[sel];
        log_state();
    } else if (c == 'a' || c == 'A') {
        int all = 1;
        for (int i = 0; i < img_count; i++) {
            if (!marked[i]) {
                all = 0;
            }
        }
        for (int i = 0; i < img_count; i++) {
            marked[i] = all ? 0 : 1;
        }
        log_state();
    } else if (c == 'f' || c == 'F') {
        out_fmt = (out_fmt + 1) % 3;
        log_state();
    } else if (c == 'z' || c == 'Z') {
        scale_idx = (scale_idx + 1) % 4;
        log_state();
    } else if (c == '\n' || c == '\r') {
        convert_all();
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
    int list_y = 10 + 2 * (cell_h + 4);
    if (y >= list_y) {
        int idx = (y - list_y) / cell_h;
        if (idx >= 0 && idx < img_count && idx < 12) {
            if (idx == sel) {
                marked[sel] = !marked[sel];
            } else {
                sel = idx;
            }
        }
    }
}

void app_main(void) {
    gui_log("imgconv: isolated app started");
    img_scan();
    img_set_status("Mark images with Space, choose format "
                   "and scale, then Enter.",
                   "Spaceで選択し、形式と縮小率を選んで"
                   "Enterで変換します",
                   0);
    log_state();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("imgconv: faulting now (on purpose)");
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
