/* PrismOS — エンコード変換 (enccore.h)。 */
#include "enccore.h"

#include "../shell/charset_tables.h"

/* ---- 共通 ---- */

typedef struct {
    uint8_t *out;
    size_t cap;
    size_t pos;
    int full;
} enc_writer;

static void wr_put(enc_writer *w, uint8_t b) {
    if (w->pos >= w->cap) {
        w->full = 1;
        return;
    }
    w->out[w->pos++] = b;
}

static int wr_finish(enc_writer *w, enc_result *res,
                     size_t replaced) {
    res->out_len = w->pos;
    res->replaced = replaced;
    return w->full ? ENC_ERR_OUTPUT_FULL : ENC_OK;
}

static int enc_check(const uint8_t *in, uint8_t *out,
                     enc_result *res) {
    if (res == NULL || in == NULL || out == NULL) {
        return ENC_ERR_BAD_ARG;
    }
    res->out_len = 0;
    res->replaced = 0;
    res->err_pos = 0;
    return ENC_OK;
}

static int is_space_byte(uint8_t c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int hex_value(uint8_t c) {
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

/* ---- Base64 ---- */

static const char B64_ALPHABET[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789+/";

int enc_base64_encode(const uint8_t *in, size_t in_len,
                      uint8_t *out, size_t out_cap,
                      enc_result *res) {
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    size_t i = 0;
    while (i + 3 <= in_len) {
        uint32_t v = ((uint32_t)in[i] << 16) |
                     ((uint32_t)in[i + 1] << 8) | in[i + 2];
        wr_put(&w, (uint8_t)B64_ALPHABET[(v >> 18) & 63]);
        wr_put(&w, (uint8_t)B64_ALPHABET[(v >> 12) & 63]);
        wr_put(&w, (uint8_t)B64_ALPHABET[(v >> 6) & 63]);
        wr_put(&w, (uint8_t)B64_ALPHABET[v & 63]);
        i += 3;
    }
    size_t rest = in_len - i;
    if (rest == 1) {
        uint32_t v = (uint32_t)in[i] << 16;
        wr_put(&w, (uint8_t)B64_ALPHABET[(v >> 18) & 63]);
        wr_put(&w, (uint8_t)B64_ALPHABET[(v >> 12) & 63]);
        wr_put(&w, '=');
        wr_put(&w, '=');
    } else if (rest == 2) {
        uint32_t v = ((uint32_t)in[i] << 16) |
                     ((uint32_t)in[i + 1] << 8);
        wr_put(&w, (uint8_t)B64_ALPHABET[(v >> 18) & 63]);
        wr_put(&w, (uint8_t)B64_ALPHABET[(v >> 12) & 63]);
        wr_put(&w, (uint8_t)B64_ALPHABET[(v >> 6) & 63]);
        wr_put(&w, '=');
    }
    return wr_finish(&w, res, 0);
}

static int b64_value(uint8_t c) {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

int enc_base64_decode(const uint8_t *in, size_t in_len,
                      uint8_t *out, size_t out_cap,
                      enc_result *res) {
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    /* 4 文字の組を集める。= は末尾の組でのみ許す。 */
    int vals[4];
    size_t val_pos[4];
    int n = 0;
    int pad = 0;
    size_t pad_pos = 0;
    for (size_t i = 0; i < in_len; i++) {
        uint8_t c = in[i];
        if (is_space_byte(c)) {
            continue;
        }
        if (c == '=') {
            if (n < 2) {
                res->err_pos = i;
                res->out_len = w.pos;
                return ENC_ERR_INPUT;
            }
            if (pad == 0) {
                pad_pos = i;
            }
            pad++;
            n++;
            if (n == 4) {
                break;
            }
            continue;
        }
        if (pad > 0) {
            /* = の後に文字が続くのは不正。 */
            res->err_pos = pad_pos;
            res->out_len = w.pos;
            return ENC_ERR_INPUT;
        }
        int v = b64_value(c);
        if (v < 0) {
            res->err_pos = i;
            res->out_len = w.pos;
            return ENC_ERR_INPUT;
        }
        vals[n] = v;
        val_pos[n] = i;
        n++;
        if (n == 4) {
            uint32_t x = ((uint32_t)vals[0] << 18) |
                         ((uint32_t)vals[1] << 12) |
                         ((uint32_t)vals[2] << 6) |
                         (uint32_t)vals[3];
            wr_put(&w, (uint8_t)(x >> 16));
            wr_put(&w, (uint8_t)(x >> 8));
            wr_put(&w, (uint8_t)x);
            n = 0;
        }
    }
    if (pad > 0) {
        /* = で終わった組。後ろに空白以外が無いか
         * 確かめる (上の break で抜けた場合)。 */
        if (n != 4) {
            res->err_pos = pad_pos;
            res->out_len = w.pos;
            return ENC_ERR_INPUT;
        }
        size_t i = pad_pos;
        int eq = 0;
        while (i < in_len &&
               (in[i] == '=' || is_space_byte(in[i]))) {
            if (in[i] == '=') {
                eq++;
            }
            i++;
        }
        if (i < in_len || eq != pad) {
            res->err_pos = pad_pos;
            res->out_len = w.pos;
            return ENC_ERR_INPUT;
        }
        int data = 4 - pad;
        if (data < 2) {
            res->err_pos = pad_pos;
            res->out_len = w.pos;
            return ENC_ERR_INPUT;
        }
        uint32_t x = (uint32_t)vals[0] << 18 |
                     (uint32_t)vals[1] << 12;
        wr_put(&w, (uint8_t)(x >> 16));
        if (data == 3) {
            x |= (uint32_t)vals[2] << 6;
            wr_put(&w, (uint8_t)(x >> 8));
        }
        return wr_finish(&w, res, 0);
    }
    if (n == 1) {
        /* 1 文字だけ残るのは不正。 */
        res->err_pos = val_pos[0];
        res->out_len = w.pos;
        return ENC_ERR_INPUT;
    }
    if (n >= 2) {
        /* = 詰め無しの末尾も受ける。 */
        uint32_t x = (uint32_t)vals[0] << 18 |
                     (uint32_t)vals[1] << 12;
        wr_put(&w, (uint8_t)(x >> 16));
        if (n == 3) {
            x |= (uint32_t)vals[2] << 6;
            wr_put(&w, (uint8_t)(x >> 8));
        }
    }
    return wr_finish(&w, res, 0);
}

/* ---- URL パーセント ---- */

static int url_unreserved(uint8_t c) {
    return (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.' ||
           c == '_' || c == '~';
}

int enc_url_encode(const uint8_t *in, size_t in_len,
                   uint8_t *out, size_t out_cap,
                   enc_result *res) {
    static const char HEX[] = "0123456789ABCDEF";
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    for (size_t i = 0; i < in_len; i++) {
        uint8_t c = in[i];
        if (url_unreserved(c)) {
            wr_put(&w, c);
        } else {
            wr_put(&w, '%');
            wr_put(&w, (uint8_t)HEX[c >> 4]);
            wr_put(&w, (uint8_t)HEX[c & 15]);
        }
    }
    return wr_finish(&w, res, 0);
}

int enc_url_decode(const uint8_t *in, size_t in_len,
                   uint8_t *out, size_t out_cap,
                   enc_result *res) {
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    for (size_t i = 0; i < in_len; i++) {
        uint8_t c = in[i];
        if (c == '%') {
            if (i + 2 >= in_len) {
                res->err_pos = i;
                res->out_len = w.pos;
                return ENC_ERR_INPUT;
            }
            int hi = hex_value(in[i + 1]);
            int lo = hex_value(in[i + 2]);
            if (hi < 0 || lo < 0) {
                res->err_pos = i;
                res->out_len = w.pos;
                return ENC_ERR_INPUT;
            }
            wr_put(&w, (uint8_t)(hi * 16 + lo));
            i += 2;
        } else if (c == '+') {
            wr_put(&w, ' ');
        } else {
            wr_put(&w, c);
        }
    }
    return wr_finish(&w, res, 0);
}

/* ---- 16進 ---- */

int enc_hex_encode(const uint8_t *in, size_t in_len,
                   uint8_t *out, size_t out_cap,
                   enc_result *res) {
    static const char HEX[] = "0123456789abcdef";
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    for (size_t i = 0; i < in_len; i++) {
        wr_put(&w, (uint8_t)HEX[in[i] >> 4]);
        wr_put(&w, (uint8_t)HEX[in[i] & 15]);
    }
    return wr_finish(&w, res, 0);
}

int enc_hex_decode(const uint8_t *in, size_t in_len,
                   uint8_t *out, size_t out_cap,
                   enc_result *res) {
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    int hi = -1;
    size_t hi_pos = 0;
    for (size_t i = 0; i < in_len; i++) {
        uint8_t c = in[i];
        if (is_space_byte(c)) {
            continue;
        }
        int v = hex_value(c);
        if (v < 0) {
            res->err_pos = i;
            res->out_len = w.pos;
            return ENC_ERR_INPUT;
        }
        if (hi < 0) {
            hi = v;
            hi_pos = i;
        } else {
            wr_put(&w, (uint8_t)(hi * 16 + v));
            hi = -1;
        }
    }
    if (hi >= 0) {
        /* 奇数桁。 */
        res->err_pos = hi_pos;
        res->out_len = w.pos;
        return ENC_ERR_INPUT;
    }
    return wr_finish(&w, res, 0);
}

/* ---- UTF-8 の読み書き ---- */

/* 1 文字読む。成功で消費バイト数 (1〜4) と
 * コードポイント、不正なら 0。 */
static size_t utf8_decode_one(const uint8_t *in,
                              size_t in_len, uint32_t *cp) {
    if (in_len == 0) {
        return 0;
    }
    uint8_t c = in[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    size_t need;
    uint32_t v;
    uint32_t min_v;
    if ((c & 0xE0) == 0xC0) {
        need = 2;
        v = c & 0x1F;
        min_v = 0x80;
    } else if ((c & 0xF0) == 0xE0) {
        need = 3;
        v = c & 0x0F;
        min_v = 0x800;
    } else if ((c & 0xF8) == 0xF0) {
        need = 4;
        v = c & 0x07;
        min_v = 0x10000;
    } else {
        return 0;
    }
    if (in_len < need) {
        return 0;
    }
    for (size_t i = 1; i < need; i++) {
        if ((in[i] & 0xC0) != 0x80) {
            return 0;
        }
        v = (v << 6) | (in[i] & 0x3F);
    }
    if (v < min_v || v > 0x10FFFF ||
        (v >= 0xD800 && v <= 0xDFFF)) {
        return 0;
    }
    *cp = v;
    return need;
}

static void utf8_write_one(enc_writer *w, uint32_t cp) {
    if (cp < 0x80) {
        wr_put(w, (uint8_t)cp);
    } else if (cp < 0x800) {
        wr_put(w, (uint8_t)(0xC0 | (cp >> 6)));
        wr_put(w, (uint8_t)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        wr_put(w, (uint8_t)(0xE0 | (cp >> 12)));
        wr_put(w, (uint8_t)(0x80 | ((cp >> 6) & 0x3F)));
        wr_put(w, (uint8_t)(0x80 | (cp & 0x3F)));
    } else {
        wr_put(w, (uint8_t)(0xF0 | (cp >> 18)));
        wr_put(w, (uint8_t)(0x80 | ((cp >> 12) & 0x3F)));
        wr_put(w, (uint8_t)(0x80 | ((cp >> 6) & 0x3F)));
        wr_put(w, (uint8_t)(0x80 | (cp & 0x3F)));
    }
}

int enc_utf8_valid(const uint8_t *in, size_t in_len) {
    if (in == NULL) {
        return 0;
    }
    size_t i = 0;
    while (i < in_len) {
        uint32_t cp = 0;
        size_t n = utf8_decode_one(in + i, in_len - i, &cp);
        if (n == 0) {
            return 0;
        }
        i += n;
    }
    return 1;
}

/* ---- 文字コード変換表の引き方 ---- */

/* 表は (コード << 16) | コードポイント の並びで、
 * コード順に並んでいる。 */
static uint32_t map_forward(const uint32_t *map, size_t count,
                            uint32_t code) {
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        uint32_t k = map[mid] >> 16;
        if (k == code) {
            return map[mid] & 0xFFFF;
        }
        if (k < code) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return 0;
}

/* 逆引き索引: (コードポイント << 16) | コード を
 * 昇順に並べたもの。初回に表から作る。静的領域に
 * 置く (Shift_JIS 約 27KB + EUC-JP 約 27KB)。 */
static uint32_t rev_sjis[SJIS_MAP_LEN];
static uint32_t rev_euc[EUCJP_MAP_LEN];
static int rev_ready;

static void rev_sort(uint32_t *a, size_t n) {
    /* クイックソート (再帰は深さ log n 程度)。 */
    if (n < 2) {
        return;
    }
    uint32_t pivot = a[n / 2];
    size_t i = 0;
    size_t j = n - 1;
    for (;;) {
        while (a[i] < pivot) {
            i++;
        }
        while (a[j] > pivot) {
            j--;
        }
        if (i >= j) {
            break;
        }
        uint32_t t = a[i];
        a[i] = a[j];
        a[j] = t;
        i++;
        j--;
    }
    rev_sort(a, i);
    rev_sort(a + i, n - i);
}

static void rev_build(void) {
    if (rev_ready) {
        return;
    }
    for (size_t i = 0; i < SJIS_MAP_LEN; i++) {
        rev_sjis[i] = ((SJIS_map[i] & 0xFFFF) << 16) |
                      (SJIS_map[i] >> 16);
    }
    for (size_t i = 0; i < EUCJP_MAP_LEN; i++) {
        rev_euc[i] = ((EUCJP_map[i] & 0xFFFF) << 16) |
                     (EUCJP_map[i] >> 16);
    }
    rev_sort(rev_sjis, SJIS_MAP_LEN);
    rev_sort(rev_euc, EUCJP_MAP_LEN);
    rev_ready = 1;
}

static uint32_t map_reverse(const uint32_t *rev, size_t count,
                            uint32_t cp) {
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        uint32_t k = rev[mid] >> 16;
        if (k == cp) {
            return rev[mid] & 0xFFFF;
        }
        if (k < cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return 0;
}

/* ---- 1 文字単位の変換 ---- */

/* 文字コードの種類。 */
enum { CS_SJIS = 0, CS_EUC = 1 };

/* Shift_JIS / EUC-JP の 1 文字を読む。成功で消費
 * バイト数とコードポイント、不正・未対応なら 0
 * (呼び出し側が置換して 1 バイト進めるか、
 * skip に入った分だけ進める)。 */
static size_t cs_decode_one(int cs, const uint8_t *in,
                            size_t in_len, uint32_t *cp,
                            size_t *skip) {
    *skip = 1;
    if (in_len == 0) {
        return 0;
    }
    uint8_t c = in[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    if (cs == CS_SJIS) {
        if (c >= 0xA1 && c <= 0xDF) {
            *cp = 0xFF61 + (uint32_t)(c - 0xA1);
            return 1;
        }
        int lead = (c >= 0x81 && c <= 0x9F) ||
                   (c >= 0xE0 && c <= 0xFC);
        if (!lead || in_len < 2) {
            return 0;
        }
        uint8_t t = in[1];
        int trail = (t >= 0x40 && t <= 0x7E) ||
                    (t >= 0x80 && t <= 0xFC);
        if (!trail) {
            return 0;
        }
        uint32_t v = map_forward(
            SJIS_map, SJIS_MAP_LEN,
            ((uint32_t)c << 8) | t);
        if (v == 0) {
            *skip = 2; /* 形は合っているが表に無い */
            return 0;
        }
        *cp = v;
        return 2;
    }
    /* EUC-JP */
    if (c == 0x8F) {
        /* JIS X 0212 は未対応。形が合っていれば
         * 3 バイトまとめて置換する。 */
        if (in_len >= 3 && in[1] >= 0xA1 && in[1] <= 0xFE &&
            in[2] >= 0xA1 && in[2] <= 0xFE) {
            *skip = 3;
        }
        return 0;
    }
    if (in_len < 2) {
        return 0;
    }
    uint8_t t = in[1];
    int pair = (c == 0x8E && t >= 0xA1 && t <= 0xDF) ||
               (c >= 0xA1 && c <= 0xFE && t >= 0xA1 &&
                t <= 0xFE);
    if (!pair) {
        return 0;
    }
    uint32_t v = map_forward(EUCJP_map, EUCJP_MAP_LEN,
                             ((uint32_t)c << 8) | t);
    if (v == 0) {
        *skip = 2;
        return 0;
    }
    *cp = v;
    return 2;
}

/* コードポイントを Shift_JIS / EUC-JP で書く。
 * 書けたら 1、表に無ければ 0 (何も書かない)。 */
static int cs_encode_one(int cs, enc_writer *w, uint32_t cp) {
    if (cp < 0x80) {
        wr_put(w, (uint8_t)cp);
        return 1;
    }
    if (cp >= 0xFF61 && cp <= 0xFF9F) {
        uint8_t kana = (uint8_t)(0xA1 + (cp - 0xFF61));
        if (cs == CS_SJIS) {
            wr_put(w, kana);
        } else {
            wr_put(w, 0x8E);
            wr_put(w, kana);
        }
        return 1;
    }
    rev_build();
    uint32_t code =
        cs == CS_SJIS
            ? map_reverse(rev_sjis, SJIS_MAP_LEN, cp)
            : map_reverse(rev_euc, EUCJP_MAP_LEN, cp);
    if (code == 0) {
        return 0;
    }
    wr_put(w, (uint8_t)(code >> 8));
    wr_put(w, (uint8_t)code);
    return 1;
}

static int cs_to_utf8(int cs, const uint8_t *in,
                      size_t in_len, uint8_t *out,
                      size_t out_cap, enc_result *res) {
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    size_t replaced = 0;
    size_t i = 0;
    while (i < in_len) {
        uint32_t cp = 0;
        size_t skip = 1;
        size_t n =
            cs_decode_one(cs, in + i, in_len - i, &cp, &skip);
        if (n == 0) {
            utf8_write_one(&w, 0xFFFD);
            replaced++;
            i += skip;
        } else {
            utf8_write_one(&w, cp);
            i += n;
        }
    }
    return wr_finish(&w, res, replaced);
}

static int utf8_to_cs(int cs, const uint8_t *in,
                      size_t in_len, uint8_t *out,
                      size_t out_cap, enc_result *res) {
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    size_t replaced = 0;
    size_t i = 0;
    while (i < in_len) {
        uint32_t cp = 0;
        size_t n =
            utf8_decode_one(in + i, in_len - i, &cp);
        if (n == 0) {
            wr_put(&w, '?');
            replaced++;
            i += 1;
            continue;
        }
        if (!cs_encode_one(cs, &w, cp)) {
            wr_put(&w, '?');
            replaced++;
        }
        i += n;
    }
    return wr_finish(&w, res, replaced);
}

static int cs_to_cs(int from, int to, const uint8_t *in,
                    size_t in_len, uint8_t *out,
                    size_t out_cap, enc_result *res) {
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    enc_writer w = {out, out_cap, 0, 0};
    size_t replaced = 0;
    size_t i = 0;
    while (i < in_len) {
        uint32_t cp = 0;
        size_t skip = 1;
        size_t n = cs_decode_one(from, in + i, in_len - i,
                                 &cp, &skip);
        if (n == 0) {
            wr_put(&w, '?');
            replaced++;
            i += skip;
            continue;
        }
        if (!cs_encode_one(to, &w, cp)) {
            wr_put(&w, '?');
            replaced++;
        }
        i += n;
    }
    return wr_finish(&w, res, replaced);
}

int enc_sjis_to_utf8(const uint8_t *in, size_t in_len,
                     uint8_t *out, size_t out_cap,
                     enc_result *res) {
    return cs_to_utf8(CS_SJIS, in, in_len, out, out_cap,
                      res);
}

int enc_euc_to_utf8(const uint8_t *in, size_t in_len,
                    uint8_t *out, size_t out_cap,
                    enc_result *res) {
    return cs_to_utf8(CS_EUC, in, in_len, out, out_cap, res);
}

int enc_utf8_to_sjis(const uint8_t *in, size_t in_len,
                     uint8_t *out, size_t out_cap,
                     enc_result *res) {
    return utf8_to_cs(CS_SJIS, in, in_len, out, out_cap,
                      res);
}

int enc_utf8_to_euc(const uint8_t *in, size_t in_len,
                    uint8_t *out, size_t out_cap,
                    enc_result *res) {
    return utf8_to_cs(CS_EUC, in, in_len, out, out_cap, res);
}

int enc_sjis_to_euc(const uint8_t *in, size_t in_len,
                    uint8_t *out, size_t out_cap,
                    enc_result *res) {
    return cs_to_cs(CS_SJIS, CS_EUC, in, in_len, out,
                    out_cap, res);
}

int enc_euc_to_sjis(const uint8_t *in, size_t in_len,
                    uint8_t *out, size_t out_cap,
                    enc_result *res) {
    return cs_to_cs(CS_EUC, CS_SJIS, in, in_len, out,
                    out_cap, res);
}

/* ---- 改行コード ---- */

int enc_newline_convert(const uint8_t *in, size_t in_len,
                        uint8_t *out, size_t out_cap,
                        int target, enc_result *res) {
    int rc = enc_check(in, out, res);
    if (rc != ENC_OK) {
        return rc;
    }
    if (target != ENC_NL_LF && target != ENC_NL_CRLF &&
        target != ENC_NL_CR) {
        return ENC_ERR_BAD_ARG;
    }
    enc_writer w = {out, out_cap, 0, 0};
    size_t i = 0;
    while (i < in_len) {
        uint8_t c = in[i];
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1 < in_len &&
                in[i + 1] == '\n') {
                i++; /* CRLF は 1 つの改行 */
            }
            if (target == ENC_NL_CRLF) {
                wr_put(&w, '\r');
                wr_put(&w, '\n');
            } else if (target == ENC_NL_CR) {
                wr_put(&w, '\r');
            } else {
                wr_put(&w, '\n');
            }
            i++;
        } else {
            wr_put(&w, c);
            i++;
        }
    }
    return wr_finish(&w, res, 0);
}
