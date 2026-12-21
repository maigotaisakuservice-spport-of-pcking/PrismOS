/* PrismOS — バーコード生成 (分離ゲスト)
 *
 * 110 本プログラム第 48 弾 (78/110)。JAN/EAN-13
 * (12 桁入力でチェックデジットを補い、13 桁入力では
 * 検証する) と CODE39 (開始/終了文字、任意で
 * モジュラス 43 チェック文字) を生成し、
 * barcode.bmp へ保存する。
 *
 * 操作: 文字入力、Backspace=削除、左右=規格切替、
 * 上下=CODE39 チェック文字切替、F6=BMP保存。
 * (F キーは全体ショートカットと重なるため F6 以外使わない)
 */
#include "imgcommon.h"
#include "../kernel/barcore.h"
#include "../kernel/barcore.c"

static char text[64] = "490123456789";
static int type_code39; /* 0=EAN-13 1=CODE39 */
static int add_check = 1;
static uint8_t modules[1024];
static int module_count;
static char full_text[80];
static char check_char;
static int encode_ok;
static int last_saved;

static void reencode(void) {
    check_char = 0;
    if (type_code39) {
        module_count = barcode_code39_modules(
            text, add_check, modules, sizeof(modules),
            &check_char);
        encode_ok = module_count > 0;
        full_text[0] = '\0';
        img_cat(full_text, sizeof(full_text), "*");
        img_cat(full_text, sizeof(full_text), text);
        if (add_check && check_char != 0) {
            char tmp[2] = {check_char, '\0'};
            img_cat(full_text, sizeof(full_text), tmp);
        }
        img_cat(full_text, sizeof(full_text), "*");
    } else {
        char full[14];
        module_count = barcode_ean13_modules(
            text, modules, sizeof(modules), full);
        encode_ok = module_count > 0;
        full_text[0] = '\0';
        if (encode_ok) {
            img_cat(full_text, sizeof(full_text), full);
            check_char = full[12];
        }
    }
}

static int module_checksum(void) {
    int sum = 0;
    for (int i = 0; i < module_count; i++) {
        sum = sum * 31 + modules[i] + 1;
    }
    return sum & 0xFFFF;
}

static void log_state(const char *what) {
    char buf[256];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "barcode: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " ok ");
    img_cat_num(buf, sizeof(buf), encode_ok);
    img_cat(buf, sizeof(buf), " type ");
    img_cat(buf, sizeof(buf),
            type_code39 ? "CODE39" : "EAN13");
    img_cat(buf, sizeof(buf), " modules ");
    img_cat_num(buf, sizeof(buf), module_count);
    img_cat(buf, sizeof(buf), " checksum ");
    img_cat_num(buf, sizeof(buf), module_checksum());
    img_cat(buf, sizeof(buf), " full ");
    img_cat(buf, sizeof(buf), full_text);
    img_cat(buf, sizeof(buf), " check ");
    if (check_char != 0) {
        char tmp[2] = {check_char, '\0'};
        img_cat(buf, sizeof(buf), tmp);
    } else {
        img_cat(buf, sizeof(buf), "-");
    }
    img_cat(buf, sizeof(buf), " saved ");
    img_cat_num(buf, sizeof(buf), last_saved);
    gui_log(buf);
}

