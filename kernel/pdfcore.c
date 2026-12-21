/* PrismOS — PDF パーサ/レンダラ (pdfcore.h)。
 *
 * 値 (pdf_val) は元のバイト列への参照として保持し、
 * 辞書・配列は走査して引く (AST を作らない)。
 * ストリーム展開は呼び出し側バッファ (doc 内) へ。
 * すべての走査に上限があり、壊れた入力でも止まる。
 */
#include "pdfcore.h"
#include "string.h"

#include "../shell/inflate.h"
#include "../shell/mldsa.h"
#include "../shell/sha3.h"

/* ---- 小物 ---- */

static int pdf_is_ws(uint8_t c) {
    return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 ||
           c == 32;
}
static int pdf_is_delim(uint8_t c) {
    return pdf_is_ws(c) || c == '(' || c == ')' || c == '<' ||
           c == '>' || c == '[' || c == ']' || c == '{' ||
           c == '}' || c == '/' || c == '%';
}
static int pdf_is_digit(uint8_t c) {
    return c >= '0' && c <= '9';
}
static int pdf_hexval(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static size_t pdf_slen(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') n++;
    return n;
}
static int pdf_memeq(const uint8_t *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != (uint8_t)b[i]) return 0;
    }
    return 1;
}
static pdf_fx fx_mul(pdf_fx a, pdf_fx b) {
    return (pdf_fx)(((int64_t)a * (int64_t)b) >> 16);
}
static pdf_fx fx_div(pdf_fx a, pdf_fx b) {
    if (b == 0) return 0;
    return (pdf_fx)(((int64_t)a << 16) / (int64_t)b);
}
static pdf_fx fx_abs(pdf_fx a) { return a < 0 ? -a : a; }
static int fx_round(pdf_fx a) {
    return (int)((a + (a >= 0 ? 32768 : -32768)) >> 16);
}
static pdf_fx fx_clamp(pdf_fx v, pdf_fx lo, pdf_fx hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* UTF-8 へ 1 文字。書いたバイト数を返す。 */
static int utf8_put(char *out, size_t cap, size_t *pos,
                    uint32_t cp) {
    char tmp[4];
    int n;
    if (cp < 0x80) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        tmp[0] = (char)(0xC0 | (cp >> 6));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        tmp[0] = (char)(0xE0 | (cp >> 12));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        tmp[0] = (char)(0xF0 | (cp >> 18));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    if (*pos + (size_t)n >= cap) return 0;
    for (int i = 0; i < n; i++) out[(*pos)++] = tmp[i];
    return n;
}

/* WinAnsi (CP1252) の 0x80-0x9F。 */
static const uint16_t winansi_hi[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020,
    0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D,
    0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D,
    0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A,
    0x0153, 0x009D, 0x017E, 0x0178,
};
static uint32_t winansi_cp(uint8_t c) {
    if (c >= 0x80 && c < 0xA0) return winansi_hi[c - 0x80];
    return c;
}

/* ---- 値の解析 ---- */

enum {
    V_NULL = 0,
    V_BOOL,
    V_INT,
    V_REAL,
    V_NAME,
    V_STR,    /* リテラル文字列 (生バイト列、未展開) */
    V_HEXSTR, /* 16 進文字列 (生) */
    V_ARRAY,  /* ptr/len は [ ] の内側 */
    V_DICT,   /* ptr/len は << >> の内側 */
    V_REF,
    V_STREAM, /* dict + ストリーム生データ */
    V_KEYWORD,
};

typedef struct {
    int type;
    int32_t i;
    pdf_fx fx;
    const uint8_t *ptr;
    size_t len;
    int ref_num;
    int ref_gen;
    const uint8_t *dict_ptr;
    size_t dict_len;
    const uint8_t *stream_ptr;
    size_t stream_len;
} pdf_val;

typedef struct {
    const uint8_t *p;
    const uint8_t *end;
} lexer;

static void lex_skip(lexer *lx) {
    for (;;) {
        while (lx->p < lx->end && pdf_is_ws(*lx->p)) lx->p++;
        if (lx->p < lx->end && *lx->p == '%') {
            while (lx->p < lx->end && *lx->p != '\n' &&
                   *lx->p != '\r')
                lx->p++;
            continue;
        }
        break;
    }
}

/* 数値かキーワードかを読む。読めたら 1。 */
static int lex_word(lexer *lx, const uint8_t **ptr, size_t *len) {
    lex_skip(lx);
    if (lx->p >= lx->end) return 0;
    const uint8_t *s = lx->p;
    while (lx->p < lx->end && !pdf_is_delim(*lx->p)) lx->p++;
    if (lx->p == s) return 0;
    *ptr = s;
    *len = (size_t)(lx->p - s);
    return 1;
}

/* 数値トークンを解釈する。整数なら *is_int=1。 */
static int parse_number(const uint8_t *s, size_t len,
                        int32_t *iv, pdf_fx *fx, int *is_int) {
    size_t i = 0;
    int neg = 0;
    if (i < len && (s[i] == '+' || s[i] == '-')) {
        neg = s[i] == '-';
        i++;
    }
    int64_t whole = 0;
    int digits = 0;
    while (i < len && pdf_is_digit(s[i])) {
        whole = whole * 10 + (s[i] - '0');
        if (whole > 2000000000LL) whole = 2000000000LL;
        i++;
        digits++;
    }
    int64_t frac = 0;
    int64_t fdiv = 1;
    int dot = 0;
    if (i < len && s[i] == '.') {
        dot = 1;
        i++;
        while (i < len && pdf_is_digit(s[i])) {
            if (fdiv < 1000000) {
                frac = frac * 10 + (s[i] - '0');
                fdiv *= 10;
            }
            i++;
            digits++;
        }
    }
    if (digits == 0 || i != len) return 0;
    int64_t v = (whole << 16) + (frac << 16) / fdiv;
    if (neg) v = -v;
    if (v > 0x7FFFFFFFLL) v = 0x7FFFFFFFLL;
    if (v < -0x7FFFFFFFLL) v = -0x7FFFFFFFLL;
    *fx = (pdf_fx)v;
    *iv = (int32_t)(neg ? -whole : whole);
    *is_int = !dot;
    return 1;
}

static int parse_val(pdf_doc *doc, lexer *lx, pdf_val *out,
                     int depth);

/* 括弧対応の生スパン [start, end) を取る。open/close は
 * 1 バイト (配列) か 2 バイト (辞書 << >>)。 */
static int scan_span(lexer *lx, int dict, const uint8_t **ptr,
                     size_t *len) {
    const uint8_t *start = lx->p;
    int depth = 0;
    const uint8_t *p = lx->p;
    while (p < lx->end) {
        uint8_t c = *p;
        if (c == '%') {
            while (p < lx->end && *p != '\n' && *p != '\r') p++;
            continue;
        }
        if (c == '(') {
            int d = 1;
            p++;
            while (p < lx->end && d > 0) {
                if (*p == '\\') {
                    p += 2;
                    continue;
                }
                if (*p == '(') d++;
                if (*p == ')') d--;
                p++;
            }
            continue;
        }
        if (c == '<') {
            if (p + 1 < lx->end && p[1] == '<') {
                depth++;
                p += 2;
                continue;
            }
            /* 16 進文字列 */
            p++;
            while (p < lx->end && *p != '>') p++;
            if (p < lx->end) p++;
            continue;
        }
        if (c == '>') {
            if (p + 1 < lx->end && p[1] == '>') {
                depth--;
                p += 2;
                if (depth == 0) {
                    if (!dict) return 0;
                    *ptr = start + 2;
                    *len = (size_t)((p - 2) - (start + 2));
                    lx->p = p;
                    return 1;
                }
                continue;
            }
            p++;
            continue;
        }
        if (!dict && c == '[') {
            depth++;
            p++;
            continue;
        }
        if (!dict && c == ']') {
            depth--;
            p++;
            if (depth == 0) {
                *ptr = start + 1;
                *len = (size_t)((p - 1) - (start + 1));
                lx->p = p;
                return 1;
            }
            continue;
        }
        if (dict && c == '[') {
            /* 辞書内の配列は括弧対応で飛ばす。 */
            lexer sub = {p, lx->end};
            const uint8_t *sp;
            size_t sl;
            if (!scan_span(&sub, 0, &sp, &sl)) return 0;
            p = sub.p;
            continue;
        }
        p++;
    }
    return 0;
}

static int parse_val(pdf_doc *doc, lexer *lx, pdf_val *out,
                     int depth) {
    (void)doc;
    if (depth > 24) return 0;
    lex_skip(lx);
    if (lx->p >= lx->end) return 0;
    memset(out, 0, sizeof(*out));
    uint8_t c = *lx->p;
    if (c == '/') {
        lx->p++;
        const uint8_t *s = lx->p;
        while (lx->p < lx->end && !pdf_is_delim(*lx->p))
            lx->p++;
        out->type = V_NAME;
        out->ptr = s;
        out->len = (size_t)(lx->p - s);
        return 1;
    }
    if (c == '(') {
        const uint8_t *s = lx->p;
        int d = 1;
        lx->p++;
        while (lx->p < lx->end && d > 0) {
            if (*lx->p == '\\') {
                lx->p += 2;
                continue;
            }
            if (*lx->p == '(') d++;
            if (*lx->p == ')') d--;
            lx->p++;
        }
        if (d != 0) return 0;
        out->type = V_STR;
        out->ptr = s;
        out->len = (size_t)(lx->p - s);
        return 1;
    }
    if (c == '<') {
        if (lx->p + 1 < lx->end && lx->p[1] == '<') {
            out->type = V_DICT;
            return scan_span(lx, 1, &out->ptr, &out->len);
        }
        const uint8_t *s = lx->p;
        lx->p++;
        while (lx->p < lx->end && *lx->p != '>') lx->p++;
        if (lx->p >= lx->end) return 0;
        lx->p++;
        out->type = V_HEXSTR;
        out->ptr = s;
        out->len = (size_t)(lx->p - s);
        return 1;
    }
    if (c == '[') {
        out->type = V_ARRAY;
        return scan_span(lx, 0, &out->ptr, &out->len);
    }
    const uint8_t *w;
    size_t wl;
    if (!lex_word(lx, &w, &wl)) return 0;
    int32_t iv;
    pdf_fx fx;
    int is_int;
    if (parse_number(w, wl, &iv, &fx, &is_int)) {
        if (is_int) {
            /* "N G R" の間接参照か先読みする。 */
            lexer save = *lx;
            const uint8_t *w2;
            size_t wl2;
            int32_t iv2;
            pdf_fx fx2;
            int is_int2;
            if (lex_word(lx, &w2, &wl2) &&
                parse_number(w2, wl2, &iv2, &fx2, &is_int2) &&
                is_int2 && iv2 >= 0 && iv2 < 100000) {
                lexer save2 = *lx;
                const uint8_t *w3;
                size_t wl3;
                if (lex_word(lx, &w3, &wl3) && wl3 == 1 &&
                    w3[0] == 'R' && iv >= 0) {
                    out->type = V_REF;
                    out->ref_num = iv;
                    out->ref_gen = iv2;
                    return 1;
                }
                *lx = save2;
            }
            *lx = save;
            out->type = V_INT;
            out->i = iv;
            out->fx = fx;
            return 1;
        }
        out->type = V_REAL;
        out->fx = fx;
        out->i = fx >> 16;
        return 1;
    }
    if (wl == 4 && pdf_memeq(w, "true", 4)) {
        out->type = V_BOOL;
        out->i = 1;
        return 1;
    }
    if (wl == 5 && pdf_memeq(w, "false", 5)) {
        out->type = V_BOOL;
        out->i = 0;
        return 1;
    }
    if (wl == 4 && pdf_memeq(w, "null", 4)) {
        out->type = V_NULL;
        return 1;
    }
    out->type = V_KEYWORD;
    out->ptr = w;
    out->len = wl;
    return 1;
}

/* 名前が key と一致するか (#xx 展開込み)。 */
static int name_eq(const pdf_val *v, const char *key) {
    if (v->type != V_NAME) return 0;
    size_t ki = 0;
    size_t i = 0;
    while (i < v->len && key[ki] != '\0') {
        uint8_t c = v->ptr[i];
        if (c == '#' && i + 2 < v->len) {
            int hi = pdf_hexval(v->ptr[i + 1]);
            int lo = pdf_hexval(v->ptr[i + 2]);
            if (hi >= 0 && lo >= 0) {
                c = (uint8_t)(hi * 16 + lo);
                i += 3;
            } else {
                i++;
            }
        } else {
            i++;
        }
        if (c != (uint8_t)key[ki]) return 0;
        ki++;
    }
    return i >= v->len && key[ki] == '\0';
}

/* 名前を buf へ展開する。 */
static void name_copy(const pdf_val *v, char *buf, size_t cap) {
    size_t o = 0;
    if (v->type == V_NAME) {
        size_t i = 0;
        while (i < v->len && o + 1 < cap) {
            uint8_t c = v->ptr[i];
            if (c == '#' && i + 2 < v->len) {
                int hi = pdf_hexval(v->ptr[i + 1]);
                int lo = pdf_hexval(v->ptr[i + 2]);
                if (hi >= 0 && lo >= 0) {
                    c = (uint8_t)(hi * 16 + lo);
                    i += 3;
                    buf[o++] = (char)c;
                    continue;
                }
            }
            buf[o++] = (char)c;
            i++;
        }
    }
    buf[o] = '\0';
}

/* 文字列値を生バイト列へ展開する。戻り値は長さ。 */
static size_t str_bytes(const pdf_val *v, uint8_t *out,
                        size_t cap) {
    size_t o = 0;
    if (v->type == V_HEXSTR) {
        int hi = -1;
        for (size_t i = 1; i + 1 < v->len; i++) {
            int h = pdf_hexval(v->ptr[i]);
            if (h < 0) continue;
            if (hi < 0) {
                hi = h;
            } else {
                if (o < cap) out[o++] = (uint8_t)(hi * 16 + h);
                hi = -1;
            }
        }
        if (hi >= 0 && o < cap) out[o++] = (uint8_t)(hi * 16);
        return o;
    }
    if (v->type != V_STR) return 0;
    size_t i = 1;
    size_t end = v->len > 0 ? v->len - 1 : 0;
    int depth = 1;
    while (i < end) {
        uint8_t c = v->ptr[i];
        if (c == '\\' && i + 1 < v->len) {
            uint8_t e = v->ptr[i + 1];
            i += 2;
            switch (e) {
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case '(':
            case ')':
            case '\\': c = e; break;
            case '\n': continue;
            case '\r':
                if (i < v->len && v->ptr[i] == '\n') i++;
                continue;
            default:
                if (e >= '0' && e <= '7') {
                    int val = e - '0';
                    int n = 1;
                    while (n < 3 && i < v->len &&
                           v->ptr[i] >= '0' && v->ptr[i] <= '7') {
                        val = val * 8 + (v->ptr[i] - '0');
                        i++;
                        n++;
                    }
                    c = (uint8_t)val;
                } else {
                    c = e;
                }
                break;
            }
            if (o < cap) out[o++] = c;
            continue;
        }
        if (c == '(') depth++;
        if (c == ')') {
            depth--;
            if (depth == 0) break;
        }
        if (o < cap) out[o++] = c;
        i++;
    }
    return o;
}

/* PDF 文字列を UTF-8 へ (UTF-16BE か PDFDocEncoding
 * 近似 = WinAnsi)。 */
static void str_utf8(const pdf_val *v, char *out, size_t cap) {
    uint8_t raw[512];
    size_t n = str_bytes(v, raw, sizeof(raw));
    size_t pos = 0;
    if (n >= 2 && raw[0] == 0xFE && raw[1] == 0xFF) {
        for (size_t i = 2; i + 1 < n; i += 2) {
            uint32_t cp = ((uint32_t)raw[i] << 8) | raw[i + 1];
            if (cp >= 0xD800 && cp < 0xDC00 && i + 3 < n) {
                uint32_t lo =
                    ((uint32_t)raw[i + 2] << 8) | raw[i + 3];
                if (lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) +
                         (lo - 0xDC00);
                    i += 2;
                }
            }
            utf8_put(out, cap, &pos, cp);
        }
    } else {
        for (size_t i = 0; i < n; i++) {
            utf8_put(out, cap, &pos, winansi_cp(raw[i]));
        }
    }
    if (cap > 0) out[pos < cap ? pos : cap - 1] = '\0';
}

/* ---- オブジェクト取得 ---- */

static int objstm_cache_num = -1;

static int fetch_obj(pdf_doc *doc, int num, pdf_val *out,
                     int depth);

static int resolve(pdf_doc *doc, const pdf_val *v, pdf_val *out,
                   int depth) {
    if (v->type != V_REF) {
        *out = *v;
        return 1;
    }
    if (depth > 8) return 0;
    return fetch_obj(doc, v->ref_num, out, depth + 1);
}

/* 辞書から key を引く (参照は解決しない)。 */
static int dict_get_raw(pdf_doc *doc, const pdf_val *dict,
                        const char *key, pdf_val *out) {
    const uint8_t *ptr;
    size_t len;
    if (dict->type == V_DICT) {
        ptr = dict->ptr;
        len = dict->len;
    } else if (dict->type == V_STREAM) {
        ptr = dict->dict_ptr;
        len = dict->dict_len;
    } else {
        return 0;
    }
    lexer lx = {ptr, ptr + len};
    for (int guard = 0; guard < 512; guard++) {
        pdf_val k;
        if (!parse_val(doc, &lx, &k, 0)) return 0;
        if (k.type != V_NAME) continue;
        pdf_val v;
        if (!parse_val(doc, &lx, &v, 0)) return 0;
        if (name_eq(&k, key)) {
            *out = v;
            return 1;
        }
    }
    return 0;
}

static int dict_get(pdf_doc *doc, const pdf_val *dict,
                    const char *key, pdf_val *out) {
    pdf_val v;
    if (!dict_get_raw(doc, dict, key, &v)) return 0;
    return resolve(doc, &v, out, 0);
}

static int array_len(pdf_doc *doc, const pdf_val *arr) {
    if (arr->type != V_ARRAY) return 0;
    lexer lx = {arr->ptr, arr->ptr + arr->len};
    int n = 0;
    pdf_val v;
    while (parse_val(doc, &lx, &v, 0)) {
        n++;
        if (n > 4096) break;
    }
    return n;
}

static int array_get(pdf_doc *doc, const pdf_val *arr, int idx,
                     pdf_val *out) {
    if (arr->type != V_ARRAY || idx < 0) return 0;
    lexer lx = {arr->ptr, arr->ptr + arr->len};
    for (int i = 0;; i++) {
        pdf_val v;
        if (!parse_val(doc, &lx, &v, 0)) return 0;
        if (i == idx) {
            *out = v;
            return 1;
        }
    }
}

static int array_get_resolved(pdf_doc *doc, const pdf_val *arr,
                              int idx, pdf_val *out) {
    pdf_val v;
    if (!array_get(doc, arr, idx, &v)) return 0;
    return resolve(doc, &v, out, 0);
}

static int val_int(pdf_doc *doc, const pdf_val *v, int32_t *out) {
    pdf_val r;
    if (!resolve(doc, v, &r, 0)) return 0;
    if (r.type == V_INT || r.type == V_REAL) {
        *out = r.i;
        return 1;
    }
    return 0;
}

static int val_fx(pdf_doc *doc, const pdf_val *v, pdf_fx *out) {
    pdf_val r;
    if (!resolve(doc, v, &r, 0)) return 0;
    if (r.type == V_INT || r.type == V_REAL) {
        *out = r.fx;
        return 1;
    }
    return 0;
}

static int dict_int(pdf_doc *doc, const pdf_val *dict,
                    const char *key, int32_t *out) {
    pdf_val v;
    if (!dict_get_raw(doc, dict, key, &v)) return 0;
    return val_int(doc, &v, out);
}

/* ---- ストリーム展開 ---- */

static int decode_asciihex(const uint8_t *src, size_t len,
                           uint8_t *out, size_t cap) {
    size_t o = 0;
    int hi = -1;
    for (size_t i = 0; i < len; i++) {
        if (src[i] == '>') break;
        int h = pdf_hexval(src[i]);
        if (h < 0) continue;
        if (hi < 0) {
            hi = h;
        } else {
            if (o >= cap) return -1;
            out[o++] = (uint8_t)(hi * 16 + h);
            hi = -1;
        }
    }
    if (hi >= 0) {
        if (o >= cap) return -1;
        out[o++] = (uint8_t)(hi * 16);
    }
    return (int)o;
}

static int decode_ascii85(const uint8_t *src, size_t len,
                          uint8_t *out, size_t cap) {
    size_t o = 0;
    uint32_t acc = 0;
    int n = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = src[i];
        if (pdf_is_ws(c)) continue;
        if (c == '~') break;
        if (c == 'z' && n == 0) {
            if (o + 4 > cap) return -1;
            out[o++] = 0;
            out[o++] = 0;
            out[o++] = 0;
            out[o++] = 0;
            continue;
        }
        if (c < '!' || c > 'u') return -1;
        acc = acc * 85 + (uint32_t)(c - '!');
        n++;
        if (n == 5) {
            if (o + 4 > cap) return -1;
            out[o++] = (uint8_t)(acc >> 24);
            out[o++] = (uint8_t)(acc >> 16);
            out[o++] = (uint8_t)(acc >> 8);
            out[o++] = (uint8_t)acc;
            acc = 0;
            n = 0;
        }
    }
    if (n > 1) {
        for (int i = n; i < 5; i++) acc = acc * 85 + 84;
        for (int i = 0; i < n - 1; i++) {
            if (o >= cap) return -1;
            out[o++] = (uint8_t)(acc >> (24 - 8 * i));
        }
    }
    return (int)o;
}

