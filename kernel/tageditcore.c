/* 音楽タグ: WAV LIST/INFO と ID3v2 の読み書き。 */
#include "tageditcore.h"

static int eq4(const uint8_t *p, const char *s) {
    return p[0] == (uint8_t)s[0] && p[1] == (uint8_t)s[1] &&
           p[2] == (uint8_t)s[2] && p[3] == (uint8_t)s[3];
}
static uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t rd32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static void wr32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wr32be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static size_t slen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}
static void copy_field(char *dst, const uint8_t *src, size_t n) {
    size_t i = 0;
    while (i < n && src[i] && i + 1 < TAG_FIELD_MAX) {
        dst[i] = (char)src[i];
        i++;
    }
    dst[i] = '\0';
}

int tag_fmt_from_name(const char *name) {
    size_t n = slen(name);
    if (n < 4) return -1;
    const char *e = name + n - 4;
    char a = e[1], b = e[2], c = e[3];
    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
    if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    if (e[0] == '.' && a == 'w' && b == 'a' && c == 'v') return 0;
    if (e[0] == '.' && a == 'm' && b == 'p' && c == '3') return 1;
    return -1;
}

static char *wav_field(music_tags *t, const uint8_t *id) {
    if (eq4(id, "INAM")) return t->title;
    if (eq4(id, "IART")) return t->artist;
    if (eq4(id, "IPRD")) return t->album;
    if (eq4(id, "ICRD")) return t->year;
    if (eq4(id, "IGNR")) return t->genre;
    if (eq4(id, "ICMT")) return t->comment;
    return NULL;
}

static int wav_read(const uint8_t *d, size_t len,
                    music_tags *t) {
    if (len < 12 || !eq4(d, "RIFF") || !eq4(d + 8, "WAVE")) {
        return TAG_ERR_FORMAT;
    }
    size_t pos = 12;
    while (pos + 8 <= len) {
        uint32_t sz = rd32le(d + pos + 4);
        if ((size_t)sz > len || pos + 8 + sz > len) {
            return TAG_ERR_BROKEN;
        }
        if (eq4(d + pos, "LIST") && sz >= 4 &&
            eq4(d + pos + 8, "INFO")) {
            size_t p = pos + 12;
            size_t end = pos + 8 + sz;
            while (p + 8 <= end) {
                uint32_t s2 = rd32le(d + p + 4);
                if (p + 8 + s2 > end) return TAG_ERR_BROKEN;
                char *f = wav_field(t, d + p);
                if (f) {
                    copy_field(f, d + p + 8, s2);
                    t->has_tags = 1;
                }
                p += 8 + s2 + (s2 & 1u);
            }
        }
        pos += 8 + sz + (sz & 1u);
    }
    return TAG_OK;
}

/* ID3v2 テキストフレームを UTF-8 へ (enc 0/3 はそのまま、
 * enc 1/2 は UTF-16 の ASCII 範囲だけ写す)。 */
