/* PrismOS — IME 入力の共通部品 (分離ゲスト用)。
 * 変換エンジンはシェル保持で、確定文字列だけが
 * ゲストへ渡る。F9 でオン/オフ。 */
#ifndef PRISM_IMECOMMON_H
#define PRISM_IMECOMMON_H

#include "guilib.h"

static gui_ime_io ime_io;

/* UTF-8 の途中では切らずに文字列を足す。 */
static int ime_append(char *dst, size_t cap, const char *s) {
    size_t cur = g_strlen(dst);
    size_t i = 0;
    int all = 1;
    while (s[i] != '\0') {
        unsigned char c = (unsigned char)s[i];
        size_t step = c < 0x80 ? 1
                      : (c & 0xE0) == 0xC0 ? 2
                      : (c & 0xF0) == 0xE0 ? 3
                      : (c & 0xF8) == 0xF0 ? 4
                                           : 1;
        if (c < 0x20 || c == 0x7F) {
            i++;
            continue;
        }
        if (cur + step >= cap) {
            all = 0;
            break;
        }
        for (size_t k = 0; k < step && s[i + k] != '\0'; k++) {
            dst[cur++] = s[i + k];
        }
        i += step;
    }
    dst[cur] = '\0';
    return all;
}

static void ime_backspace(char *dst) {
    size_t n = g_strlen(dst);
    if (n == 0) {
        return;
    }
    n--;
    while (n > 0 && ((unsigned char)dst[n] & 0xC0) == 0x80) {
        n--;
    }
    dst[n] = '\0';
}

/* キーを IME へ渡す。消費したら 1 を返し、確定文字は
 * dst へ足す。F9 はここで切り替える。 */
static int ime_feed_into(int c, char *dst, size_t cap) {
    if (c == KEY_F9) {
        g_memset(&ime_io, 0, sizeof(ime_io));
        ime_io.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime_io);
        return 1;
    }
    g_memset(&ime_io, 0, sizeof(ime_io));
    ime_io.op = GUI_IME_FEED;
    ime_io.c = c;
    if (gui_ime(&ime_io) != 0) {
        return 0;
    }
    if (ime_io.commit[0] != '\0') {
        ime_append(dst, cap, ime_io.commit);
    }
    return ime_io.consumed != 0;
}

static void ime_query(void) {
    g_memset(&ime_io, 0, sizeof(ime_io));
    ime_io.op = GUI_IME_QUERY;
    (void)gui_ime(&ime_io);
}

/* 変換中パネルを画面下部 (bottom_y の上) へ描く。 */
static void ime_draw_panel(int bottom_y) {
    ime_query();
    if (!ime_io.on || !ime_io.active) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    int rows = 1 + (int)ime_io.cand_count;
    int w = 320;
    int h = rows * ch + 8;
    int px = 8;
    int py = bottom_y - h - 2;
    if (py < 0) {
        py = 0;
    }
    uint32_t panel = g_theme.title_bg;
    gui_fill((uint32_t)px, (uint32_t)py, (uint32_t)w,
             (uint32_t)h, panel);
    gui_fill((uint32_t)px, (uint32_t)py, (uint32_t)w, 2,
             g_theme.accent);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime_io.display, 0xFFFFFF, (int32_t)panel);
    for (uint32_t i = 0; i < ime_io.cand_count; i++) {
        int ry = py + 4 + (int)(i + 1) * ch;
        if ((int)i == (int)ime_io.cand_index) {
            gui_fill((uint32_t)(px + 2), (uint32_t)ry,
                     (uint32_t)(w - 4), (uint32_t)ch,
                     g_theme.accent);
        }
        char line[80];
        line[0] = (char)('1' + (int)i);
        line[1] = ' ';
        line[2] = '\0';
        ime_append(line, sizeof(line), ime_io.cand[i]);
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry, line,
                       0xFFFFFF, -1);
    }
}

#endif /* PRISM_IMECOMMON_H */