static int decode_runlength(const uint8_t *src, size_t len,
                            uint8_t *out, size_t cap) {
    size_t o = 0;
    size_t i = 0;
    while (i < len) {
        uint8_t c = src[i++];
        if (c == 128) break;
        if (c < 128) {
            size_t n = (size_t)c + 1;
            if (i + n > len || o + n > cap) return -1;
            memcpy(out + o, src + i, n);
            o += n;
            i += n;
        } else {
            size_t n = 257u - c;
            if (i >= len || o + n > cap) return -1;
            memset(out + o, src[i++], n);
            o += n;
        }
    }
    return (int)o;
}

/* FlateDecode の予測子 (PNG/TIFF) を戻す。 */
static int apply_predictor(pdf_doc *doc, const pdf_val *parms,
                           uint8_t *buf, int len, size_t cap) {
    int32_t predictor = 1;
    int32_t columns = 1;
    int32_t colors = 1;
    int32_t bpc = 8;
    if (parms != NULL) {
        dict_int(doc, parms, "Predictor", &predictor);
        dict_int(doc, parms, "Columns", &columns);
        dict_int(doc, parms, "Colors", &colors);
        dict_int(doc, parms, "BitsPerComponent", &bpc);
    }
    if (predictor <= 1) return len;
    if (columns <= 0 || columns > 65536 || colors <= 0 ||
        colors > 8 || bpc <= 0 || bpc > 16)
        return -1;
    int row = (int)((columns * colors * bpc + 7) / 8);
    int bpp = (int)((colors * bpc + 7) / 8);
    if (bpp < 1) bpp = 1;
    if (predictor == 2) {
        /* TIFF: 左のピクセルとの差分 (8bit 前提の近似)。 */
        if (bpc != 8) return len;
        for (int y = 0; y * row < len; y++) {
            uint8_t *r = buf + y * row;
            int rn = len - y * row < row ? len - y * row : row;
            for (int x = bpp; x < rn; x++) {
                r[x] = (uint8_t)(r[x] + r[x - bpp]);
            }
        }
        return len;
    }
    /* PNG: 行頭 1 バイトのフィルタ種別。 */
    int stride = row + 1;
    int rows = len / stride;
    if (rows * row > (int)cap) return -1;
    /* 後ろから前に詰めるため、まず末尾へ寄せる。 */
    if (rows * stride > (int)cap) return -1;
    memmove(buf + (cap - (size_t)len), buf, (size_t)len);
    const uint8_t *src = buf + (cap - (size_t)len);
    for (int y = 0; y < rows; y++) {
        const uint8_t *srow = src + y * stride;
        uint8_t *drow = buf + y * row;
        int ft = srow[0];
        for (int x = 0; x < row; x++) {
            int a = x >= bpp ? drow[x - bpp] : 0;
            int b = y > 0 ? drow[x - row] : 0;
            int c = (x >= bpp && y > 0) ? drow[x - row - bpp] : 0;
            int v = srow[1 + x];
            switch (ft) {
            case 0: break;
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) / 2; break;
            case 4: {
                int p = a + b - c;
                int pa = p > a ? p - a : a - p;
                int pb = p > b ? p - b : b - p;
                int pc = p > c ? p - c : c - p;
                int pr = (pa <= pb && pa <= pc) ? a
                         : (pb <= pc)           ? b
                                                : c;
                v += pr;
                break;
            }
            default: return -1;
            }
            drow[x] = (uint8_t)v;
        }
    }
    return rows * row;
}

/* ストリームを展開する。戻り値は長さ、負は失敗。
 * out は cap バイト。作業用に doc->stream_buf2 を使う
 * 場合がある (複数フィルタ時)。 */
static int stream_decode(pdf_doc *doc, const pdf_val *stm,
                         uint8_t *out, size_t cap) {
    if (stm->type != V_STREAM) return -1;
    pdf_val filter;
    int have_filter = dict_get(doc, stm, "Filter", &filter);
    if (!have_filter) {
        if (stm->stream_len > cap) return -1;
        memcpy(out, stm->stream_ptr, stm->stream_len);
        return (int)stm->stream_len;
    }
    pdf_val parms;
    int have_parms = dict_get(doc, stm, "DecodeParms", &parms);
    if (!have_parms) {
        have_parms = dict_get(doc, stm, "DP", &parms);
    }
    /* フィルタ列を順に適用する。 */
    const uint8_t *src = stm->stream_ptr;
    size_t src_len = stm->stream_len;
    int nfilters = filter.type == V_ARRAY
                       ? array_len(doc, &filter)
                       : 1;
    if (nfilters <= 0 || nfilters > 4) return -1;
    for (int fi = 0; fi < nfilters; fi++) {
        pdf_val fname;
        if (filter.type == V_ARRAY) {
            if (!array_get_resolved(doc, &filter, fi, &fname))
                return -1;
        } else {
            fname = filter;
        }
        pdf_val fparms;
        const pdf_val *fp = NULL;
        if (have_parms) {
            if (parms.type == V_ARRAY) {
                if (array_get_resolved(doc, &parms, fi,
                                       &fparms) &&
                    fparms.type == V_DICT)
                    fp = &fparms;
            } else if (parms.type == V_DICT && fi == 0) {
                fp = &parms;
            }
        }
        /* 最終段は out へ、それ以外は作業バッファへ。
         * out と作業バッファが重ならないよう選ぶ
         * (同じバッファで展開すると入力を潰す)。 */
        static uint8_t filter_buf[PDF_STREAM_CAP];
        uint8_t *work = out == doc->stream_buf2
                            ? filter_buf
                            : doc->stream_buf2;
        size_t work_cap = out == doc->stream_buf2
                              ? sizeof(filter_buf)
                              : sizeof(doc->stream_buf2);
        uint8_t *dst = (fi == nfilters - 1) ? out : work;
        size_t dst_cap = (fi == nfilters - 1) ? cap : work_cap;
        int n;
        if (name_eq(&fname, "FlateDecode") ||
            name_eq(&fname, "Fl")) {
            /* zlib ヘッダ 2 バイトを飛ばす。 */
            const uint8_t *z = src;
            size_t zl = src_len;
            if (zl >= 2 && (z[0] & 0x0F) == 8) {
                z += 2;
                zl -= 2;
            }
            n = inflate_decompress(z, zl, dst, dst_cap);
            if (n < 0) return -1;
            n = apply_predictor(doc, fp, dst, n, dst_cap);
            if (n < 0) return -1;
        } else if (name_eq(&fname, "ASCIIHexDecode") ||
                   name_eq(&fname, "AHx")) {
            n = decode_asciihex(src, src_len, dst, dst_cap);
            if (n < 0) return -1;
        } else if (name_eq(&fname, "ASCII85Decode") ||
                   name_eq(&fname, "A85")) {
            n = decode_ascii85(src, src_len, dst, dst_cap);
            if (n < 0) return -1;
        } else if (name_eq(&fname, "RunLengthDecode") ||
                   name_eq(&fname, "RL")) {
            n = decode_runlength(src, src_len, dst, dst_cap);
            if (n < 0) return -1;
        } else {
            doc->warnings |= PDF_WARN_IMAGE_FILTER;
            return -2; /* 未対応フィルタ */
        }
        src = dst;
        src_len = (size_t)n;
        if (fi == nfilters - 1) return n;
    }
    return -1;
}

/* オブジェクトストリーム内のオブジェクトを取り出す。 */
static int fetch_from_objstm(pdf_doc *doc, int num,
                             pdf_val *out, int depth) {
    int stm_num = doc->obj_stm[num];
    int idx = doc->obj_idx[num];
    if (stm_num <= 0 || stm_num >= PDF_MAX_OBJ) return 0;
    if (objstm_cache_num != stm_num) {
        pdf_val stm;
        if (!fetch_obj(doc, stm_num, &stm, depth + 1))
            return 0;
        if (stm.type != V_STREAM) return 0;
        int n = stream_decode(doc, &stm, doc->stream_buf2,
                              sizeof(doc->stream_buf2));
        if (n < 0) return 0;
        objstm_cache_num = stm_num;
        /* 展開長は stream_buf2 の先頭に置けないため、
         * 辞書の /Length 相当を再計算する代わりに
         * N と First から走査範囲を決める。 */
        (void)n;
    }
    pdf_val stm;
    if (!fetch_obj(doc, stm_num, &stm, depth + 1)) return 0;
    int32_t count = 0;
    int32_t first = 0;
    if (!dict_int(doc, &stm, "N", &count) ||
        !dict_int(doc, &stm, "First", &first))
        return 0;
    if (idx < 0 || idx >= count || first < 0 ||
        first >= (int32_t)sizeof(doc->stream_buf2))
        return 0;
    /* ヘッダ: "番号 オフセット" の組が count 個。 */
    lexer lx = {doc->stream_buf2,
                doc->stream_buf2 + first};
    int32_t off = -1;
    int32_t next_off = -1;
    for (int i = 0; i < count; i++) {
        const uint8_t *w;
        size_t wl;
        int32_t onum, ooff, is_int;
        pdf_fx fx;
        if (!lex_word(&lx, &w, &wl) ||
            !parse_number(w, wl, &onum, &fx, &is_int))
            return 0;
        if (!lex_word(&lx, &w, &wl) ||
            !parse_number(w, wl, &ooff, &fx, &is_int))
            return 0;
        if (i == idx) {
            if (onum != num) return 0;
            off = ooff;
        }
        if (i == idx + 1) next_off = ooff;
    }
    if (off < 0) return 0;
    const uint8_t *start = doc->stream_buf2 + first + off;
    const uint8_t *end = next_off >= 0
                             ? doc->stream_buf2 + first + next_off
                             : doc->stream_buf2 +
                                   sizeof(doc->stream_buf2);
    if (start >= doc->stream_buf2 + sizeof(doc->stream_buf2))
        return 0;
    if (end > doc->stream_buf2 + sizeof(doc->stream_buf2))
        end = doc->stream_buf2 + sizeof(doc->stream_buf2);
    lexer olx = {start, end};
    return parse_val(doc, &olx, out, 0);
}

static int fetch_obj(pdf_doc *doc, int num, pdf_val *out,
                     int depth) {
    if (num <= 0 || num >= PDF_MAX_OBJ || depth > 12)
        return 0;
    int32_t off = doc->obj_off[num];
    if (off == -2) {
        return fetch_from_objstm(doc, num, out, depth);
    }
    if (off < 0 || (size_t)off >= doc->len) return 0;
    lexer lx = {doc->data + off, doc->data + doc->len};
    const uint8_t *w;
    size_t wl;
    int32_t onum, ogen, is_int;
    pdf_fx fx;
    if (!lex_word(&lx, &w, &wl) ||
        !parse_number(w, wl, &onum, &fx, &is_int) ||
        onum != num)
        return 0;
    if (!lex_word(&lx, &w, &wl) ||
        !parse_number(w, wl, &ogen, &fx, &is_int))
        return 0;
    if (!lex_word(&lx, &w, &wl) || wl != 3 ||
        !pdf_memeq(w, "obj", 3))
        return 0;
    if (!parse_val(doc, &lx, out, 0)) return 0;
    if (out->type == V_DICT) {
        /* stream が続くか。 */
        lexer save = lx;
        lex_skip(&lx);
        if (lx.end - lx.p >= 6 &&
            pdf_memeq(lx.p, "stream", 6)) {
            lx.p += 6;
            /* stream の直後の改行を 1 つ飛ばす。 */
            if (lx.p < lx.end && *lx.p == '\r') lx.p++;
            if (lx.p < lx.end && *lx.p == '\n') lx.p++;
            int32_t length = -1;
            dict_int(doc, out, "Length", &length);
            const uint8_t *sdata = lx.p;
            size_t slen;
            if (length >= 0 &&
                sdata + length <= doc->data + doc->len) {
                slen = (size_t)length;
            } else {
                /* endstream を探す (上限つき)。 */
                const uint8_t *p = sdata;
                const uint8_t *limit =
                    doc->data + doc->len;
                slen = 0;
                while (p + 9 <= limit) {
                    if (pdf_memeq(p, "endstream", 9)) {
                        slen = (size_t)(p - sdata);
                        break;
                    }
                    p++;
                }
                if (slen == 0 && p + 9 > limit) return 0;
                /* 末尾の改行を除く。 */
                while (slen > 0 &&
                       (sdata[slen - 1] == '\n' ||
                        sdata[slen - 1] == '\r'))
                    slen--;
            }
            out->type = V_STREAM;
            out->dict_ptr = out->ptr;
            out->dict_len = out->len;
            out->stream_ptr = sdata;
            out->stream_len = slen;
            return 1;
        }
        lx = save;
    }
    return 1;
}

/* ---- xref と文書オープン ---- */

/* 末尾から startxref を探す。 */
static int find_startxref(pdf_doc *doc, size_t *out) {
    size_t tail = doc->len > 2048 ? doc->len - 2048 : 0;
    const uint8_t *p = doc->data + tail;
    const uint8_t *end = doc->data + doc->len;
    const uint8_t *found = NULL;
    while (p + 9 <= end) {
        if (pdf_memeq(p, "startxref", 9)) found = p;
        p++;
    }
    if (found == NULL) return 0;
    lexer lx = {found + 9, end};
    const uint8_t *w;
    size_t wl;
    int32_t v, is_int;
    pdf_fx fx;
    if (!lex_word(&lx, &w, &wl) ||
        !parse_number(w, wl, &v, &fx, &is_int) || v < 0)
        return 0;
    *out = (size_t)v;
    return 1;
}

/* xref テーブル 1 つを読む。trailer 辞書を返す。 */
static int read_xref_table(pdf_doc *doc, size_t off,
                           pdf_val *trailer) {
    lexer lx = {doc->data + off, doc->data + doc->len};
    const uint8_t *w;
    size_t wl;
    if (!lex_word(&lx, &w, &wl) || wl != 4 ||
        !pdf_memeq(w, "xref", 4))
        return 0;
    for (int guard = 0; guard < 64; guard++) {
        lexer save = lx;
        int32_t first, count, is_int;
        pdf_fx fx;
        if (!lex_word(&lx, &w, &wl)) return 0;
        if (wl == 7 && pdf_memeq(w, "trailer", 7)) {
            return parse_val(doc, &lx, trailer, 0) &&
                   trailer->type == V_DICT;
        }
        if (!parse_number(w, wl, &first, &fx, &is_int))
            return 0;
        if (!lex_word(&lx, &w, &wl) ||
            !parse_number(w, wl, &count, &fx, &is_int))
            return 0;
        if (first < 0 || count < 0 || count > PDF_MAX_OBJ * 2)
            return 0;
        for (int32_t i = 0; i < count; i++) {
            int32_t ooff, ogen;
            if (!lex_word(&lx, &w, &wl) ||
                !parse_number(w, wl, &ooff, &fx, &is_int))
                return 0;
            if (!lex_word(&lx, &w, &wl) ||
                !parse_number(w, wl, &ogen, &fx, &is_int))
                return 0;
            if (!lex_word(&lx, &w, &wl)) return 0;
            int num = first + i;
            if (num > 0 && num < PDF_MAX_OBJ && wl == 1 &&
                w[0] == 'n' && doc->obj_off[num] == -1 &&
                ooff > 0 && (size_t)ooff < doc->len) {
                doc->obj_off[num] = ooff;
                if (num > doc->obj_max) doc->obj_max = num;
            }
        }
        (void)save;
    }
    return 0;
}

/* xref ストリーム 1 つを読む。 */
static int read_xref_stream(pdf_doc *doc, size_t off,
                            pdf_val *trailer) {
    /* オフセット位置のオブジェクトを直接読む。 */
    lexer lx = {doc->data + off, doc->data + doc->len};
    const uint8_t *w;
    size_t wl;
    int32_t onum, ogen, is_int;
    pdf_fx fx;
    if (!lex_word(&lx, &w, &wl) ||
        !parse_number(w, wl, &onum, &fx, &is_int))
        return 0;
    if (!lex_word(&lx, &w, &wl) ||
        !parse_number(w, wl, &ogen, &fx, &is_int))
        return 0;
    if (!lex_word(&lx, &w, &wl) || wl != 3 ||
        !pdf_memeq(w, "obj", 3))
        return 0;
    pdf_val dict;
    if (!parse_val(doc, &lx, &dict, 0) || dict.type != V_DICT)
        return 0;
    pdf_val type;
    if (!dict_get_raw(doc, &dict, "Type", &type) ||
        !name_eq(&type, "XRef"))
        return 0;
    lex_skip(&lx);
    if (lx.end - lx.p < 6 || !pdf_memeq(lx.p, "stream", 6))
        return 0;
    lx.p += 6;
    if (lx.p < lx.end && *lx.p == '\r') lx.p++;
    if (lx.p < lx.end && *lx.p == '\n') lx.p++;
    int32_t length = -1;
    dict_int(doc, &dict, "Length", &length);
    if (length < 0 || lx.p + length > doc->data + doc->len)
        return 0;
    pdf_val stm = dict;
    stm.type = V_STREAM;
    stm.dict_ptr = dict.ptr;
    stm.dict_len = dict.len;
    stm.stream_ptr = lx.p;
    stm.stream_len = (size_t)length;
    pdf_val warr;
    if (!dict_get(doc, &stm, "W", &warr) ||
        warr.type != V_ARRAY)
        return 0;
    int32_t wdt[3];
    for (int i = 0; i < 3; i++) {
        pdf_val e;
        if (!array_get_resolved(doc, &warr, i, &e) ||
            !val_int(doc, &e, &wdt[i]) || wdt[i] < 0 ||
            wdt[i] > 8)
            return 0;
    }
    int32_t size = 0;
    dict_int(doc, &stm, "Size", &size);
    int entry = wdt[0] + wdt[1] + wdt[2];
    if (entry <= 0) return 0;
    int n = stream_decode(doc, &stm, doc->stream_buf2,
                          sizeof(doc->stream_buf2));
    if (n < 0) return 0;
    objstm_cache_num = -1;
    /* /Index (無ければ [0 Size]) */
    pdf_val index;
    int have_index = dict_get(doc, &stm, "Index", &index) &&
                     index.type == V_ARRAY;
    int pairs = have_index ? array_len(doc, &index) / 2 : 1;
    if (pairs <= 0 || pairs > 64) return 0;
    size_t pos = 0;
    for (int pi = 0; pi < pairs; pi++) {
        int32_t first = 0;
        int32_t count = size;
        if (have_index) {
            pdf_val e;
            if (!array_get_resolved(doc, &index, pi * 2, &e) ||
                !val_int(doc, &e, &first))
                return 0;
            if (!array_get_resolved(doc, &index, pi * 2 + 1,
                                    &e) ||
                !val_int(doc, &e, &count))
                return 0;
        }
        if (first < 0 || count < 0 || count > PDF_MAX_OBJ * 2)
            return 0;
        for (int32_t i = 0; i < count; i++) {
            if (pos + (size_t)entry > (size_t)n) return 0;
            const uint8_t *e = doc->stream_buf2 + pos;
            pos += (size_t)entry;
            int64_t f[3] = {1, 0, 0};
            int o = 0;
            for (int k = 0; k < 3; k++) {
                int64_t v = 0;
                for (int b = 0; b < wdt[k]; b++) {
                    v = (v << 8) | e[o + b];
                }
                o += wdt[k];
                if (wdt[k] > 0) f[k] = v;
            }
            int num = first + i;
            if (num <= 0 || num >= PDF_MAX_OBJ) continue;
            if (doc->obj_off[num] != -1) continue;
            if (f[0] == 1 && f[1] > 0 &&
                f[1] < (int64_t)doc->len) {
                doc->obj_off[num] = (int32_t)f[1];
                if (num > doc->obj_max) doc->obj_max = num;
            } else if (f[0] == 2 && f[1] > 0 &&
                       f[1] < PDF_MAX_OBJ) {
                doc->obj_off[num] = -2;
                doc->obj_stm[num] = (int32_t)f[1];
                doc->obj_idx[num] = (int32_t)f[2];
                if (num > doc->obj_max) doc->obj_max = num;
            }
        }
    }
    *trailer = stm;
    return 1;
}

/* 壊れた xref の再構築: "N G obj" を走査する。 */
static void rebuild_xref(pdf_doc *doc) {
    const uint8_t *p = doc->data;
    const uint8_t *end = doc->data + doc->len;
    int guard = 0;
    while (p < end && guard < 200000) {
        guard++;
        /* 行頭付近の数字を探す。 */
        if (!pdf_is_digit(*p) ||
            (p > doc->data && !pdf_is_ws(p[-1]))) {
            p++;
            continue;
        }
        lexer lx = {p, end};
        const uint8_t *w;
        size_t wl;
        int32_t onum, ogen, is_int;
        pdf_fx fx;
        if (lex_word(&lx, &w, &wl) &&
            parse_number(w, wl, &onum, &fx, &is_int) &&
            is_int && onum > 0 && onum < PDF_MAX_OBJ &&
            lex_word(&lx, &w, &wl) &&
            parse_number(w, wl, &ogen, &fx, &is_int) &&
            is_int && ogen >= 0 && ogen < 100000 &&
            lex_word(&lx, &w, &wl) && wl == 3 &&
            pdf_memeq(w, "obj", 3)) {
            /* 後ろのものが新しい (増分更新)。 */
            doc->obj_off[onum] = (int32_t)(p - doc->data);
            if (onum > doc->obj_max) doc->obj_max = onum;
            p = lx.p;
            continue;
        }
        p++;
    }
    doc->warnings |= PDF_WARN_XREF_REBUILT;
}

