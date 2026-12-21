/* PrismOS — QRコード生成/読み取り (分離ゲスト)
 *
 * 110 本プログラム第 48 弾 (77/110)。テキスト/URL から
 * QR コード (バイトモード、バージョン 1〜6、誤り訂正
 * L/M/Q/H) を生成し、qr.bmp / qr.png へ保存する。
 * 読み取りは画像ファイル (BMP/PNG/PPM) からの復号で、
 * リードソロモン誤り訂正付き。軸に沿った画像のみ対応
 * で、カメラ撮影のような傾き・歪みは未対応 (実機
 * カメラ未検証)。
 *
 * 操作: 文字入力、Backspace=削除、左右=誤り訂正レベル、
 * Tab=画像一覧 (Enter=その画像を復号)、F6=BMP保存、
 * PgDn=PNG保存、PgUp=qr.bmp を読み戻して復号。
 * (F キーは全体ショートカットと重なるため F6 以外使わない)
 */
#include "imgcommon.h"
#include "../kernel/qrcore.h"
#include "../kernel/qrcore.c"

static int sel;
static int list_mode;
static char text[160] = "https://gakuboard.f5.si";
static int ec_level = QR_EC_M;
static uint8_t modules[QR_MAX_SIZE * QR_MAX_SIZE];
static int qr_size;
static int qr_version;
static int encode_ok;
static char decoded[256];
static int decoded_len = -1;
static int decoded_version;
static int decoded_ec;
static int last_saved;

static const char *ec_name(int ec) {
    static const char *const names[4] = {"L", "M", "Q", "H"};
    return names[ec & 3];
}

static void reencode(void) {
    encode_ok = qr_encode(text, ec_level, modules, &qr_size,
                          &qr_version) == 0;
}

static void log_state(const char *what) {
    char buf[256];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "qrcode: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " ok ");
    img_cat_num(buf, sizeof(buf), encode_ok);
    img_cat(buf, sizeof(buf), " version ");
    img_cat_num(buf, sizeof(buf), qr_version);
    img_cat(buf, sizeof(buf), " size ");
    img_cat_num(buf, sizeof(buf), qr_size);
    img_cat(buf, sizeof(buf), " ec ");
    img_cat(buf, sizeof(buf), ec_name(ec_level));
    img_cat(buf, sizeof(buf), " textlen ");
    img_cat_num(buf, sizeof(buf), (int)g_strlen(text));
    img_cat(buf, sizeof(buf), " saved ");
    img_cat_num(buf, sizeof(buf), last_saved);
    img_cat(buf, sizeof(buf), " decoded ");
    img_cat_num(buf, sizeof(buf), decoded_len);
    if (decoded_len > 0) {
        img_cat(buf, sizeof(buf), " match ");
        int match = g_strlen(decoded) == g_strlen(text);
        if (match) {
            for (size_t i = 0; text[i] != '\0'; i++) {
                if (decoded[i] != text[i]) {
                    match = 0;
                    break;
                }
            }
        }
        img_cat_num(buf, sizeof(buf), match);
    }
    gui_log(buf);
}

/* 現在の QR を img_rgb へ描く (静寂帯 4 モジュール)。 */
static int render_to_image(int scale) {
    if (!encode_ok) {
        return -1;
    }
    int dim = (qr_size + 8) * scale;
    if (dim > IMG_MAX_W || dim > IMG_MAX_H) {
        return -1;
    }
    img_w = dim;
    img_h = dim;
    for (int y = 0; y < dim; y++) {
        for (int x = 0; x < dim; x++) {
            int mx = x / scale - 4;
            int my = y / scale - 4;
            int dark = mx >= 0 && mx < qr_size && my >= 0 &&
                       my < qr_size &&
                       modules[my * qr_size + mx];
            uint8_t *p =
                img_rgb + ((size_t)y * (size_t)dim + x) * 3u;
            p[0] = p[1] = p[2] = dark ? 0 : 255;
        }
    }
    img_loaded = 1;
    return dim;
}

static void save_qr(int fmt, const char *name) {
    if (render_to_image(4) < 0) {
        img_set_status("Text too long for version 6.",
                       "長すぎます (バージョン6上限)", 1);
        return;
    }
    int n = img_save(name, fmt);
    if (n > 0) {
        last_saved = n;
        char buf[128];
        buf[0] = '\0';
        img_cat(buf, sizeof(buf), L("Saved ", "保存しました "));
        img_cat(buf, sizeof(buf), name);
        size_t i = 0;
        while (buf[i] != '\0' && i + 1 < sizeof(img_status)) {
            img_status[i] = buf[i];
            i++;
        }
        img_status[i] = '\0';
        img_status_err = 0;
        log_state("saved");
        img_scan();
    }
}

static void decode_current_image(const char *name) {
    decoded_len = qr_decode_image(img_rgb, img_w, img_h,
                                  decoded, sizeof(decoded),
                                  &decoded_version,
                                  &decoded_ec);
    if (decoded_len < 0) {
        img_set_status("No QR code found (axis-aligned "
                       "images only).",
                       "QRが見つかりません (軸に沿った"
                       "画像のみ対応)",
                       1);
    } else {
        img_set_status("QR decoded.", "QRを復号しました", 0);
    }
    (void)name;
    log_state("decoded");
}

