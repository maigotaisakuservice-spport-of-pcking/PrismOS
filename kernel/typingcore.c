/* PrismOS — タイピング練習の純粋ロジック (実装) */
#include "typingcore.h"

static const char *const TEXTS[TYPING_LEVELS][TYPING_TEXTS_PER_LEVEL] = {
    {
        "the quick brown fox jumps over the lazy dog",
        "pack my box with five dozen liquor jugs",
        "how vexingly quick daft zebras jump",
    },
    {
        "Practice makes perfect, so type a little every day.",
        "The five boxing wizards jump quickly at dawn.",
        "Bright vixens jump; dozy fowl quack in the yard.",
    },
    {
        "In 2026, PrismOS shipped 110 built-in apps (batch 51).",
        "Jack amazed a few girls by dropping the antique vase!",
        "Two driven jocks help fax my big quiz #42 quickly.",
    },
};

const char *typing_text(int level, int index) {
    if (level < 0 || level >= TYPING_LEVELS) {
        level = 0;
    }
    if (index < 0 || index >= TYPING_TEXTS_PER_LEVEL) {
        index = 0;
    }
    return TEXTS[level][index];
}

int typing_text_count(int level) {
    (void)level;
    return TYPING_TEXTS_PER_LEVEL;
}

void typing_init(typing_state *st) {
    st->pos = 0;
    st->correct = 0;
    st->incorrect = 0;
    st->done = 0;
}

int typing_feed(typing_state *st, const char *text, int c) {
    if (st->done || text[st->pos] == '\0') {
        st->done = 1;
        return -1;
    }
    if (c < 0x20 || c > 0x7E) {
        return -1;
    }
    if (c == (uint8_t)text[st->pos]) {
        st->correct++;
        st->pos++;
        if (text[st->pos] == '\0') {
            st->done = 1;
        }
        return 1;
    }
    st->incorrect++;
    return 0;
}

int typing_accuracy_permille(const typing_state *st) {
    int total = st->correct + st->incorrect;
    if (total == 0) {
        return 1000;
    }
    return st->correct * 1000 / total;
}

int typing_wpm(const typing_state *st, int elapsed_sec) {
    if (elapsed_sec <= 0) {
        return 0;
    }
    /* (correct/5) 語を elapsed_sec 秒で打った換算。 */
    return st->correct * 60 / (5 * elapsed_sec);
}

static int append_int(char *buf, size_t cap, int p, int v) {
    char tmp[12];
    int t = 0;
    if (v < 0) {
        if (p + 1 < (int)cap) buf[p++] = '-';
        v = -v;
    }
    if (v == 0) tmp[t++] = '0';
    while (v > 0) {
        tmp[t++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (t > 0 && p + 1 < (int)cap) {
        buf[p++] = tmp[--t];
    }
    return p;
}

int typing_format_result(char *buf, size_t cap, int level,
                         const typing_state *st, int wpm) {
    int p = 0;
    p = append_int(buf, cap, p, level);
    if (p + 1 < (int)cap) buf[p++] = ' ';
    p = append_int(buf, cap, p, st->correct);
    if (p + 1 < (int)cap) buf[p++] = ' ';
    p = append_int(buf, cap, p, st->incorrect);
    if (p + 1 < (int)cap) buf[p++] = ' ';
    p = append_int(buf, cap, p, wpm);
    if (p + 1 < (int)cap) buf[p++] = '\n';
    if (p < (int)cap) buf[p] = '\0';
    return p;
}

static int parse_int(const char **pp, int *out) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    int sign = 1;
    if (*p == '-') {
        sign = -1;
        p++;
    }
    if (*p < '0' || *p > '9') {
        return -1;
    }
    int v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        p++;
    }
    *out = sign * v;
    *pp = p;
    return 0;
}

int typing_parse_result(const char *line, int *level, int *correct,
                        int *incorrect, int *wpm) {
    const char *p = line;
    if (parse_int(&p, level) != 0 ||
        parse_int(&p, correct) != 0 ||
        parse_int(&p, incorrect) != 0 ||
        parse_int(&p, wpm) != 0) {
        return -1;
    }
    return 0;
}