/* Catalog を探す (再構築時)。 */
static int find_catalog(pdf_doc *doc) {
    for (int num = 1; num <= doc->obj_max; num++) {
        pdf_val v;
        if (!fetch_obj(doc, num, &v, 0)) continue;
        if (v.type != V_DICT && v.type != V_STREAM) continue;
        pdf_val t;
        if (dict_get_raw(doc, &v, "Type", &t) &&
            name_eq(&t, "Catalog"))
            return num;
    }
    return 0;
}

/* ページツリーを辿る。 */
typedef struct {
    pdf_val resources;
    int have_resources;
    pdf_fx mediabox[4];
    int have_mediabox;
    pdf_fx cropbox[4];
    int have_cropbox;
    int rotate;
} page_inherit;

static int box_of(pdf_doc *doc, const pdf_val *dict,
                  const char *key, pdf_fx box[4]) {
    pdf_val arr;
    if (!dict_get(doc, dict, key, &arr) ||
        arr.type != V_ARRAY)
        return 0;
    for (int i = 0; i < 4; i++) {
        pdf_val e;
        if (!array_get_resolved(doc, &arr, i, &e) ||
            !val_fx(doc, &e, &box[i]))
            return 0;
    }
    return 1;
}

static void walk_pages(pdf_doc *doc, int num,
                       page_inherit inh, int depth,
                       uint8_t *visited) {
    if (depth > 32 || num <= 0 || num >= PDF_MAX_OBJ)
        return;
    if (visited[num]) return;
    visited[num] = 1;
    pdf_val node;
    if (!fetch_obj(doc, num, &node, 0)) return;
    if (node.type != V_DICT && node.type != V_STREAM) return;
    pdf_fx box[4];
    if (box_of(doc, &node, "MediaBox", box)) {
        memcpy(inh.mediabox, box, sizeof(box));
        inh.have_mediabox = 1;
    }
    if (box_of(doc, &node, "CropBox", box)) {
        memcpy(inh.cropbox, box, sizeof(box));
        inh.have_cropbox = 1;
    }
    int32_t rot;
    if (dict_int(doc, &node, "Rotate", &rot)) {
        inh.rotate = ((rot % 360) + 360) % 360;
    }
    pdf_val res;
    if (dict_get(doc, &node, "Resources", &res) &&
        res.type == V_DICT) {
        inh.resources = res;
        inh.have_resources = 1;
    }
    pdf_val kids;
    int is_pages = dict_get_raw(doc, &node, "Kids", &kids) &&
                   kids.type == V_ARRAY;
    if (is_pages) {
        int n = array_len(doc, &kids);
        if (n > 1024) n = 1024;
        for (int i = 0; i < n; i++) {
            pdf_val k;
            if (!array_get(doc, &kids, i, &k)) continue;
            if (k.type == V_REF) {
                walk_pages(doc, k.ref_num, inh, depth + 1,
                           visited);
            }
        }
        return;
    }
    /* ページ本体。 */
    if (doc->page_count >= PDF_MAX_PAGES) {
        doc->warnings |= PDF_WARN_LIMIT;
        return;
    }
    pdf_fx *b = inh.have_cropbox ? inh.cropbox : inh.mediabox;
    pdf_fx w = PDF_FX(612);
    pdf_fx h = PDF_FX(792);
    if (inh.have_mediabox || inh.have_cropbox) {
        w = fx_abs(b[2] - b[0]);
        h = fx_abs(b[3] - b[1]);
    }
    if (inh.rotate == 90 || inh.rotate == 270) {
        pdf_fx t = w;
        w = h;
        h = t;
    }
    if (w < PDF_FX(10)) w = PDF_FX(10);
    if (h < PDF_FX(10)) h = PDF_FX(10);
    int idx = doc->page_count++;
    doc->page_obj[idx] = num;
    doc->page_w[idx] = w;
    doc->page_h[idx] = h;
}

/* ページの継承属性を改めて集める (描画時)。 */
static int page_attrs(pdf_doc *doc, int page, pdf_val *page_dict,
                      page_inherit *inh) {
    memset(inh, 0, sizeof(*inh));
    if (page < 0 || page >= doc->page_count) return 0;
    /* 親を辿って継承を集める (子優先で上書き)。 */
    int chain[32];
    int n = 0;
    int num = doc->page_obj[page];
    while (num > 0 && num < PDF_MAX_OBJ && n < 32) {
        chain[n++] = num;
        pdf_val node;
        if (!fetch_obj(doc, num, &node, 0)) break;
        pdf_val parent;
        if (!dict_get_raw(doc, &node, "Parent", &parent) ||
            parent.type != V_REF)
            break;
        num = parent.ref_num;
        for (int i = 0; i < n; i++) {
            if (chain[i] == num) {
                num = 0;
                break;
            }
        }
    }
    for (int i = n - 1; i >= 0; i--) {
        pdf_val node;
        if (!fetch_obj(doc, chain[i], &node, 0)) continue;
        pdf_fx box[4];
        if (box_of(doc, &node, "MediaBox", box)) {
            memcpy(inh->mediabox, box, sizeof(box));
            inh->have_mediabox = 1;
        }
        if (box_of(doc, &node, "CropBox", box)) {
            memcpy(inh->cropbox, box, sizeof(box));
            inh->have_cropbox = 1;
        }
        int32_t rot;
        if (dict_int(doc, &node, "Rotate", &rot)) {
            inh->rotate = ((rot % 360) + 360) % 360;
        }
        pdf_val res;
        if (dict_get(doc, &node, "Resources", &res) &&
            res.type == V_DICT) {
            inh->resources = res;
            inh->have_resources = 1;
        }
        if (i == 0) *page_dict = node;
    }
    return n > 0;
}

/* ---- しおり ---- */

static int page_index_of(pdf_doc *doc, int obj_num) {
    for (int i = 0; i < doc->page_count; i++) {
        if (doc->page_obj[i] == obj_num) return i;
    }
    return -1;
}

static int dest_page(pdf_doc *doc, const pdf_val *dest) {
    pdf_val d;
    if (!resolve(doc, dest, &d, 0)) return -1;
    if (d.type == V_ARRAY) {
        pdf_val first;
        if (!array_get(doc, &d, 0, &first)) return -1;
        if (first.type == V_REF)
            return page_index_of(doc, first.ref_num);
        return -1;
    }
    return -1;
}

static void walk_outline(pdf_doc *doc, int num, int depth,
                         uint8_t *visited) {
    int guard = 0;
    while (num > 0 && num < PDF_MAX_OBJ && depth <= 8 &&
           guard++ < PDF_MAX_OUTLINE) {
        if (visited[num]) return;
        visited[num] = 1;
        pdf_val node;
        if (!fetch_obj(doc, num, &node, 0)) return;
        if (doc->outline_count < PDF_MAX_OUTLINE) {
            pdf_outline_ent *e =
                &doc->outline[doc->outline_count];
            pdf_val title;
            e->title[0] = '\0';
            if (dict_get(doc, &node, "Title", &title)) {
                str_utf8(&title, e->title, sizeof(e->title));
            }
            e->page = -1;
            pdf_val dest;
            if (dict_get_raw(doc, &node, "Dest", &dest)) {
                e->page = dest_page(doc, &dest);
            } else {
                pdf_val act;
                if (dict_get(doc, &node, "A", &act)) {
                    pdf_val d;
                    if (dict_get_raw(doc, &act, "D", &d)) {
                        e->page = dest_page(doc, &d);
                    }
                }
            }
            e->depth = depth;
            if (e->title[0] != '\0') doc->outline_count++;
        }
        pdf_val first;
        if (dict_get_raw(doc, &node, "First", &first) &&
            first.type == V_REF) {
            walk_outline(doc, first.ref_num, depth + 1,
                         visited);
        }
        pdf_val next;
        if (!dict_get_raw(doc, &node, "Next", &next) ||
            next.type != V_REF)
            return;
        num = next.ref_num;
    }
}

/* ---- 署名 ---- */

/* PrismOS 形式の署名辞書:
 *   /Type /Sig /Filter /PrismOS /SubFilter /PrismMLDSA
 *   /ByteRange [a b c d] /Contents <hex: ML-DSA 署名>
 *   /PrismPubKey <hex: ML-DSA 公開鍵>
 * 署名対象は ByteRange の 2 区間を連結したものの
 * SHA3-256 ダイジェスト。 */
static void check_signature(pdf_doc *doc, const pdf_val *root) {
    memset(&doc->sig, 0, sizeof(doc->sig));
    pdf_val acro;
    if (!dict_get(doc, root, "AcroForm", &acro)) return;
    pdf_val fields;
    if (!dict_get(doc, &acro, "Fields", &fields) ||
        fields.type != V_ARRAY)
        return;
    int n = array_len(doc, &fields);
    if (n > 64) n = 64;
    for (int i = 0; i < n; i++) {
        pdf_val field;
        if (!array_get_resolved(doc, &fields, i, &field))
            continue;
        pdf_val ft;
        if (!dict_get_raw(doc, &field, "FT", &ft) ||
            !name_eq(&ft, "Sig"))
            continue;
        pdf_val v;
        if (!dict_get(doc, &field, "V", &v)) continue;
        doc->sig.present = 1;
        pdf_val s;
        if (dict_get(doc, &v, "Name", &s))
            str_utf8(&s, doc->sig.name, sizeof(doc->sig.name));
        if (dict_get(doc, &v, "Reason", &s))
            str_utf8(&s, doc->sig.reason,
                     sizeof(doc->sig.reason));
        if (dict_get(doc, &v, "M", &s))
            str_utf8(&s, doc->sig.date, sizeof(doc->sig.date));
        pdf_val sub;
        int prism = dict_get_raw(doc, &v, "SubFilter", &sub) &&
                    name_eq(&sub, "PrismMLDSA");
        doc->sig.prism_format = prism;
        pdf_val br;
        int64_t range[4] = {0, 0, 0, 0};
        int have_range = 0;
        if (dict_get(doc, &v, "ByteRange", &br) &&
            br.type == V_ARRAY && array_len(doc, &br) >= 4) {
            have_range = 1;
            for (int k = 0; k < 4; k++) {
                pdf_val e;
                int32_t ev;
                if (!array_get_resolved(doc, &br, k, &e) ||
                    !val_int(doc, &e, &ev)) {
                    have_range = 0;
                    break;
                }
                range[k] = ev;
            }
        }
        if (have_range) {
            int64_t len = (int64_t)doc->len;
            int ok = range[0] == 0 && range[1] > 0 &&
                     range[1] < range[2] &&
                     range[2] + range[3] <= len &&
                     range[3] > 0;
            doc->sig.byte_range_ok = ok;
            doc->sig.modified_after =
                ok && (range[2] + range[3] != len);
            if (ok && prism) {
                pdf_val contents;
                pdf_val pubkey;
                static uint8_t sig_bytes[MLDSA44_SIG_LEN];
                static uint8_t pk_bytes[MLDSA44_PK_LEN];
                if (dict_get(doc, &v, "Contents", &contents) &&
                    dict_get(doc, &v, "PrismPubKey", &pubkey) &&
                    str_bytes(&contents, sig_bytes,
                              sizeof(sig_bytes)) ==
                        MLDSA44_SIG_LEN &&
                    str_bytes(&pubkey, pk_bytes,
                              sizeof(pk_bytes)) ==
                        MLDSA44_PK_LEN) {
                    uint8_t digest[32];
                    shake_ctx ctx;
                    shake256_init(&ctx);
                    shake_absorb(&ctx, doc->data,
                                 (size_t)range[1]);
                    shake_absorb(&ctx, doc->data + range[2],
                                 (size_t)range[3]);
                    shake_finalize(&ctx, 0x06); /* SHA3-256 */
                    shake_squeeze(&ctx, digest, 32);
                    doc->sig.verified =
                        mldsa44_verify(pk_bytes, digest,
                                       sizeof(digest),
                                       sig_bytes) == 0;
                }
            }
        }
        return; /* 最初の署名だけ見る */
    }
}

/* ---- オープン ---- */

int pdf_open(pdf_doc *doc, const uint8_t *data, size_t len) {
    memset(doc, 0, sizeof(*doc));
    doc->data = data;
    doc->len = len;
    objstm_cache_num = -1;
    for (int i = 0; i < PDF_MAX_OBJ; i++) doc->obj_off[i] = -1;
    if (len < 32) return PDF_ERR_NOT_PDF;
    /* %PDF- ヘッダ (先頭 1024 バイト以内)。 */
    int found = 0;
    size_t scan = len > 1024 ? 1024 : len;
    for (size_t i = 0; i + 5 <= scan; i++) {
        if (pdf_memeq(data + i, "%PDF-", 5)) {
            found = 1;
            break;
        }
    }
    if (!found) return PDF_ERR_NOT_PDF;

    pdf_val trailer;
    int have_trailer = 0;
    size_t xref_off;
    if (find_startxref(doc, &xref_off) && xref_off < len) {
        size_t off = xref_off;
        for (int chain = 0; chain < 16; chain++) {
            pdf_val tr;
            int ok = 0;
            if (off + 4 <= len &&
                pdf_memeq(data + off, "xref", 4)) {
                ok = read_xref_table(doc, off, &tr);
            } else {
                ok = read_xref_stream(doc, off, &tr);
            }
            if (!ok) break;
            if (!have_trailer) {
                trailer = tr;
                have_trailer = 1;
            }
            int32_t prev = -1;
            if (!dict_int(doc, &tr, "Prev", &prev) || prev < 0 ||
                (size_t)prev >= len)
                break;
            off = (size_t)prev;
        }
    }
    int root_num = 0;
    if (have_trailer) {
        pdf_val root_ref;
        if (dict_get_raw(doc, &trailer, "Root", &root_ref) &&
            root_ref.type == V_REF)
            root_num = root_ref.ref_num;
        pdf_val enc;
        if (dict_get_raw(doc, &trailer, "Encrypt", &enc)) {
            doc->encrypted = 1;
            doc->warnings |= PDF_WARN_ENCRYPTED;
            return PDF_ERR_ENCRYPTED;
        }
        pdf_val info;
        if (dict_get(doc, &trailer, "Info", &info)) {
            pdf_val s;
            if (dict_get(doc, &info, "Title", &s))
                str_utf8(&s, doc->title, sizeof(doc->title));
            if (dict_get(doc, &info, "Author", &s))
                str_utf8(&s, doc->author,
                         sizeof(doc->author));
        }
    }
    if (root_num <= 0 || doc->obj_max == 0) {
        /* xref が壊れている: 走査で再構築する。 */
        for (int i = 0; i < PDF_MAX_OBJ; i++)
            doc->obj_off[i] = -1;
        doc->obj_max = 0;
        rebuild_xref(doc);
        root_num = find_catalog(doc);
        if (root_num <= 0) return PDF_ERR_BROKEN;
    }
    doc->root_obj = root_num;
    pdf_val root;
    if (!fetch_obj(doc, root_num, &root, 0))
        return PDF_ERR_BROKEN;
    pdf_val pages_ref;
    if (!dict_get_raw(doc, &root, "Pages", &pages_ref) ||
        pages_ref.type != V_REF)
        return PDF_ERR_NO_PAGES;
    static uint8_t visited[PDF_MAX_OBJ];
    memset(visited, 0, sizeof(visited));
    page_inherit inh;
    memset(&inh, 0, sizeof(inh));
    walk_pages(doc, pages_ref.ref_num, inh, 0, visited);
    if (doc->page_count == 0) return PDF_ERR_NO_PAGES;

    pdf_val outlines;
    if (dict_get(doc, &root, "Outlines", &outlines)) {
        pdf_val first;
        if (dict_get_raw(doc, &outlines, "First", &first) &&
            first.type == V_REF) {
            memset(visited, 0, sizeof(visited));
            walk_outline(doc, first.ref_num, 0, visited);
        }
    }
    check_signature(doc, &root);
    return PDF_OK;
}

int pdf_page_size(const pdf_doc *doc, int page, pdf_fx *w,
                  pdf_fx *h) {
    if (page < 0 || page >= doc->page_count)
        return PDF_ERR_RANGE;
    *w = doc->page_w[page];
    *h = doc->page_h[page];
    return PDF_OK;
}

/* ---- フォント ---- */

#define PDF_MAX_FONTS 16
#define PDF_TOU_MAX 128
#define PDF_CIDW_MAX 128

typedef struct {
    char name[32]; /* リソース名 */
    int bold;
    int italic;
    int two_byte;
    int32_t first_char;
    pdf_fx widths[256];
    int have_widths;
    pdf_fx default_width;
    uint32_t diff_cp[256];
    int have_diff;
    uint16_t tou_from[PDF_TOU_MAX];
    uint32_t tou_to[PDF_TOU_MAX];
    int tou_n;
    uint16_t cidw_from[PDF_CIDW_MAX];
    uint16_t cidw_to[PDF_CIDW_MAX];
    pdf_fx cidw_val[PDF_CIDW_MAX];
    int cidw_n;
} pdf_font;

static pdf_font pdf_fonts[PDF_MAX_FONTS];
static int pdf_font_count;

/* グリフ名 -> Unicode (よくあるものだけ + uniXXXX)。 */
static uint32_t glyph_name_cp(const char *name) {
    static const struct {
        const char *name;
        uint16_t cp;
    } table[] = {
        {"space", 0x20}, {"exclam", 0x21}, {"quotedbl", 0x22},
        {"numbersign", 0x23}, {"dollar", 0x24},
        {"percent", 0x25}, {"ampersand", 0x26},
        {"quotesingle", 0x27}, {"parenleft", 0x28},
        {"parenright", 0x29}, {"asterisk", 0x2A},
        {"plus", 0x2B}, {"comma", 0x2C}, {"hyphen", 0x2D},
        {"minus", 0x2D}, {"period", 0x2E}, {"slash", 0x2F},
        {"colon", 0x3A}, {"semicolon", 0x3B}, {"less", 0x3C},
        {"equal", 0x3D}, {"greater", 0x3E}, {"question", 0x3F},
        {"at", 0x40}, {"bracketleft", 0x5B},
        {"backslash", 0x5C}, {"bracketright", 0x5D},
        {"asciicircum", 0x5E}, {"underscore", 0x5F},
        {"grave", 0x60}, {"braceleft", 0x7B}, {"bar", 0x7C},
        {"braceright", 0x7D}, {"asciitilde", 0x7E},
        {"bullet", 0x2022}, {"endash", 0x2013},
        {"emdash", 0x2014}, {"quoteleft", 0x2018},
        {"quoteright", 0x2019}, {"quotedblleft", 0x201C},
        {"quotedblright", 0x201D}, {"ellipsis", 0x2026},
        {"Euro", 0x20AC}, {"sterling", 0xA3}, {"yen", 0xA5},
        {"copyright", 0xA9}, {"registered", 0xAE},
        {"trademark", 0x2122}, {"degree", 0xB0},
        {"plusminus", 0xB1}, {"multiply", 0xD7},
        {"divide", 0xF7}, {"fi", 0xFB01}, {"fl", 0xFB02},
        {"zero", '0'}, {"one", '1'}, {"two", '2'},
        {"three", '3'}, {"four", '4'}, {"five", '5'},
        {"six", '6'}, {"seven", '7'}, {"eight", '8'},
        {"nine", '9'},
    };
    if (name[0] != '\0' && name[1] == '\0') {
        return (uint8_t)name[0];
    }
    if (pdf_memeq((const uint8_t *)name, "uni", 3)) {
        uint32_t v = 0;
        int ok = 1;
        for (int i = 3; i < 7; i++) {
            int h = pdf_hexval((uint8_t)name[i]);
            if (h < 0) ok = 0;
            else v = v * 16 + (uint32_t)h;
        }
        if (ok && name[7] == '\0') return v;
    }
    if (name[0] == 'u' && name[1] != '\0') {
        uint32_t v = 0;
        int ok = 1;
        int n = 0;
        for (int i = 1; name[i] != '\0' && i < 7; i++) {
            int h = pdf_hexval((uint8_t)name[i]);
            if (h < 0) ok = 0;
            else {
                v = v * 16 + (uint32_t)h;
                n++;
            }
        }
        if (ok && n >= 4) return v;
    }
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]);
         i++) {
        const char *t = table[i].name;
        size_t j = 0;
        while (t[j] != '\0' && t[j] == name[j]) j++;
        if (t[j] == '\0' && name[j] == '\0') return table[i].cp;
    }
    /* "Aacute" のような基本文字+修飾は先頭文字で近似。 */
    if ((name[0] >= 'A' && name[0] <= 'Z') ||
        (name[0] >= 'a' && name[0] <= 'z')) {
        return (uint8_t)name[0];
    }
    return 0;
}

