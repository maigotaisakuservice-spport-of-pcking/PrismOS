/* PrismOS — データベースファイル解析 (dbcore.h 参照)。
 * 浮動小数点は使わない。範囲検査を全ての読み取りに
 * 入れ、壊れた入力では DB_ERR_FORMAT / DB_ERR_LIMIT
 * を返す。 */
#include "dbcore.h"

/* ---- 小物 ---- */

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int str_len(const char *s) {
    int n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int ch_lower(int c) {
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static int str_eq_ci(const char *a, const char *b) {
    int i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (ch_lower((uint8_t)a[i]) !=
            ch_lower((uint8_t)b[i])) {
            return 0;
        }
        i++;
    }
    return a[i] == b[i];
}

static void copy_trunc(char *dst, size_t cap, const char *src,
                       int *truncated) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
    if (truncated != NULL && src[i] != '\0') {
        *truncated = 1;
    }
}

/* varint を読む。pos は進める。end を超えたら -1。
 * 9 バイト目は 8 ビット全部が値になる形式。 */
static int rd_varint(const uint8_t *buf, size_t end,
                     size_t *pos, uint64_t *out) {
    uint64_t v = 0;
    for (int i = 0; i < 9; i++) {
        if (*pos >= end) {
            return -1;
        }
        uint8_t b = buf[(*pos)++];
        if (i == 8) {
            v = (v << 8) | b;
            *out = v;
            return 0;
        }
        v = (v << 7) | (uint64_t)(b & 0x7F);
        if ((b & 0x80) == 0) {
            *out = v;
            return 0;
        }
    }
    return -1;
}

/* ---- 十進数 (実数・数値比較用) ----
 * 値 = sign * digits(整数) * 10^exp10。digits は
 * 先頭・末尾の 0 を除いた十進数字列 (最上位が先頭)。 */
#define DEC_DIGITS 800
typedef struct {
    int sign; /* -1, 0, 1 */
    int ndig;
    int exp10;
    uint8_t dig[DEC_DIGITS];
} dec_t;

static void dec_normalize(dec_t *d) {
    int lead = 0;
    while (lead < d->ndig && d->dig[lead] == 0) {
        lead++;
    }
    if (lead == d->ndig) {
        d->sign = 0;
        d->ndig = 1;
        d->dig[0] = 0;
        d->exp10 = 0;
        return;
    }
    if (lead > 0) {
        for (int i = 0; i + lead < d->ndig; i++) {
            d->dig[i] = d->dig[i + lead];
        }
        d->ndig -= lead;
    }
    while (d->ndig > 1 && d->dig[d->ndig - 1] == 0) {
        d->ndig--;
        d->exp10++;
    }
}

static void dec_from_u64(dec_t *d, uint64_t v, int sign) {
    uint8_t rev[20];
    int n = 0;
    if (v == 0) {
        d->sign = 0;
        d->ndig = 1;
        d->dig[0] = 0;
        d->exp10 = 0;
        return;
    }
    while (v > 0) {
        rev[n++] = (uint8_t)(v % 10);
        v /= 10;
    }
    d->sign = sign;
    d->ndig = n;
    d->exp10 = 0;
    for (int i = 0; i < n; i++) {
        d->dig[i] = rev[n - 1 - i];
    }
}

static void dec_from_i64(dec_t *d, int64_t v) {
    if (v < 0) {
        /* INT64_MIN でも溢れないよう符号なしで反転。 */
        dec_from_u64(d, (uint64_t)(-(v + 1)) + 1, -1);
    } else {
        dec_from_u64(d, (uint64_t)v, 1);
    }
}

/* 小さい数 (2 か 5) を掛ける。桁あふれは起きない
 * 呼び方だけをする (倍精度の範囲では最大約 770 桁)。 */
static void dec_mul_small(dec_t *d, int m) {
    int carry = 0;
    for (int i = d->ndig - 1; i >= 0; i--) {
        int cur = d->dig[i] * m + carry;
        d->dig[i] = (uint8_t)(cur % 10);
        carry = cur / 10;
    }
    while (carry > 0 && d->ndig < DEC_DIGITS) {
        for (int i = d->ndig; i > 0; i--) {
            d->dig[i] = d->dig[i - 1];
        }
        d->dig[0] = (uint8_t)(carry % 10);
        carry /= 10;
        d->ndig++;
    }
}

/* 実数のビット列から十進数へ。有限でない場合は
 * sign に 2 (無限大、符号は dig[0]) / 3 (NaN) を入れる。 */
static void dec_from_real_bits(dec_t *d, uint64_t bits) {
    int neg = (int)(bits >> 63);
    int expf = (int)((bits >> 52) & 0x7FF);
    uint64_t frac = bits & ((1ULL << 52) - 1);
    if (expf == 0x7FF) {
        d->sign = frac != 0 ? 3 : 2;
        d->ndig = 1;
        d->dig[0] = (uint8_t)neg;
        d->exp10 = 0;
        return;
    }
    uint64_t m;
    int e;
    if (expf == 0) {
        m = frac;
        e = -1074;
    } else {
        m = frac | (1ULL << 52);
        e = expf - 1023 - 52;
    }
    if (m == 0) {
        dec_from_u64(d, 0, 0);
        return;
    }
    dec_from_u64(d, m, neg ? -1 : 1);
    if (e >= 0) {
        for (int i = 0; i < e; i++) {
            dec_mul_small(d, 2);
        }
        d->exp10 = 0;
    } else {
        for (int i = 0; i < -e; i++) {
            dec_mul_small(d, 5);
        }
        d->exp10 = e;
    }
    dec_normalize(d);
}

/* 数値リテラルを読む。全体が数値でなければ -1。 */
static int dec_parse_literal(dec_t *d, const char *s) {
    int i = 0;
    int sign = 1;
    if (s[i] == '+' || s[i] == '-') {
        if (s[i] == '-') {
            sign = -1;
        }
        i++;
    }
    int ndig = 0;
    int frac_dig = 0;
    int seen_dot = 0;
    int any = 0;
    for (; s[i] != '\0'; i++) {
        char c = s[i];
        if (c == '.' && !seen_dot) {
            seen_dot = 1;
            continue;
        }
        if (c < '0' || c > '9') {
            break;
        }
        any = 1;
        if (seen_dot) {
            frac_dig++;
        }
        if (ndig < DEC_DIGITS) {
            d->dig[ndig++] = (uint8_t)(c - '0');
        } else if (!seen_dot) {
            frac_dig--; /* 整数部の余分な桁は指数で補う */
        }
    }
    if (!any) {
        return -1;
    }
    int exp10 = -frac_dig;
    if (s[i] == 'e' || s[i] == 'E') {
        i++;
        int esign = 1;
        if (s[i] == '+' || s[i] == '-') {
            if (s[i] == '-') {
                esign = -1;
            }
            i++;
        }
        if (s[i] < '0' || s[i] > '9') {
            return -1;
        }
        int ev = 0;
        while (s[i] >= '0' && s[i] <= '9') {
            if (ev < 100000) {
                ev = ev * 10 + (s[i] - '0');
            }
            i++;
        }
        exp10 += esign * ev;
    }
    if (s[i] != '\0') {
        return -1;
    }
    d->sign = sign;
    d->ndig = ndig;
    d->exp10 = exp10;
    dec_normalize(d);
    return 0;
}