static void save_bmp(void) {
    if (!encode_ok) {
        img_set_status("Invalid input for this symbology.",
                       "この規格では無効な入力です", 1);
        return;
    }
    int scale = 3;
    int quiet = 10;
    int dim_w = (module_count + quiet * 2) * scale;
    if (dim_w > IMG_MAX_W) {
        scale = 2;
        dim_w = (module_count + quiet * 2) * scale;
    }
    if (dim_w > IMG_MAX_W) {
        scale = 1;
        dim_w = (module_count + quiet * 2) * scale;
    }
    if (dim_w > IMG_MAX_W) {
        img_set_status("Barcode too wide to save.",
                       "幅が大きすぎて保存できません", 1);
        return;
    }
    int dim_h = 90;
    img_w = dim_w;
    img_h = dim_h;
    for (int y = 0; y < dim_h; y++) {
        for (int x = 0; x < dim_w; x++) {
            int mx = x / scale - quiet;
            int bar = mx >= 0 && mx < module_count &&
                      modules[mx] && y < 70;
            uint8_t *p =
                img_rgb + ((size_t)y * (size_t)dim_w + x) *
                              3u;
            p[0] = p[1] = p[2] = bar ? 0 : 255;
        }
    }
    /* 下部に文字を焼き込む。 */
    img_draw_text(img_rgb, dim_w, dim_h, quiet * scale, 74,
                  full_text, 0x000000, 1);
    img_loaded = 1;
    int n = img_save("barcode.bmp", IMG_FMT_BMP);
    if (n > 0) {
        last_saved = n;
        img_set_status("Saved barcode.bmp.",
                       "barcode.bmp に保存しました", 0);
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
                   L("Barcode (JAN/EAN-13, CODE39)",
                     "バーコード (JAN/EAN-13、CODE39)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    char line[320];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Input: ", "入力: "));
    img_cat(line, sizeof(line), text);
    img_cat(line, sizeof(line), "_");
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Type: ", "規格: "));
    img_cat(line, sizeof(line),
            type_code39 ? "CODE39" : "JAN/EAN-13");
    if (type_code39) {
        img_cat(line, sizeof(line),
                add_check ? L("  Check char: on",
                              "  チェック文字: あり")
                          : L("  Check char: off",
                              "  チェック文字: なし"));
    }
    if (encode_ok) {
        img_cat(line, sizeof(line), L("  Full: ", "  全体: "));
        img_cat(line, sizeof(line), full_text);
        img_cat(line, sizeof(line), L("  Modules: ",
                                      "  モジュール: "));
        img_cat_num(line, sizeof(line), module_count);
    } else {
        img_cat(line, sizeof(line),
                type_code39
                    ? L("  Invalid characters",
                        "  使えない文字があります")
                    : L("  Enter 12 digits (or 13 with "
                        "check digit)",
                        "  12桁入力 (13桁はチェック"
                        "デジット検証)"));
    }
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->dim,
                   (int32_t)th->window_bg);
    y += cell_h + 8;
    if (encode_ok) {
        int scale = 600 / (module_count + 20);
        if (scale < 1) scale = 1;
        if (scale > 4) scale = 4;
        int dim_w = (module_count + 20) * scale;
        gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)dim_w,
                 150, 0xFFFFFF);
        for (int i = 0; i < module_count; i++) {
            if (modules[i]) {
                gui_fill((uint32_t)(x + (i + 10) * scale),
                         (uint32_t)(y + 10), (uint32_t)scale,
                         110, 0x000000);
            }
        }
        gui_text_small((uint32_t)(x + 10 * scale),
                       (uint32_t)(y + 126), full_text,
                       0x000000, 0xFFFFFF);
    }
    img_draw_footer(
        "Type input, Left/Right symbology, "
        "Up/Down check char, F6 save BMP",
        "文字入力、左右=規格切替、上下=チェック文字、"
        "F6=BMP保存");
}

static void on_key(int c) {
    if (c == 0x08 || c == 0x7F) {
        size_t n = g_strlen(text);
        if (n > 0) {
            text[n - 1] = '\0';
        }
        reencode();
        log_state("edit");
    } else if (c == KEY_RIGHT || c == KEY_LEFT) {
        type_code39 = !type_code39;
        if (type_code39 &&
            g_strlen(text) == 12) {
            /* CODE39 の例へ切り替える。 */
            g_strcpy(text, "CODE39");
        }
        reencode();
        log_state("type");
    } else if (c == KEY_UP || c == KEY_DOWN) {
        add_check = !add_check;
        reencode();
        log_state("check");
    } else if (c == KEY_F6) {
        save_bmp();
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
    gui_log("barcode: isolated app started");
    img_scan();
    reencode();
    img_set_status("Left/Right switches EAN-13/CODE39. F6 saves "
                   "barcode.bmp.",
                   "左右でEAN-13/CODE39切替。F6でbarcode.bmp"
                   "保存",
                   0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("barcode: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