/* ToUnicode CMap を読む。 */
static void parse_tounicode(pdf_doc *doc, pdf_font *font,
                            const pdf_val *stm) {
    int n = stream_decode(doc, stm, doc->image_buf,
                          sizeof(doc->image_buf));
    objstm_cache_num = -1;
    if (n <= 0) return;
    const uint8_t *p = doc->image_buf;
    const uint8_t *end = p + n;
    /* <XXXX> トークンを順に拾い、bfchar/bfrange の
     * 文脈で解釈する簡易方式: 連続する 16 進トークン列を
     * 集め、直前のキーワードで組にする。 */
    uint32_t toks[8];
    int ntok = 0;
    int mode = 0; /* 1=bfchar 2=bfrange */
    while (p < end) {
        if (*p == '<' && p + 1 < end && p[1] != '<') {
            uint32_t v = 0;
            int digits = 0;
            p++;
            /* UTF-16BE の複数単位は先頭だけ取る
             * (サロゲートペアは結合する)。 */
            uint32_t first = 0;
            int units = 0;
            while (p < end && *p != '>') {
                int h = pdf_hexval(*p);
                if (h >= 0) {
                    v = v * 16 + (uint32_t)h;
                    digits++;
                    if (digits == 4) {
                        if (units == 0) first = v;
                        else if (units == 1 && first >= 0xD800 &&
                                 first < 0xDC00 && v >= 0xDC00 &&
                                 v < 0xE000) {
                            first = 0x10000 +
                                    ((first - 0xD800) << 10) +
                                    (v - 0xDC00);
                        }
                        units++;
                        v = 0;
                        digits = 0;
                    }
                }
                p++;
            }
            if (p < end) p++;
            if (units == 0 && digits > 0) first = v;
            if (ntok < 8) toks[ntok++] = first;
            if (mode == 1 && ntok == 2) {
                if (font->tou_n < PDF_TOU_MAX) {
                    font->tou_from[font->tou_n] =
                        (uint16_t)toks[0];
                    font->tou_to[font->tou_n] = toks[1];
                    font->tou_n++;
                }
                ntok = 0;
            } else if (mode == 2 && ntok == 3) {
                uint32_t lo = toks[0];
                uint32_t hi = toks[1];
                uint32_t dst = toks[2];
                if (hi >= lo && hi - lo < 4096) {
                    for (uint32_t c = lo; c <= hi; c++) {
                        if (font->tou_n >= PDF_TOU_MAX) break;
                        font->tou_from[font->tou_n] =
                            (uint16_t)c;
                        font->tou_to[font->tou_n] =
                            dst + (c - lo);
                        font->tou_n++;
                    }
                }
                ntok = 0;
            }
            continue;
        }
        if ((*p >= 'a' && *p <= 'z') ||
            (*p >= 'A' && *p <= 'Z')) {
            const uint8_t *s = p;
            while (p < end &&
                   ((*p >= 'a' && *p <= 'z') ||
                    (*p >= 'A' && *p <= 'Z') ||
                    (*p >= '0' && *p <= '9')))
                p++;
            size_t wl = (size_t)(p - s);
            if (wl == 11 && pdf_memeq(s, "beginbfchar", 11)) {
                mode = 1;
                ntok = 0;
            } else if (wl == 12 &&
                       pdf_memeq(s, "beginbfrange", 12)) {
                mode = 2;
                ntok = 0;
            } else if (wl >= 3 && pdf_memeq(s, "end", 3)) {
                mode = 0;
                ntok = 0;
            }
            continue;
        }
        p++;
    }
}

static int contains_ci(const char *s, const char *needle) {
    size_t nl = pdf_slen(needle);
    for (size_t i = 0; s[i] != '\0'; i++) {
        size_t j = 0;
        while (j < nl && s[i + j] != '\0') {
            char a = s[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            j++;
        }
        if (j == nl) return 1;
    }
    return 0;
}

static void setup_one_font(pdf_doc *doc, const char *res_name,
                           const pdf_val *fdict) {
    if (pdf_font_count >= PDF_MAX_FONTS) return;
    pdf_font *font = &pdf_fonts[pdf_font_count];
    memset(font, 0, sizeof(*font));
    size_t i = 0;
    while (res_name[i] != '\0' && i + 1 < sizeof(font->name)) {
        font->name[i] = res_name[i];
        i++;
    }
    font->name[i] = '\0';
    font->default_width = PDF_FX(1) * 3 / 5; /* 0.6em */
    pdf_val v;
    char base[96] = "";
    if (dict_get(doc, fdict, "BaseFont", &v)) {
        name_copy(&v, base, sizeof(base));
    }
    /* サブセット接頭辞 "ABCDEF+" を除く。 */
    const char *bname = base;
    for (int k = 0; base[k] != '\0'; k++) {
        if (base[k] == '+') {
            bname = base + k + 1;
            break;
        }
    }
    font->bold = contains_ci(bname, "bold");
    font->italic = contains_ci(bname, "italic") ||
                   contains_ci(bname, "oblique");
    pdf_val subtype;
    int is_type0 = dict_get_raw(doc, fdict, "Subtype",
                                &subtype) &&
                   name_eq(&subtype, "Type0");
    int is_type3 = dict_get_raw(doc, fdict, "Subtype",
                                &subtype) &&
                   name_eq(&subtype, "Type3");
    if (is_type3) doc->warnings |= PDF_WARN_TYPE3;
    font->two_byte = is_type0;
    if (contains_ci(bname, "courier") ||
        contains_ci(bname, "mono")) {
        font->default_width = PDF_FX(1) * 3 / 5;
    }
    /* Encoding / Differences */
    pdf_val enc;
    if (dict_get(doc, fdict, "Encoding", &enc)) {
        if (enc.type == V_DICT) {
            pdf_val diffs;
            if (dict_get(doc, &enc, "Differences", &diffs) &&
                diffs.type == V_ARRAY) {
                lexer lx = {diffs.ptr, diffs.ptr + diffs.len};
                int code = 0;
                pdf_val e;
                int guard = 0;
                while (parse_val(doc, &lx, &e, 0) &&
                       guard++ < 1024) {
                    if (e.type == V_INT) {
                        code = e.i;
                    } else if (e.type == V_NAME) {
                        if (code >= 0 && code < 256) {
                            char gname[48];
                            name_copy(&e, gname, sizeof(gname));
                            font->diff_cp[code] =
                                glyph_name_cp(gname);
                            font->have_diff = 1;
                        }
                        code++;
                    }
                }
            }
        }
    }
    /* Widths (単純フォント) */
    int32_t first = 0;
    pdf_val widths;
    if (dict_int(doc, fdict, "FirstChar", &first) &&
        dict_get(doc, fdict, "Widths", &widths) &&
        widths.type == V_ARRAY) {
        font->first_char = first;
        int n = array_len(doc, &widths);
        if (n > 256) n = 256;
        for (int k = 0; k < n; k++) {
            pdf_val e;
            pdf_fx w;
            if (array_get_resolved(doc, &widths, k, &e) &&
                val_fx(doc, &e, &w)) {
                font->widths[k] = w / 1000;
                font->have_widths = 1;
            }
        }
    }
    /* Type0: 子孫フォントの DW と W */
    if (is_type0) {
        pdf_val desc;
        if (dict_get(doc, fdict, "DescendantFonts", &desc) &&
            desc.type == V_ARRAY) {
            pdf_val cid;
            if (array_get_resolved(doc, &desc, 0, &cid)) {
                int32_t dw;
                if (dict_int(doc, &cid, "DW", &dw)) {
                    font->default_width =
                        (pdf_fx)(dw * PDF_FX_ONE / 1000);
                }
                pdf_val warr;
                if (dict_get(doc, &cid, "W", &warr) &&
                    warr.type == V_ARRAY) {
                    lexer lx = {warr.ptr, warr.ptr + warr.len};
                    pdf_val e;
                    int guard = 0;
                    int32_t c1 = -1;
                    while (parse_val(doc, &lx, &e, 0) &&
                           guard++ < 4096) {
                        if (e.type == V_ARRAY) {
                            if (c1 >= 0) {
                                int n = array_len(doc, &e);
                                if (n > 512) n = 512;
                                for (int k = 0; k < n; k++) {
                                    pdf_val we;
                                    pdf_fx w;
                                    if (array_get_resolved(
                                            doc, &e, k, &we) &&
                                        val_fx(doc, &we, &w) &&
                                        font->cidw_n <
                                            PDF_CIDW_MAX) {
                                        int s = font->cidw_n++;
                                        font->cidw_from[s] =
                                            (uint16_t)(c1 + k);
                                        font->cidw_to[s] =
                                            (uint16_t)(c1 + k);
                                        font->cidw_val[s] =
                                            w / 1000;
                                    }
                                }
                            }
                            c1 = -1;
                        } else if (e.type == V_INT ||
                                   e.type == V_REAL) {
                            if (c1 < 0) {
                                c1 = e.i;
                            } else {
                                /* c1 c2 w 形式: 次が幅 */
                                int32_t c2 = e.i;
                                pdf_val we;
                                if (parse_val(doc, &lx, &we,
                                              0) &&
                                    font->cidw_n <
                                        PDF_CIDW_MAX) {
                                    pdf_fx w;
                                    if (val_fx(doc, &we, &w)) {
                                        int s = font->cidw_n++;
                                        font->cidw_from[s] =
                                            (uint16_t)c1;
                                        font->cidw_to[s] =
                                            (uint16_t)c2;
                                        font->cidw_val[s] =
                                            w / 1000;
                                    }
                                }
                                c1 = -1;
                            }
                        }
                    }
                }
            }
        }
    }
    pdf_val tou;
    if (dict_get(doc, fdict, "ToUnicode", &tou) &&
        tou.type == V_STREAM) {
        parse_tounicode(doc, font, &tou);
    }
    pdf_font_count++;
}

static void setup_fonts(pdf_doc *doc, const pdf_val *resources) {
    pdf_font_count = 0;
    if (resources == NULL) return;
    pdf_val fonts;
    if (!dict_get(doc, resources, "Font", &fonts) ||
        fonts.type != V_DICT)
        return;
    lexer lx = {fonts.ptr, fonts.ptr + fonts.len};
    for (int guard = 0; guard < 128; guard++) {
        pdf_val k;
        if (!parse_val(doc, &lx, &k, 0)) break;
        if (k.type != V_NAME) continue;
        pdf_val v;
        if (!parse_val(doc, &lx, &v, 0)) break;
        char name[32];
        name_copy(&k, name, sizeof(name));
        pdf_val fdict;
        if (resolve(doc, &v, &fdict, 0) &&
            (fdict.type == V_DICT || fdict.type == V_STREAM)) {
            setup_one_font(doc, name, &fdict);
        }
    }
}

static pdf_font *find_font(const char *name) {
    for (int i = 0; i < pdf_font_count; i++) {
        const char *a = pdf_fonts[i].name;
        size_t j = 0;
        while (a[j] != '\0' && a[j] == name[j]) j++;
        if (a[j] == '\0' && name[j] == '\0')
            return &pdf_fonts[i];
    }
    return NULL;
}

static uint32_t font_cp(pdf_doc *doc, pdf_font *font,
                        uint32_t code) {
    if (font != NULL) {
        for (int i = 0; i < font->tou_n; i++) {
            if (font->tou_from[i] == code)
                return font->tou_to[i];
        }
        if (!font->two_byte && font->have_diff && code < 256 &&
            font->diff_cp[code] != 0)
            return font->diff_cp[code];
        if (font->two_byte) {
            doc->warnings |= PDF_WARN_FONT;
            return 0xFFFD;
        }
    }
    if (code < 256) return winansi_cp((uint8_t)code);
    doc->warnings |= PDF_WARN_FONT;
    return 0xFFFD;
}

static pdf_fx font_width(pdf_font *font, uint32_t code) {
    if (font == NULL) return PDF_FX(1) * 3 / 5;
    if (font->two_byte) {
        for (int i = 0; i < font->cidw_n; i++) {
            if (code >= font->cidw_from[i] &&
                code <= font->cidw_to[i])
                return font->cidw_val[i];
        }
        return font->default_width;
    }
    if (font->have_widths) {
        int idx = (int)code - font->first_char;
        if (idx >= 0 && idx < 256 && font->widths[idx] != 0)
            return font->widths[idx];
    }
    return font->default_width;
}

/* ---- 色 ---- */

enum {
    CS_GRAY = 0,
    CS_RGB,
    CS_CMYK,
    CS_INDEXED,
    CS_PATTERN,
    CS_OTHER,
};

typedef struct {
    int kind;
    int base_kind; /* Indexed の基底 */
    uint8_t lookup[256 * 4];
    int lookup_n; /* 項目数 */
    int hival;
} colorspace;

static uint32_t rgb_of(int r, int g, int b) {
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) |
           (uint32_t)b;
}

static int fx_to_255(pdf_fx v) {
    int n = (int)(((int64_t)v * 255) >> 16);
    if (n < 0) n = 0;
    if (n > 255) n = 255;
    return n;
}

static uint32_t cmyk_rgb(pdf_fx c, pdf_fx m, pdf_fx y, pdf_fx k) {
    pdf_fx r = PDF_FX_ONE - fx_clamp(c + k, 0, PDF_FX_ONE);
    pdf_fx g = PDF_FX_ONE - fx_clamp(m + k, 0, PDF_FX_ONE);
    pdf_fx b = PDF_FX_ONE - fx_clamp(y + k, 0, PDF_FX_ONE);
    return rgb_of(fx_to_255(r), fx_to_255(g), fx_to_255(b));
}

/* 色空間値を解釈する。 */
static void parse_colorspace(pdf_doc *doc, const pdf_val *v,
                             colorspace *cs, int depth) {
    memset(cs, 0, sizeof(*cs));
    cs->kind = CS_GRAY;
    cs->base_kind = CS_GRAY;
    if (depth > 4) return;
    pdf_val r;
    if (!resolve(doc, v, &r, 0)) return;
    if (r.type == V_NAME) {
        if (name_eq(&r, "DeviceGray") || name_eq(&r, "G")) {
            cs->kind = CS_GRAY;
        } else if (name_eq(&r, "DeviceRGB") ||
                   name_eq(&r, "RGB")) {
            cs->kind = CS_RGB;
        } else if (name_eq(&r, "DeviceCMYK") ||
                   name_eq(&r, "CMYK")) {
            cs->kind = CS_CMYK;
        } else if (name_eq(&r, "Pattern")) {
            cs->kind = CS_PATTERN;
            doc->warnings |= PDF_WARN_PATTERN;
        } else {
            cs->kind = CS_OTHER;
            doc->warnings |= PDF_WARN_COLORSPACE;
        }
        return;
    }
    if (r.type != V_ARRAY) return;
    pdf_val head;
    if (!array_get_resolved(doc, &r, 0, &head)) return;
    if (name_eq(&head, "Indexed") || name_eq(&head, "I")) {
        pdf_val base;
        colorspace bcs;
        if (array_get(doc, &r, 1, &base)) {
            parse_colorspace(doc, &base, &bcs, depth + 1);
            cs->base_kind = bcs.kind == CS_INDEXED
                                ? bcs.base_kind
                                : bcs.kind;
        }
        pdf_val hi;
        int32_t hival = 255;
        if (array_get_resolved(doc, &r, 2, &hi)) {
            val_int(doc, &hi, &hival);
        }
        cs->hival = hival > 255 ? 255 : (int)hival;
        pdf_val lookup;
        if (array_get(doc, &r, 3, &lookup)) {
            pdf_val lr;
            if (resolve(doc, &lookup, &lr, 0)) {
                if (lr.type == V_STR || lr.type == V_HEXSTR) {
                    cs->lookup_n = (int)str_bytes(
                        &lr, cs->lookup, sizeof(cs->lookup));
                } else if (lr.type == V_STREAM) {
                    int n = stream_decode(doc, &lr, cs->lookup,
                                          sizeof(cs->lookup));
                    objstm_cache_num = -1;
                    cs->lookup_n = n > 0 ? n : 0;
                }
            }
        }
        cs->kind = CS_INDEXED;
        return;
    }
    if (name_eq(&head, "ICCBased")) {
        pdf_val stm;
        if (array_get_resolved(doc, &r, 1, &stm)) {
            pdf_val alt;
            if (dict_get(doc, &stm, "Alternate", &alt)) {
                parse_colorspace(doc, &alt, cs, depth + 1);
                return;
            }
            int32_t ncomp = 3;
            dict_int(doc, &stm, "N", &ncomp);
            cs->kind = ncomp == 1 ? CS_GRAY
                       : ncomp == 4 ? CS_CMYK
                                    : CS_RGB;
            return;
        }
    }
    if (name_eq(&head, "CalGray")) {
        cs->kind = CS_GRAY;
        return;
    }
    if (name_eq(&head, "CalRGB")) {
        cs->kind = CS_RGB;
        return;
    }
    if (name_eq(&head, "Lab")) {
        cs->kind = CS_OTHER;
        doc->warnings |= PDF_WARN_COLORSPACE;
        return;
    }
    if (name_eq(&head, "Separation") ||
        name_eq(&head, "DeviceN")) {
        /* 代替色空間で近似する。 */
        pdf_val alt;
        int alt_idx = name_eq(&head, "Separation") ? 2 : 2;
        if (array_get(doc, &r, alt_idx, &alt)) {
            parse_colorspace(doc, &alt, cs, depth + 1);
            doc->warnings |= PDF_WARN_COLORSPACE;
            return;
        }
        cs->kind = CS_GRAY;
        return;
    }
    if (name_eq(&head, "Pattern")) {
        cs->kind = CS_PATTERN;
        doc->warnings |= PDF_WARN_PATTERN;
        return;
    }
    cs->kind = CS_OTHER;
    doc->warnings |= PDF_WARN_COLORSPACE;
}

static int cs_components(const colorspace *cs) {
    switch (cs->kind) {
    case CS_GRAY: return 1;
    case CS_RGB: return 3;
    case CS_CMYK: return 4;
    case CS_INDEXED: return 1;
    default: return 1;
    }
}

static uint32_t cs_color(const colorspace *cs,
                         const pdf_fx *comp, int ncomp) {
    switch (cs->kind) {
    case CS_RGB:
        if (ncomp >= 3)
            return rgb_of(fx_to_255(comp[0]),
                          fx_to_255(comp[1]),
                          fx_to_255(comp[2]));
        break;
    case CS_CMYK:
        if (ncomp >= 4)
            return cmyk_rgb(comp[0], comp[1], comp[2], comp[3]);
        break;
    case CS_INDEXED: {
        int idx = ncomp >= 1 ? fx_round(comp[0]) : 0;
        if (idx < 0) idx = 0;
        if (idx > cs->hival) idx = cs->hival;
        int per = cs->base_kind == CS_RGB    ? 3
                  : cs->base_kind == CS_CMYK ? 4
                                             : 1;
        const uint8_t *e = cs->lookup + idx * per;
        if (idx * per + per > cs->lookup_n) break;
        if (per == 3) return rgb_of(e[0], e[1], e[2]);
        if (per == 4)
            return cmyk_rgb((pdf_fx)e[0] << 8, (pdf_fx)e[1] << 8,
                            (pdf_fx)e[2] << 8,
                            (pdf_fx)e[3] << 8);
        return rgb_of(e[0], e[0], e[0]);
    }
    default:
        break;
    }
    int g = ncomp >= 1 ? fx_to_255(comp[0]) : 0;
    return rgb_of(g, g, g);
}

/* ---- 画像 ---- */

typedef struct {
    int w;
    int h;
    int bpc;
    int mask;
    colorspace cs;
    pdf_fx decode[8];
    int have_decode;
} image_params;

/* 展開済み生サンプル (doc->image_buf 先頭、raw_len) を
 * RGB へ変換して sink へ渡す。変換は後ろ向きに行い、
 * 同じバッファ内で完結する。 */
static void emit_image(pdf_doc *doc, const pdf_sink *sink,
                       void *user, const image_params *ip,
                       int raw_len, pdf_fx x, pdf_fx y,
                       pdf_fx w, pdf_fx h, uint32_t fill_rgb) {
    int iw = ip->w;
    int ih = ip->h;
    if (iw <= 0 || ih <= 0 || iw > PDF_IMAGE_MAX_W ||
        ih > PDF_IMAGE_MAX_H) {
        doc->warnings |= PDF_WARN_LIMIT;
        return;
    }
    int comps = ip->mask ? 1 : cs_components(&ip->cs);
    if (ip->cs.kind == CS_INDEXED) comps = 1;
    int row_bits = iw * comps * ip->bpc;
    int row_bytes = (row_bits + 7) / 8;
    if (raw_len < row_bytes * ih) {
        /* 足りない分は 0 で埋める。 */
        if (row_bytes * ih > (int)sizeof(doc->image_buf))
            return;
        memset(doc->image_buf + raw_len, 0,
               (size_t)(row_bytes * ih - raw_len));
    }
    uint8_t *buf = doc->image_buf;
    /* 同じバッファ内で変換する。出力が入力より大きい
     * ときは後ろから、小さいときは前から変換して
     * 未読サンプルを潰さない。 */
    int backward = iw * 3 >= row_bytes;
    for (int yi = 0; yi < ih; yi++) {
        int py = backward ? ih - 1 - yi : yi;
        for (int xi = 0; xi < iw; xi++) {
            int px = backward ? iw - 1 - xi : xi;
            /* サンプル値を取り出す。 */
            uint32_t sample[4] = {0, 0, 0, 0};
            for (int c = 0; c < comps && c < 4; c++) {
                int bitpos = (px * comps + c) * ip->bpc;
                const uint8_t *row = buf + py * row_bytes;
                uint32_t v = 0;
                if (ip->bpc == 8) {
                    v = row[bitpos / 8];
                } else if (ip->bpc == 16) {
                    v = row[bitpos / 8];
                } else {
                    int byte = row[bitpos / 8];
                    int shift = 8 - ip->bpc - (bitpos % 8);
                    v = (uint32_t)((byte >> shift) &
                                   ((1 << ip->bpc) - 1));
                }
                sample[c] = v;
            }
            uint32_t rgb;
            if (ip->mask) {
                int paint;
                if (ip->have_decode) {
                    pdf_fx mapped = sample[0] ? ip->decode[1]
                                              : ip->decode[0];
                    paint = mapped != 0;
                } else {
                    paint = sample[0] != 0;
                }
                rgb = paint ? fill_rgb : 0xFFFFFFu;
                /* マスクの非描画部は白で近似する
                 * (透明度未対応)。 */
                if (!paint)
                    doc->warnings |= PDF_WARN_TRANSPARENCY;
            } else if (ip->cs.kind == CS_INDEXED) {
                pdf_fx idx = PDF_FX((int)sample[0]);
                rgb = cs_color(&ip->cs, &idx, 1);
            } else {
                pdf_fx comp[4];
                uint32_t maxv = ip->bpc >= 8
                                    ? 255
                                    : ((1u << ip->bpc) - 1);
                for (int c = 0; c < 4; c++) {
                    pdf_fx v = (pdf_fx)((sample[c] << 16) /
                                        (maxv ? maxv : 1));
                    if (ip->have_decode && c < comps) {
                        pdf_fx d0 = ip->decode[c * 2];
                        pdf_fx d1 = ip->decode[c * 2 + 1];
                        v = d0 + fx_mul(v, d1 - d0);
                    }
                    comp[c] = fx_clamp(v, 0, PDF_FX_ONE);
                }
                rgb = cs_color(&ip->cs, comp, comps);
            }
            uint8_t *dst = buf + (py * iw + px) * 3;
            dst[0] = (uint8_t)(rgb >> 16);
            dst[1] = (uint8_t)(rgb >> 8);
            dst[2] = (uint8_t)rgb;
        }
    }
    if (sink != NULL && sink->image != NULL) {
        sink->image(user, x, y, w, h, buf, iw, ih);
    }
}