static int dec_compare(const dec_t *a, const dec_t *b) {
    /* 無限大 / NaN は有限より大きい側に置く (NaN は
     * 通常 NULL として保存されるため実質来ない)。 */
    int a_inf = a->sign >= 2;
    int b_inf = b->sign >= 2;
    if (a_inf || b_inf) {
        int av = a->sign == 2 && a->dig[0] ? -2
                 : a->sign >= 2          ? 2
                                         : a->sign;
        int bv = b->sign == 2 && b->dig[0] ? -2
                 : b->sign >= 2          ? 2
                                         : b->sign;
        if (av != bv) {
            return av < bv ? -1 : 1;
        }
        return 0;
    }
    if (a->sign != b->sign) {
        return a->sign < b->sign ? -1 : 1;
    }
    if (a->sign == 0) {
        return 0;
    }
    int adj_a = a->exp10 + a->ndig;
    int adj_b = b->exp10 + b->ndig;
    int mag = 0;
    if (adj_a != adj_b) {
        mag = adj_a < adj_b ? -1 : 1;
    } else {
        int n = a->ndig > b->ndig ? a->ndig : b->ndig;
        for (int i = 0; i < n; i++) {
            int da = i < a->ndig ? a->dig[i] : 0;
            int db = i < b->ndig ? b->dig[i] : 0;
            if (da != db) {
                mag = da < db ? -1 : 1;
                break;
            }
        }
    }
    return a->sign > 0 ? mag : -mag;
}

/* 有効数字 15 桁へ丸める (表示用)。 */
static void dec_round15(dec_t *d) {
    if (d->sign == 0 || d->sign >= 2 || d->ndig <= 15) {
        return;
    }
    int round_up = d->dig[15] >= 5;
    d->exp10 += d->ndig - 15;
    d->ndig = 15;
    if (round_up) {
        int i = 14;
        while (i >= 0 && d->dig[i] == 9) {
            d->dig[i] = 0;
            i--;
        }
        if (i < 0) {
            d->dig[0] = 1;
            d->exp10 += 15;
            d->ndig = 1;
        } else {
            d->dig[i]++;
        }
    }
    dec_normalize(d);
}

static int out_append(char *out, size_t cap, int pos,
                      const char *s) {
    int i = 0;
    while (s[i] != '\0' && pos + 1 < (int)cap) {
        out[pos++] = s[i++];
    }
    if (cap > 0) {
        out[pos] = '\0';
    }
    return pos;
}

static int out_append_ch(char *out, size_t cap, int pos,
                         char c) {
    char s[2] = {c, '\0'};
    return out_append(out, cap, pos, s);
}

static int out_append_int(char *out, size_t cap, int pos,
                          int v) {
    char rev[12];
    int n = 0;
    if (v < 0) {
        pos = out_append_ch(out, cap, pos, '-');
        v = -v;
    }
    if (v == 0) {
        return out_append_ch(out, cap, pos, '0');
    }
    while (v > 0) {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n > 0) {
        pos = out_append_ch(out, cap, pos, rev[--n]);
    }
    return pos;
}

int db_format_real_bits(uint64_t bits, char *out, size_t cap) {
    if (out == NULL || cap < 8) {
        return DB_ERR_ARG;
    }
    dec_t d;
    dec_from_real_bits(&d, bits);
    if (d.sign == 3) {
        out_append(out, cap, 0, "NaN");
        return str_len(out);
    }
    if (d.sign == 2) {
        out_append(out, cap, 0, d.dig[0] ? "-Inf" : "Inf");
        return str_len(out);
    }
    int pos = 0;
    if (d.sign < 0) {
        pos = out_append_ch(out, cap, pos, '-');
    }
    if (d.sign == 0) {
        pos = out_append(out, cap, pos, "0.0");
        return pos;
    }
    dec_round15(&d);
    int adj = d.exp10 + d.ndig; /* 10^(adj-1) の位が先頭 */
    int x = adj - 1;
    if (x < -4 || x >= 15) {
        /* 指数表記: d.ddde±XX */
        pos = out_append_ch(out, cap, pos,
                            (char)('0' + d.dig[0]));
        pos = out_append_ch(out, cap, pos, '.');
        if (d.ndig == 1) {
            pos = out_append_ch(out, cap, pos, '0');
        }
        for (int i = 1; i < d.ndig; i++) {
            pos = out_append_ch(out, cap, pos,
                                (char)('0' + d.dig[i]));
        }
        pos = out_append_ch(out, cap, pos, 'e');
        pos = out_append_ch(out, cap, pos, x < 0 ? '-' : '+');
        int ax = x < 0 ? -x : x;
        if (ax < 10) {
            pos = out_append_ch(out, cap, pos, '0');
        }
        pos = out_append_int(out, cap, pos, ax);
        return pos;
    }
    if (adj <= 0) {
        pos = out_append(out, cap, pos, "0.");
        for (int i = 0; i < -adj; i++) {
            pos = out_append_ch(out, cap, pos, '0');
        }
        for (int i = 0; i < d.ndig; i++) {
            pos = out_append_ch(out, cap, pos,
                                (char)('0' + d.dig[i]));
        }
        return pos;
    }
    for (int i = 0; i < adj; i++) {
        int dig = i < d.ndig ? d.dig[i] : 0;
        pos = out_append_ch(out, cap, pos, (char)('0' + dig));
    }
    pos = out_append_ch(out, cap, pos, '.');
    if (d.ndig <= adj) {
        pos = out_append_ch(out, cap, pos, '0');
    }
    for (int i = adj; i < d.ndig; i++) {
        pos = out_append_ch(out, cap, pos,
                            (char)('0' + d.dig[i]));
    }
    return pos;
}

/* ---- レコード ---- */

static int serial_len(uint64_t serial, size_t *out_len) {
    switch (serial) {
    case 0: *out_len = 0; return DB_VAL_NULL;
    case 1: *out_len = 1; return DB_VAL_INT;
    case 2: *out_len = 2; return DB_VAL_INT;
    case 3: *out_len = 3; return DB_VAL_INT;
    case 4: *out_len = 4; return DB_VAL_INT;
    case 5: *out_len = 6; return DB_VAL_INT;
    case 6: *out_len = 8; return DB_VAL_INT;
    case 7: *out_len = 8; return DB_VAL_REAL;
    case 8: *out_len = 0; return DB_VAL_INT;
    case 9: *out_len = 0; return DB_VAL_INT;
    case 10:
    case 11:
        return -1; /* 予約済み */
    default:
        if (serial & 1) {
            *out_len = (size_t)((serial - 13) / 2);
            return DB_VAL_TEXT;
        }
        *out_len = (size_t)((serial - 12) / 2);
        return DB_VAL_BLOB;
    }
}

/* レコード内の idx 番目の値を探す。見つかれば型、
 * 無ければ DB_VAL_MISSING、壊れていれば -1。
 * off / vlen / serial は NULL 可。 */
static int record_value(const uint8_t *payload, size_t len,
                        int idx, size_t *off, size_t *vlen,
                        uint64_t *serial_out) {
    if (idx < 0) {
        return DB_VAL_MISSING;
    }
    size_t pos = 0;
    uint64_t hdr_len = 0;
    if (rd_varint(payload, len, &pos, &hdr_len) != 0 ||
        hdr_len < pos || hdr_len > len) {
        return -1;
    }
    size_t data = (size_t)hdr_len;
    int col = 0;
    while (pos < (size_t)hdr_len) {
        uint64_t serial = 0;
        if (rd_varint(payload, (size_t)hdr_len, &pos,
                      &serial) != 0) {
            return -1;
        }
        size_t vl = 0;
        int type = serial_len(serial, &vl);
        if (type < 0 || data + vl > len || data + vl < data) {
            return -1;
        }
        if (col == idx) {
            if (off != NULL) {
                *off = data;
            }
            if (vlen != NULL) {
                *vlen = vl;
            }
            if (serial_out != NULL) {
                *serial_out = serial;
            }
            return type;
        }
        data += vl;
        col++;
        if (col > 4096) {
            return -1;
        }
    }
    return DB_VAL_MISSING;
}

