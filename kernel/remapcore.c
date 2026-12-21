/* PrismOS — キーリマップの純粋ロジック (95/110) */
#include "remapcore.h"

int remap_validate(const remap_pair *pairs, int count) {
    if (count < 0 || count > REMAP_MAX_PAIRS) {
        return 0;
    }
    if (count > 0 && pairs == NULL) {
        return 0;
    }
    for (int i = 0; i < count; i++) {
        if (pairs[i].from == 0 || pairs[i].from > 0x7F ||
            pairs[i].to == 0 || pairs[i].to > 0x7F ||
            pairs[i].from == pairs[i].to) {
            return 0;
        }
        for (int j = i + 1; j < count; j++) {
            if (pairs[i].from == pairs[j].from) {
                return 0;
            }
        }
    }
    return 1;
}

uint8_t remap_apply(const remap_pair *pairs, int count,
                    uint8_t sc) {
    if (sc == 0xE0 || pairs == NULL || count <= 0) {
        return sc;
    }
    uint8_t base = (uint8_t)(sc & 0x7F);
    for (int i = 0; i < count; i++) {
        if (pairs[i].from == base) {
            return (uint8_t)(pairs[i].to | (sc & 0x80));
        }
    }
    return sc;
}

uint8_t remap_lookup(const remap_pair *pairs, int count,
                     uint8_t from) {
    if (pairs != NULL) {
        for (int i = 0; i < count; i++) {
            if (pairs[i].from == from) {
                return pairs[i].to;
            }
        }
    }
    return from;
}

int remap_set(remap_pair *pairs, int count, uint8_t from,
              uint8_t to) {
    if (pairs == NULL || count < 0 ||
        count > REMAP_MAX_PAIRS || from == 0 ||
        from > 0x7F || to == 0 || to > 0x7F) {
        return -1;
    }
    for (int i = 0; i < count; i++) {
        if (pairs[i].from == from) {
            if (to == from) {
                for (int j = i + 1; j < count; j++) {
                    pairs[j - 1] = pairs[j];
                }
                return count - 1;
            }
            pairs[i].to = to;
            return count;
        }
    }
    if (to == from) {
        return count; /* 割り当てなしのまま */
    }
    if (count >= REMAP_MAX_PAIRS) {
        return -1;
    }
    pairs[count].from = from;
    pairs[count].to = to;
    return count + 1;
}

static char hex_digit(int v) {
    return (char)(v < 10 ? '0' + v : 'a' + (v - 10));
}

