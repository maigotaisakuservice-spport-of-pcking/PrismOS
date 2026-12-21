/* PrismOS — バーコード生成の純粋ロジック
 * (110 本プログラム第 48 弾)。 */
#include "barcore.h"

static int is_digit(char c) {
    return c >= '0' && c <= '9';
}

int barcode_ean13_check(const char *digits12) {
    if (digits12 == NULL) {
        return -1;
    }
    int sum = 0;
    for (int i = 0; i < 12; i++) {
        if (!is_digit(digits12[i])) {
            return -1;
        }
        int d = digits12[i] - '0';
        sum += (i % 2 == 0) ? d : d * 3;
    }
    if (digits12[12] != '\0') {
        return -1;
    }
    return (10 - sum % 10) % 10;
}

/* 左側 L コードと G コード (7 モジュール)。 */
static const char *const ean_l[10] = {
    "0001101", "0011001", "0010011", "0111101", "0100011",
    "0110001", "0101111", "0111011", "0110111", "0001011"};
static const char *const ean_g[10] = {
    "0100111", "0110011", "0011011", "0100001", "0011101",
    "0111001", "0000101", "0010001", "0001001", "0010111"};
/* 先頭数字による左 6 桁の L/G 並び (1=G)。 */
static const char *const ean_parity[10] = {
    "000000", "001011", "001101", "001110", "010011",
    "011001", "011100", "010101", "010110", "011010"};

int barcode_ean13_modules(const char *digits,
                          uint8_t *modules, int cap,
                          char *full_out) {
    if (digits == NULL || modules == NULL || cap < 95) {
        return -1;
    }
    int len = 0;
    while (digits[len] != '\0') {
        len++;
    }
    char full[14];
    if (len == 12) {
        int check = barcode_ean13_check(digits);
        if (check < 0) {
            return -1;
        }
        for (int i = 0; i < 12; i++) {
            full[i] = digits[i];
        }
        full[12] = (char)('0' + check);
    } else if (len == 13) {
        char first12[13];
        for (int i = 0; i < 12; i++) {
            first12[i] = digits[i];
        }
        first12[12] = '\0';
        int check = barcode_ean13_check(first12);
        if (check < 0 || !is_digit(digits[12]) ||
            digits[12] - '0' != check) {
            return -1;
        }
        for (int i = 0; i < 13; i++) {
            full[i] = digits[i];
        }
    } else {
        return -1;
    }
    full[13] = '\0';
    if (full_out != NULL) {
        for (int i = 0; i < 14; i++) {
            full_out[i] = full[i];
        }
    }
    int pos = 0;
    /* 左ガード。 */
    modules[pos++] = 1;
    modules[pos++] = 0;
    modules[pos++] = 1;
    const char *parity = ean_parity[full[0] - '0'];
    for (int i = 0; i < 6; i++) {
        int d = full[1 + i] - '0';
        const char *code = parity[i] == '1' ? ean_g[d]
                                            : ean_l[d];
        for (int j = 0; j < 7; j++) {
            modules[pos++] = (uint8_t)(code[j] == '1');
        }
    }
    /* 中央ガード。 */
    modules[pos++] = 0;
    modules[pos++] = 1;
    modules[pos++] = 0;
    modules[pos++] = 1;
    modules[pos++] = 0;
    for (int i = 0; i < 6; i++) {
        int d = full[7 + i] - '0';
        /* 右側 R コードは L コードの反転。 */
        for (int j = 0; j < 7; j++) {
            modules[pos++] =
                (uint8_t)(ean_l[d][j] == '0');
        }
    }
    /* 右ガード。 */
    modules[pos++] = 1;
    modules[pos++] = 0;
    modules[pos++] = 1;
    return pos; /* 95 */
}

/* CODE39: 文字集合 (値 = 添字) と 9 要素パターン
 * (1=太、0=細。バー/スペース交互でバーから始まる)。 */
static const char code39_chars[] =
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%";
static const char *const code39_patterns[43] = {
    "000110100", "100100001", "001100001", "101100000",
    "000110001", "100110000", "001110000", "000100101",
    "100100100", "001100100", "100001001", "001001001",
    "101001000", "000011001", "100011000", "001011000",
    "000001101", "100001100", "001001100", "000011100",
    "100000011", "001000011", "101000010", "000010011",
    "100010010", "001010010", "000000111", "100000110",
    "001000110", "000010110", "110000001", "011000001",
    "111000000", "010010001", "110010000", "011010000",
    "010000101", "110000100", "011000100", "010101000",
    "010100010", "010001010", "000101010"};
static const char code39_star[] = "010010100";

static int code39_value(char c) {
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    for (int i = 0; i < 43; i++) {
        if (code39_chars[i] == c) {
            return i;
        }
    }
    return -1;
}

static int code39_emit(const char *pattern, uint8_t *modules,
                       int cap, int pos) {
    for (int i = 0; i < 9; i++) {
        int width = pattern[i] == '1' ? 2 : 1;
        int bar = i % 2 == 0;
        for (int j = 0; j < width; j++) {
            if (pos >= cap) {
                return -1;
            }
            modules[pos++] = (uint8_t)bar;
        }
    }
    return pos;
}

int barcode_code39_modules(const char *text, int add_check,
                           uint8_t *modules, int cap,
                           char *check_out) {
    if (text == NULL || modules == NULL || cap <= 0) {
        return -1;
    }
    int len = 0;
    int sum = 0;
    while (text[len] != '\0') {
        int v = code39_value(text[len]);
        if (v < 0) {
            return -1;
        }
        sum += v;
        len++;
    }
    if (len == 0) {
        return -1;
    }
    int pos = code39_emit(code39_star, modules, cap, 0);
    if (pos < 0) {
        return -1;
    }
    for (int i = 0; i < len; i++) {
        if (pos >= cap) {
            return -1;
        }
        modules[pos++] = 0; /* 文字間ギャップ */
        pos = code39_emit(code39_patterns[code39_value(
                              text[i])],
                          modules, cap, pos);
        if (pos < 0) {
            return -1;
        }
    }
    if (add_check) {
        int v = sum % 43;
        if (check_out != NULL) {
            *check_out = code39_chars[v];
        }
        if (pos >= cap) {
            return -1;
        }
        modules[pos++] = 0;
        pos = code39_emit(code39_patterns[v], modules, cap,
                          pos);
        if (pos < 0) {
            return -1;
        }
    }
    if (pos >= cap) {
        return -1;
    }
    modules[pos++] = 0;
    pos = code39_emit(code39_star, modules, cap, pos);
    return pos;
}