static int64_t record_int(const uint8_t *p, size_t vlen,
                          uint64_t serial) {
    if (serial == 8) {
        return 0;
    }
    if (serial == 9) {
        return 1;
    }
    uint64_t v = 0;
    for (size_t i = 0; i < vlen; i++) {
        v = (v << 8) | p[i];
    }
    /* 符号拡張。 */
    if (vlen > 0 && vlen < 8 && (p[0] & 0x80)) {
        v |= (~0ULL) << (vlen * 8);
    }
    return (int64_t)v;
}

int db_value_type(const uint8_t *payload, size_t payload_len,
                  int idx, int rowid_alias) {
    if (payload == NULL) {
        return DB_VAL_MISSING;
    }
    if (rowid_alias) {
        return DB_VAL_INT;
    }
    int t = record_value(payload, payload_len, idx, NULL,
                         NULL, NULL);
    return t < 0 ? DB_VAL_MISSING : t;
}

/* UTF-16 (le/be) の 1 コード単位を読む。 */
static uint32_t rd_u16(const uint8_t *p, uint32_t encoding) {
    if (encoding == 2) {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
    }
    return ((uint32_t)p[0] << 8) | (uint32_t)p[1];
}

static int put_utf8(char *out, size_t cap, int pos,
                    uint32_t cp) {
    uint8_t b[4];
    int n;
    if (cp < 0x80) {
        b[0] = (uint8_t)cp;
        n = 1;
    } else if (cp < 0x800) {
        b[0] = (uint8_t)(0xC0 | (cp >> 6));
        b[1] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        b[0] = (uint8_t)(0xE0 | (cp >> 12));
        b[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        b[0] = (uint8_t)(0xF0 | (cp >> 18));
        b[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        b[3] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 4;
    }
    for (int i = 0; i < n; i++) {
        pos = out_append_ch(out, cap, pos, (char)b[i]);
    }
    return pos;
}

/* テキスト値を UTF-8 で out へ書く (制御文字は
 * escape=1 なら \xNN 形式)。書いた長さを返し、
 * 収まらなければ *truncated を立てる。 */
static int text_to_utf8(uint32_t encoding, const uint8_t *p,
                        size_t vlen, char *out, size_t cap,
                        int escape, int *truncated) {
    static const char HEX[] = "0123456789abcdef";
    int pos = 0;
    if (cap > 0) {
        out[0] = '\0';
    }
    size_t i = 0;
    while (i < vlen) {
        uint32_t cp;
        if (encoding == 1) {
            /* UTF-8 はそのまま 1 バイトずつ (検証は
             * しない。壊れた並びも表示側で化けるだけ)。 */
            uint8_t c = p[i++];
            if (escape && (c < 0x20 || c == 0x7F) &&
                c != '\n' && c != '\t') {
                if (pos + 4 >= (int)cap) {
                    break;
                }
                pos = out_append(out, cap, pos, "\\x");
                pos = out_append_ch(out, cap, pos,
                                    HEX[c >> 4]);
                pos = out_append_ch(out, cap, pos,
                                    HEX[c & 15]);
            } else {
                if (pos + 1 >= (int)cap) {
                    break;
                }
                pos = out_append_ch(out, cap, pos, (char)c);
            }
            continue;
        }
        if (i + 2 > vlen) {
            break; /* 奇数バイトの末尾は落とす */
        }
        cp = rd_u16(p + i, encoding);
        i += 2;
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 2 <= vlen) {
            uint32_t lo = rd_u16(p + i, encoding);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) +
                     (lo - 0xDC00);
                i += 2;
            } else {
                cp = 0xFFFD;
            }
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        if (escape && (cp < 0x20 || cp == 0x7F) &&
            cp != '\n' && cp != '\t') {
            if (pos + 4 >= (int)cap) {
                break;
            }
            pos = out_append(out, cap, pos, "\\x");
            pos = out_append_ch(out, cap, pos,
                                HEX[(cp >> 4) & 15]);
            pos = out_append_ch(out, cap, pos,
                                HEX[cp & 15]);
            continue;
        }
        if (pos + 4 >= (int)cap) {
            break;
        }
        pos = put_utf8(out, cap, pos, cp);
    }
    if (truncated != NULL && i < vlen) {
        *truncated = 1;
    }
    return pos;
}

int db_format_value(uint32_t encoding, const uint8_t *payload,
                    size_t payload_len, int idx,
                    int64_t rowid, int rowid_alias,
                    char *out, size_t cap, int *out_type,
                    int *truncated) {
    static const char HEX[] = "0123456789abcdef";
    if (out == NULL || cap == 0 || payload == NULL) {
        return DB_ERR_ARG;
    }
    out[0] = '\0';
    if (truncated != NULL) {
        *truncated = 0;
    }
    if (rowid_alias) {
        if (out_type != NULL) {
            *out_type = DB_VAL_INT;
        }
        dec_t d;
        dec_from_i64(&d, rowid);
        int pos = 0;
        if (d.sign < 0) {
            pos = out_append_ch(out, cap, pos, '-');
        }
        for (int i = 0; i < d.ndig; i++) {
            pos = out_append_ch(out, cap, pos,
                                (char)('0' + d.dig[i]));
        }
        return pos;
    }
    size_t off = 0;
    size_t vlen = 0;
    uint64_t serial = 0;
    int type = record_value(payload, payload_len, idx, &off,
                            &vlen, &serial);
    if (type < 0) {
        return DB_ERR_FORMAT;
    }
    if (out_type != NULL) {
        *out_type = type;
    }
    const uint8_t *p = payload + off;
    int pos = 0;
    switch (type) {
    case DB_VAL_MISSING:
        /* 後から追加された列でレコードに値が無い。
         * 本来は既定値になるが式は評価しないので、
         * NULL と偽らずその旨を出す。 */
        return out_append(out, cap, 0, "(default)");
    case DB_VAL_NULL:
        return out_append(out, cap, 0, "NULL");
    case DB_VAL_INT: {
        dec_t d;
        dec_from_i64(&d, record_int(p, vlen, serial));
        if (d.sign < 0) {
            pos = out_append_ch(out, cap, pos, '-');
        }
        for (int i = 0; i < d.ndig; i++) {
            pos = out_append_ch(out, cap, pos,
                                (char)('0' + d.dig[i]));
        }
        return pos;
    }
    case DB_VAL_REAL: {
        uint64_t bits = 0;
        for (int i = 0; i < 8; i++) {
            bits = (bits << 8) | p[i];
        }
        return db_format_real_bits(bits, out, cap);
    }
    case DB_VAL_TEXT:
        return text_to_utf8(encoding, p, vlen, out, cap, 1,
                            truncated);
    default: { /* ブロブ */
        pos = out_append(out, cap, pos, "X'");
        size_t i = 0;
        while (i < vlen && pos + 3 < (int)cap) {
            pos = out_append_ch(out, cap, pos,
                                HEX[p[i] >> 4]);
            pos = out_append_ch(out, cap, pos,
                                HEX[p[i] & 15]);
            i++;
        }
        if (truncated != NULL && i < vlen) {
            *truncated = 1;
        }
        pos = out_append_ch(out, cap, pos, '\'');
        return pos;
    }
    }
}