/* ---- コンテンツストリーム解釈 ---- */

typedef struct {
    pdf_fx a, b, c, d, e, f;
} mat;

static mat mat_mul(mat outer, mat inner) {
    mat r;
    r.a = fx_mul(outer.a, inner.a) + fx_mul(outer.c, inner.b);
    r.b = fx_mul(outer.b, inner.a) + fx_mul(outer.d, inner.b);
    r.c = fx_mul(outer.a, inner.c) + fx_mul(outer.c, inner.d);
    r.d = fx_mul(outer.b, inner.c) + fx_mul(outer.d, inner.d);
    r.e = fx_mul(outer.a, inner.e) + fx_mul(outer.c, inner.f) +
          outer.e;
    r.f = fx_mul(outer.b, inner.e) + fx_mul(outer.d, inner.f) +
          outer.f;
    return r;
}

static pdf_pt mat_apply(mat m, pdf_fx x, pdf_fx y) {
    pdf_pt p;
    p.x = fx_mul(m.a, x) + fx_mul(m.c, y) + m.e;
    p.y = fx_mul(m.b, x) + fx_mul(m.d, y) + m.f;
    return p;
}

static pdf_fx fx_sqrt(pdf_fx v) {
    if (v <= 0) return 0;
    int64_t n = (int64_t)v << 16;
    int64_t r = n;
    int64_t y = (r + 1) / 2;
    while (y < r) {
        r = y;
        y = (r + n / r) / 2;
    }
    return (pdf_fx)r;
}

static pdf_fx mat_scale(mat m) {
    pdf_fx sx = fx_sqrt(fx_mul(m.a, m.a) + fx_mul(m.b, m.b));
    pdf_fx sy = fx_sqrt(fx_mul(m.c, m.c) + fx_mul(m.d, m.d));
    pdf_fx s = sx > sy ? sx : sy;
    return s > 0 ? s : PDF_FX_ONE;
}

typedef struct {
    mat ctm;
    uint32_t fill_rgb;
    uint32_t stroke_rgb;
    colorspace fill_cs;
    colorspace stroke_cs;
    pdf_fx line_width;
    pdf_fx dash[8];
    int dash_n;
    pdf_fx dash_phase;
    int clip_set;
    pdf_fx clip[4]; /* x0 y0 x1 y1 (ページ空間) */
    /* テキスト状態 */
    pdf_fx tc;
    pdf_fx tw;
    pdf_fx tz; /* 水平拡縮 % */
    pdf_fx tl;
    pdf_fx font_size;
    pdf_font *font;
    int render_mode;
    pdf_fx rise;
} gstate;

#define PDF_PATH_MAX 2048
#define PDF_SUB_MAX 64

typedef struct {
    pdf_doc *doc;
    const pdf_sink *sink;
    void *user;
    const pdf_val *resources;
    int depth;
    int ops;
    /* パス */
    pdf_pt pts[PDF_PATH_MAX];
    int sub_counts[PDF_SUB_MAX];
    int n_sub;
    int n_pts;
    int cur_open; /* 現在のサブパスが開いている */
    /* テキスト抽出 */
    char *extract;
    size_t extract_cap;
    size_t extract_len;
} interp;

static void extract_put(interp *it, const char *s, size_t n) {
    if (it->extract == NULL) return;
    for (size_t i = 0; i < n; i++) {
        if (it->extract_len + 1 < it->extract_cap) {
            it->extract[it->extract_len++] = s[i];
        }
    }
    it->extract[it->extract_len] = '\0';
}

static void extract_newline(interp *it) {
    if (it->extract == NULL || it->extract_len == 0) return;
    if (it->extract[it->extract_len - 1] != '\n') {
        extract_put(it, "\n", 1);
    }
}

static void path_reset(interp *it) {
    it->n_sub = 0;
    it->n_pts = 0;
    it->cur_open = 0;
}

static void path_point(interp *it, pdf_pt p, int move) {
    if (move || !it->cur_open) {
        if (it->n_sub >= PDF_SUB_MAX) {
            it->doc->warnings |= PDF_WARN_LIMIT;
            return;
        }
        it->sub_counts[it->n_sub++] = 0;
        it->cur_open = 1;
    }
    if (it->n_pts >= PDF_PATH_MAX) {
        it->doc->warnings |= PDF_WARN_LIMIT;
        return;
    }
    /* 同一点の連続は省く。 */
    if (it->sub_counts[it->n_sub - 1] > 0) {
        pdf_pt last = it->pts[it->n_pts - 1];
        if (last.x == p.x && last.y == p.y) return;
    }
    it->pts[it->n_pts++] = p;
    it->sub_counts[it->n_sub - 1]++;
}

static void path_close(interp *it) {
    if (!it->cur_open || it->n_sub == 0) return;
    int count = it->sub_counts[it->n_sub - 1];
    if (count > 0) {
        pdf_pt first = it->pts[it->n_pts - count];
        path_point(it, first, 0);
    }
    it->cur_open = 0;
}

static void curve_flat(interp *it, pdf_pt p0, pdf_pt p1,
                       pdf_pt p2, pdf_pt p3, int depth) {
    if (depth >= 6) {
        path_point(it, p3, 0);
        return;
    }
    /* 制御点の弦からの距離で平坦さを判定する。 */
    pdf_fx dx = p3.x - p0.x;
    pdf_fx dy = p3.y - p0.y;
    pdf_fx len2 = fx_mul(dx, dx) + fx_mul(dy, dy);
    pdf_fx d1 = fx_abs(fx_mul(p1.x - p0.x, dy) -
                       fx_mul(p1.y - p0.y, dx));
    pdf_fx d2 = fx_abs(fx_mul(p2.x - p0.x, dy) -
                       fx_mul(p2.y - p0.y, dx));
    pdf_fx tol = PDF_FX_ONE / 2; /* 0.5pt */
    if (len2 < PDF_FX_ONE ||
        (d1 < fx_mul(tol, len2) && d2 < fx_mul(tol, len2))) {
        path_point(it, p3, 0);
        return;
    }
    pdf_pt m01 = {(p0.x + p1.x) / 2, (p0.y + p1.y) / 2};
    pdf_pt m12 = {(p1.x + p2.x) / 2, (p1.y + p2.y) / 2};
    pdf_pt m23 = {(p2.x + p3.x) / 2, (p2.y + p3.y) / 2};
    pdf_pt m012 = {(m01.x + m12.x) / 2, (m01.y + m12.y) / 2};
    pdf_pt m123 = {(m12.x + m23.x) / 2, (m12.y + m23.y) / 2};
    pdf_pt mid = {(m012.x + m123.x) / 2,
                  (m012.y + m123.y) / 2};
    curve_flat(it, p0, m01, m012, mid, depth + 1);
    curve_flat(it, mid, m123, m23, p3, depth + 1);
}

static int clip_contains(const gstate *gs, pdf_fx x, pdf_fx y) {
    if (!gs->clip_set) return 1;
    return x >= gs->clip[0] && x <= gs->clip[2] &&
           y >= gs->clip[1] && y <= gs->clip[3];
}

static void emit_fill(interp *it, const gstate *gs,
                      int even_odd) {
    if (it->sink == NULL || it->n_pts == 0) return;
    /* 軸平行の矩形 1 つなら fill_rect で速く。 */
    if (it->n_sub == 1 && it->sub_counts[0] >= 4 &&
        it->sub_counts[0] <= 5) {
        pdf_fx x0 = it->pts[0].x, x1 = x0;
        pdf_fx y0 = it->pts[0].y, y1 = y0;
        int rect = 1;
        for (int i = 1; i < it->sub_counts[0]; i++) {
            pdf_pt p = it->pts[i];
            if (p.x < x0) x0 = p.x;
            if (p.x > x1) x1 = p.x;
            if (p.y < y0) y0 = p.y;
            if (p.y > y1) y1 = p.y;
        }
        for (int i = 0; i < it->sub_counts[0]; i++) {
            pdf_pt p = it->pts[i];
            if (!((p.x == x0 || p.x == x1) &&
                  (p.y == y0 || p.y == y1)))
                rect = 0;
        }
        if (rect && x1 > x0 && y1 > y0) {
            if (gs->clip_set) {
                if (x0 < gs->clip[0]) x0 = gs->clip[0];
                if (y0 < gs->clip[1]) y0 = gs->clip[1];
                if (x1 > gs->clip[2]) x1 = gs->clip[2];
                if (y1 > gs->clip[3]) y1 = gs->clip[3];
                if (x1 <= x0 || y1 <= y0) return;
            }
            if (it->sink->fill_rect != NULL) {
                it->sink->fill_rect(it->user, x0, y0, x1 - x0,
                                    y1 - y0, gs->fill_rgb);
            }
            return;
        }
    }
    if (it->sink->fill_path != NULL) {
        it->sink->fill_path(it->user, it->pts, it->sub_counts,
                            it->n_sub, even_odd, gs->fill_rgb);
    }
}

static void emit_stroke_seg(interp *it, const gstate *gs,
                            pdf_pt a, pdf_pt b,
                            pdf_fx width) {
    if (it->sink == NULL || it->sink->stroke_line == NULL)
        return;
    it->sink->stroke_line(it->user, a.x, a.y, b.x, b.y, width,
                          gs->stroke_rgb);
}

static void emit_stroke(interp *it, const gstate *gs) {
    if (it->sink == NULL || it->n_pts == 0) return;
    pdf_fx width = fx_mul(gs->line_width, mat_scale(gs->ctm));
    if (width < PDF_FX_ONE / 4) width = PDF_FX_ONE / 4;
    int offset = 0;
    for (int s = 0; s < it->n_sub; s++) {
        int count = it->sub_counts[s];
        if (gs->dash_n == 0) {
            for (int i = 1; i < count; i++) {
                emit_stroke_seg(it, gs, it->pts[offset + i - 1],
                                it->pts[offset + i], width);
            }
        } else {
            /* 破線: パターンに沿って区切る。 */
            pdf_fx scale = mat_scale(gs->ctm);
            int di = 0;
            pdf_fx remain = fx_mul(gs->dash[0], scale);
            int drawing = 1;
            pdf_fx phase = fx_mul(gs->dash_phase, scale);
            while (phase > 0 && gs->dash_n > 0) {
                if (phase < remain) {
                    remain -= phase;
                    phase = 0;
                } else {
                    phase -= remain;
                    di = (di + 1) % gs->dash_n;
                    remain = fx_mul(gs->dash[di], scale);
                    drawing = !drawing;
                }
            }
            for (int i = 1; i < count; i++) {
                pdf_pt a = it->pts[offset + i - 1];
                pdf_pt b = it->pts[offset + i];
                pdf_fx dx = b.x - a.x;
                pdf_fx dy = b.y - a.y;
                /* 長さの近似 (最大値+最小値/2)。 */
                pdf_fx adx = fx_abs(dx);
                pdf_fx ady = fx_abs(dy);
                pdf_fx seg = (adx > ady ? adx : ady) +
                             (adx < ady ? adx : ady) / 2;
                pdf_fx done = 0;
                int guard = 0;
                while (done < seg && guard++ < 512) {
                    pdf_fx step = remain;
                    if (step <= 0) step = seg - done;
                    if (done + step > seg) step = seg - done;
                    if (drawing && step > 0) {
                        pdf_fx t0 = fx_div(done, seg);
                        pdf_fx t1 = fx_div(done + step, seg);
                        pdf_pt pa = {a.x + fx_mul(dx, t0),
                                     a.y + fx_mul(dy, t0)};
                        pdf_pt pb = {a.x + fx_mul(dx, t1),
                                     a.y + fx_mul(dy, t1)};
                        emit_stroke_seg(it, gs, pa, pb, width);
                    }
                    done += step;
                    remain -= step;
                    if (remain <= 0) {
                        di = (di + 1) % gs->dash_n;
                        remain = fx_mul(gs->dash[di], scale);
                        drawing = !drawing;
                        if (remain <= 0) {
                            remain = PDF_FX_ONE;
                        }
                    }
                }
            }
        }
        offset += count;
    }
}

/* リソース辞書のカテゴリから名前を引く。 */
static int resource_get(interp *it, const char *category,
                        const char *name, pdf_val *out) {
    if (it->resources == NULL) return 0;
    pdf_val cat;
    if (!dict_get(it->doc, it->resources, category, &cat) ||
        cat.type != V_DICT)
        return 0;
    return dict_get(it->doc, &cat, name, out);
}

typedef struct {
    gstate gs;
    gstate stack[16];
    int sp;
    mat tm;
    mat tlm;
    int in_text;
    pdf_pt cur; /* 現在点 (ページ空間) */
    int have_cur;
} istate;

/* 文字列 1 つを表示/抽出し、送り幅 (テキスト空間) を
 * 返す。adjust は TJ の調整値 (1/1000 em、負で広がる)。 */
static pdf_fx show_string(interp *it, istate *st,
                          const uint8_t *bytes, size_t len,
                          pdf_fx adjust) {
    pdf_doc *doc = it->doc;
    pdf_font *font = st->gs.font;
    char utf8[1024];
    size_t upos = 0;
    pdf_fx advance = 0;
    size_t i = 0;
    while (i < len) {
        uint32_t code;
        if (font != NULL && font->two_byte) {
            if (i + 1 >= len) break;
            code = ((uint32_t)bytes[i] << 8) | bytes[i + 1];
            i += 2;
        } else {
            code = bytes[i++];
        }
        uint32_t cp = font_cp(doc, font, code);
        if (cp != 0) {
            if (upos + 8 < sizeof(utf8)) {
                utf8_put(utf8, sizeof(utf8), &upos, cp);
            }
        }
        pdf_fx w = fx_mul(font_width(font, code),
                          st->gs.font_size);
        w += st->gs.tc;
        if (code == 32 && !(font != NULL && font->two_byte)) {
            w += st->gs.tw;
        }
        advance += w;
    }
    advance = fx_mul(advance, fx_div(st->gs.tz, PDF_FX(100)));
    advance -= fx_mul(fx_div(adjust, PDF_FX(1000)),
                      st->gs.font_size);
    if (upos > 0) {
        utf8[upos] = '\0';
        extract_put(it, utf8, upos);
        if (it->sink != NULL && it->sink->text != NULL &&
            st->gs.render_mode != 3) {
            mat m = mat_mul(st->gs.ctm, st->tm);
            pdf_pt pos = mat_apply(m, 0, st->gs.rise);
            pdf_fx size = fx_mul(st->gs.font_size,
                                 mat_scale(m));
            if (clip_contains(&st->gs, pos.x, pos.y)) {
                it->sink->text(
                    it->user, pos.x, pos.y, size,
                    st->gs.fill_rgb,
                    font != NULL ? font->bold : 0,
                    font != NULL ? font->italic : 0, utf8,
                    (int)upos);
            }
        }
    }
    return advance;
}

static void text_advance(istate *st, pdf_fx advance) {
    mat move = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, advance, 0};
    st->tm = mat_mul(st->tm, move);
}

static void show_text_val(interp *it, istate *st,
                          const pdf_val *v) {
    uint8_t bytes[2048];
    size_t n = str_bytes(v, bytes, sizeof(bytes));
    pdf_fx adv = show_string(it, st, bytes, n, 0);
    text_advance(st, adv);
}

/* 画像 XObject / インライン画像の共通処理。 */
static void do_image(interp *it, istate *st,
                     const image_params *ip, int raw_len) {
    pdf_pt c00 = mat_apply(st->gs.ctm, 0, 0);
    pdf_pt c10 = mat_apply(st->gs.ctm, PDF_FX_ONE, 0);
    pdf_pt c01 = mat_apply(st->gs.ctm, 0, PDF_FX_ONE);
    pdf_pt c11 = mat_apply(st->gs.ctm, PDF_FX_ONE, PDF_FX_ONE);
    pdf_fx x0 = c00.x, x1 = c00.x, y0 = c00.y, y1 = c00.y;
    pdf_pt cs[3] = {c10, c01, c11};
    for (int i = 0; i < 3; i++) {
        if (cs[i].x < x0) x0 = cs[i].x;
        if (cs[i].x > x1) x1 = cs[i].x;
        if (cs[i].y < y0) y0 = cs[i].y;
        if (cs[i].y > y1) y1 = cs[i].y;
    }
    if (x1 <= x0 || y1 <= y0) return;
    emit_image(it->doc, it->sink, it->user, ip, raw_len, x0, y0,
               x1 - x0, y1 - y0, st->gs.fill_rgb);
}

static void interpret(interp *it, const uint8_t *data, size_t len,
                      istate *st);

static void do_xobject(interp *it, istate *st,
                       const char *name) {
    pdf_doc *doc = it->doc;
    pdf_val xo;
    if (!resource_get(it, "XObject", name, &xo)) return;
    if (xo.type != V_STREAM) return;
    pdf_val subtype;
    if (!dict_get_raw(doc, &xo, "Subtype", &subtype)) return;
    if (name_eq(&subtype, "Image")) {
        image_params ip;
        memset(&ip, 0, sizeof(ip));
        int32_t v;
        if (dict_int(doc, &xo, "Width", &v)) ip.w = v;
        if (dict_int(doc, &xo, "Height", &v)) ip.h = v;
        ip.bpc = 1;
        if (dict_int(doc, &xo, "BitsPerComponent", &v))
            ip.bpc = v;
        pdf_val mask;
        if (dict_get(doc, &xo, "ImageMask", &mask) &&
            mask.type == V_BOOL)
            ip.mask = mask.i;
        pdf_val cs;
        if (dict_get(doc, &xo, "ColorSpace", &cs)) {
            /* 名前がリソースの色空間を指す場合。 */
            if (cs.type == V_NAME) {
                char csname[32];
                name_copy(&cs, csname, sizeof(csname));
                pdf_val named;
                if (resource_get(it, "ColorSpace", csname,
                                 &named)) {
                    parse_colorspace(doc, &named, &ip.cs, 0);
                } else {
                    parse_colorspace(doc, &cs, &ip.cs, 0);
                }
            } else {
                parse_colorspace(doc, &cs, &ip.cs, 0);
            }
        }
        pdf_val dec;
        if (dict_get(doc, &xo, "Decode", &dec) &&
            dec.type == V_ARRAY) {
            ip.have_decode = 1;
            int n = array_len(doc, &dec);
            if (n > 8) n = 8;
            for (int i = 0; i < n; i++) {
                pdf_val e;
                if (array_get_resolved(doc, &dec, i, &e)) {
                    val_fx(doc, &e, &ip.decode[i]);
                }
            }
        }
        pdf_val smask;
        if (dict_get_raw(doc, &xo, "SMask", &smask)) {
            doc->warnings |= PDF_WARN_TRANSPARENCY;
        }
        if (ip.w > PDF_IMAGE_MAX_W || ip.h > PDF_IMAGE_MAX_H ||
            ip.w <= 0 || ip.h <= 0) {
            doc->warnings |= PDF_WARN_LIMIT;
            /* プレースホルダを描く。 */
            if (it->sink != NULL &&
                it->sink->fill_rect != NULL) {
                pdf_pt a = mat_apply(st->gs.ctm, 0, 0);
                pdf_pt b = mat_apply(st->gs.ctm, PDF_FX_ONE,
                                     PDF_FX_ONE);
                pdf_fx x0 = a.x < b.x ? a.x : b.x;
                pdf_fx y0 = a.y < b.y ? a.y : b.y;
                pdf_fx x1 = a.x > b.x ? a.x : b.x;
                pdf_fx y1 = a.y > b.y ? a.y : b.y;
                it->sink->fill_rect(it->user, x0, y0, x1 - x0,
                                    y1 - y0, 0xCCCCCC);
            }
            return;
        }
        int n = stream_decode(doc, &xo, doc->image_buf,
                              sizeof(doc->image_buf));
        objstm_cache_num = -1;
        if (n < 0) {
            doc->warnings |= PDF_WARN_IMAGE_FILTER;
            if (it->sink != NULL &&
                it->sink->fill_rect != NULL) {
                pdf_pt a = mat_apply(st->gs.ctm, 0, 0);
                pdf_pt b = mat_apply(st->gs.ctm, PDF_FX_ONE,
                                     PDF_FX_ONE);
                pdf_fx x0 = a.x < b.x ? a.x : b.x;
                pdf_fx y0 = a.y < b.y ? a.y : b.y;
                pdf_fx x1 = a.x > b.x ? a.x : b.x;
                pdf_fx y1 = a.y > b.y ? a.y : b.y;
                it->sink->fill_rect(it->user, x0, y0, x1 - x0,
                                    y1 - y0, 0xCCCCCC);
            }
            return;
        }
        do_image(it, st, &ip, n);
        return;
    }
    if (name_eq(&subtype, "Form")) {
        if (it->depth >= 1) {
            /* フォームの入れ子は 1 段まで (作業バッファ
             * の都合)。 */
            doc->warnings |= PDF_WARN_LIMIT;
            return;
        }
        int n = stream_decode(doc, &xo, doc->stream_buf2,
                              sizeof(doc->stream_buf2));
        objstm_cache_num = -1;
        if (n < 0) return;
        mat form_m = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, 0, 0};
        pdf_val marr;
        if (dict_get(doc, &xo, "Matrix", &marr) &&
            marr.type == V_ARRAY) {
            pdf_fx e[6];
            int ok = 1;
            for (int i = 0; i < 6; i++) {
                pdf_val ev;
                if (!array_get_resolved(doc, &marr, i, &ev) ||
                    !val_fx(doc, &ev, &e[i]))
                    ok = 0;
            }
            if (ok) {
                form_m.a = e[0];
                form_m.b = e[1];
                form_m.c = e[2];
                form_m.d = e[3];
                form_m.e = e[4];
                form_m.f = e[5];
            }
        }
        pdf_val res;
        const pdf_val *saved_res = it->resources;
        pdf_val form_res;
        int have_form_res =
            dict_get(doc, &xo, "Resources", &form_res) &&
            form_res.type == V_DICT;
        if (have_form_res) {
            it->resources = &form_res;
            setup_fonts(doc, &form_res);
        }
        gstate saved_gs = st->gs;
        st->gs.ctm = mat_mul(st->gs.ctm, form_m);
        it->depth++;
        interpret(it, doc->stream_buf2, (size_t)n, st);
        it->depth--;
        st->gs = saved_gs;
        it->resources = saved_res;
        if (have_form_res) {
            setup_fonts(doc, saved_res);
        }
        (void)res;
        return;
    }
    doc->warnings |= PDF_WARN_OPERATOR;
}