static void id3_text(char *dst, const uint8_t *p, size_t n) {
    dst[0] = '\0';
    if (n == 0) return;
    uint8_t enc = p[0];
    p++; n--;
    if (enc == 0 || enc == 3) {
        copy_field(dst, p, n);
        return;
    }
    int be = enc == 2;
    if (enc == 1 && n >= 2) {
        be = p[0] == 0xFE && p[1] == 0xFF;
        p += 2; n -= 2;
    }
    size_t o = 0;
    for (size_t i = 0; i + 1 < n && o + 1 < TAG_FIELD_MAX;
         i += 2) {
        uint32_t cp = be ? ((uint32_t)p[i] << 8) | p[i + 1]
                         : ((uint32_t)p[i + 1] << 8) | p[i];
        if (cp == 0) break;
        if (cp < 0x80) {
            dst[o++] = (char)cp;
        } else if (cp < 0x800 && o + 2 < TAG_FIELD_MAX) {
            dst[o++] = (char)(0xC0 | (cp >> 6));
            dst[o++] = (char)(0x80 | (cp & 0x3F));
        } else if (o + 3 < TAG_FIELD_MAX) {
            dst[o++] = (char)(0xE0 | (cp >> 12));
            dst[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            dst[o++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    dst[o] = '\0';
}

static char *id3_field(music_tags *t, const uint8_t *id) {
    if (eq4(id, "TIT2")) return t->title;
    if (eq4(id, "TPE1")) return t->artist;
    if (eq4(id, "TALB")) return t->album;
    if (eq4(id, "TYER") || eq4(id, "TDRC")) return t->year;
    if (eq4(id, "TCON")) return t->genre;
    return NULL;
}

/* ID3v2 ヘッダの全体長 (無ければ 0、壊れていれば負)。 */
static long id3_span(const uint8_t *d, size_t len, int *ver) {
    if (len < 10 || d[0] != 'I' || d[1] != 'D' || d[2] != '3') {
        return 0;
    }
    if (d[3] != 3 && d[3] != 4) return TAG_ERR_FORMAT;
    if ((d[6] | d[7] | d[8] | d[9]) & 0x80) {
        return TAG_ERR_BROKEN;
    }
    uint32_t sz = ((uint32_t)d[6] << 21) |
                  ((uint32_t)d[7] << 14) |
                  ((uint32_t)d[8] << 7) | d[9];
    if (10 + (size_t)sz > len) return TAG_ERR_BROKEN;
    *ver = d[3];
    return (long)(10 + sz);
}

static int mp3_read(const uint8_t *d, size_t len,
                    music_tags *t) {
    int ver = 0;
    long span = id3_span(d, len, &ver);
    if (span < 0) return (int)span;
    if (span == 0) return TAG_OK;
    size_t pos = 10;
    while (pos + 10 <= (size_t)span) {
        if (d[pos] == 0) break;
        uint32_t sz = ver == 4
            ? (((uint32_t)d[pos + 4] << 21) |
               ((uint32_t)d[pos + 5] << 14) |
               ((uint32_t)d[pos + 6] << 7) | d[pos + 7])
            : rd32be(d + pos + 4);
        if (pos + 10 + sz > (size_t)span) {
            return TAG_ERR_BROKEN;
        }
        char *f = id3_field(t, d + pos);
        if (f) {
            id3_text(f, d + pos + 10, sz);
            t->has_tags = 1;
        }
        if (eq4(d + pos, "COMM") && sz > 5) {
            /* enc + 言語3 + 説明(終端付き) の後が本文。 */
            const uint8_t *p = d + pos + 10;
            size_t q = 4;
            while (q < sz && p[q]) q++;
            if (q + 1 < sz) {
                copy_field(t->comment, p + q + 1, sz - q - 1);
                t->has_tags = 1;
            }
        }
        pos += 10 + sz;
    }
    return TAG_OK;
}

int tag_read(const uint8_t *data, size_t len, int fmt,
             music_tags *out) {
    for (size_t i = 0; i < sizeof(*out); i++) {
        ((uint8_t *)out)[i] = 0;
    }
    if (fmt == 0) return wav_read(data, len, out);
    if (fmt == 1) return mp3_read(data, len, out);
    return TAG_ERR_FORMAT;
}

static const char *fields_of(const music_tags *t, int i) {
    switch (i) {
    case 0: return t->title;
    case 1: return t->artist;
    case 2: return t->album;
    case 3: return t->year;
    case 4: return t->genre;
    default: return t->comment;
    }
}

static int wav_write(const uint8_t *d, size_t len,
                     const music_tags *t, uint8_t *out,
                     size_t cap) {
    if (len < 12 || !eq4(d, "RIFF") || !eq4(d + 8, "WAVE")) {
        return TAG_ERR_FORMAT;
    }
    static const char *const ids[6] = {"INAM", "IART", "IPRD",
                                       "ICRD", "IGNR", "ICMT"};
    /* INFO チャンクを組み立てる。 */
    uint8_t info[8 + 4 + 6 * (8 + TAG_FIELD_MAX + 1)];
    size_t ip = 0;
    for (int i = 0; i < 4; i++) info[ip++] = (uint8_t)"LIST"[i];
    ip += 4;
    for (int i = 0; i < 4; i++) info[ip++] = (uint8_t)"INFO"[i];
    for (int i = 0; i < 6; i++) {
        const char *v = fields_of(t, i);
        size_t n = slen(v);
        if (n == 0) continue;
        for (int k = 0; k < 4; k++) {
            info[ip++] = (uint8_t)ids[i][k];
        }
        wr32le(info + ip, (uint32_t)(n + 1));
        ip += 4;
        for (size_t k = 0; k < n; k++) info[ip++] = (uint8_t)v[k];
        info[ip++] = 0;
        if ((n + 1) & 1u) info[ip++] = 0;
    }
    wr32le(info + 4, (uint32_t)(ip - 8));
    /* 既存 LIST/INFO を除いて写し、data の前に挿入する。 */
    size_t op = 0;
    if (cap < 12) return TAG_ERR_NOMEM;
    for (int i = 0; i < 12; i++) out[op++] = d[i];
    int inserted = 0;
    size_t pos = 12;
    while (pos + 8 <= len) {
        uint32_t sz = rd32le(d + pos + 4);
        size_t chunk = 8 + (size_t)sz + (sz & 1u);
        if (pos + chunk > len) return TAG_ERR_BROKEN;
        int is_info = eq4(d + pos, "LIST") && sz >= 4 &&
                      eq4(d + pos + 8, "INFO");
        if (!is_info) {
            if (eq4(d + pos, "data") && !inserted) {
                if (op + ip > cap) return TAG_ERR_NOMEM;
                for (size_t k = 0; k < ip; k++) out[op++] = info[k];
                inserted = 1;
            }
            if (op + chunk > cap) return TAG_ERR_NOMEM;
            for (size_t k = 0; k < chunk; k++) {
                out[op++] = d[pos + k];
            }
        }
        pos += chunk;
    }
    if (!inserted) {
        if (op + ip > cap) return TAG_ERR_NOMEM;
        for (size_t k = 0; k < ip; k++) out[op++] = info[k];
    }
    if (pos < len) { /* 末尾の余りはそのまま */
        if (op + (len - pos) > cap) return TAG_ERR_NOMEM;
        while (pos < len) out[op++] = d[pos++];
    }
    wr32le(out + 4, (uint32_t)(op - 8));
    return (int)op;
}

static int mp3_write(const uint8_t *d, size_t len,
                     const music_tags *t, uint8_t *out,
                     size_t cap) {
    int ver = 0;
    long span = id3_span(d, len, &ver);
    if (span < 0) return (int)span;
    static const char *const ids[5] = {"TIT2", "TPE1", "TALB",
                                       "TYER", "TCON"};
    uint8_t frames[6 * (10 + TAG_FIELD_MAX + 4)];
    size_t fp = 0;
    for (int i = 0; i < 6; i++) {
        const char *v = fields_of(t, i);
        size_t n = slen(v);
        if (n == 0) continue;
        const char *id = i < 5 ? ids[i] : "COMM";
        for (int k = 0; k < 4; k++) frames[fp++] = (uint8_t)id[k];
        uint32_t payload = (uint32_t)(n + 1 + (i == 5 ? 4 : 0));
        wr32be(frames + fp, payload);
        fp += 4;
        frames[fp++] = 0;
        frames[fp++] = 0;
        frames[fp++] = 3; /* UTF-8 */
        if (i == 5) {
            frames[fp++] = 'e'; frames[fp++] = 'n';
            frames[fp++] = 'g'; frames[fp++] = 0;
        }
        for (size_t k = 0; k < n; k++) {
            frames[fp++] = (uint8_t)v[k];
        }
    }
    size_t audio = len - (size_t)span;
    if (10 + fp + audio > cap) return TAG_ERR_NOMEM;
    size_t op = 0;
    out[op++] = 'I'; out[op++] = 'D'; out[op++] = '3';
    out[op++] = 3; out[op++] = 0; out[op++] = 0;
    out[op++] = (uint8_t)((fp >> 21) & 0x7F);
    out[op++] = (uint8_t)((fp >> 14) & 0x7F);
    out[op++] = (uint8_t)((fp >> 7) & 0x7F);
    out[op++] = (uint8_t)(fp & 0x7F);
    for (size_t k = 0; k < fp; k++) out[op++] = frames[k];
    for (size_t k = 0; k < audio; k++) {
        out[op++] = d[span + (long)k];
    }
    return (int)op;
}

int tag_write(const uint8_t *data, size_t len, int fmt,
              const music_tags *tags, uint8_t *out, size_t cap) {
    if (fmt == 0) return wav_write(data, len, tags, out, cap);
    if (fmt == 1) return mp3_write(data, len, tags, out, cap);
    return TAG_ERR_FORMAT;
}