/* 値の十進数表現 (数値でなければ -1)。 */
static int value_dec(const uint8_t *payload, size_t len,
                     int idx, int64_t rowid, int alias,
                     dec_t *d) {
    if (alias) {
        dec_from_i64(d, rowid);
        return 0;
    }
    size_t off = 0;
    size_t vlen = 0;
    uint64_t serial = 0;
    int type = record_value(payload, len, idx, &off, &vlen,
                            &serial);
    if (type == DB_VAL_INT) {
        dec_from_i64(d,
                     record_int(payload + off, vlen, serial));
        return 0;
    }
    if (type == DB_VAL_REAL) {
        uint64_t bits = 0;
        for (int i = 0; i < 8; i++) {
            bits = (bits << 8) | payload[off + i];
        }
        dec_from_real_bits(d, bits);
        return 0;
    }
    return -1;
}

static int type_rank(int type) {
    switch (type) {
    case DB_VAL_NULL:
    case DB_VAL_MISSING:
        return 0;
    case DB_VAL_INT:
    case DB_VAL_REAL:
        return 1;
    case DB_VAL_TEXT:
        return 2;
    default:
        return 3;
    }
}

int db_compare_values(uint32_t encoding,
                      const uint8_t *pa, size_t la, int ia,
                      int64_t rowida, int aliasa,
                      const uint8_t *pb, size_t lb, int ib,
                      int64_t rowidb, int aliasb) {
    int ta = db_value_type(pa, la, ia, aliasa);
    int tb = db_value_type(pb, lb, ib, aliasb);
    int ra = type_rank(ta);
    int rb = type_rank(tb);
    if (ra != rb) {
        return ra < rb ? -1 : 1;
    }
    if (ra == 0) {
        return 0;
    }
    if (ra == 1) {
        dec_t da;
        dec_t db;
        if (value_dec(pa, la, ia, rowida, aliasa, &da) != 0 ||
            value_dec(pb, lb, ib, rowidb, aliasb, &db) != 0) {
            return 0;
        }
        return dec_compare(&da, &db);
    }
    size_t oa = 0, va = 0, ob = 0, vb = 0;
    (void)record_value(pa, la, ia, &oa, &va, NULL);
    (void)record_value(pb, lb, ib, &ob, &vb, NULL);
    if (ta == DB_VAL_TEXT && encoding != 1) {
        /* UTF-16 のコード単位順はコードポイント順と
         * 一致するのでそのまま比べられる。 */
        size_t na = va / 2;
        size_t nb = vb / 2;
        size_t n = na < nb ? na : nb;
        for (size_t i = 0; i < n; i++) {
            uint32_t ca = rd_u16(pa + oa + i * 2, encoding);
            uint32_t cb = rd_u16(pb + ob + i * 2, encoding);
            if (ca != cb) {
                return ca < cb ? -1 : 1;
            }
        }
        if (na != nb) {
            return na < nb ? -1 : 1;
        }
        return 0;
    }
    size_t n = va < vb ? va : vb;
    for (size_t i = 0; i < n; i++) {
        if (pa[oa + i] != pb[ob + i]) {
            return pa[oa + i] < pb[ob + i] ? -1 : 1;
        }
    }
    if (va != vb) {
        return va < vb ? -1 : 1;
    }
    return 0;
}

static int bytes_contains(const uint8_t *hay, size_t hlen,
                          const uint8_t *needle, size_t nlen) {
    if (nlen == 0) {
        return 1;
    }
    if (nlen > hlen) {
        return 0;
    }
    for (size_t i = 0; i + nlen <= hlen; i++) {
        size_t j = 0;
        while (j < nlen && hay[i + j] == needle[j]) {
            j++;
        }
        if (j == nlen) {
            return 1;
        }
    }
    return 0;
}

int db_value_matches(uint32_t encoding,
                     const uint8_t *payload, size_t payload_len,
                     int idx, int64_t rowid, int rowid_alias,
                     int op, const char *literal) {
    if (payload == NULL || literal == NULL) {
        return 0;
    }
    int type = db_value_type(payload, payload_len, idx,
                             rowid_alias);
    int is_null = type == DB_VAL_NULL ||
                  type == DB_VAL_MISSING;
    if (op == DB_OP_IS_NULL) {
        return is_null;
    }
    if (op == DB_OP_NOT_NULL) {
        return !is_null;
    }
    if (is_null) {
        return 0;
    }
    int cmp;
    if (type == DB_VAL_INT || type == DB_VAL_REAL) {
        dec_t cell;
        dec_t lit;
        if (value_dec(payload, payload_len, idx, rowid,
                      rowid_alias, &cell) != 0) {
            return 0;
        }
        if (dec_parse_literal(&lit, literal) != 0) {
            /* 数値 < テキストの型順序。CONTAINS は
             * 表示文字列への部分一致として扱う。 */
            if (op == DB_OP_CONTAINS) {
                char buf[64];
                int t = 0;
                int tr = 0;
                if (db_format_value(encoding, payload,
                                    payload_len, idx, rowid,
                                    rowid_alias, buf,
                                    sizeof(buf), &t,
                                    &tr) < 0) {
                    return 0;
                }
                return bytes_contains(
                    (const uint8_t *)buf,
                    (size_t)str_len(buf),
                    (const uint8_t *)literal,
                    (size_t)str_len(literal));
            }
            cmp = -1;
        } else {
            if (op == DB_OP_CONTAINS) {
                char buf[64];
                int t = 0;
                int tr = 0;
                if (db_format_value(encoding, payload,
                                    payload_len, idx, rowid,
                                    rowid_alias, buf,
                                    sizeof(buf), &t,
                                    &tr) < 0) {
                    return 0;
                }
                return bytes_contains(
                    (const uint8_t *)buf,
                    (size_t)str_len(buf),
                    (const uint8_t *)literal,
                    (size_t)str_len(literal));
            }
            cmp = dec_compare(&cell, &lit);
        }
    } else {
        size_t off = 0;
        size_t vlen = 0;
        if (record_value(payload, payload_len, idx, &off,
                         &vlen, NULL) < 0) {
            return 0;
        }
        if (type == DB_VAL_TEXT && encoding != 1) {
            /* UTF-8 へ変換してから比べる。長いテキストは
             * 先頭 2047 バイト分だけが対象になる。 */
            static char buf[2048];
            int tr = 0;
            int n = text_to_utf8(encoding, payload + off,
                                 vlen, buf, sizeof(buf), 0,
                                 &tr);
            if (op == DB_OP_CONTAINS) {
                return bytes_contains(
                    (const uint8_t *)buf, (size_t)n,
                    (const uint8_t *)literal,
                    (size_t)str_len(literal));
            }
            size_t ln = (size_t)str_len(literal);
            size_t m = (size_t)n < ln ? (size_t)n : ln;
            cmp = 0;
            for (size_t i = 0; i < m; i++) {
                if ((uint8_t)buf[i] != (uint8_t)literal[i]) {
                    cmp = (uint8_t)buf[i] <
                                  (uint8_t)literal[i]
                              ? -1
                              : 1;
                    break;
                }
            }
            if (cmp == 0 && (size_t)n != ln) {
                cmp = (size_t)n < ln ? -1 : 1;
            }
        } else {
            if (op == DB_OP_CONTAINS) {
                return bytes_contains(
                    payload + off, vlen,
                    (const uint8_t *)literal,
                    (size_t)str_len(literal));
            }
            size_t ln = (size_t)str_len(literal);
            size_t m = vlen < ln ? vlen : ln;
            cmp = 0;
            for (size_t i = 0; i < m; i++) {
                if (payload[off + i] !=
                    (uint8_t)literal[i]) {
                    cmp = payload[off + i] <
                                  (uint8_t)literal[i]
                              ? -1
                              : 1;
                    break;
                }
            }
            if (cmp == 0 && vlen != ln) {
                cmp = vlen < ln ? -1 : 1;
            }
            if (type == DB_VAL_BLOB && cmp == 0) {
                /* ブロブとテキストは型が違うので等しく
                 * ならない (ブロブの方が大きい)。 */
                cmp = 1;
            }
        }
    }
    switch (op) {
    case DB_OP_EQ: return cmp == 0;
    case DB_OP_NE: return cmp != 0;
    case DB_OP_LT: return cmp < 0;
    case DB_OP_LE: return cmp <= 0;
    case DB_OP_GT: return cmp > 0;
    case DB_OP_GE: return cmp >= 0;
    default: return 0;
    }
}