static pdf_fx op_fx(interp *it, const pdf_val *v) {
    pdf_fx fx = 0;
    val_fx(it->doc, v, &fx);
    return fx;
}

static int op_is(const pdf_val *v, const char *op) {
    if (v->type != V_KEYWORD) return 0;
    size_t n = pdf_slen(op);
    return v->len == n && pdf_memeq(v->ptr, op, n);
}

/* インライン画像 BI ... ID ... EI。lx は BI の直後。 */
static void inline_image(interp *it, istate *st, lexer *lx) {
    pdf_doc *doc = it->doc;
    image_params ip;
    memset(&ip, 0, sizeof(ip));
    ip.bpc = 1;
    char filter[16] = "";
    for (int guard = 0; guard < 64; guard++) {
        pdf_val k;
        if (!parse_val(doc, lx, &k, 0)) return;
        if (op_is(&k, "ID")) break;
        if (k.type != V_NAME) continue;
        pdf_val v;
        if (!parse_val(doc, lx, &v, 0)) return;
        char key[16];
        name_copy(&k, key, sizeof(key));
        int32_t iv;
        if ((key[0] == 'W' && key[1] == '\0') ||
            pdf_memeq((const uint8_t *)key, "Width", 6)) {
            if (val_int(doc, &v, &iv)) ip.w = iv;
        } else if ((key[0] == 'H' && key[1] == '\0') ||
                   pdf_memeq((const uint8_t *)key, "Height",
                             7)) {
            if (val_int(doc, &v, &iv)) ip.h = iv;
        } else if (pdf_memeq((const uint8_t *)key, "BPC", 4) ||
                   pdf_memeq((const uint8_t *)key,
                             "BitsPerComponent", 17)) {
            if (val_int(doc, &v, &iv)) ip.bpc = iv;
        } else if (pdf_memeq((const uint8_t *)key, "IM", 3) ||
                   pdf_memeq((const uint8_t *)key, "ImageMask",
                             10)) {
            if (v.type == V_BOOL) ip.mask = v.i;
        } else if (pdf_memeq((const uint8_t *)key, "CS", 3) ||
                   pdf_memeq((const uint8_t *)key, "ColorSpace",
                             11)) {
            if (v.type == V_NAME) {
                char csname[32];
                name_copy(&v, csname, sizeof(csname));
                pdf_val named;
                if (resource_get(it, "ColorSpace", csname,
                                 &named)) {
                    parse_colorspace(doc, &named, &ip.cs, 0);
                } else if (csname[0] == 'G' &&
                           csname[1] == '\0') {
                    ip.cs.kind = CS_GRAY;
                } else if (pdf_memeq((const uint8_t *)csname,
                                     "RGB", 4)) {
                    ip.cs.kind = CS_RGB;
                } else if (pdf_memeq((const uint8_t *)csname,
                                     "CMYK", 5)) {
                    ip.cs.kind = CS_CMYK;
                } else if (csname[0] == 'I' &&
                           csname[1] == '\0') {
                    ip.cs.kind = CS_INDEXED;
                } else {
                    parse_colorspace(doc, &v, &ip.cs, 0);
                }
            } else {
                parse_colorspace(doc, &v, &ip.cs, 0);
            }
        } else if ((key[0] == 'F' && key[1] == '\0') ||
                   pdf_memeq((const uint8_t *)key, "Filter",
                             7)) {
            pdf_val fv = v;
            if (v.type == V_ARRAY) {
                array_get_resolved(doc, &v, 0, &fv);
            }
            name_copy(&fv, filter, sizeof(filter));
        } else if ((key[0] == 'D' && key[1] == '\0') ||
                   pdf_memeq((const uint8_t *)key, "Decode",
                             7)) {
            if (v.type == V_ARRAY) {
                ip.have_decode = 1;
                int n = array_len(doc, &v);
                if (n > 8) n = 8;
                for (int i = 0; i < n; i++) {
                    pdf_val e;
                    if (array_get_resolved(doc, &v, i, &e)) {
                        val_fx(doc, &e, &ip.decode[i]);
                    }
                }
            }
        }
    }
    /* ID の直後の空白 1 バイトを飛ばす。 */
    if (lx->p < lx->end && pdf_is_ws(*lx->p)) lx->p++;
    const uint8_t *data = lx->p;
    /* " EI" の終端を探す。 */
    const uint8_t *p = data;
    const uint8_t *found = NULL;
    while (p + 3 <= lx->end) {
        if (pdf_is_ws(p[0]) && p[1] == 'E' && p[2] == 'I' &&
            (p + 3 >= lx->end || pdf_is_delim(p[3]))) {
            found = p;
            break;
        }
        p++;
    }
    if (found == NULL) {
        lx->p = lx->end;
        return;
    }
    size_t raw_len = (size_t)(found - data);
    lx->p = found + 3;
    if (ip.w <= 0 || ip.h <= 0 || ip.w > PDF_IMAGE_MAX_W ||
        ip.h > PDF_IMAGE_MAX_H) {
        doc->warnings |= PDF_WARN_LIMIT;
        return;
    }
    int n;
    if (filter[0] == '\0') {
        if (raw_len > sizeof(doc->image_buf)) return;
        memcpy(doc->image_buf, data, raw_len);
        n = (int)raw_len;
    } else if (pdf_memeq((const uint8_t *)filter, "Fl", 3) ||
               pdf_memeq((const uint8_t *)filter,
                         "FlateDecode", 12)) {
        const uint8_t *z = data;
        size_t zl = raw_len;
        if (zl >= 2 && (z[0] & 0x0F) == 8) {
            z += 2;
            zl -= 2;
        }
        n = inflate_decompress(z, zl, doc->image_buf,
                               sizeof(doc->image_buf));
    } else if (pdf_memeq((const uint8_t *)filter, "AHx", 4) ||
               pdf_memeq((const uint8_t *)filter,
                         "ASCIIHexDecode", 15)) {
        n = decode_asciihex(data, raw_len, doc->image_buf,
                            sizeof(doc->image_buf));
    } else if (pdf_memeq((const uint8_t *)filter, "A85", 4) ||
               pdf_memeq((const uint8_t *)filter,
                         "ASCII85Decode", 14)) {
        n = decode_ascii85(data, raw_len, doc->image_buf,
                           sizeof(doc->image_buf));
    } else if (pdf_memeq((const uint8_t *)filter, "RL", 3) ||
               pdf_memeq((const uint8_t *)filter,
                         "RunLengthDecode", 16)) {
        n = decode_runlength(data, raw_len, doc->image_buf,
                             sizeof(doc->image_buf));
    } else {
        doc->warnings |= PDF_WARN_IMAGE_FILTER;
        return;
    }
    if (n < 0) return;
    do_image(it, st, &ip, n);
}

static void interpret(interp *it, const uint8_t *data, size_t len,
                      istate *st) {
    pdf_doc *doc = it->doc;
    lexer lx = {data, data + len};
    pdf_val stack[32];
    int sp = 0;
    for (;;) {
        if (++it->ops > 400000) {
            doc->warnings |= PDF_WARN_LIMIT;
            return;
        }
        pdf_val v;
        if (!parse_val(doc, &lx, &v, 0)) return;
        if (v.type != V_KEYWORD) {
            if (sp < 32) {
                stack[sp++] = v;
            }
            continue;
        }
        /* 演算子。 */
        gstate *gs = &st->gs;
        if (op_is(&v, "q")) {
            if (st->sp < 16) st->stack[st->sp++] = *gs;
        } else if (op_is(&v, "Q")) {
            if (st->sp > 0) *gs = st->stack[--st->sp];
        } else if (op_is(&v, "cm") && sp >= 6) {
            mat m = {op_fx(it, &stack[sp - 6]),
                     op_fx(it, &stack[sp - 5]),
                     op_fx(it, &stack[sp - 4]),
                     op_fx(it, &stack[sp - 3]),
                     op_fx(it, &stack[sp - 2]),
                     op_fx(it, &stack[sp - 1])};
            gs->ctm = mat_mul(gs->ctm, m);
        } else if (op_is(&v, "w") && sp >= 1) {
            gs->line_width = op_fx(it, &stack[sp - 1]);
        } else if (op_is(&v, "d") && sp >= 2) {
            pdf_val arr;
            if (resolve(doc, &stack[sp - 2], &arr, 0) &&
                arr.type == V_ARRAY) {
                int n = array_len(doc, &arr);
                if (n > 8) n = 8;
                gs->dash_n = n;
                for (int i = 0; i < n; i++) {
                    pdf_val e;
                    gs->dash[i] = 0;
                    if (array_get_resolved(doc, &arr, i, &e)) {
                        val_fx(doc, &e, &gs->dash[i]);
                    }
                }
            }
            gs->dash_phase = op_fx(it, &stack[sp - 1]);
        } else if (op_is(&v, "gs") && sp >= 1) {
            char name[32];
            name_copy(&stack[sp - 1], name, sizeof(name));
            pdf_val egs;
            if (resource_get(it, "ExtGState", name, &egs)) {
                pdf_val av;
                pdf_fx alpha;
                if (dict_get(doc, &egs, "ca", &av) &&
                    val_fx(doc, &av, &alpha) &&
                    alpha < PDF_FX_ONE)
                    doc->warnings |= PDF_WARN_TRANSPARENCY;
                if (dict_get(doc, &egs, "CA", &av) &&
                    val_fx(doc, &av, &alpha) &&
                    alpha < PDF_FX_ONE)
                    doc->warnings |= PDF_WARN_TRANSPARENCY;
                if (dict_get(doc, &egs, "BM", &av) &&
                    av.type == V_NAME &&
                    !name_eq(&av, "Normal") &&
                    !name_eq(&av, "Compatible"))
                    doc->warnings |= PDF_WARN_TRANSPARENCY;
                if (dict_get(doc, &egs, "LW", &av)) {
                    val_fx(doc, &av, &gs->line_width);
                }
            }
        } else if (op_is(&v, "m") && sp >= 2) {
            pdf_pt p = mat_apply(gs->ctm,
                                 op_fx(it, &stack[sp - 2]),
                                 op_fx(it, &stack[sp - 1]));
            path_point(it, p, 1);
            st->cur = p;
            st->have_cur = 1;
        } else if (op_is(&v, "l") && sp >= 2) {
            pdf_pt p = mat_apply(gs->ctm,
                                 op_fx(it, &stack[sp - 2]),
                                 op_fx(it, &stack[sp - 1]));
            path_point(it, p, 0);
            st->cur = p;
            st->have_cur = 1;
        } else if (op_is(&v, "c") && sp >= 6) {
            pdf_pt p1 = mat_apply(gs->ctm,
                                  op_fx(it, &stack[sp - 6]),
                                  op_fx(it, &stack[sp - 5]));
            pdf_pt p2 = mat_apply(gs->ctm,
                                  op_fx(it, &stack[sp - 4]),
                                  op_fx(it, &stack[sp - 3]));
            pdf_pt p3 = mat_apply(gs->ctm,
                                  op_fx(it, &stack[sp - 2]),
                                  op_fx(it, &stack[sp - 1]));
            curve_flat(it, st->cur, p1, p2, p3, 0);
            st->cur = p3;
        } else if (op_is(&v, "v") && sp >= 4) {
            pdf_pt p2 = mat_apply(gs->ctm,
                                  op_fx(it, &stack[sp - 4]),
                                  op_fx(it, &stack[sp - 3]));
            pdf_pt p3 = mat_apply(gs->ctm,
                                  op_fx(it, &stack[sp - 2]),
                                  op_fx(it, &stack[sp - 1]));
            curve_flat(it, st->cur, st->cur, p2, p3, 0);
            st->cur = p3;
        } else if (op_is(&v, "y") && sp >= 4) {
            pdf_pt p1 = mat_apply(gs->ctm,
                                  op_fx(it, &stack[sp - 4]),
                                  op_fx(it, &stack[sp - 3]));
            pdf_pt p3 = mat_apply(gs->ctm,
                                  op_fx(it, &stack[sp - 2]),
                                  op_fx(it, &stack[sp - 1]));
            curve_flat(it, st->cur, p1, p3, p3, 0);
            st->cur = p3;
        } else if (op_is(&v, "h")) {
            path_close(it);
        } else if (op_is(&v, "re") && sp >= 4) {
            pdf_fx x = op_fx(it, &stack[sp - 4]);
            pdf_fx y = op_fx(it, &stack[sp - 3]);
            pdf_fx w = op_fx(it, &stack[sp - 2]);
            pdf_fx h = op_fx(it, &stack[sp - 1]);
            path_point(it, mat_apply(gs->ctm, x, y), 1);
            path_point(it, mat_apply(gs->ctm, x + w, y), 0);
            path_point(it, mat_apply(gs->ctm, x + w, y + h), 0);
            path_point(it, mat_apply(gs->ctm, x, y + h), 0);
            path_close(it);
            st->cur = mat_apply(gs->ctm, x, y);
        } else if (op_is(&v, "S")) {
            emit_stroke(it, gs);
            path_reset(it);
        } else if (op_is(&v, "s")) {
            path_close(it);
            emit_stroke(it, gs);
            path_reset(it);
        } else if (op_is(&v, "f") || op_is(&v, "F")) {
            emit_fill(it, gs, 0);
            path_reset(it);
        } else if (op_is(&v, "f*")) {
            emit_fill(it, gs, 1);
            path_reset(it);
        } else if (op_is(&v, "B")) {
            emit_fill(it, gs, 0);
            emit_stroke(it, gs);
            path_reset(it);
        } else if (op_is(&v, "B*")) {
            emit_fill(it, gs, 1);
            emit_stroke(it, gs);
            path_reset(it);
        } else if (op_is(&v, "b")) {
            path_close(it);
            emit_fill(it, gs, 0);
            emit_stroke(it, gs);
            path_reset(it);
        } else if (op_is(&v, "b*")) {
            path_close(it);
            emit_fill(it, gs, 1);
            emit_stroke(it, gs);
            path_reset(it);
        } else if (op_is(&v, "n")) {
            path_reset(it);
        } else if (op_is(&v, "W") || op_is(&v, "W*")) {
            /* 矩形クリップだけ近似対応。 */
            if (it->n_pts > 0) {
                pdf_fx x0 = it->pts[0].x, x1 = x0;
                pdf_fx y0 = it->pts[0].y, y1 = y0;
                for (int i = 1; i < it->n_pts; i++) {
                    if (it->pts[i].x < x0) x0 = it->pts[i].x;
                    if (it->pts[i].x > x1) x1 = it->pts[i].x;
                    if (it->pts[i].y < y0) y0 = it->pts[i].y;
                    if (it->pts[i].y > y1) y1 = it->pts[i].y;
                }
                if (it->n_sub != 1 || it->sub_counts[0] > 5) {
                    doc->warnings |= PDF_WARN_CLIP;
                }
                if (gs->clip_set) {
                    if (x0 < gs->clip[0]) x0 = gs->clip[0];
                    if (y0 < gs->clip[1]) y0 = gs->clip[1];
                    if (x1 > gs->clip[2]) x1 = gs->clip[2];
                    if (y1 > gs->clip[3]) y1 = gs->clip[3];
                }
                gs->clip[0] = x0;
                gs->clip[1] = y0;
                gs->clip[2] = x1;
                gs->clip[3] = y1;
                gs->clip_set = 1;
            }
            /* パスは残る (後続の n 等で消える)。 */
        } else if (op_is(&v, "BT")) {
            st->in_text = 1;
            mat ident = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, 0, 0};
            st->tm = ident;
            st->tlm = ident;
        } else if (op_is(&v, "ET")) {
            st->in_text = 0;
            extract_newline(it);
        } else if (op_is(&v, "Tc") && sp >= 1) {
            gs->tc = op_fx(it, &stack[sp - 1]);
        } else if (op_is(&v, "Tw") && sp >= 1) {
            gs->tw = op_fx(it, &stack[sp - 1]);
        } else if (op_is(&v, "Tz") && sp >= 1) {
            gs->tz = op_fx(it, &stack[sp - 1]);
            if (gs->tz == 0) gs->tz = PDF_FX(100);
        } else if (op_is(&v, "TL") && sp >= 1) {
            gs->tl = op_fx(it, &stack[sp - 1]);
        } else if (op_is(&v, "Tf") && sp >= 2) {
            char name[32];
            name_copy(&stack[sp - 2], name, sizeof(name));
            gs->font = find_font(name);
            gs->font_size = op_fx(it, &stack[sp - 1]);
            if (gs->font == NULL) {
                doc->warnings |= PDF_WARN_FONT;
            }
        } else if (op_is(&v, "Tr") && sp >= 1) {
            gs->render_mode = fx_round(op_fx(it, &stack[sp - 1]));
        } else if (op_is(&v, "Ts") && sp >= 1) {
            gs->rise = op_fx(it, &stack[sp - 1]);
        } else if (op_is(&v, "Td") && sp >= 2) {
            pdf_fx tx = op_fx(it, &stack[sp - 2]);
            pdf_fx ty = op_fx(it, &stack[sp - 1]);
            mat move = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, tx, ty};
            st->tlm = mat_mul(st->tlm, move);
            st->tm = st->tlm;
            if (ty != 0) {
                extract_newline(it);
            } else if (tx > gs->font_size * 2 &&
                       it->extract != NULL &&
                       it->extract_len > 0 &&
                       it->extract[it->extract_len - 1] != ' ' &&
                       it->extract[it->extract_len - 1] !=
                           '\n') {
                /* 表の列移動のような大きな横移動は
                 * 語の区切りとみなす。 */
                extract_put(it, " ", 1);
            }
        } else if (op_is(&v, "TD") && sp >= 2) {
            pdf_fx tx = op_fx(it, &stack[sp - 2]);
            pdf_fx ty = op_fx(it, &stack[sp - 1]);
            gs->tl = -ty;
            mat move = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, tx, ty};
            st->tlm = mat_mul(st->tlm, move);
            st->tm = st->tlm;
            if (ty != 0) extract_newline(it);
        } else if (op_is(&v, "Tm") && sp >= 6) {
            mat m = {op_fx(it, &stack[sp - 6]),
                     op_fx(it, &stack[sp - 5]),
                     op_fx(it, &stack[sp - 4]),
                     op_fx(it, &stack[sp - 3]),
                     op_fx(it, &stack[sp - 2]),
                     op_fx(it, &stack[sp - 1])};
            st->tm = m;
            st->tlm = m;
        } else if (op_is(&v, "T*")) {
            mat move = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, 0,
                        -gs->tl};
            st->tlm = mat_mul(st->tlm, move);
            st->tm = st->tlm;
            extract_newline(it);
        } else if (op_is(&v, "Tj") && sp >= 1) {
            show_text_val(it, st, &stack[sp - 1]);
        } else if (op_is(&v, "TJ") && sp >= 1) {
            pdf_val arr;
            if (resolve(doc, &stack[sp - 1], &arr, 0) &&
                arr.type == V_ARRAY) {
                lexer alx = {arr.ptr, arr.ptr + arr.len};
                pdf_val e;
                int guard = 0;
                while (parse_val(doc, &alx, &e, 0) &&
                       guard++ < 4096) {
                    if (e.type == V_STR || e.type == V_HEXSTR) {
                        show_text_val(it, st, &e);
                    } else if (e.type == V_INT ||
                               e.type == V_REAL) {
                        pdf_fx adj = op_fx(it, &e);
                        text_advance(
                            st, -fx_mul(fx_div(adj,
                                               PDF_FX(1000)),
                                        gs->font_size));
                        if (adj < PDF_FX(-250)) {
                            extract_put(it, " ", 1);
                        }
                    }
                }
            }
        } else if (op_is(&v, "'") && sp >= 1) {
            mat move = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, 0,
                        -gs->tl};
            st->tlm = mat_mul(st->tlm, move);
            st->tm = st->tlm;
            extract_newline(it);
            show_text_val(it, st, &stack[sp - 1]);
        } else if (op_is(&v, "\"") && sp >= 3) {
            gs->tw = op_fx(it, &stack[sp - 3]);
            gs->tc = op_fx(it, &stack[sp - 2]);
            mat move = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, 0,
                        -gs->tl};
            st->tlm = mat_mul(st->tlm, move);
            st->tm = st->tlm;
            extract_newline(it);
            show_text_val(it, st, &stack[sp - 1]);
        } else if (op_is(&v, "d0") || op_is(&v, "d1")) {
            doc->warnings |= PDF_WARN_TYPE3;
        } else if (op_is(&v, "CS") && sp >= 1) {
            pdf_val cs = stack[sp - 1];
            if (cs.type == V_NAME) {
                char name[32];
                name_copy(&cs, name, sizeof(name));
                pdf_val named;
                if (resource_get(it, "ColorSpace", name,
                                 &named)) {
                    parse_colorspace(doc, &named,
                                     &gs->stroke_cs, 0);
                } else {
                    parse_colorspace(doc, &cs, &gs->stroke_cs,
                                     0);
                }
            } else {
                parse_colorspace(doc, &cs, &gs->stroke_cs, 0);
            }
        } else if (op_is(&v, "cs") && sp >= 1) {
            pdf_val cs = stack[sp - 1];
            if (cs.type == V_NAME) {
                char name[32];
                name_copy(&cs, name, sizeof(name));
                pdf_val named;
                if (resource_get(it, "ColorSpace", name,
                                 &named)) {
                    parse_colorspace(doc, &named, &gs->fill_cs,
                                     0);
                } else {
                    parse_colorspace(doc, &cs, &gs->fill_cs, 0);
                }
            } else {
                parse_colorspace(doc, &cs, &gs->fill_cs, 0);
            }
        } else if ((op_is(&v, "SC") || op_is(&v, "SCN")) &&
                   sp >= 1) {
            if (stack[sp - 1].type == V_NAME) {
                doc->warnings |= PDF_WARN_PATTERN;
                gs->stroke_rgb = 0x808080;
            } else {
                int ncomp = cs_components(&gs->stroke_cs);
                if (ncomp > sp) ncomp = sp;
                pdf_fx comp[4] = {0, 0, 0, 0};
                for (int i = 0; i < ncomp; i++) {
                    comp[i] = op_fx(it, &stack[sp - ncomp + i]);
                }
                gs->stroke_rgb =
                    cs_color(&gs->stroke_cs, comp, ncomp);
            }
        } else if ((op_is(&v, "sc") || op_is(&v, "scn")) &&
                   sp >= 1) {
            if (stack[sp - 1].type == V_NAME) {
                doc->warnings |= PDF_WARN_PATTERN;
                gs->fill_rgb = 0x808080;
            } else {
                int ncomp = cs_components(&gs->fill_cs);
                if (ncomp > sp) ncomp = sp;
                pdf_fx comp[4] = {0, 0, 0, 0};
                for (int i = 0; i < ncomp; i++) {
                    comp[i] = op_fx(it, &stack[sp - ncomp + i]);
                }
                gs->fill_rgb =
                    cs_color(&gs->fill_cs, comp, ncomp);
            }
        } else if (op_is(&v, "G") && sp >= 1) {
            int g = fx_to_255(op_fx(it, &stack[sp - 1]));
            gs->stroke_rgb = rgb_of(g, g, g);
            gs->stroke_cs.kind = CS_GRAY;
        } else if (op_is(&v, "g") && sp >= 1) {
            int g = fx_to_255(op_fx(it, &stack[sp - 1]));
            gs->fill_rgb = rgb_of(g, g, g);
            gs->fill_cs.kind = CS_GRAY;
        } else if (op_is(&v, "RG") && sp >= 3) {
            gs->stroke_rgb = rgb_of(
                fx_to_255(op_fx(it, &stack[sp - 3])),
                fx_to_255(op_fx(it, &stack[sp - 2])),
                fx_to_255(op_fx(it, &stack[sp - 1])));
            gs->stroke_cs.kind = CS_RGB;
        } else if (op_is(&v, "rg") && sp >= 3) {
            gs->fill_rgb = rgb_of(
                fx_to_255(op_fx(it, &stack[sp - 3])),
                fx_to_255(op_fx(it, &stack[sp - 2])),
                fx_to_255(op_fx(it, &stack[sp - 1])));
            gs->fill_cs.kind = CS_RGB;
        } else if (op_is(&v, "K") && sp >= 4) {
            gs->stroke_rgb = cmyk_rgb(
                op_fx(it, &stack[sp - 4]),
                op_fx(it, &stack[sp - 3]),
                op_fx(it, &stack[sp - 2]),
                op_fx(it, &stack[sp - 1]));
            gs->stroke_cs.kind = CS_CMYK;
        } else if (op_is(&v, "k") && sp >= 4) {
            gs->fill_rgb = cmyk_rgb(op_fx(it, &stack[sp - 4]),
                                    op_fx(it, &stack[sp - 3]),
                                    op_fx(it, &stack[sp - 2]),
                                    op_fx(it, &stack[sp - 1]));
            gs->fill_cs.kind = CS_CMYK;
        } else if (op_is(&v, "sh")) {
            doc->warnings |= PDF_WARN_SHADING;
        } else if (op_is(&v, "Do") && sp >= 1) {
            char name[32];
            name_copy(&stack[sp - 1], name, sizeof(name));
            do_xobject(it, st, name);
        } else if (op_is(&v, "BI")) {
            inline_image(it, st, &lx);
        } else if (op_is(&v, "MP") || op_is(&v, "DP") ||
                   op_is(&v, "BMC") || op_is(&v, "BDC") ||
                   op_is(&v, "EMC") || op_is(&v, "BX") ||
                   op_is(&v, "EX") || op_is(&v, "J") ||
                   op_is(&v, "j") || op_is(&v, "M") ||
                   op_is(&v, "ri") || op_is(&v, "i")) {
            /* 印付け・線端形状などは無視する。 */
        } else {
            doc->warnings |= PDF_WARN_OPERATOR;
        }
        sp = 0;
    }
}

