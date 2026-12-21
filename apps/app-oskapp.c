/* PrismOS — 画面キーボード (分離ゲスト)
 *
 * 110 本プログラム第 52 弾 (93/110)。英数キーを
 * クリックするとシェルへキー注入され、フォーカス
 * 中のアプリへ物理キーと同じ経路で届く (この
 * アプリ自身がフォーカス中は入力欄に入る)。
 * かなキーは UTF-8 文字として入力欄へ入る。
 * シェルの画面キーボードパネル (他アプリでも
 * 使える) の表示切替もできる。
 *
 * 操作: クリック=入力、Tab=英数/かな切替、
 * o=シェルパネル切替、Enter=コピー、Backspace=削除。
 */
#include "guilib.h"
#include "../kernel/oskcore.h"
#include "../kernel/oskcore.c"

static char buf[OSK_BUF_MAX];
static int kana_mode;
static int panel_on;

#define KEY_X 40
#define KEY_Y 150
#define KEY_W 72
#define KEY_H 56
#define KEY_GAP 6

static void cat_str(char *b, size_t cap, const char *s) {
    size_t p = g_strlen(b);
    while (*s != '\0' && p + 1 < cap) b[p++] = *s++;
    b[p] = '\0';
}
static void cat_num(char *b, size_t cap, int v) {
    size_t p = g_strlen(b);
    if (p + 12 < cap) {
        char *e = g_append_u32(b + p, (uint32_t)v);
        *e = '\0';
    }
}

static void log_state(const char *what) {
    char b[384];
    b[0] = '\0';
    cat_str(b, sizeof(b), "oskapp: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " mode ");
    cat_str(b, sizeof(b), kana_mode ? "kana" : "en");
    cat_str(b, sizeof(b), " panel ");
    cat_num(b, sizeof(b), panel_on);
    cat_str(b, sizeof(b), " text [");
    cat_str(b, sizeof(b), buf);
    cat_str(b, sizeof(b), "]");
    gui_log(b);
}

static void a11y_op(uint32_t op, int code) {
    static gui_a11y_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = op;
    io.code = code;
    if (gui_a11y(&io) == 0) {
        panel_on = io.osk != 0;
    }
}

static void press_key(int row, int col) {
    if (kana_mode) {
        const char *k = osk_key_kana(row, col);
        if (k != NULL) {
            osk_buf_append(buf, sizeof(buf), k);
            log_state("kana");
        }
    } else {
        int code = (unsigned char)osk_row_en(row)[col];
        /* シェルへ注入。フォーカス中のアプリ (今は
         * このアプリ) へキーイベントとして戻る。 */
        a11y_op(GUI_A11Y_INJECT, code);
        log_state("injected");
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8,
                   L("On-Screen Keyboard", "画面キーボード"),
                   th->accent, (int32_t)th->window_bg);
    gui_fill_round(8, 40, 780, 56, 8, th->card);
    gui_text_aa(20, 56, buf[0] != '\0' ? buf : "_",
                th->text, (int32_t)th->card, 28);
    for (int r = 0; r < OSK_ROWS; r++) {
        for (int c = 0; c < OSK_COLS; c++) {
            int x = KEY_X + c * (KEY_W + KEY_GAP);
            int y = KEY_Y + r * (KEY_H + KEY_GAP);
            gui_fill_round((uint32_t)x, (uint32_t)y,
                           KEY_W, KEY_H, 8, th->card);
            char label[8];
            if (kana_mode) {
                const char *k = osk_key_kana(r, c);
                label[0] = '\0';
                cat_str(label, sizeof(label), k);
            } else {
                label[0] = osk_row_en(r)[c];
                label[1] = '\0';
            }
            gui_text_aa((uint32_t)(x + KEY_W / 2 - 10),
                        (uint32_t)(y + KEY_H / 2 - 14),
                        label, th->text,
                        (int32_t)th->card, 28);
        }
    }
    char status[160];
    status[0] = '\0';
    cat_str(status, sizeof(status),
            kana_mode ? L("Kana", "かな")
                      : L("English", "英数"));
    cat_str(status, sizeof(status),
            L("  Shell panel ", "  シェルパネル "));
    cat_str(status, sizeof(status),
            panel_on ? L("on", "入") : L("off", "切"));
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - 2 * cell_h - 6),
                   status, th->dim,
                   (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Click keys, Tab: en/kana, o: shell panel, Enter: copy text",
          "クリック=入力、Tab=英数/かな、o=シェルパネル、Enter=コピー"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (c == '\t') {
        kana_mode = !kana_mode;
        log_state("mode");
    } else if (c == 'o' || c == 'O') {
        a11y_op(GUI_A11Y_TOGGLE_OSK, 0);
        log_state("panel");
    } else if (c == '\r' || c == '\n') {
        gui_textclip_set(buf, g_strlen(buf), 0);
        log_state("copied");
    } else if (c == '\b' || c == 0x7F) {
        osk_buf_backspace(buf);
        log_state("backspace");
    } else if (c >= 0x20 && c < 0x7F) {
        char s[2] = {(char)c, '\0'};
        osk_buf_append(buf, sizeof(buf), s);
        log_state("typed");
    }
}

void app_main(void) {
    gui_log("oskapp: isolated app started");
    buf[0] = '\0';
    kana_mode = 0;
    a11y_op(GUI_A11Y_GET, 0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("oskapp: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        } else if (ev.type == GUI_EV_CLICK) {
            gui_theme_refresh();
            int mx = g_theme.mouse_x;
            int my = g_theme.mouse_y;
            int col = (mx - KEY_X) / (KEY_W + KEY_GAP);
            int row = (my - KEY_Y) / (KEY_H + KEY_GAP);
            if (mx >= KEY_X && my >= KEY_Y &&
                col >= 0 && col < OSK_COLS &&
                row >= 0 && row < OSK_ROWS &&
                (mx - KEY_X) % (KEY_W + KEY_GAP) < KEY_W &&
                (my - KEY_Y) % (KEY_H + KEY_GAP) < KEY_H) {
                press_key(row, col);
            }
        }
        draw();
    }
}