/* ---- B-tree 走査 ---- */

typedef struct {
    const uint8_t *buf;
    size_t len;
    const db_info *info;
    int without_rowid;
    uint8_t *scratch;
    size_t scratch_cap;
    db_row_fn fn;
    void *ctx;
    uint32_t rows;
    int stopped;
    uint8_t visited[DB_MAX_PAGES / 8];
} scan_t;

static int page_seen(scan_t *s, uint32_t page) {
    if (page == 0 || page > s->info->page_count ||
        page > DB_MAX_PAGES) {
        return -1;
    }
    uint8_t mask = (uint8_t)(1u << ((page - 1) & 7));
    if (s->visited[(page - 1) / 8] & mask) {
        return -1; /* 循環・共有は壊れた入力として拒否 */
    }
    s->visited[(page - 1) / 8] |= mask;
    return 0;
}

/* セルの payload を scratch へ復元する。local はページ内
 * にある分、残りはオーバーフローページ列から読む。 */
static int read_payload(scan_t *s, const uint8_t *page,
                        size_t cell_end, size_t local,
                        uint64_t payload_len, int is_index) {
    uint32_t usable =
        s->info->page_size - s->info->reserved;
    if (payload_len > DB_MAX_PAYLOAD) {
        return DB_ERR_LIMIT;
    }
    if (payload_len > s->scratch_cap) {
        return DB_ERR_LIMIT;
    }
    if (cell_end > usable) {
        return DB_ERR_FORMAT;
    }
    size_t want_local;
    if (!is_index) {
        uint32_t x = usable - 35;
        if (payload_len <= x) {
            want_local = (size_t)payload_len;
        } else {
            uint32_t m = ((usable - 12) * 32) / 255 - 23;
            uint64_t k = m + ((payload_len - m) %
                              (usable - 4));
            want_local = (size_t)(k <= x ? k : m);
        }
    } else {
        uint32_t x = ((usable - 12) * 64) / 255 - 23;
        if (payload_len <= x) {
            want_local = (size_t)payload_len;
        } else {
            uint32_t m = ((usable - 12) * 32) / 255 - 23;
            uint64_t k = m + ((payload_len - m) %
                              (usable - 4));
            want_local = (size_t)(k <= x ? k : m);
        }
    }
    if (local != want_local) {
        return DB_ERR_FORMAT;
    }
    if (local > 0) {
        for (size_t i = 0; i < local; i++) {
            s->scratch[i] = page[cell_end - local + i];
        }
    }
    size_t have = local;
    if (have >= payload_len) {
        return DB_OK;
    }
    /* オーバーフロー先頭ページ番号は local 分の直後。 */
    if (cell_end + 4 > usable) {
        return DB_ERR_FORMAT;
    }
    uint32_t ovf = rd32(page + cell_end);
    while (have < payload_len) {
        if (page_seen(s, ovf) != 0) {
            return DB_ERR_FORMAT;
        }
        const uint8_t *op =
            s->buf + (size_t)(ovf - 1) * s->info->page_size;
        uint32_t next = rd32(op);
        size_t chunk = usable - 4;
        if (chunk > payload_len - have) {
            chunk = (size_t)(payload_len - have);
        }
        for (size_t i = 0; i < chunk; i++) {
            s->scratch[have + i] = op[4 + i];
        }
        have += chunk;
        if (have < payload_len) {
            if (next == 0) {
                return DB_ERR_FORMAT;
            }
            ovf = next;
        }
    }
    return DB_OK;
}

static int scan_page(scan_t *s, uint32_t pageno, int depth);

/* 1 セルを処理する。pos はセル先頭 (ページ内位置)。 */
static int scan_cell(scan_t *s, const uint8_t *page,
                     size_t hdr, size_t pos, int interior) {
    uint32_t usable =
        s->info->page_size - s->info->reserved;
    size_t p = pos;
    uint32_t child = 0;
    if (interior) {
        if (p + 4 > usable) {
            return DB_ERR_FORMAT;
        }
        child = rd32(page + p);
        p += 4;
    }
    if (s->without_rowid) {
        /* 索引 B-tree: payload 長 + payload。内部セルも
         * 行そのものを持つ。主キー順は「子の部分木 →
         * セル自身」なので子を先に走査する (payload の
         * 復元は子の走査で scratch が上書きされた後)。 */
        if (interior && !s->stopped) {
            int rc = scan_page(s, child, 0);
            if (rc != DB_OK) {
                return rc;
            }
        }
        uint64_t plen = 0;
        if (rd_varint(page, usable, &p, &plen) != 0) {
            return DB_ERR_FORMAT;
        }
        size_t local_start = p;
        /* local 長は read_payload 側で検算するので、
         * ここではページ内に収まる上限だけ求める。 */
        uint32_t x = ((usable - 12) * 64) / 255 - 23;
        size_t local;
        if (plen <= x) {
            local = (size_t)plen;
        } else {
            uint32_t m = ((usable - 12) * 32) / 255 - 23;
            uint64_t k = m + ((plen - m) % (usable - 4));
            local = (size_t)(k <= x ? k : m);
        }
        if (local_start + local > usable) {
            return DB_ERR_FORMAT;
        }
        int rc = read_payload(s, page, local_start + local,
                              local, plen, 1);
        if (rc != DB_OK) {
            return rc;
        }
        if (!s->stopped) {
            s->rows++;
            if (s->fn(s->ctx, 0, 0, s->scratch,
                      (size_t)plen) == 0) {
                s->stopped = 1;
            }
        }
        (void)hdr;
        return DB_OK;
    }
    if (interior) {
        /* 表の内部セル: 子ページ + 区切り rowid のみ。 */
        uint64_t key = 0;
        if (rd_varint(page, usable, &p, &key) != 0) {
            return DB_ERR_FORMAT;
        }
        if (!s->stopped) {
            return scan_page(s, child, 0);
        }
        return DB_OK;
    }
    /* 表の葉セル: payload 長 + rowid + payload。 */
    uint64_t plen = 0;
    uint64_t rowid_bits = 0;
    if (rd_varint(page, usable, &p, &plen) != 0 ||
        rd_varint(page, usable, &p, &rowid_bits) != 0) {
        return DB_ERR_FORMAT;
    }
    uint32_t x = usable - 35;
    size_t local;
    if (plen <= x) {
        local = (size_t)plen;
    } else {
        uint32_t m = ((usable - 12) * 32) / 255 - 23;
        uint64_t k = m + ((plen - m) % (usable - 4));
        local = (size_t)(k <= x ? k : m);
    }
    if (p + local > usable) {
        return DB_ERR_FORMAT;
    }
    int rc = read_payload(s, page, p + local, local, plen, 0);
    if (rc != DB_OK) {
        return rc;
    }
    if (!s->stopped) {
        s->rows++;
        if (s->fn(s->ctx, (int64_t)rowid_bits, 1, s->scratch,
                  (size_t)plen) == 0) {
            s->stopped = 1;
        }
    }
    (void)hdr;
    return DB_OK;
}