static void read_back(void) {
    if (img_load("qr.bmp") != 0) {
        img_set_status("qr.bmp not found (save with F6).",
                       "qr.bmp がありません (F6で保存)", 1);
        return;
    }
    decode_current_image("qr.bmp");
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("QR Code (byte mode, version 1-6, "
                     "EC L/M/Q/H)",
                     "QRコード (バイトモード、"
                     "バージョン1-6、誤り訂正L/M/Q/H)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    if (list_mode) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("Decode an image: Up/Down + Enter, "
                         "Tab = back",
                         "画像を復号: 上下+Enter、Tab=戻る"),
                       th->text, (int32_t)th->window_bg);
        y += cell_h + 4;
        img_draw_list(x, y, sel, NULL, 16);
        img_draw_footer("Up/Down select, Enter decode, "
                        "Tab back",
                        "上下=選択、Enter=復号、Tab=戻る");
        return;
    }
    char line[320];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Text: ", "テキスト: "));
    img_cat(line, sizeof(line), text);
    img_cat(line, sizeof(line), "_");
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    line[0] = '\0';
    img_cat(line, sizeof(line), L("EC level: ", "誤り訂正: "));
    img_cat(line, sizeof(line), ec_name(ec_level));
    if (encode_ok) {
        img_cat(line, sizeof(line), L("  Version: ",
                                      "  バージョン: "));
        img_cat_num(line, sizeof(line), qr_version);
        img_cat(line, sizeof(line), "  ");
        img_cat_num(line, sizeof(line), qr_size);
        img_cat(line, sizeof(line), "x");
        img_cat_num(line, sizeof(line), qr_size);
    } else {
        img_cat(line, sizeof(line),
                L("  Too long", "  長すぎます"));
    }
    img_cat(line, sizeof(line), L("  Capacity: ", "  容量: "));
    img_cat_num(line, sizeof(line),
                qr_byte_capacity(6, ec_level));
    img_cat(line, sizeof(line), " B");
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->dim,
                   (int32_t)th->window_bg);
    y += cell_h + 6;
    if (encode_ok) {
        int scale = 280 / (qr_size + 8);
        if (scale < 2) scale = 2;
        int dim = (qr_size + 8) * scale;
        gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)dim,
                 (uint32_t)dim, 0xFFFFFF);
        for (int my = 0; my < qr_size; my++) {
            for (int mx = 0; mx < qr_size; mx++) {
                if (modules[my * qr_size + mx]) {
                    gui_fill((uint32_t)(x + (mx + 4) * scale),
                             (uint32_t)(y + (my + 4) * scale),
                             (uint32_t)scale, (uint32_t)scale,
                             0x000000);
                }
            }
        }
        y += dim + 6;
    }
    if (decoded_len >= 0) {
        line[0] = '\0';
        img_cat(line, sizeof(line),
                L("Decoded: ", "復号結果: "));
        img_cat(line, sizeof(line), decoded);
        gui_text_small((uint32_t)x, (uint32_t)y, line,
                       th->accent, (int32_t)th->window_bg);
    }
    img_draw_footer(
        "Type text, Left/Right EC level, Tab decode, "
        "F6 save BMP, PgDn save PNG, PgUp read back",
        "文字入力、左右=誤り訂正、Tab=画像復号、"
        "F6=BMP保存、PgDn=PNG保存、PgUp=読み戻し");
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
            if (sel < img_count &&
                img_load(img_names[sel]) == 0) {
                list_mode = 0;
                decode_current_image(img_names[sel]);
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
    } else if (c == 0x08 || c == 0x7F) {
        size_t n = g_strlen(text);
        if (n > 0) {
            text[n - 1] = '\0';
        }
        reencode();
        log_state("edit");
    } else if (c == KEY_RIGHT || c == KEY_LEFT) {
        ec_level = (ec_level + 1) % 4;
        reencode();
        log_state("ec");
    } else if (c == KEY_F6) {
        save_qr(IMG_FMT_BMP, "qr.bmp");
    } else if (c == KEY_PGDN) {
        save_qr(IMG_FMT_PNG, "qr.png");
    } else if (c == KEY_PGUP) {
        read_back();
    } else if (c >= 0x20 && c < 0x7F) {
        size_t n = g_strlen(text);
        if (n + 1 < sizeof(text)) {
            text[n] = (char)c;
            text[n + 1] = '\0';
        }
        reencode();
        log_state("edit");
    }
}

void app_main(void) {
    gui_log("qrcode: isolated app started");
    img_scan();
    reencode();
    img_set_status("Left/Right EC level, F6 save BMP, "
                   "PgDn save PNG, PgUp read back.",
                   "左右=誤り訂正、F6=BMP保存、"
                   "PgDn=PNG保存、PgUp=読み戻して復号",
                   0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("qrcode: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
