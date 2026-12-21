/* PrismOS — フラッシュカードの純粋ロジック実装。 */
#include "flashcore.h"

static int copy_field(char *dst, const char *src, size_t len) {
    if (len == 0 || len >= FLASH_TEXT_MAX) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        if ((unsigned char)src[i] < 0x20) {
            return 0;
        }
        dst[i] = src[i];
    }
    dst[len] = '\0';
    return 1;
}
static int parse_num(const char *s, size_t len, int *out) {
    if (len == 0 || len > 6) {
        return 0;
    }
    int v = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 1;
}

int flash_parse(const char *text, size_t len, flash_card *cards,
                int cap) {
    int n = 0;
    size_t p = 0;
    while (p < len && n < cap) {
        size_t start = p;
        while (p < len && text[p] != '\n') {
            p++;
        }
        size_t llen = p - start;
        if (p < len) {
            p++;
        }
        if (llen > 0 && text[start + llen - 1] == '\r') {
            llen--;
        }
        if (llen == 0 || text[start] == '#') {
            continue;
        }
        /* タブで最大 4 欄へ分ける。 */
        size_t fpos[4];
        size_t flen[4];
        int nf = 0;
        size_t cur = start;
        for (size_t i = 0; i <= llen && nf < 4; i++) {
            if (i == llen || text[start + i] == '\t') {
                fpos[nf] = cur;
                flen[nf] = start + i - cur;
                nf++;
                cur = start + i + 1;
            }
        }
        if (nf < 2) {
            continue;
        }
        flash_card c;
        c.correct = 0;
        c.wrong = 0;
        if (!copy_field(c.front, text + fpos[0], flen[0]) ||
            !copy_field(c.back, text + fpos[1], flen[1])) {
            continue;
        }
        if (nf >= 3) {
            parse_num(text + fpos[2], flen[2], &c.correct);
        }
        if (nf >= 4) {
            parse_num(text + fpos[3], flen[3], &c.wrong);
        }
        cards[n++] = c;
    }
    return n;
}

static int put_s(char *buf, size_t cap, size_t *pos,
                 const char *s) {
    while (*s != '\0') {
        if (*pos + 1 >= cap) {
            return -1;
        }
        buf[(*pos)++] = *s++;
    }
    return 0;
}
static int put_u(char *buf, size_t cap, size_t *pos, int v) {
    char tmp[12];
    int n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    }
    while (v > 0) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n > 0) {
        if (*pos + 1 >= cap) {
            return -1;
        }
        buf[(*pos)++] = tmp[--n];
    }
    return 0;
}

int flash_write(const flash_card *cards, int n, char *buf,
                size_t cap) {
    size_t pos = 0;
    for (int i = 0; i < n; i++) {
        if (put_s(buf, cap, &pos, cards[i].front) != 0 ||
            put_s(buf, cap, &pos, "\t") != 0 ||
            put_s(buf, cap, &pos, cards[i].back) != 0 ||
            put_s(buf, cap, &pos, "\t") != 0 ||
            put_u(buf, cap, &pos, cards[i].correct) != 0 ||
            put_s(buf, cap, &pos, "\t") != 0 ||
            put_u(buf, cap, &pos, cards[i].wrong) != 0 ||
            put_s(buf, cap, &pos, "\n") != 0) {
            return -1;
        }
    }
    if (pos >= cap) {
        return -1;
    }
    buf[pos] = '\0';
    return (int)pos;
}

void flash_shuffle(int *order, int n, uint32_t seed) {
    for (int i = 0; i < n; i++) {
        order[i] = i;
    }
    uint32_t s = seed ? seed : 1;
    for (int i = n - 1; i > 0; i--) {
        s = s * 1664525u + 1013904223u;
        int j = (int)((s >> 16) % (uint32_t)(i + 1));
        int t = order[i];
        order[i] = order[j];
        order[j] = t;
    }
}