static int scan_page(scan_t *s, uint32_t pageno, int depth) {
    static int cur_depth;
    if (depth == 0 && pageno != 0) {
        /* 再帰の深さは静的カウンタで数える (単一
         * スレッド前提。ゲストもホストテストも同じ)。 */
    }
    if (cur_depth > 64) {
        return DB_ERR_LIMIT;
    }
    if (page_seen(s, pageno) != 0) {
        return DB_ERR_FORMAT;
    }
    const uint8_t *page =
        s->buf + (size_t)(pageno - 1) * s->info->page_size;
    size_t hdr = pageno == 1 ? 100 : 0;
    uint32_t usable =
        s->info->page_size - s->info->reserved;
    if (hdr + 8 > usable) {
        return DB_ERR_FORMAT;
    }
    uint8_t type = page[hdr];
    int interior;
    if (s->without_rowid) {
        if (type == 2) {
            interior = 1;
        } else if (type == 10) {
            interior = 0;
        } else {
            return DB_ERR_FORMAT;
        }
    } else {
        if (type == 5) {
            interior = 1;
        } else if (type == 13) {
            interior = 0;
        } else {
            return DB_ERR_FORMAT;
        }
    }
    /* 空きブロック列と断片は使わないが、範囲だけ見る。 */
    uint16_t freeblock = rd16(page + hdr + 1);
    if (freeblock != 0 && freeblock >= usable) {
        return DB_ERR_FORMAT;
    }
    uint32_t ncell = rd16(page + hdr + 3);
    uint32_t content = rd16(page + hdr + 5);
    if (content == 0) {
        content = 65536;
    }
    if (content > usable) {
        return DB_ERR_FORMAT;
    }
    size_t hdr_len = interior ? 12 : 8;
    if (hdr + hdr_len + (size_t)ncell * 2 > usable) {
        return DB_ERR_FORMAT;
    }
    if (ncell > 0 && content < hdr + hdr_len + ncell * 2) {
        return DB_ERR_FORMAT;
    }
    cur_depth++;
    int rc = DB_OK;
    for (uint32_t i = 0; i < ncell && !s->stopped; i++) {
        uint32_t off =
            rd16(page + hdr + hdr_len + (size_t)i * 2);
        if (off < hdr + hdr_len + ncell * 2 || off >= usable) {
            rc = DB_ERR_FORMAT;
            break;
        }
        rc = scan_cell(s, page, hdr, off, interior);
        if (rc != DB_OK) {
            break;
        }
    }
    if (rc == DB_OK && interior && !s->stopped) {
        uint32_t right = rd32(page + hdr + 8);
        rc = scan_page(s, right, 0);
    }
    cur_depth--;
    return rc;
}

int db_scan(const uint8_t *buf, size_t len,
            const db_info *info, uint32_t rootpage,
            int without_rowid, uint8_t *scratch,
            size_t scratch_cap, db_row_fn fn, void *ctx,
            uint32_t *out_rows) {
    if (buf == NULL || info == NULL || scratch == NULL ||
        fn == NULL || rootpage == 0) {
        return DB_ERR_ARG;
    }
    if (len < (size_t)info->page_size * info->page_count) {
        return DB_ERR_FORMAT;
    }
    static scan_t s;
    for (size_t i = 0; i < sizeof(s.visited); i++) {
        s.visited[i] = 0;
    }
    s.buf = buf;
    s.len = len;
    s.info = info;
    s.without_rowid = without_rowid;
    s.scratch = scratch;
    s.scratch_cap = scratch_cap;
    s.fn = fn;
    s.ctx = ctx;
    s.rows = 0;
    s.stopped = 0;
    int rc = scan_page(&s, rootpage, 0);
    if (out_rows != NULL) {
        *out_rows = s.rows;
    }
    return rc;
}

/* ---- ファイルヘッダとスキーマ ---- */

typedef struct {
    db_object *objects;
    int max;
    int count;
    db_info *info;
    int error;
} schema_ctx;

static void schema_row(void *vctx, int64_t rowid,
                       int has_rowid,
                       const uint8_t *payload, size_t len);

static int schema_cb(void *vctx, int64_t rowid,
                     int has_rowid, const uint8_t *payload,
                     size_t len) {
    schema_row(vctx, rowid, has_rowid, payload, len);
    return 1;
}

static void schema_text(uint32_t encoding,
                        const uint8_t *payload, size_t len,
                        int idx, char *dst, size_t cap,
                        int *truncated) {
    dst[0] = '\0';
    size_t off = 0;
    size_t vlen = 0;
    int type = record_value(payload, len, idx, &off, &vlen,
                            NULL);
    if (type != DB_VAL_TEXT) {
        return;
    }
    (void)text_to_utf8(encoding, payload + off, vlen, dst,
                       cap, 0, truncated);
}

static void schema_row(void *vctx, int64_t rowid,
                       int has_rowid,
                       const uint8_t *payload, size_t len) {
    schema_ctx *c = (schema_ctx *)vctx;
    (void)rowid;
    (void)has_rowid;
    char type[16];
    int tr = 0;
    schema_text(c->info->encoding, payload, len, 0, type,
                sizeof(type), &tr);
    if (str_eq_ci(type, "table")) {
        c->info->table_count++;
    } else if (str_eq_ci(type, "index")) {
        c->info->index_count++;
    } else if (str_eq_ci(type, "view")) {
        c->info->view_count++;
    } else if (str_eq_ci(type, "trigger")) {
        c->info->trigger_count++;
    } else {
        return;
    }
    if (c->count >= c->max) {
        c->info->objects_truncated = 1;
        return;
    }
    db_object *o = &c->objects[c->count];
    for (size_t i = 0; i < sizeof(*o); i++) {
        ((uint8_t *)o)[i] = 0;
    }
    copy_trunc(o->type, sizeof(o->type), type, NULL);
    schema_text(c->info->encoding, payload, len, 1, o->name,
                sizeof(o->name), &tr);
    schema_text(c->info->encoding, payload, len, 2,
                o->tbl_name, sizeof(o->tbl_name), &tr);
    dec_t d;
    if (value_dec(payload, len, 3, 0, 0, &d) == 0 &&
        d.sign >= 0) {
        /* rootpage は小さい整数のはず。十進から戻す。 */
        uint64_t v = 0;
        for (int i = 0; i < d.ndig && i < 10; i++) {
            v = v * 10 + d.dig[i];
        }
        for (int i = 0; i < d.exp10 && v <= 0xFFFFFFFFULL;
             i++) {
            v *= 10;
        }
        o->rootpage =
            v > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)v;
    }
    int sql_tr = 0;
    schema_text(c->info->encoding, payload, len, 4, o->sql,
                sizeof(o->sql), &sql_tr);
    o->sql_truncated = sql_tr;
    c->count++;
}