/* ページ空間への初期変換を作る。 */
static mat page_transform(const page_inherit *inh) {
    pdf_fx x0 = 0, y0 = 0, x1 = PDF_FX(612), y1 = PDF_FX(792);
    if (inh->have_cropbox) {
        x0 = inh->cropbox[0];
        y0 = inh->cropbox[1];
        x1 = inh->cropbox[2];
        y1 = inh->cropbox[3];
    } else if (inh->have_mediabox) {
        x0 = inh->mediabox[0];
        y0 = inh->mediabox[1];
        x1 = inh->mediabox[2];
        y1 = inh->mediabox[3];
    }
    pdf_fx w = x1 - x0;
    pdf_fx h = y1 - y0;
    mat m;
    switch (inh->rotate) {
    case 90:
        /* (x,y) -> (y - y0, x - x0) */
        m.a = 0;
        m.b = PDF_FX_ONE;
        m.c = PDF_FX_ONE;
        m.d = 0;
        m.e = -y0;
        m.f = -x0;
        break;
    case 180:
        m.a = -PDF_FX_ONE;
        m.b = 0;
        m.c = 0;
        m.d = PDF_FX_ONE;
        m.e = x1;
        m.f = -y0;
        break;
    case 270:
        m.a = 0;
        m.b = -PDF_FX_ONE;
        m.c = -PDF_FX_ONE;
        m.d = 0;
        m.e = y1;
        m.f = x1;
        break;
    default:
        /* (x,y) -> (x - x0, y1 - y) */
        m.a = PDF_FX_ONE;
        m.b = 0;
        m.c = 0;
        m.d = -PDF_FX_ONE;
        m.e = -x0;
        m.f = y1;
        break;
    }
    (void)w;
    (void)h;
    return m;
}

static int render_common(pdf_doc *doc, int page,
                         const pdf_sink *sink, void *user,
                         char *extract, size_t extract_cap) {
    if (page < 0 || page >= doc->page_count)
        return PDF_ERR_RANGE;
    pdf_val page_dict;
    page_inherit inh;
    if (!page_attrs(doc, page, &page_dict, &inh))
        return PDF_ERR_BROKEN;
    static interp it;
    memset(&it, 0, sizeof(it));
    it.doc = doc;
    it.sink = sink;
    it.user = user;
    it.resources = inh.have_resources ? &inh.resources : NULL;
    it.extract = extract;
    it.extract_cap = extract_cap;
    if (extract != NULL && extract_cap > 0) extract[0] = '\0';
    setup_fonts(doc, it.resources);
    static istate st;
    memset(&st, 0, sizeof(st));
    st.gs.ctm = page_transform(&inh);
    st.gs.fill_rgb = 0;
    st.gs.stroke_rgb = 0;
    st.gs.fill_cs.kind = CS_GRAY;
    st.gs.stroke_cs.kind = CS_GRAY;
    st.gs.line_width = PDF_FX_ONE;
    st.gs.tz = PDF_FX(100);
    st.gs.font_size = PDF_FX(12);
    mat ident = {PDF_FX_ONE, 0, 0, PDF_FX_ONE, 0, 0};
    st.tm = ident;
    st.tlm = ident;

    pdf_val contents;
    if (!dict_get_raw(doc, &page_dict, "Contents", &contents)) {
        return (int)doc->warnings;
    }
    pdf_val resolved;
    if (!resolve(doc, &contents, &resolved, 0)) {
        return (int)doc->warnings;
    }
    if (resolved.type == V_STREAM) {
        int n = stream_decode(doc, &resolved, doc->stream_buf,
                              sizeof(doc->stream_buf));
        objstm_cache_num = -1;
        if (n >= 0) {
            interpret(&it, doc->stream_buf, (size_t)n, &st);
        } else {
            doc->warnings |= PDF_WARN_LIMIT;
        }
    } else if (resolved.type == V_ARRAY) {
        int count = array_len(doc, &resolved);
        if (count > 64) count = 64;
        size_t total = 0;
        for (int i = 0; i < count; i++) {
            pdf_val part;
            if (!array_get_resolved(doc, &resolved, i, &part) ||
                part.type != V_STREAM)
                continue;
            /* 連結して 1 本として解釈する。 */
            int n = stream_decode(
                doc, &part, doc->stream_buf + total,
                sizeof(doc->stream_buf) - total);
            objstm_cache_num = -1;
            if (n < 0) break;
            total += (size_t)n;
            if (total + 1 < sizeof(doc->stream_buf)) {
                doc->stream_buf[total++] = '\n';
            }
        }
        if (total > 0) {
            interpret(&it, doc->stream_buf, total, &st);
        }
    }
    return (int)doc->warnings;
}

int pdf_render_page(pdf_doc *doc, int page,
                    const pdf_sink *sink, void *user) {
    return render_common(doc, page, sink, user, NULL, 0);
}

int pdf_extract_text(pdf_doc *doc, int page, char *out,
                     size_t cap) {
    if (cap == 0) return PDF_ERR_RANGE;
    int rc = render_common(doc, page, NULL, NULL, out, cap);
    if (rc < 0) return rc;
    return (int)pdf_slen(out);
}

/* 書き出し部は作業領域が大きいため、使わない側
 * (ビューアー) は PDF_NO_WRITER で外せる。 */
#ifndef PDF_NO_WRITER

/* ---- 書き出し (PDF 編集) ----
 *
 * 選択ページが参照するオブジェクトグラフを辿って
 * コピーし、番号を振り直して xref を再生成する。
 * ストリームは圧縮のまま生コピーする。注釈と
 * しおりと署名は引き継がない (編集で意味が変わる
 * ため)。上限を超えたらエラーで止まり、壊れた
 * 出力は出さない。
 */

#define WR_SPAN_CAP 16384
#define WR_MAX_COPIED 768

typedef struct {
    uint8_t *out;
    size_t cap;
    size_t len;
    int err;
} wr_out;

typedef struct {
    pdf_doc *doc;
    int32_t old_num;
    int32_t new_num;
} wr_map_ent;

static wr_map_ent wr_map[WR_MAX_COPIED];
static int wr_map_count;
static int wr_next_num;
static int32_t wr_offsets[PDF_WRITE_MAX_OBJECTS + 1];
/* 辞書スパンの作業領域。オブジェクトストリーム内の
 * 辞書は展開バッファを指し、次の取得で上書きされる
 * ため、走査前に必ずここへ写す。 */
static uint8_t wr_span[WR_SPAN_CAP];
static uint8_t wr_span2[WR_SPAN_CAP];
static uint8_t wr_span3[WR_SPAN_CAP];

static void wr_emit(wr_out *o, const void *data, size_t n) {
    if (o->err) return;
    if (o->len + n > o->cap) {
        o->err = PDF_ERR_TOO_BIG;
        return;
    }
    memcpy(o->out + o->len, data, n);
    o->len += n;
}

static void wr_emit_str(wr_out *o, const char *s) {
    wr_emit(o, s, pdf_slen(s));
}

static void wr_emit_int(wr_out *o, int32_t v) {
    char buf[16];
    int n = 0;
    uint32_t u;
    if (v < 0) {
        wr_emit_str(o, "-");
        u = (uint32_t)(-(v + 1)) + 1;
    } else {
        u = (uint32_t)v;
    }
    if (u == 0) buf[n++] = '0';
    char rev[16];
    int r = 0;
    while (u > 0) {
        rev[r++] = (char)('0' + (int)(u % 10));
        u /= 10;
    }
    while (r > 0) buf[n++] = rev[--r];
    buf[n] = '\0';
    wr_emit_str(o, buf);
}

/* 固定小数点を小数 2 桁までで書く。 */
static void wr_emit_fx(wr_out *o, pdf_fx v) {
    int64_t scaled = ((int64_t)v * 100 + (v >= 0 ? 32768 : -32768)) >> 16;
    int32_t whole = (int32_t)(scaled / 100);
    int32_t frac = (int32_t)(scaled % 100);
    if (frac < 0) frac = -frac;
    if (scaled < 0 && whole == 0) wr_emit_str(o, "-");
    wr_emit_int(o, whole);
    if (frac != 0) {
        char buf[4];
        buf[0] = '.';
        buf[1] = (char)('0' + frac / 10);
        buf[2] = (char)('0' + frac % 10);
        buf[3] = '\0';
        if (buf[2] == '0') buf[2] = '\0';
        wr_emit_str(o, buf);
    }
}

static int wr_map_find(pdf_doc *doc, int old_num) {
    for (int i = 0; i < wr_map_count; i++) {
        if (wr_map[i].doc == doc &&
            wr_map[i].old_num == old_num) {
            return wr_map[i].new_num;
        }
    }
    return 0;
}

/* 参照先をコピー対象に登録する。戻り値は新しい
 * 番号、負はエラー。 */
static int wr_map_add(pdf_doc *doc, int old_num) {
    int found = wr_map_find(doc, old_num);
    if (found > 0) return found;
    if (old_num <= 0 || old_num >= PDF_MAX_OBJ) {
        return PDF_ERR_UNSUPPORTED;
    }
    if (wr_map_count >= WR_MAX_COPIED ||
        wr_next_num > PDF_WRITE_MAX_OBJECTS) {
        return PDF_ERR_TOO_BIG;
    }
    wr_map[wr_map_count].doc = doc;
    wr_map[wr_map_count].old_num = old_num;
    wr_map[wr_map_count].new_num = wr_next_num;
    wr_map_count++;
    return wr_next_num++;
}

/* スパンを走査する。out が NULL なら参照の収集、
 * そうでなければ参照を書き換えて出力する。
 * 文字列・名前の中身は参照と誤認しない。 */
static int wr_scan(pdf_doc *doc, const uint8_t *p, size_t len,
                   wr_out *o) {
    lexer lx = {p, p + len};
    for (int guard = 0; guard < 65536; guard++) {
        lex_skip(&lx);
        if (lx.p >= lx.end) return PDF_OK;
        uint8_t c = *lx.p;
        if (c == '(') {
            const uint8_t *s = lx.p;
            int d = 1;
            lx.p++;
            while (lx.p < lx.end && d > 0) {
                if (*lx.p == '\\') {
                    lx.p += 2;
                    continue;
                }
                if (*lx.p == '(') d++;
                if (*lx.p == ')') d--;
                lx.p++;
            }
            if (d != 0) return PDF_ERR_BROKEN;
            if (o) {
                wr_emit(o, s, (size_t)(lx.p - s));
                wr_emit_str(o, " ");
            }
            continue;
        }
        if (c == '<' && !(lx.p + 1 < lx.end &&
                          lx.p[1] == '<')) {
            const uint8_t *s = lx.p;
            lx.p++;
            while (lx.p < lx.end && *lx.p != '>') lx.p++;
            if (lx.p >= lx.end) return PDF_ERR_BROKEN;
            lx.p++;
            if (o) {
                wr_emit(o, s, (size_t)(lx.p - s));
                wr_emit_str(o, " ");
            }
            continue;
        }
        if (c == '<' || c == '>' || c == '[' || c == ']') {
            int two = (c == '<' || c == '>') &&
                      lx.p + 1 < lx.end && lx.p[1] == c;
            if (o) {
                wr_emit(o, lx.p, two ? 2 : 1);
                wr_emit_str(o, " ");
            }
            lx.p += two ? 2 : 1;
            continue;
        }
        if (c == '/') {
            const uint8_t *s = lx.p;
            lx.p++;
            while (lx.p < lx.end && !pdf_is_delim(*lx.p)) {
                lx.p++;
            }
            if (o) {
                wr_emit(o, s, (size_t)(lx.p - s));
                wr_emit_str(o, " ");
            }
            continue;
        }
        const uint8_t *w;
        size_t wl;
        if (!lex_word(&lx, &w, &wl)) return PDF_ERR_BROKEN;
        int32_t iv, iv2;
        pdf_fx fx, fx2;
        int is_int, is_int2;
        if (parse_number(w, wl, &iv, &fx, &is_int) && is_int &&
            iv > 0) {
            lexer save = lx;
            const uint8_t *w2;
            size_t wl2;
            if (lex_word(&lx, &w2, &wl2) &&
                parse_number(w2, wl2, &iv2, &fx2, &is_int2) &&
                is_int2 && iv2 >= 0 && iv2 < 100000) {
                const uint8_t *w3;
                size_t wl3;
                if (lex_word(&lx, &w3, &wl3) && wl3 == 1 &&
                    w3[0] == 'R') {
                    if (o) {
                        int nn = wr_map_find(doc, iv);
                        if (nn <= 0) return PDF_ERR_BROKEN;
                        wr_emit_int(o, nn);
                        wr_emit_str(o, " 0 R ");
                    } else {
                        int rc = wr_map_add(doc, iv);
                        if (rc < 0) return rc;
                    }
                    continue;
                }
            }
            lx = save;
        }
        if (o) {
            wr_emit(o, w, wl);
            wr_emit_str(o, " ");
        }
    }
    return PDF_ERR_TOO_BIG;
}

/* 値の中の参照を収集する。 */
static int wr_collect_val(pdf_doc *doc, const pdf_val *v) {
    if (v->type == V_REF) {
        int rc = wr_map_add(doc, v->ref_num);
        return rc < 0 ? rc : PDF_OK;
    }
    if (v->type == V_DICT || v->type == V_ARRAY) {
        return wr_scan(doc, v->ptr, v->len, NULL);
    }
    if (v->type == V_STREAM) {
        return wr_scan(doc, v->dict_ptr, v->dict_len, NULL);
    }
    return PDF_OK;
}

/* 値を参照書き換えつきで出力する。 */
static int wr_emit_val(pdf_doc *doc, const pdf_val *v,
                       wr_out *o) {
    switch (v->type) {
    case V_REF: {
        int nn = wr_map_find(doc, v->ref_num);
        if (nn <= 0) return PDF_ERR_BROKEN;
        wr_emit_int(o, nn);
        wr_emit_str(o, " 0 R");
        return o->err;
    }
    case V_DICT:
        wr_emit_str(o, "<< ");
        {
            int rc = wr_scan(doc, v->ptr, v->len, o);
            if (rc != PDF_OK) return rc;
        }
        wr_emit_str(o, ">>");
        return o->err;
    case V_ARRAY:
        wr_emit_str(o, "[ ");
        {
            int rc = wr_scan(doc, v->ptr, v->len, o);
            if (rc != PDF_OK) return rc;
        }
        wr_emit_str(o, "]");
        return o->err;
    case V_NAME:
        wr_emit_str(o, "/");
        wr_emit(o, v->ptr, v->len);
        return o->err;
    case V_STR:
    case V_HEXSTR:
    case V_KEYWORD:
        wr_emit(o, v->ptr, v->len);
        return o->err;
    case V_INT:
        wr_emit_int(o, v->i);
        return o->err;
    case V_REAL:
        wr_emit_fx(o, v->fx);
        return o->err;
    case V_BOOL:
        wr_emit_str(o, v->i ? "true" : "false");
        return o->err;
    case V_NULL:
        wr_emit_str(o, "null");
        return o->err;
    default:
        return PDF_ERR_UNSUPPORTED;
    }
}

/* 辞書スパンを作業領域へ写す。 */
static int wr_copy_span(const uint8_t *ptr, size_t len,
                        uint8_t *dst) {
    if (len > WR_SPAN_CAP) return PDF_ERR_TOO_BIG;
    memcpy(dst, ptr, len);
    return PDF_OK;
}

typedef struct {
    pdf_fx mediabox[4];
    int have_mediabox;
    pdf_fx cropbox[4];
    int have_cropbox;
    int rotate;
    int have_resources;
    size_t resources_len; /* スパンは wr_span2 */
} wr_inherit;

/* ページの継承属性を集める。Resources スパンは
 * wr_span2 へ写して保持する。 */
