/* PrismOS — カラーパレット (分離ゲスト)
 *
 * 110 本プログラム第 47 弾 (73/110)。RGB/HSV スライダー
 * と 16 進入力で色を選び、補色・類似色・トライアド・
 * 分割補色・明度違いの配色提案を表示する。パレット
 * (最大 16 色) は palette.txt へ保存 / 読み込みでき、
 * 色コードはクリップボードへコピーできる。
 *
 * 操作: M=RGB/HSV切替、Tab=項目選択、左右=値変更、
 * H=16進入力 (6桁+Enter)、A=パレットへ追加、
 * 上下=パレット選択、Enter=選択色を現在色に、
 * D=パレットから削除、S=保存、O=読込、Y=色コードコピー。
 */
#include "guilib.h"
#include "../kernel/palcore.h"
#include "../kernel/palcore.c"

static uint32_t cur = 0x0090FF;
static int mode_hsv; /* 0=RGB 1=HSV */
static int channel;  /* 0..2 */
static uint32_t palette[PAL_MAX_COLORS];
static int pal_count;
static int pal_sel;
static int hex_mode;
static char hex_buf[8];
static int hex_len;
static char status[160];
static int status_err;

static void cat(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    if (v < 0) {
        cat(buf, cap, "-");
        v = -v;
    }
    size_t p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}
static void set_status(const char *en, const char *ja,
                       int err) {
    const char *s = L(en, ja);
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = s[i];
        i++;
    }
    status[i] = '\0';
    status_err = err;
}

static void log_state(const char *what) {
    char hex[8], comp[8];
    pal_format_hex(cur, hex);
    pal_format_hex(pal_rotate_hue(cur, 180), comp);
    int h, s, v;
    pal_rgb_to_hsv(cur, &h, &s, &v);
    char buf[224];
    buf[0] = '\0';
    cat(buf, sizeof(buf), "palette: ");
    cat(buf, sizeof(buf), what);
    cat(buf, sizeof(buf), " color ");
    cat(buf, sizeof(buf), hex);
    cat(buf, sizeof(buf), " hsv ");
    cat_num(buf, sizeof(buf), h);
    cat(buf, sizeof(buf), ",");
    cat_num(buf, sizeof(buf), s);
    cat(buf, sizeof(buf), ",");
    cat_num(buf, sizeof(buf), v);
    cat(buf, sizeof(buf), " complement ");
    cat(buf, sizeof(buf), comp);
    cat(buf, sizeof(buf), " pal ");
    cat_num(buf, sizeof(buf), pal_count);
    gui_log(buf);
}

static int chan_value(int ch) {
    if (mode_hsv) {
        int h, s, v;
        pal_rgb_to_hsv(cur, &h, &s, &v);
        return ch == 0 ? h : ch == 1 ? s : v;
    }
    return (int)(cur >> (16 - 8 * ch)) & 0xFF;
}
static int chan_max(int ch) {
    return mode_hsv && ch == 0 ? 359 : 255;
}
static void chan_set(int ch, int value) {
    if (value < 0) value = 0;
    if (value > chan_max(ch)) value = chan_max(ch);
    if (mode_hsv) {
        int h, s, v;
        pal_rgb_to_hsv(cur, &h, &s, &v);
        if (ch == 0) h = value;
        if (ch == 1) s = value;
        if (ch == 2) v = value;
        cur = pal_hsv_to_rgb(h, s, v);
    } else {
        int shift = 16 - 8 * ch;
        cur = (cur & ~(0xFFu << shift)) |
              ((uint32_t)value << shift);
    }
}

static void save_palette(void) {
    static char buf[PAL_MAX_COLORS * 8 + 1];
    int n = pal_serialize(palette, pal_count, buf,
                          sizeof(buf));
    if (n < 0 || gui_file_write("palette.txt", buf,
                                (size_t)n) != 0) {
        set_status("Could not save palette.txt.",
                   "palette.txt を保存できませんでした", 1);
        return;
    }
    set_status("Saved palette.txt.",
               "palette.txt に保存しました", 0);
    log_state("saved");
}