int db_parse(const uint8_t *buf, size_t len, db_info *info,
             db_object *objects, int max_objects,
             int *out_count) {
    static const char MAGIC[16] = "SQLite format 3";
    if (buf == NULL || info == NULL || objects == NULL ||
        max_objects < 0) {
        return DB_ERR_ARG;
    }
    for (size_t i = 0; i < sizeof(*info); i++) {
        ((uint8_t *)info)[i] = 0;
    }
    if (out_count != NULL) {
        *out_count = 0;
    }
    if (len < 512) {
        return DB_ERR_FORMAT;
    }
    for (int i = 0; i < 16; i++) {
        if (buf[i] != (uint8_t)MAGIC[i]) {
            return DB_ERR_FORMAT;
        }
    }
    uint32_t page_size = rd16(buf + 16);
    if (page_size == 1) {
        page_size = 65536;
    }
    if (page_size < 512 || page_size > 65536 ||
        (page_size & (page_size - 1)) != 0) {
        return DB_ERR_FORMAT;
    }
    if (len < page_size || len % page_size != 0) {
        return DB_ERR_FORMAT;
    }
    uint32_t pages = (uint32_t)(len / page_size);
    if (pages > DB_MAX_PAGES) {
        return DB_ERR_LIMIT;
    }
    info->page_size = page_size;
    info->page_count = pages;
    info->write_version = buf[18];
    info->read_version = buf[19];
    if ((info->write_version != 1 &&
         info->write_version != 2) ||
        (info->read_version != 1 && info->read_version != 2)) {
        return DB_ERR_FORMAT;
    }
    info->reserved = buf[20];
    if (info->reserved >= page_size ||
        page_size - info->reserved < 480) {
        return DB_ERR_FORMAT;
    }
    if (buf[21] != 64 || buf[22] != 32 || buf[23] != 32) {
        return DB_ERR_FORMAT;
    }
    info->header_pages = rd32(buf + 28);
    if (info->header_pages > pages) {
        return DB_ERR_FORMAT; /* 切り捨てられたファイル */
    }
    uint32_t freelist_trunk = rd32(buf + 32);
    info->freelist_pages = rd32(buf + 36);
    if (freelist_trunk > pages ||
        info->freelist_pages > pages) {
        return DB_ERR_FORMAT;
    }
    info->schema_cookie = rd32(buf + 40);
    uint32_t schema_format = rd32(buf + 44);
    if (schema_format > 4) { /* 0 は表がまだ無い空の DB */
        return DB_ERR_FORMAT;
    }
    info->user_version = rd32(buf + 60);
    info->encoding = rd32(buf + 56);
    if (info->encoding < 1 || info->encoding > 3) {
        return DB_ERR_FORMAT;
    }
    /* スキーマ表 (ルートページ 1) を走査する。復元用
     * scratch は静的に持つ (最大 payload 分)。 */
    static uint8_t scratch[65536];
    schema_ctx c;
    c.objects = objects;
    c.max = max_objects;
    c.count = 0;
    c.info = info;
    c.error = 0;
    uint32_t rows = 0;
    int rc = db_scan(buf, len, info, 1, 0, scratch,
                     sizeof(scratch), schema_cb, &c, &rows);
    if (out_count != NULL) {
        *out_count = c.count;
    }
    return rc;
}

/* ---- CREATE TABLE の解析 ---- */

static int is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
           c == '\f';
}

static const char *skip_space(const char *p) {
    while (is_space(*p)) {
        p++;
    }
    return p;
}

/* 識別子を 1 つ読む (引用符付き可)。読めたら終端の
 * 次を返し、名前を dst へ入れる。読めなければ NULL。 */
static const char *read_ident(const char *p, char *dst,
                              size_t cap) {
    p = skip_space(p);
    size_t w = 0;
    if (*p == '"' || *p == '`' || *p == '\'') {
        char q = *p++;
        while (*p != '\0') {
            if (*p == q) {
                if (p[1] == q) {
                    if (w + 1 < cap) {
                        dst[w++] = q;
                    }
                    p += 2;
                    continue;
                }
                p++;
                break;
            }
            if (w + 1 < cap) {
                dst[w++] = *p;
            }
            p++;
        }
        dst[w] = '\0';
        return w > 0 ? p : NULL;
    }
    if (*p == '[') {
        p++;
        while (*p != '\0' && *p != ']') {
            if (w + 1 < cap) {
                dst[w++] = *p;
            }
            p++;
        }
        if (*p == ']') {
            p++;
        }
        dst[w] = '\0';
        return w > 0 ? p : NULL;
    }
    while (*p != '\0' && !is_space(*p) && *p != '(' &&
           *p != ')' && *p != ',' && *p != ';') {
        if (w + 1 < cap) {
            dst[w++] = *p;
        }
        p++;
    }
    dst[w] = '\0';
    return w > 0 ? p : NULL;
}

/* 文字列中の単語 (大文字小文字を区別しない) の有無。
 * 引用符の中は見ない。 */
static int has_word(const char *s, const char *word) {
    int wlen = str_len(word);
    for (int i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (c == '\'' || c == '"' || c == '`') {
            i++;
            while (s[i] != '\0' && s[i] != c) {
                i++;
            }
            if (s[i] == '\0') {
                return 0;
            }
            continue;
        }
        if (i > 0 && !is_space(s[i - 1]) && s[i - 1] != '(' &&
            s[i - 1] != ',') {
            continue;
        }
        int j = 0;
        while (j < wlen &&
               ch_lower((uint8_t)s[i + j]) ==
                   ch_lower((uint8_t)word[j])) {
            j++;
        }
        if (j == wlen) {
            char after = s[i + wlen];
            if (after == '\0' || is_space(after) ||
                after == '(' || after == ')' ||
                after == ',' || after == ';') {
                return 1;
            }
        }
    }
    return 0;
}

/* 項目文字列 (列定義 1 つ分) を解析する。表制約なら
 * 0、列なら 1 を返す。pk_seq は主キー順の採番用。 */
