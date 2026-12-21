/* PrismOS — スクリーンショット編集 (分離ゲスト)
 *
 * 110 本プログラム第 45 弾 (64/110)。画面キャプチャ
 * (委譲 syscall 93: シェルがフレームバッファを
 * 320x200 へ縮小して shot-src.bmp に保存) または
 * 既存の BMP/PNG/PPM 画像を開き、矢印・矩形・楕円・
 * 線・テキスト注釈・モザイクを焼き込んで
 * annotated.bmp に保存する (写真アプリで開ける)。
 *
 * 操作: C=キャプチャ、Tab=画像一覧から開く、
 * 1..6=道具 (矢印/矩形/楕円/線/文字/モザイク)、
 * 矢印キー=カーソル移動、Space=始点/終点の確定
 * (文字は入力して Enter で刻む)、色は R/G/B/Y/K/W、
 * S=保存、U=元に戻す (開き直し)。
 * 上限 320x200・256KB は画面にも明記する。
 */
#include "imgcommon.h"

#define TOOL_ARROW 0
#define TOOL_RECT 1
#define TOOL_ELLIPSE 2
#define TOOL_LINE 3
#define TOOL_TEXT 4
#define TOOL_MOSAIC 5

static int tool = TOOL_ARROW;
static int cx = 40, cy = 40;
static int ax = -1, ay = -1; /* 始点 (-1 = 未設定) */
static uint32_t color = 0xFF0000;
static int sel;
static int list_mode;
static char text_buf[32];
static int text_len;
static int preview_x, preview_y, preview_w, preview_h;
static gui_shotedit_io io;

static const char *tool_name(int t) {
    static const char *const en[6] = {"Arrow", "Rect", "Ellipse",
                                      "Line", "Text", "Mosaic"};
    static const char *const ja[6] = {"矢印", "矩形", "楕円",
                                      "線", "文字", "モザイク"};
    return LANG_JA ? ja[t] : en[t];
}

static void log_state(void) {
    char buf[128];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "shotedit: state loaded ");
    img_cat_num(buf, sizeof(buf), img_loaded);
    img_cat(buf, sizeof(buf), " size ");
    img_cat_num(buf, sizeof(buf), img_w);
    img_cat(buf, sizeof(buf), "x");
    img_cat_num(buf, sizeof(buf), img_h);
    img_cat(buf, sizeof(buf), " red ");
    img_cat_num(buf, sizeof(buf),
                img_loaded
                    ? (int)img_count_near(
                          img_rgb,
                          (size_t)img_w * (size_t)img_h,
                          0xFF0000, 0)
                    : 0);
    gui_log(buf);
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
        ax = ay = -1;
        cx = img_w / 4;
        cy = img_h / 4;
        img_set_status("Captured the screen (320x200). "
                       "Pick a tool and press Space twice.",
                       "画面を取り込みました (320x200)。"
                       "道具を選びSpaceを2回押してください",
                       0);
        gui_log("shotedit: captured");
        log_state();
    }
}

static void apply_shape(void) {
    if (!img_loaded || ax < 0) {
        return;
    }
    if (tool == TOOL_ARROW) {
        img_draw_arrow(img_rgb, img_w, img_h, ax, ay, cx, cy,
                       color, 3);
    } else if (tool == TOOL_RECT) {
        img_draw_rect(img_rgb, img_w, img_h, ax, ay, cx, cy,
                      color, 3);
    } else if (tool == TOOL_ELLIPSE) {
        img_draw_ellipse(img_rgb, img_w, img_h, ax, ay, cx, cy,
                         color, 3);
    } else if (tool == TOOL_LINE) {
        img_draw_line(img_rgb, img_w, img_h, ax, ay, cx, cy,
                      color, 3);
    } else if (tool == TOOL_MOSAIC) {
        img_mosaic(img_rgb, img_w, img_h, ax, ay, cx, cy, 8);
    }
    char buf[96];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "shotedit: drew ");
    img_cat(buf, sizeof(buf), tool_name(tool));
    gui_log(buf);
    ax = ay = -1;
    log_state();
}