static void load_palette(void) {
    static char buf[4096];
    long len = gui_file_read("palette.txt", buf,
                             sizeof(buf) - 1);
    if (len <= 0) {
        set_status("palette.txt not found.",
                   "palette.txt がありません", 1);
        return;
    }
    buf[len] = '\0';
    int bad = 0;
    pal_count = pal_parse(buf, (size_t)len, palette,
                          PAL_MAX_COLORS, &bad);
    pal_sel = 0;
    char msg[128];
    msg[0] = '\0';
    cat(msg, sizeof(msg),
        L("Loaded palette.txt: ", "palette.txt 読込: "));
    cat_num(msg, sizeof(msg), pal_count);
    cat(msg, sizeof(msg), L(" colors", " 色"));
    if (bad > 0) {
        cat(msg, sizeof(msg),
            L(", bad lines skipped: ", "、不正な行を除外: "));
        cat_num(msg, sizeof(msg), bad);
    }
    size_t i = 0;
    while (msg[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = msg[i];
        i++;
    }
    status[i] = '\0';
    status_err = 0;
    log_state("loaded");
}

static void swatch(int x, int y, int w, int h, uint32_t c,
                   const char *label) {
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)w,
             (uint32_t)h, c);
    char hex[8];
    pal_format_hex(c, hex);
    char line[64];
    line[0] = '\0';
    cat(line, sizeof(line), label);
    cat(line, sizeof(line), " ");
    cat(line, sizeof(line), hex);
    gui_text_small((uint32_t)x, (uint32_t)(y + h + 2), line,
                   g_theme.text,
                   (int32_t)g_theme.window_bg);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Color Palette (RGB/HSV, harmonies, "
                     "16 colors)",
                     "カラーパレット (RGB/HSV、配色提案、"
                     "16色)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 6;
    /* 現在色とスライダー。 */
    swatch(x, y, 120, 72, cur, L("Current", "現在色"));
    int sx = x + 150;
    static const char *const rgb_names[3] = {"R", "G", "B"};
    static const char *const hsv_names[3] = {"H", "S", "V"};
    for (int ch = 0; ch < 3; ch++) {
        int ry = y + ch * 30;
        char line[64];
        line[0] = '\0';
        cat(line, sizeof(line), ch == channel ? "[" : " ");
        cat(line, sizeof(line),
            mode_hsv ? hsv_names[ch] : rgb_names[ch]);
        cat(line, sizeof(line), " ");
        cat_num(line, sizeof(line), chan_value(ch));
        cat(line, sizeof(line), ch == channel ? "]" : " ");
        gui_text_small((uint32_t)sx, (uint32_t)ry, line,
                       ch == channel ? th->accent : th->text,
                       (int32_t)th->window_bg);
        int bar_x = sx + 90;
        int bar_w = 260;
        gui_fill((uint32_t)bar_x, (uint32_t)ry + 2,
                 (uint32_t)bar_w, 10, th->border);
        int fill = bar_w * chan_value(ch) / chan_max(ch);
        gui_fill((uint32_t)bar_x, (uint32_t)ry + 2,
                 (uint32_t)fill, 10, th->accent);
    }
    char mode_line[96];
    mode_line[0] = '\0';
    cat(mode_line, sizeof(mode_line),
        mode_hsv ? L("Mode: HSV (M)", "方式: HSV (M)")
                 : L("Mode: RGB (M)", "方式: RGB (M)"));
    if (hex_mode) {
        cat(mode_line, sizeof(mode_line), "   #");
        cat(mode_line, sizeof(mode_line), hex_buf);
        cat(mode_line, sizeof(mode_line), "_");
    }
    gui_text_small((uint32_t)sx, (uint32_t)(y + 92), mode_line,
                   th->dim, (int32_t)th->window_bg);
    y += 122;
    /* 配色提案。 */
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Harmonies", "配色提案"), th->accent,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    struct {
        const char *en;
        const char *ja;
        uint32_t c;
    } harm[7];
    harm[0].en = "Complement"; harm[0].ja = "補色";
    harm[0].c = pal_rotate_hue(cur, 180);
    harm[1].en = "Analogous+"; harm[1].ja = "類似+";
    harm[1].c = pal_rotate_hue(cur, 30);
    harm[2].en = "Analogous-"; harm[2].ja = "類似-";
    harm[2].c = pal_rotate_hue(cur, -30);
    harm[3].en = "Triad+"; harm[3].ja = "トライアド+";
    harm[3].c = pal_rotate_hue(cur, 120);
    harm[4].en = "Triad-"; harm[4].ja = "トライアド-";
    harm[4].c = pal_rotate_hue(cur, -120);
    harm[5].en = "Split+"; harm[5].ja = "分割補色+";
    harm[5].c = pal_rotate_hue(cur, 150);
    harm[6].en = "Shade"; harm[6].ja = "明度違い";
    harm[6].c = pal_shade(cur, 60);
    for (int i = 0; i < 7; i++) {
        swatch(x + i * 128, y, 112, 44, harm[i].c,
               L(harm[i].en, harm[i].ja));
    }
    y += 44 + cell_h + 12;
    /* パレット。 */
    char pline[96];
    pline[0] = '\0';
    cat(pline, sizeof(pline), L("Palette (", "パレット ("));
    cat_num(pline, sizeof(pline), pal_count);
    cat(pline, sizeof(pline), "/16)");
    gui_text_small((uint32_t)x, (uint32_t)y, pline, th->accent,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    for (int i = 0; i < pal_count; i++) {
        int px = x + (i % 8) * 112;
        int py = y + (i / 8) * 52;
        gui_fill((uint32_t)px, (uint32_t)py, 96, 32,
                 palette[i]);
        if (i == pal_sel) {
            gui_fill((uint32_t)px, (uint32_t)py, 96, 3,
                     th->accent);
            gui_fill((uint32_t)px, (uint32_t)py + 29, 96, 3,
                     th->accent);
        }
        char hex[8];
        pal_format_hex(palette[i], hex);
        gui_text_small((uint32_t)px, (uint32_t)(py + 34), hex,
                       th->dim, (int32_t)th->window_bg);
    }
    if (pal_count == 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("(empty: A adds the current color)",
                         "(空: Aで現在色を追加)"),
                       th->dim, (int32_t)th->window_bg);
    }
    if (status[0] != '\0') {
        gui_text_small(12,
                       (uint32_t)((int)th->surf_h -
                                  2 * cell_h - 6),
                       status,
                       status_err ? 0xE5484D : th->accent,
                       (int32_t)th->window_bg);
    }
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - cell_h - 4),
                   L("M mode, Tab channel, Left/Right adjust, "
                     "H hex, A add, Up/Down+Enter pick, "
                     "D delete, S/O save/load, Y copy",
                     "M=方式、Tab=項目、左右=調整、H=16進、"
                     "A=追加、上下+Enter=選択、D=削除、"
                     "S/O=保存/読込、Y=コピー"),
                   th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (hex_mode) {
        if (c == '\n' || c == '\r') {
            uint32_t parsed;
            hex_buf[hex_len] = '\0';
            if (hex_len == 6 &&
                pal_parse_hex(hex_buf, &parsed) == 0) {
                cur = parsed;
                set_status("Color set from hex.",
                           "16進で色を設定しました", 0);
                log_state("hex");
            } else {
                set_status("Enter 6 hex digits.",
                           "16進6桁を入力してください", 1);
            }
            hex_mode = 0;
        } else if (c == 0x7F || c == 0x08) {
            if (hex_len > 0) {
                hex_buf[--hex_len] = '\0';
            }
        } else if (hex_len < 6 &&
                   ((c >= '0' && c <= '9') ||
                    (c >= 'a' && c <= 'f') ||
                    (c >= 'A' && c <= 'F'))) {
            hex_buf[hex_len++] = (char)c;
            hex_buf[hex_len] = '\0';
        }
        return;
    }
    if (c == 'm' || c == 'M') {
        mode_hsv = !mode_hsv;
        log_state("mode");
    } else if (c == '\t') {
        channel = (channel + 1) % 3;
    } else if (c == KEY_LEFT) {
        chan_set(channel,
                 chan_value(channel) -
                     (mode_hsv && channel == 0 ? 5 : 8));
        log_state("adjust");
    } else if (c == KEY_RIGHT) {
        chan_set(channel,
                 chan_value(channel) +
                     (mode_hsv && channel == 0 ? 5 : 8));
        log_state("adjust");
    } else if (c == 'h' || c == 'H') {
        hex_mode = 1;
        hex_len = 0;
        hex_buf[0] = '\0';
        set_status("Type 6 hex digits, then Enter.",
                   "16進6桁を入力してEnter", 0);
    } else if (c == 'a' || c == 'A') {
        if (pal_count >= PAL_MAX_COLORS) {
            set_status("Palette is full (16).",
                       "パレットが満杯です (16)", 1);
        } else {
            palette[pal_count++] = cur;
            pal_sel = pal_count - 1;
            set_status("Added to palette.",
                       "パレットへ追加しました", 0);
            log_state("added");
        }
    } else if (c == KEY_UP) {
        if (pal_sel > 0) pal_sel--;
    } else if (c == KEY_DOWN) {
        if (pal_sel + 1 < pal_count) pal_sel++;
    } else if (c == '\n' || c == '\r') {
        if (pal_count > 0) {
            cur = palette[pal_sel];
            log_state("picked");
        }
    } else if (c == 'd' || c == 'D') {
        if (pal_count > 0) {
            for (int i = pal_sel; i + 1 < pal_count; i++) {
                palette[i] = palette[i + 1];
            }
            pal_count--;
            if (pal_sel >= pal_count && pal_sel > 0) {
                pal_sel--;
            }
            log_state("deleted");
        }
    } else if (c == 's' || c == 'S') {
        save_palette();
    } else if (c == 'o' || c == 'O') {
        load_palette();
    } else if (c == 'y' || c == 'Y') {
        char hex[8];
        pal_format_hex(cur, hex);
        if (gui_textclip_set(hex, 7, 0) == 0) {
            set_status("Color code copied.",
                       "色コードをコピーしました", 0);
            log_state("copied");
        } else {
            set_status("Copy failed.", "コピーできませんでした",
                       1);
        }
    }
}

void app_main(void) {
    gui_log("palette: isolated app started");
    set_status("H enters a hex color. A adds it to the "
               "palette, S saves palette.txt.",
               "Hで16進入力。Aでパレットへ追加、"
               "Sでpalette.txt保存",
               0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("palette: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