int remap_serialize(const remap_pair *pairs, int count,
                    char *buf, size_t cap) {
    if (buf == NULL || cap == 0 ||
        !remap_validate(pairs, count)) {
        return -1;
    }
    size_t need = count == 0
                      ? 0
                      : (size_t)count * 6 - 1;
    if (need + 1 > cap) {
        return -1;
    }
    size_t p = 0;
    for (int i = 0; i < count; i++) {
        if (i > 0) {
            buf[p++] = ',';
        }
        buf[p++] = hex_digit(pairs[i].from >> 4);
        buf[p++] = hex_digit(pairs[i].from & 0xF);
        buf[p++] = ':';
        buf[p++] = hex_digit(pairs[i].to >> 4);
        buf[p++] = hex_digit(pairs[i].to & 0xF);
    }
    buf[p] = '\0';
    return (int)p;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

int remap_parse(const char *text, remap_pair *pairs,
                int max_pairs) {
    if (text == NULL || pairs == NULL || max_pairs < 0) {
        return -1;
    }
    if (text[0] == '\0') {
        return 0;
    }
    int count = 0;
    const char *p = text;
    for (;;) {
        int f0 = hex_val(p[0]);
        int f1 = p[0] != '\0' ? hex_val(p[1]) : -1;
        if (f0 < 0 || f1 < 0 || p[2] != ':') {
            return -1;
        }
        int t0 = hex_val(p[3]);
        int t1 = p[3] != '\0' ? hex_val(p[4]) : -1;
        if (t0 < 0 || t1 < 0) {
            return -1;
        }
        if (count >= max_pairs ||
            count >= REMAP_MAX_PAIRS) {
            return -1;
        }
        pairs[count].from = (uint8_t)(f0 * 16 + f1);
        pairs[count].to = (uint8_t)(t0 * 16 + t1);
        count++;
        p += 5;
        if (p[0] == '\0') {
            break;
        }
        if (p[0] != ',' || p[1] == '\0') {
            return -1;
        }
        p++;
    }
    if (!remap_validate(pairs, count)) {
        return -1;
    }
    return count;
}

/* 対象キー: 修飾キーと特殊キーが中心。無変換 (0x7B)・
 * 変換 (0x79)・かな (0x70) は JIS 配列の実在コードで、
 * 素では文字を出さないため、割り当て先にすると
 * そのキーを無効化できる。 */
static const struct {
    uint8_t sc;
    const char *en;
    const char *ja;
} REMAP_KEYS[] = {
    {0x3A, "CapsLock", "CapsLock"},
    {0x1D, "Left Ctrl", "左Ctrl"},
    {0x01, "Esc", "Esc"},
    {0x38, "Left Alt", "左Alt"},
    {0x2A, "Left Shift", "左Shift"},
    {0x36, "Right Shift", "右Shift"},
    {0x0F, "Tab", "Tab"},
    {0x0E, "Backspace", "Backspace"},
    {0x1C, "Enter", "Enter"},
    {0x39, "Space", "Space"},
    {0x7B, "Muhenkan", "無変換"},
    {0x79, "Henkan", "変換"},
    {0x70, "Kana", "かな"},
    {0x29, "Hankaku/Zenkaku", "半角/全角"},
    {0x3B, "F1", "F1"},
    {0x3C, "F2", "F2"},
    {0x1E, "A", "A"},
    {0x2C, "Z", "Z"},
};

int remap_key_count(void) {
    return (int)(sizeof(REMAP_KEYS) / sizeof(REMAP_KEYS[0]));
}

uint8_t remap_key_scancode(int index) {
    if (index < 0 || index >= remap_key_count()) {
        return 0;
    }
    return REMAP_KEYS[index].sc;
}

const char *remap_key_name_en(int index) {
    if (index < 0 || index >= remap_key_count()) {
        return "?";
    }
    return REMAP_KEYS[index].en;
}

const char *remap_key_name_ja(int index) {
    if (index < 0 || index >= remap_key_count()) {
        return "?";
    }
    return REMAP_KEYS[index].ja;
}

int remap_key_index(uint8_t sc) {
    for (int i = 0; i < remap_key_count(); i++) {
        if (REMAP_KEYS[i].sc == sc) {
            return i;
        }
    }
    return -1;
}

static const struct {
    const char *en;
    const char *ja;
    remap_pair pairs[2];
    int count;
} REMAP_PRESETS[] = {
    {"CapsLock as Ctrl", "CapsLockをCtrlに",
     {{0x3A, 0x1D}, {0, 0}}, 1},
    {"Left Ctrl as CapsLock", "左CtrlをCapsLockに",
     {{0x1D, 0x3A}, {0, 0}}, 1},
    {"Swap CapsLock and Ctrl", "CapsLockとCtrlを入替",
     {{0x3A, 0x1D}, {0x1D, 0x3A}}, 2},
    {"Swap Esc and CapsLock", "EscとCapsLockを入替",
     {{0x01, 0x3A}, {0x3A, 0x01}}, 2},
    {"Muhenkan as Esc", "無変換をEscに",
     {{0x7B, 0x01}, {0, 0}}, 1},
    {"Henkan as Enter", "変換をEnterに",
     {{0x79, 0x1C}, {0, 0}}, 1},
};

int remap_preset_count(void) {
    return (int)(sizeof(REMAP_PRESETS) /
                 sizeof(REMAP_PRESETS[0]));
}

const char *remap_preset_name_en(int index) {
    if (index < 0 || index >= remap_preset_count()) {
        return "?";
    }
    return REMAP_PRESETS[index].en;
}

const char *remap_preset_name_ja(int index) {
    if (index < 0 || index >= remap_preset_count()) {
        return "?";
    }
    return REMAP_PRESETS[index].ja;
}

int remap_preset_pairs(int index, remap_pair *pairs,
                       int max_pairs) {
    if (index < 0 || index >= remap_preset_count() ||
        pairs == NULL ||
        max_pairs < REMAP_PRESETS[index].count) {
        return -1;
    }
    for (int i = 0; i < REMAP_PRESETS[index].count; i++) {
        pairs[i] = REMAP_PRESETS[index].pairs[i];
    }
    return REMAP_PRESETS[index].count;
}