static void save(void) {
    if (!img_loaded) {
        img_set_status("Nothing to save. Capture or open an "
                       "image first.",
                       "保存する画像がありません。先に"
                       "キャプチャか画像を開いてください",
                       1);
        return;
    }
    int n = img_save("annotated.bmp", IMG_FMT_BMP);
    if (n > 0) {
        char buf[160];
        buf[0] = '\0';
        img_cat(buf, sizeof(buf),
                L("Saved annotated.bmp (", "annotated.bmp に保存 ("));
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
        gui_log("shotedit: saved annotated.bmp");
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
                   L("Screenshot Editor (BMP/PNG/PPM, "
                     "max 320x200)",
                     "スクリーンショット編集 (BMP/PNG/PPM、"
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
    char line[192];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Tool: ", "道具: "));
    img_cat(line, sizeof(line), tool_name(tool));
    img_cat(line, sizeof(line), L("  cursor ", "  カーソル "));
    img_cat_num(line, sizeof(line), cx);
    img_cat(line, sizeof(line), ",");
    img_cat_num(line, sizeof(line), cy);
    if (ax >= 0) {
        img_cat(line, sizeof(line), L("  from ", "  始点 "));
        img_cat_num(line, sizeof(line), ax);
        img_cat(line, sizeof(line), ",");
        img_cat_num(line, sizeof(line), ay);
    }
    if (tool == TOOL_TEXT) {
        img_cat(line, sizeof(line), L("  text: ", "  文字: "));
        img_cat(line, sizeof(line), text_buf);
        img_cat(line, sizeof(line), "_");
    }
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    preview_x = x;
    preview_y = y;
    img_preview(x, y, (int)th->surf_w - 24,
                (int)th->surf_h - y - 3 * cell_h - 16,
                &preview_w, &preview_h);
    /* カーソルと始点をプレビュー上に示す。 */
    if (img_loaded && preview_w > 0) {
        int px = preview_x + cx * preview_w / img_w;
        int py = preview_y + cy * preview_h / img_h;
        gui_fill((uint32_t)(px - 6), (uint32_t)py, 13, 2, color);
        gui_fill((uint32_t)px, (uint32_t)(py - 6), 2, 13, color);
        if (ax >= 0) {
            int qx = preview_x + ax * preview_w / img_w;
            int qy = preview_y + ay * preview_h / img_h;
            gui_fill((uint32_t)(qx - 4), (uint32_t)(qy - 4), 9, 9,
                     color);
        }
    }
    img_draw_footer(
        "C capture, Tab open, 1-6 tool, arrows cursor, "
        "Space set/draw, R/G/B/Y/K/W color, S save",
        "C=キャプチャ、Tab=開く、1-6=道具、矢印=カーソル、"
        "Space=始点/描画、R/G/B/Y/K/W=色、S=保存");
}

static void on_key(int c) {
    if (list_mode) {
        if (c == '\t') {
            list_mode = 0;
        } else if (c == KEY_UP && sel > 0) {
            sel--;
        } else if (c == KEY_DOWN && sel + 1 < img_count) {
            sel++;
        } else if ((c == '\n' || c == '\r') && img_count > 0) {
            if (img_load(img_names[sel]) == 0) {
                list_mode = 0;
                ax = ay = -1;
                cx = img_w / 4;
                cy = img_h / 4;
                img_set_status("Opened. Pick a tool and press "
                               "Space twice.",
                               "開きました。道具を選びSpaceを"
                               "2回押してください",
                               0);
                gui_log("shotedit: opened image");
                log_state();
            }
        }
        return;
    }
    if (tool == TOOL_TEXT && c >= 32 && c < 127 &&
        c != '1' && text_len < 30) {
        /* 文字入力中は印字可能文字を集める。ただし
         * 道具切替の数字は下で処理する。 */
        if (!(c >= '1' && c <= '6' && text_len == 0)) {
            text_buf[text_len++] = (char)c;
            text_buf[text_len] = '\0';
            return;
        }
    }
    if (c == 8 || c == 127) {
        if (text_len > 0) {
            text_buf[--text_len] = '\0';
        }
        return;
    }
    if (c == 'c' || c == 'C') {
        capture();
    } else if (c == '\t') {
        img_scan();
        list_mode = 1;
        if (sel >= img_count) {
            sel = img_count > 0 ? img_count - 1 : 0;
        }
    } else if (c >= '1' && c <= '6') {
        tool = c - '1';
        ax = ay = -1;
    } else if (c == KEY_LEFT) {
        cx -= 8;
    } else if (c == KEY_RIGHT) {
        cx += 8;
    } else if (c == KEY_UP) {
        cy -= 8;
    } else if (c == KEY_DOWN) {
        cy += 8;
    } else if (c == ' ') {
        if (!img_loaded) {
            img_set_status("Capture or open an image first.",
                           "先にキャプチャか画像を開いて"
                           "ください",
                           1);
        } else if (tool == TOOL_TEXT) {
            img_set_status("Type text, then Enter stamps it.",
                           "文字を入力しEnterで刻みます", 0);
        } else if (ax < 0) {
            ax = cx;
            ay = cy;
        } else {
            apply_shape();
        }
    } else if (c == '\n' || c == '\r') {
        if (tool == TOOL_TEXT && img_loaded && text_len > 0) {
            img_draw_text(img_rgb, img_w, img_h, cx, cy, text_buf,
                          color, 2);
            gui_log("shotedit: drew text");
            text_len = 0;
            text_buf[0] = '\0';
            log_state();
        }
    } else if (c == 's' || c == 'S') {
        save();
    } else if (c == 'r' || c == 'R') {
        color = 0xFF0000;
    } else if (c == 'g' || c == 'G') {
        color = 0x00AA00;
    } else if (c == 'b' || c == 'B') {
        color = 0x0000FF;
    } else if (c == 'y' || c == 'Y') {
        color = 0xFFD60A;
    } else if (c == 'k' || c == 'K') {
        color = 0x000000;
    } else if (c == 'w' || c == 'W') {
        color = 0xFFFFFF;
    }
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (img_loaded) {
        if (cx >= img_w) cx = img_w - 1;
        if (cy >= img_h) cy = img_h - 1;
    }
}

static void on_click(int x, int y) {
    if (list_mode || !img_loaded || preview_w <= 0) {
        return;
    }
    if (x >= preview_x && x < preview_x + preview_w &&
        y >= preview_y && y < preview_y + preview_h) {
        cx = (x - preview_x) * img_w / preview_w;
        cy = (y - preview_y) * img_h / preview_h;
        if (tool != TOOL_TEXT) {
            if (ax < 0) {
                ax = cx;
                ay = cy;
            } else {
                apply_shape();
            }
        }
    }
}

void app_main(void) {
    gui_log("shotedit: isolated app started");
    img_scan();
    img_set_status("Press C to capture the screen, or Tab to "
                   "open a BMP/PNG/PPM image.",
                   "Cで画面を取り込むか、TabでBMP/PNG/PPM"
                   "画像を開いてください",
                   0);
    log_state();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("shotedit: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        switch (ev.type) {
        case GUI_EV_KEY:
            on_key((int)ev.code);
            break;
        case GUI_EV_CLICK:
            on_click(ev.x, ev.y);
            break;
        default:
            break;
        }
        draw();
    }
}
