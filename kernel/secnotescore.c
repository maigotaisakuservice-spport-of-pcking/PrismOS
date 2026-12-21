/* PrismOS - 秘密メモの純粋ロジック (第40弾 50/110)。
 * 形式と方針は secnotescore.h を参照。 */
#include "secnotescore.h"

static size_t sn_strlen(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') n++;
    return n;
}

int secnotes_title_ok(const char *s) {
    if (s == NULL || s[0] == '\0') return 0;
    if (sn_strlen(s) >= SECNOTES_TITLE_CAP) return 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F) return 0;
    }
    return 1;
}

int secnotes_body_ok(const char *s) {
    if (s == NULL) return 0;
    if (sn_strlen(s) >= SECNOTES_BODY_CAP) return 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c < 0x20 && c != '\n' && c != '\t') ||
            c == 0x7F) {
            return 0;
        }
    }
    return 1;
}

/* 10 進数を out へ書く。書いた桁数。 */
static size_t sn_put_dec(char *out, size_t cap, size_t v) {
    char rev[20];
    int n = 0;
    if (v == 0) rev[n++] = '0';
    while (v > 0) {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    if ((size_t)n > cap) return 0;
    for (int i = 0; i < n; i++) out[i] = rev[n - 1 - i];
    return (size_t)n;
}

size_t secnotes_serialize(const secnotes_entry *entries,
                          int count, char *out, size_t cap) {
    if (entries == NULL || out == NULL || count < 0 ||
        count > SECNOTES_MAX_ENTRIES) {
        return 0;
    }
    size_t p = 0;
    for (int i = 0; i < count; i++) {
        const secnotes_entry *e = &entries[i];
        if (!secnotes_title_ok(e->title) ||
            !secnotes_body_ok(e->body)) {
            return 0;
        }
        size_t tlen = sn_strlen(e->title);
        size_t blen = sn_strlen(e->body);
        /* "N " + tlen + " " + blen + "\n" + title + body
         * + "\n" */
        if (p + 2 > cap) return 0;
        out[p++] = 'N';
        out[p++] = ' ';
        size_t w = sn_put_dec(out + p, cap - p, tlen);
        if (w == 0) return 0;
        p += w;
        if (p + 1 > cap) return 0;
        out[p++] = ' ';
        w = sn_put_dec(out + p, cap - p, blen);
        if (w == 0) return 0;
        p += w;
        if (p + 1 + tlen + blen + 1 > cap) return 0;
        out[p++] = '\n';
        for (size_t k = 0; k < tlen; k++) out[p++] = e->title[k];
        for (size_t k = 0; k < blen; k++) out[p++] = e->body[k];
        out[p++] = '\n';
    }
    return p;
}

/* 10 進数を読む。読めたら *out に入れて次の位置、
 * 読めなければ (size_t)-1。桁あふれは上限で弾く
 * (ヘッダは信頼できない入力)。 */
static size_t sn_get_dec(const char *text, size_t len,
                         size_t pos, size_t *out) {
    if (pos >= len || text[pos] < '0' || text[pos] > '9') {
        return (size_t)-1;
    }
    size_t v = 0;
    while (pos < len && text[pos] >= '0' && text[pos] <= '9') {
        v = v * 10u + (size_t)(text[pos] - '0');
        if (v > SECNOTES_BODY_CAP) return (size_t)-1;
        pos++;
    }
    *out = v;
    return pos;
}

int secnotes_parse(const char *text, size_t len,
                   secnotes_entry *entries, int cap) {
    if (text == NULL || entries == NULL || cap < 0) return -1;
    if (cap > SECNOTES_MAX_ENTRIES) cap = SECNOTES_MAX_ENTRIES;
    size_t pos = 0;
    int count = 0;
    while (pos < len) {
        if (count >= cap) return -1;
        if (pos + 2 > len || text[pos] != 'N' ||
            text[pos + 1] != ' ') {
            return -1;
        }
        pos += 2;
        size_t tlen = 0, blen = 0;
        pos = sn_get_dec(text, len, pos, &tlen);
        if (pos == (size_t)-1) return -1;
        if (pos >= len || text[pos] != ' ') return -1;
        pos++;
        pos = sn_get_dec(text, len, pos, &blen);
        if (pos == (size_t)-1) return -1;
        if (pos >= len || text[pos] != '\n') return -1;
        pos++;
        if (tlen == 0 || tlen >= SECNOTES_TITLE_CAP ||
            blen >= SECNOTES_BODY_CAP) {
            return -1;
        }
        if (pos + tlen + blen + 1 > len) return -1;
        secnotes_entry *e = &entries[count];
        for (size_t k = 0; k < tlen; k++) {
            e->title[k] = text[pos + k];
        }
        e->title[tlen] = '\0';
        for (size_t k = 0; k < blen; k++) {
            e->body[k] = text[pos + tlen + k];
        }
        e->body[blen] = '\0';
        pos += tlen + blen;
        if (text[pos] != '\n') return -1;
        pos++;
        if (!secnotes_title_ok(e->title) ||
            !secnotes_body_ok(e->body)) {
            return -1;
        }
        count++;
    }
    return count;
}

static int sn_contains(const char *hay, const char *needle) {
    size_t hn = sn_strlen(hay);
    size_t nn = sn_strlen(needle);
    if (nn == 0) return 1;
    if (nn > hn) return 0;
    for (size_t i = 0; i + nn <= hn; i++) {
        size_t k = 0;
        while (k < nn && hay[i + k] == needle[k]) k++;
        if (k == nn) return 1;
    }
    return 0;
}

int secnotes_match(const secnotes_entry *e, const char *query) {
    if (e == NULL || query == NULL) return 0;
    if (query[0] == '\0') return 1;
    return sn_contains(e->title, query) ||
           sn_contains(e->body, query);
}

/* 1 文字の桁数とバイト数。継続バイト単独は 1 桁
 * 1 バイトとして進める (壊れた列でも止まらない)。 */
static int sn_char_cols(unsigned char c) {
    return c >= 0x80 ? 2 : 1;
}
static size_t sn_char_len(const char *text, size_t len,
                          size_t pos) {
    unsigned char c = (unsigned char)text[pos];
    size_t want = 1;
    if (c >= 0xF0) want = 4;
    else if (c >= 0xE0) want = 3;
    else if (c >= 0xC0) want = 2;
    if (pos + want > len) return 1;
    for (size_t k = 1; k < want; k++) {
        if (((unsigned char)text[pos + k] & 0xC0) != 0x80) {
            return 1;
        }
    }
    return want;
}

size_t secnotes_wrap_next(const char *text, size_t len,
                          size_t pos, int cols,
                          size_t *line_len) {
    if (cols < 2) cols = 2;
    if (pos > len) pos = len;
    size_t start = pos;
    int used = 0;
    while (pos < len) {
        if (text[pos] == '\n') {
            *line_len = pos - start;
            return pos + 1;
        }
        int w = sn_char_cols((unsigned char)text[pos]);
        if (used + w > cols && pos > start) break;
        used += w;
        pos += sn_char_len(text, len, pos);
    }
    *line_len = pos - start;
    return pos;
}

int secnotes_line_count(const char *text, int cols) {
    if (text == NULL) return 1;
    size_t len = sn_strlen(text);
    if (len == 0) return 1;
    int lines = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t ll = 0;
        size_t next = secnotes_wrap_next(text, len, pos, cols,
                                         &ll);
        lines++;
        if (next <= pos) break; /* 安全弁 */
        pos = next;
        /* 末尾の改行で終わる場合は空行を 1 行数える。 */
        if (pos == len && len > 0 && text[len - 1] == '\n') {
            lines++;
        }
    }
    return lines > 0 ? lines : 1;
}

size_t secnotes_utf8_prev_len(const char *s, size_t len) {
    if (s == NULL || len == 0) return 0;
    size_t n = 1;
    while (n < len && n < 4 &&
           ((unsigned char)s[len - n] & 0xC0) == 0x80) {
        n++;
    }
    return n;
}