static int wr_page_inherit(pdf_doc *doc, int page,
                           wr_inherit *inh) {
    memset(inh, 0, sizeof(*inh));
    if (page < 0 || page >= doc->page_count) {
        return PDF_ERR_RANGE;
    }
    int chain[32];
    int n = 0;
    int num = doc->page_obj[page];
    while (num > 0 && num < PDF_MAX_OBJ && n < 32) {
        chain[n++] = num;
        pdf_val node;
        if (!fetch_obj(doc, num, &node, 0)) break;
        if (node.type != V_DICT && node.type != V_STREAM) {
            break;
        }
        pdf_val parent;
        if (!dict_get_raw(doc, &node, "Parent", &parent) ||
            parent.type != V_REF) {
            break;
        }
        num = parent.ref_num;
        for (int i = 0; i < n; i++) {
            if (chain[i] == num) {
                num = 0;
                break;
            }
        }
    }
    if (n == 0) return PDF_ERR_BROKEN;
    for (int i = n - 1; i >= 0; i--) {
        pdf_val node;
        if (!fetch_obj(doc, chain[i], &node, 0)) continue;
        if (node.type != V_DICT && node.type != V_STREAM) {
            continue;
        }
        /* 辞書スパンを写してから参照解決する
         * (オブジェクトストリーム由来の上書き回避)。 */
        const uint8_t *dp = node.type == V_STREAM
                                ? node.dict_ptr
                                : node.ptr;
        size_t dl = node.type == V_STREAM ? node.dict_len
                                          : node.len;
        int rc = wr_copy_span(dp, dl, wr_span3);
        if (rc != PDF_OK) return rc;
        pdf_val view;
        memset(&view, 0, sizeof(view));
        view.type = V_DICT;
        view.ptr = wr_span3;
        view.len = dl;
        pdf_fx box[4];
        if (box_of(doc, &view, "MediaBox", box)) {
            memcpy(inh->mediabox, box, sizeof(box));
            inh->have_mediabox = 1;
        }
        if (box_of(doc, &view, "CropBox", box)) {
            memcpy(inh->cropbox, box, sizeof(box));
            inh->have_cropbox = 1;
        }
        int32_t rot;
        if (dict_int(doc, &view, "Rotate", &rot)) {
            inh->rotate = ((rot % 360) + 360) % 360;
        }
        pdf_val res;
        if (dict_get(doc, &view, "Resources", &res) &&
            res.type == V_DICT) {
            rc = wr_copy_span(res.ptr, res.len, wr_span2);
            if (rc != PDF_OK) return rc;
            inh->have_resources = 1;
            inh->resources_len = res.len;
        }
    }
    return PDF_OK;
}

/* ページ辞書スパンを wr_span へ写す。 */
static int wr_page_span(pdf_doc *doc, int page, size_t *len) {
    pdf_val node;
    if (!fetch_obj(doc, doc->page_obj[page], &node, 0) ||
        (node.type != V_DICT && node.type != V_STREAM)) {
        return PDF_ERR_BROKEN;
    }
    const uint8_t *dp = node.type == V_STREAM ? node.dict_ptr
                                              : node.ptr;
    size_t dl = node.type == V_STREAM ? node.dict_len
                                      : node.len;
    int rc = wr_copy_span(dp, dl, wr_span);
    if (rc != PDF_OK) return rc;
    *len = dl;
    return PDF_OK;
}

/* 辞書エントリを 1 つずつ走査する共通形。
 * key_buf にキー名 (展開済み)、val に値を入れて
 * 呼び出し側の処理を挟むため、ここでは走査位置の
 * 前進だけを担う。 */
typedef struct {
    lexer lx;
    int done;
} wr_dict_iter;

static int wr_dict_next(pdf_doc *doc, wr_dict_iter *it,
                        char *key_buf, size_t key_cap,
                        pdf_val *val) {
    if (it->done) return 0;
    for (int guard = 0; guard < 512; guard++) {
        pdf_val k;
        if (!parse_val(doc, &it->lx, &k, 0)) {
            it->done = 1;
            return 0;
        }
        if (k.type != V_NAME) continue;
        if (!parse_val(doc, &it->lx, val, 0)) {
            it->done = 1;
            return 0;
        }
        name_copy(&k, key_buf, key_cap);
        return 1;
    }
    it->done = 1;
    return 0;
}

static int wr_key_is(const char *key, const char *want) {
    size_t i = 0;
    while (key[i] != '\0' && want[i] != '\0') {
        if (key[i] != want[i]) return 0;
        i++;
    }
    return key[i] == want[i];
}

/* 収集: 1 ページ分。 */
static int wr_collect_page(const pdf_page_src *src) {
    pdf_doc *doc = src->doc;
    wr_inherit inh;
    int rc = wr_page_inherit(doc, src->page, &inh);
    if (rc != PDF_OK) return rc;
    size_t span_len;
    rc = wr_page_span(doc, src->page, &span_len);
    if (rc != PDF_OK) return rc;
    wr_dict_iter it = {{wr_span, wr_span + span_len}, 0};
    char key[64];
    pdf_val val;
    while (wr_dict_next(doc, &it, key, sizeof(key), &val)) {
        if (wr_key_is(key, "Parent") ||
            wr_key_is(key, "Annots") ||
            wr_key_is(key, "Resources")) {
            continue;
        }
        rc = wr_collect_val(doc, &val);
        if (rc != PDF_OK) return rc;
    }
    if (inh.have_resources) {
        rc = wr_scan(doc, wr_span2, inh.resources_len, NULL);
        if (rc != PDF_OK) return rc;
    }
    return PDF_OK;
}

/* 収集: コピー対象オブジェクト 1 件分。 */
static int wr_collect_object(pdf_doc *doc, int old_num) {
    pdf_val v;
    if (!fetch_obj(doc, old_num, &v, 0)) {
        return PDF_ERR_BROKEN;
    }
    if (v.type == V_STREAM) {
        int rc = wr_copy_span(v.dict_ptr, v.dict_len, wr_span);
        if (rc != PDF_OK) return rc;
        wr_dict_iter it = {{wr_span, wr_span + v.dict_len}, 0};
        char key[64];
        pdf_val val;
        while (wr_dict_next(doc, &it, key, sizeof(key),
                            &val)) {
            if (wr_key_is(key, "Length")) continue;
            rc = wr_collect_val(doc, &val);
            if (rc != PDF_OK) return rc;
        }
        return PDF_OK;
    }
    if (v.type == V_DICT || v.type == V_ARRAY) {
        /* スパンはオブジェクトストリーム由来のことが
         * あるため写してから走査する。 */
        int rc = wr_copy_span(v.ptr, v.len, wr_span);
        if (rc != PDF_OK) return rc;
        return wr_scan(doc, wr_span, v.len, NULL);
    }
    return PDF_OK;
}

static void wr_obj_header(wr_out *o, int num) {
    if (num >= 0 && num <= PDF_WRITE_MAX_OBJECTS) {
        wr_offsets[num] = (int32_t)o->len;
    }
    wr_emit_int(o, num);
    wr_emit_str(o, " 0 obj\n");
}

/* Resources を出力する。stamp 時は /Font へ
 * スタンプ用フォントを足す。 */
static int wr_emit_resources(pdf_doc *doc,
                             const wr_inherit *inh,
                             int stamp, wr_out *o) {
    wr_emit_str(o, "<< ");
    int font_done = 0;
    if (inh->have_resources) {
        wr_dict_iter it = {
            {wr_span2, wr_span2 + inh->resources_len}, 0};
        char key[64];
        pdf_val val;
        while (wr_dict_next(doc, &it, key, sizeof(key),
                            &val)) {
            if (stamp && wr_key_is(key, "Font")) {
                /* 既存フォント群を写して 1 つ足す。 */
                pdf_val font;
                if (!resolve(doc, &val, &font, 0) ||
                    font.type != V_DICT) {
                    return PDF_ERR_UNSUPPORTED;
                }
                int rc = wr_copy_span(font.ptr, font.len,
                                      wr_span3);
                if (rc != PDF_OK) return rc;
                wr_emit_str(o, "/Font << ");
                rc = wr_scan(doc, wr_span3, font.len, o);
                if (rc != PDF_OK) return rc;
                wr_emit_str(
                    o, "/PrismStamp << /Type /Font "
                       "/Subtype /Type1 /BaseFont "
                       "/Helvetica-Bold /Encoding "
                       "/WinAnsiEncoding >> >> ");
                font_done = 1;
                continue;
            }
            wr_emit_str(o, "/");
            wr_emit_str(o, key);
            wr_emit_str(o, " ");
            int rc = wr_emit_val(doc, &val, o);
            if (rc != PDF_OK) return rc;
            wr_emit_str(o, " ");
        }
    }
    if (stamp && !font_done) {
        wr_emit_str(o, "/Font << /PrismStamp << /Type /Font "
                       "/Subtype /Type1 /BaseFont "
                       "/Helvetica-Bold /Encoding "
                       "/WinAnsiEncoding >> >> ");
    }
    wr_emit_str(o, ">>");
    return o->err;
}

/* 1 ページ分の辞書を出力する。 */
static int wr_emit_page(const pdf_page_src *src, int page_num,
                        int stamp_num, wr_out *o) {
    pdf_doc *doc = src->doc;
    wr_inherit inh;
    int rc = wr_page_inherit(doc, src->page, &inh);
    if (rc != PDF_OK) return rc;
    size_t span_len;
    rc = wr_page_span(doc, src->page, &span_len);
    if (rc != PDF_OK) return rc;
    int stamp = src->stamp != NULL && src->stamp[0] != '\0';
    wr_obj_header(o, page_num);
    wr_emit_str(o, "<< /Type /Page /Parent 2 0 R ");
    /* 元のエントリ (引き継がないものは除く)。 */
    pdf_val contents;
    int have_contents = 0;
    memset(&contents, 0, sizeof(contents));
    wr_dict_iter it = {{wr_span, wr_span + span_len}, 0};
    char key[64];
    pdf_val val;
    while (wr_dict_next(doc, &it, key, sizeof(key), &val)) {
        if (wr_key_is(key, "Type") ||
            wr_key_is(key, "Parent") ||
            wr_key_is(key, "Annots") ||
            wr_key_is(key, "Rotate") ||
            wr_key_is(key, "Resources") ||
            wr_key_is(key, "MediaBox") ||
            wr_key_is(key, "CropBox")) {
            continue;
        }
        if (wr_key_is(key, "Contents")) {
            contents = val;
            have_contents = 1;
            if (stamp) continue;
        }
        wr_emit_str(o, "/");
        wr_emit_str(o, key);
        wr_emit_str(o, " ");
        rc = wr_emit_val(doc, &val, o);
        if (rc != PDF_OK) return rc;
        wr_emit_str(o, " ");
    }
    pdf_fx mb[4] = {0, 0, PDF_FX(612), PDF_FX(792)};
    if (inh.have_mediabox) {
        memcpy(mb, inh.mediabox, sizeof(mb));
    }
    wr_emit_str(o, "/MediaBox [");
    for (int i = 0; i < 4; i++) {
        wr_emit_fx(o, mb[i]);
        wr_emit_str(o, " ");
    }
    wr_emit_str(o, "] ");
    if (inh.have_cropbox) {
        wr_emit_str(o, "/CropBox [");
        for (int i = 0; i < 4; i++) {
            wr_emit_fx(o, inh.cropbox[i]);
            wr_emit_str(o, " ");
        }
        wr_emit_str(o, "] ");
    }
    int rot = ((inh.rotate + src->rotate) % 360 + 360) % 360;
    wr_emit_str(o, "/Rotate ");
    wr_emit_int(o, rot);
    wr_emit_str(o, " /Resources ");
    rc = wr_emit_resources(doc, &inh, stamp, o);
    if (rc != PDF_OK) return rc;
    if (stamp) {
        wr_emit_str(o, " /Contents [ ");
        if (have_contents) {
            if (contents.type == V_ARRAY) {
                rc = wr_scan(doc, contents.ptr,
                             contents.len, o);
                if (rc != PDF_OK) return rc;
            } else {
                rc = wr_emit_val(doc, &contents, o);
                if (rc != PDF_OK) return rc;
                wr_emit_str(o, " ");
            }
        }
        wr_emit_int(o, stamp_num);
        wr_emit_str(o, " 0 R ]");
    }
    wr_emit_str(o, " >>\nendobj\n");
    return o->err;
}

/* スタンプのコンテンツストリームを組み立てる。
 * 戻り値は長さ、負はエラー。 */
static int wr_stamp_stream(const pdf_page_src *src, char *buf,
                           size_t cap) {
    pdf_doc *doc = src->doc;
    wr_inherit inh;
    int rc = wr_page_inherit(doc, src->page, &inh);
    if (rc != PDF_OK) return rc;
    pdf_fx box[4] = {0, 0, PDF_FX(612), PDF_FX(792)};
    if (inh.have_cropbox) {
        memcpy(box, inh.cropbox, sizeof(box));
    } else if (inh.have_mediabox) {
        memcpy(box, inh.mediabox, sizeof(box));
    }
    const char *text = src->stamp;
    size_t tlen = pdf_slen(text);
    pdf_fx x = box[0] + PDF_FX(36);
    pdf_fx y = box[3] - PDF_FX(64);
    pdf_fx w = PDF_FX(16) + (pdf_fx)(tlen * 17 << 15);
    pdf_fx max_w = (box[2] - box[0]) - PDF_FX(72);
    if (w > max_w) w = max_w;
    if (w < PDF_FX(40)) w = PDF_FX(40);
    /* 小さな組み立て用出力 (cap は呼び出し側で確保)。 */
    wr_out o = {(uint8_t *)buf, cap, 0, PDF_OK};
    wr_emit_str(&o, "q 1 0 0 RG 2 w ");
    wr_emit_fx(&o, x);
    wr_emit_str(&o, " ");
    wr_emit_fx(&o, y);
    wr_emit_str(&o, " ");
    wr_emit_fx(&o, w);
    wr_emit_str(&o, " 28 re S BT /PrismStamp 14 Tf "
                    "1 0 0 rg ");
    wr_emit_fx(&o, x + PDF_FX(8));
    wr_emit_str(&o, " ");
    wr_emit_fx(&o, y + PDF_FX(10));
    wr_emit_str(&o, " Td (");
    for (size_t i = 0; i < tlen; i++) {
        char c = text[i];
        if (c == '(' || c == ')' || c == '\\') {
            wr_emit_str(&o, "\\");
        }
        wr_emit(&o, &c, 1);
    }
    wr_emit_str(&o, ") Tj ET Q\n");
    if (o.err) return o.err;
    return (int)o.len;
}

int pdf_write_pages(const pdf_page_src *srcs, int n,
                    uint8_t *out, size_t cap,
                    size_t *out_len) {
    if (srcs == NULL || out == NULL || out_len == NULL ||
        n <= 0 || n > PDF_WRITE_MAX_PAGES) {
        return PDF_ERR_RANGE;
    }
    for (int i = 0; i < n; i++) {
        pdf_doc *doc = srcs[i].doc;
        if (doc == NULL || doc->data == NULL) {
            return PDF_ERR_RANGE;
        }
        if (doc->encrypted) return PDF_ERR_ENCRYPTED;
        if (srcs[i].page < 0 ||
            srcs[i].page >= doc->page_count) {
            return PDF_ERR_RANGE;
        }
        if (srcs[i].rotate % 90 != 0) {
            return PDF_ERR_RANGE;
        }
        if (srcs[i].stamp != NULL) {
            size_t tlen = pdf_slen(srcs[i].stamp);
            if (tlen > 64) return PDF_ERR_RANGE;
            for (size_t j = 0; j < tlen; j++) {
                uint8_t c = (uint8_t)srcs[i].stamp[j];
                if (c < 0x20 || c > 0x7E) {
                    return PDF_ERR_RANGE;
                }
            }
        }
    }
    /* 番号割り当て: 1=Catalog、2=Pages、3.. ページ、
     * 続いてスタンプ、残りがコピー対象。 */
    int stamp_count = 0;
    for (int i = 0; i < n; i++) {
        if (srcs[i].stamp != NULL &&
            srcs[i].stamp[0] != '\0') {
            stamp_count++;
        }
    }
    wr_map_count = 0;
    wr_next_num = 3 + n + stamp_count;
    if (wr_next_num > PDF_WRITE_MAX_OBJECTS) {
        return PDF_ERR_TOO_BIG;
    }
    /* 収集フェーズ。 */
    for (int i = 0; i < n; i++) {
        int rc = wr_collect_page(&srcs[i]);
        if (rc != PDF_OK) return rc;
    }
    for (int i = 0; i < wr_map_count; i++) {
        int rc = wr_collect_object(wr_map[i].doc,
                                   wr_map[i].old_num);
        if (rc != PDF_OK) return rc;
    }
    int total = wr_next_num - 1;
    /* 出力フェーズ。 */
    wr_out o = {out, cap, 0, PDF_OK};
    for (int i = 0; i <= PDF_WRITE_MAX_OBJECTS; i++) {
        wr_offsets[i] = 0;
    }
    wr_emit_str(&o, "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n");
    wr_obj_header(&o, 1);
    wr_emit_str(&o, "<< /Type /Catalog /Pages 2 0 R >>\n"
                    "endobj\n");
    wr_obj_header(&o, 2);
    wr_emit_str(&o, "<< /Type /Pages /Kids [");
    for (int i = 0; i < n; i++) {
        wr_emit_int(&o, 3 + i);
        wr_emit_str(&o, " 0 R ");
    }
    wr_emit_str(&o, "] /Count ");
    wr_emit_int(&o, n);
    wr_emit_str(&o, " >>\nendobj\n");
    int stamp_next = 3 + n;
    for (int i = 0; i < n; i++) {
        int stamp_num = 0;
        if (srcs[i].stamp != NULL &&
            srcs[i].stamp[0] != '\0') {
            stamp_num = stamp_next++;
        }
        int rc = wr_emit_page(&srcs[i], 3 + i, stamp_num, &o);
        if (rc != PDF_OK) return rc;
        if (o.err) return o.err;
    }
    stamp_next = 3 + n;
    for (int i = 0; i < n; i++) {
        if (srcs[i].stamp == NULL ||
            srcs[i].stamp[0] == '\0') {
            continue;
        }
        char sbuf[640];
        int slen = wr_stamp_stream(&srcs[i], sbuf,
                                   sizeof(sbuf));
        if (slen < 0) return slen;
        wr_obj_header(&o, stamp_next++);
        wr_emit_str(&o, "<< /Length ");
        wr_emit_int(&o, slen);
        wr_emit_str(&o, " >>\nstream\n");
        wr_emit(&o, sbuf, (size_t)slen);
        wr_emit_str(&o, "endstream\nendobj\n");
        if (o.err) return o.err;
    }
    for (int i = 0; i < wr_map_count; i++) {
        pdf_doc *doc = wr_map[i].doc;
        pdf_val v;
        if (!fetch_obj(doc, wr_map[i].old_num, &v, 0)) {
            return PDF_ERR_BROKEN;
        }
        wr_obj_header(&o, wr_map[i].new_num);
        if (v.type == V_STREAM) {
            const uint8_t *sdata = v.stream_ptr;
            size_t slen = v.stream_len;
            int rc = wr_copy_span(v.dict_ptr, v.dict_len,
                                  wr_span);
            if (rc != PDF_OK) return rc;
            wr_emit_str(&o, "<< ");
            wr_dict_iter it = {
                {wr_span, wr_span + v.dict_len}, 0};
            char key[64];
            pdf_val val;
            while (wr_dict_next(doc, &it, key, sizeof(key),
                                &val)) {
                if (wr_key_is(key, "Length")) continue;
                wr_emit_str(&o, "/");
                wr_emit_str(&o, key);
                wr_emit_str(&o, " ");
                rc = wr_emit_val(doc, &val, &o);
                if (rc != PDF_OK) return rc;
                wr_emit_str(&o, " ");
            }
            wr_emit_str(&o, "/Length ");
            wr_emit_int(&o, (int32_t)slen);
            wr_emit_str(&o, " >>\nstream\n");
            wr_emit(&o, sdata, slen);
            wr_emit_str(&o, "\nendstream\nendobj\n");
        } else {
            int rc = wr_emit_val(doc, &v, &o);
            if (rc != PDF_OK) return rc;
            wr_emit_str(&o, "\nendobj\n");
        }
        if (o.err) return o.err;
    }
    /* xref テーブルとトレーラ。 */
    size_t xref_off = o.len;
    wr_emit_str(&o, "xref\n0 ");
    wr_emit_int(&o, total + 1);
    wr_emit_str(&o, "\n0000000000 65535 f \n");
    for (int i = 1; i <= total; i++) {
        char line[24];
        int32_t off = wr_offsets[i];
        if (off <= 0) return PDF_ERR_BROKEN;
        for (int d = 9; d >= 0; d--) {
            line[d] = (char)('0' + (int)(off % 10));
            off /= 10;
        }
        line[10] = ' ';
        line[11] = '0';
        line[12] = '0';
        line[13] = '0';
        line[14] = '0';
        line[15] = '0';
        line[16] = ' ';
        line[17] = 'n';
        line[18] = ' ';
        line[19] = '\n';
        line[20] = '\0';
        wr_emit_str(&o, line);
    }
    wr_emit_str(&o, "trailer\n<< /Size ");
    wr_emit_int(&o, total + 1);
    wr_emit_str(&o, " /Root 1 0 R >>\nstartxref\n");
    wr_emit_int(&o, (int32_t)xref_off);
    wr_emit_str(&o, "\n%%EOF\n");
    if (o.err) return o.err;
    *out_len = o.len;
    return PDF_OK;
}

#endif /* PDF_NO_WRITER */
