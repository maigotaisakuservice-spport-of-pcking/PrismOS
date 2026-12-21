/* PrismOS — 画面キーボードの純粋ロジック */
#include "oskcore.h"

static const char *const ROWS_EN[OSK_ROWS] = {
    "1234567890", "qwertyuiop", "asdfghjkl;", "zxcvbnm,./"
};

/* 五十音 (あ行から、濁点なしの基本形)。 */
static const char *const KANA[OSK_ROWS][OSK_COLS] = {
    {"あ", "い", "う", "え", "お", "か", "き", "く", "け", "こ"},
    {"さ", "し", "す", "せ", "そ", "た", "ち", "つ", "て", "と"},
    {"な", "に", "ぬ", "ね", "の", "は", "ひ", "ふ", "へ", "ほ"},
    {"ま", "み", "む", "め", "も", "や", "ゆ", "よ", "ら", "り"},
};

const char *osk_row_en(int row) {
    if (row < 0 || row >= OSK_ROWS) return "";
    return ROWS_EN[row];
}

const char *osk_key_kana(int row, int col) {
    if (row < 0 || row >= OSK_ROWS ||
        col < 0 || col >= OSK_COLS) {
        return NULL;
    }
    return KANA[row][col];
}

int osk_buf_append(char *buf, size_t cap, const char *s) {
    size_t p = 0, n = 0;
    while (buf[p] != '\0') p++;
    while (s[n] != '\0') n++;
    if (p + n + 1 > cap) return 0;
    for (size_t i = 0; i < n; i++) buf[p + i] = s[i];
    buf[p + n] = '\0';
    return 1;
}

void osk_buf_backspace(char *buf) {
    size_t p = 0;
    while (buf[p] != '\0') p++;
    if (p == 0) return;
    p--;
    while (p > 0 && ((unsigned char)buf[p] & 0xC0) == 0x80) {
        p--;
    }
    buf[p] = '\0';
}