static int parse_column_item(const char *item, db_column *col,
                             int *pk_seq, db_column *cols,
                             int ncols) {
    char first[64];
    const char *rest = read_ident(item, first, sizeof(first));
    if (rest == NULL) {
        return 0;
    }
    const char *trimmed = skip_space(item);
    int quoted = *trimmed == '"' || *trimmed == '`' ||
                 *trimmed == '[' || *trimmed == '\'';
    if (!quoted &&
        (str_eq_ci(first, "CONSTRAINT") ||
        str_eq_ci(first, "PRIMARY") ||
        str_eq_ci(first, "FOREIGN") ||
         str_eq_ci(first, "UNIQUE") ||
         str_eq_ci(first, "CHECK"))) {
        if (has_word(item, "PRIMARY")) {
            /* PRIMARY KEY (a, b, ...) の列名へ順を付ける。 */
            const char *p = item;
            while (*p != '\0' && *p != '(') {
                p++;
            }
            if (*p == '(') {
                p++;
                int seq = 1;
                while (*p != '\0' && *p != ')') {
                    char nm[64];
                    const char *q =
                        read_ident(p, nm, sizeof(nm));
                    if (q == NULL) {
                        break;
                    }
                    for (int i = 0; i < ncols; i++) {
                        if (str_eq_ci(cols[i].name, nm)) {
                            cols[i].pk = seq;
                        }
                    }
                    seq++;
                    p = q;
                    while (*p != '\0' && *p != ',' &&
                           *p != ')') {
                        p++;
                    }
                    if (*p == ',') {
                        p++;
                    }
                }
            }
        }
        return 0;
    }
    for (size_t i = 0; i < sizeof(*col); i++) {
        ((uint8_t *)col)[i] = 0;
    }
    copy_trunc(col->name, sizeof(col->name), first, NULL);
    /* 型名: 制約キーワードまでの語の並び。 */
    static const char *const stop_words[] = {
        "PRIMARY", "NOT",     "NULL",    "UNIQUE",
        "CHECK",   "DEFAULT", "COLLATE", "REFERENCES",
        "GENERATED", "AS",    "CONSTRAINT", "ON",
    };
    const char *p = rest;
    size_t w = 0;
    col->decl[0] = '\0';
    for (;;) {
        p = skip_space(p);
        if (*p == '\0' || *p == ',' || *p == ')') {
            break;
        }
        char tok[64];
        const char *q = read_ident(p, tok, sizeof(tok));
        if (q == NULL) {
            break;
        }
        int stop = 0;
        for (size_t i = 0;
             i < sizeof(stop_words) / sizeof(stop_words[0]);
             i++) {
            if (str_eq_ci(tok, stop_words[i])) {
                stop = 1;
                break;
            }
        }
        if (stop) {
            break;
        }
        if (w > 0 && w + 1 < sizeof(col->decl)) {
            col->decl[w++] = ' ';
        }
        for (int i = 0; tok[i] != '\0' &&
                        w + 1 < sizeof(col->decl);
             i++) {
            col->decl[w++] = tok[i];
        }
        col->decl[w] = '\0';
        p = q;
        /* VARCHAR(10) のような括弧は型名に含める。 */
        p = skip_space(p);
        if (*p == '(') {
            int depth = 0;
            while (*p != '\0') {
                if (w + 1 < sizeof(col->decl)) {
                    col->decl[w++] = *p;
                    col->decl[w] = '\0';
                }
                if (*p == '(') {
                    depth++;
                } else if (*p == ')') {
                    depth--;
                    p++;
                    if (depth == 0) {
                        break;
                    }
                    continue;
                }
                p++;
            }
        }
    }
    if (has_word(item, "PRIMARY") && has_word(item, "KEY")) {
        col->pk = (*pk_seq)++;
        if (has_word(item, "DESC")) {
            /* INTEGER PRIMARY KEY DESC は rowid の別名に
             * ならない (仕様の癖)。 */
            col->pk_desc = 1;
        }
    }
    if (has_word(item, "NOT") && has_word(item, "NULL")) {
        col->notnull = 1;
    }
    if (has_word(item, "GENERATED") || has_word(item, "AS")) {
        col->generated = has_word(item, "STORED") ? 2 : 1;
    }
    return 1;
}

int db_parse_columns(const char *sql, db_column *cols,
                     int max_cols, int *out_count,
                     int *without_rowid, int *virtual_table,
                     int *cols_truncated) {
    if (sql == NULL || cols == NULL || max_cols < 0) {
        return DB_ERR_ARG;
    }
    if (out_count != NULL) {
        *out_count = 0;
    }
    if (without_rowid != NULL) {
        *without_rowid = 0;
    }
    if (virtual_table != NULL) {
        *virtual_table = 0;
    }
    if (cols_truncated != NULL) {
        *cols_truncated = 0;
    }
    {
        /* CREATE VIRTUAL TABLE かどうか (生成列の
         * VIRTUAL キーワードと混同しない)。 */
        char w1[16], w2[16];
        const char *q = read_ident(sql, w1, sizeof(w1));
        if (q != NULL &&
            read_ident(q, w2, sizeof(w2)) != NULL &&
            str_eq_ci(w1, "CREATE") &&
            str_eq_ci(w2, "VIRTUAL")) {
            if (virtual_table != NULL) {
                *virtual_table = 1;
            }
            return DB_OK; /* 列はモジュール依存で読めない */
        }
    }
    /* 列リストの '(' を探す (引用符の中は除く)。 */
    const char *p = sql;
    while (*p != '\0' && *p != '(') {
        if (*p == '\'' || *p == '"' || *p == '`') {
            char q = *p++;
            while (*p != '\0' && *p != q) {
                p++;
            }
            if (*p != '\0') {
                p++;
            }
            continue;
        }
        p++;
    }
    if (*p != '(') {
        return DB_OK; /* CREATE TABLE ... AS SELECT 等 */
    }
    p++;
    int ncols = 0;
    int pk_seq = 1;
    /* 項目を最上位のカンマで割って 1 つずつ見る。 */
    while (*p != '\0') {
        p = skip_space(p);
        if (*p == ')') {
            p++;
            break;
        }
        const char *start = p;
        int depth = 0;
        while (*p != '\0') {
            char c = *p;
            if (c == '\'' || c == '"' || c == '`') {
                p++;
                while (*p != '\0' && *p != c) {
                    p++;
                }
                if (*p != '\0') {
                    p++;
                }
                continue;
            }
            if (c == '(') {
                depth++;
            } else if (c == ')') {
                if (depth == 0) {
                    break;
                }
                depth--;
            } else if (c == ',' && depth == 0) {
                break;
            }
            p++;
        }
        char item[512];
        size_t ilen = (size_t)(p - start);
        if (ilen >= sizeof(item)) {
            ilen = sizeof(item) - 1;
        }
        for (size_t i = 0; i < ilen; i++) {
            item[i] = start[i];
        }
        item[ilen] = '\0';
        db_column tmp;
        /* 表制約は既存の列へ主キー順を付けるので、
         * cols を渡して判定させる。列の場合は tmp に
         * 入れてから上限を見て写す。 */
        if (parse_column_item(item, &tmp, &pk_seq, cols,
                              ncols)) {
            if (ncols < max_cols) {
                cols[ncols++] = tmp;
            } else if (cols_truncated != NULL) {
                *cols_truncated = 1;
            }
        }
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == ')') {
            p++;
        }
        break;
    }
    /* WITHOUT ROWID は列リストの後ろにある。 */
    if (without_rowid != NULL && has_word(p, "WITHOUT") &&
        has_word(p, "ROWID")) {
        *without_rowid = 1;
    }
    /* rowid の別名: 主キーが 1 列だけで型名がちょうど
     * INTEGER、WITHOUT ROWID でない場合。 */
    int pk_count = 0;
    int pk_idx = -1;
    for (int i = 0; i < ncols; i++) {
        if (cols[i].pk > 0) {
            pk_count++;
            pk_idx = i;
        }
    }
    if (pk_count == 1 && pk_idx >= 0 &&
        (without_rowid == NULL || *without_rowid == 0) &&
        !cols[pk_idx].pk_desc &&
        str_eq_ci(cols[pk_idx].decl, "INTEGER")) {
        cols[pk_idx].rowid_alias = 1;
    }
    if (out_count != NULL) {
        *out_count = ncols;
    }
    return DB_OK;
}

int db_record_index(const db_column *cols, int col_count,
                    int col, int without_rowid) {
    if (cols == NULL || col < 0 || col >= col_count) {
        return -1;
    }
    if (cols[col].generated == 1) {
        return -1; /* VIRTUAL 生成列は保存されない */
    }
    if (!without_rowid) {
        int idx = 0;
        for (int i = 0; i < col; i++) {
            if (cols[i].generated != 1) {
                idx++;
            }
        }
        return idx;
    }
    /* WITHOUT ROWID: 主キー列が主キー順に先、その後に
     * 残りの保存列が表の並び順で続く。 */
    if (cols[col].pk > 0) {
        return cols[col].pk - 1;
    }
    int pk_count = 0;
    for (int i = 0; i < col_count; i++) {
        if (cols[i].pk > 0) {
            pk_count++;
        }
    }
    int idx = pk_count;
    for (int i = 0; i < col; i++) {
        if (cols[i].pk == 0 && cols[i].generated != 1) {
            idx++;
        }
    }
    return idx;
}
