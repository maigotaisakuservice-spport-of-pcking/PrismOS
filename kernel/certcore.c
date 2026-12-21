/* PrismOS - 証明書マネージャーの純粋ロジック
 * (certcore.h 参照)。X.509 (DER/PEM) 解析とピン
 * 一覧の操作。既存の TLS クライアント (tls.c) は
 * RSA 公開鍵の取り出しだけを行う最小パーサーなので、
 * 表示用の解析はこちらに独立して置く (TLS の検証
 * 経路には触れない)。 */
#include "certcore.h"

#include "crypto.h"
#include "string.h"

/* ---- 小さな文字列組み立て ---- */

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    int truncated;
} sb;

static void sb_putc(sb *s, char c) {
    if (s->len + 1 < s->cap) {
        s->buf[s->len++] = c;
        s->buf[s->len] = '\0';
    } else {
        s->truncated = 1;
    }
}

static void sb_puts(sb *s, const char *t) {
    while (*t != '\0') {
        sb_putc(s, *t++);
    }
}

static void sb_putu(sb *s, uint32_t v) {
    char rev[12];
    int n = 0;
    if (v == 0) {
        sb_putc(s, '0');
        return;
    }
    while (v > 0) {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    while (n > 0) {
        sb_putc(s, rev[--n]);
    }
}

/* 切り詰めたら末尾を "..." にして正直に示す。 */
static void sb_finish(sb *s) {
    if (!s->truncated || s->cap < 5) {
        return;
    }
    size_t p = s->cap - 4;
    s->buf[p] = '.';
    s->buf[p + 1] = '.';
    s->buf[p + 2] = '.';
    s->buf[p + 3] = '\0';
    s->len = p + 3;
}

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* ---- DER TLV ---- */

typedef struct {
    const uint8_t *p;
    size_t len;
} cur;

/* 1 要素読む。成功で tag と値の範囲を返し、カーソルを
 * 進める。長さが親の範囲を超える・不定長・長さの
 * 長さが 4 超えは拒否 (オーバーフローしない照合)。 */
static int tlv_read(cur *c, uint8_t *tag, const uint8_t **val,
                    size_t *val_len) {
    if (c->len < 2) {
        return CERTCORE_ERR_TRUNCATED;
    }
    if ((c->p[0] & 0x1F) == 0x1F) {
        return CERTCORE_ERR_STRUCTURE; /* 多バイトタグ未対応 */
    }
    *tag = c->p[0];
    size_t hdr = 2;
    uint32_t n;
    if ((c->p[1] & 0x80) == 0) {
        n = c->p[1];
    } else {
        int nb = c->p[1] & 0x7F;
        if (nb == 0) {
            return CERTCORE_ERR_STRUCTURE; /* 不定長 */
        }
        if (nb > 4) {
            return CERTCORE_ERR_TRUNCATED; /* 巨大長 */
        }
        if (c->len < 2 + (size_t)nb) {
            return CERTCORE_ERR_TRUNCATED;
        }
        n = 0;
        for (int i = 0; i < nb; i++) {
            n = (n << 8) | c->p[2 + i];
        }
        hdr = 2 + (size_t)nb;
    }
    if ((size_t)n > c->len - hdr) {
        return CERTCORE_ERR_TRUNCATED;
    }
    *val = c->p + hdr;
    *val_len = n;
    c->p += hdr + n;
    c->len -= hdr + n;
    return CERTCORE_OK;
}

/* 汎用走査: 構築型要素へ再帰し、深さと要素数に上限を
 * かける。循環参照は長さ照合でそもそも作れない。 */
static int der_walk(cur c, int depth, int *elements) {
    while (c.len > 0) {
        uint8_t tag;
        const uint8_t *val;
        size_t val_len;
        int rc = tlv_read(&c, &tag, &val, &val_len);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        if (++(*elements) > CERTCORE_MAX_ELEMENTS) {
            return CERTCORE_ERR_ELEMENTS;
        }
        if ((tag & 0x20) != 0 && val_len > 0) {
            if (depth + 1 > CERTCORE_MAX_DEPTH) {
                return CERTCORE_ERR_DEPTH;
            }
            cur inner = {val, val_len};
            rc = der_walk(inner, depth + 1, elements);
            if (rc != CERTCORE_OK) {
                return rc;
            }
        }
    }
    return CERTCORE_OK;
}

static int expect_seq(cur *c, cur *inner) {
    uint8_t tag;
    const uint8_t *val;
    size_t val_len;
    int rc = tlv_read(c, &tag, &val, &val_len);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    if (tag != 0x30) {
        return CERTCORE_ERR_STRUCTURE;
    }
    inner->p = val;
    inner->len = val_len;
    return CERTCORE_OK;
}

/* ---- OID ---- */

static int oid_format(const uint8_t *v, size_t n, char *out,
                      size_t cap) {
    if (n == 0) {
        return CERTCORE_ERR_OID;
    }
    sb s = {out, cap, 0, 0};
    out[0] = '\0';
    uint32_t first = v[0];
    uint32_t a0 = first / 40u;
    if (a0 > 2) {
        a0 = 2;
    }
    sb_putu(&s, a0);
    sb_putc(&s, '.');
    sb_putu(&s, first - a0 * 40u);
    size_t i = 1;
    while (i < n) {
        if (v[i] == 0x80) {
            return CERTCORE_ERR_OID; /* 先行ゼロのパディング */
        }
        uint32_t arc = 0;
        int done = 0;
        while (i < n) {
            uint8_t b = v[i++];
            if (arc > 0xFFFFFFFFu / 128u) {
                return CERTCORE_ERR_OID; /* 32 ビット超え */
            }
            arc = arc * 128u + (b & 0x7F);
            if ((b & 0x80) == 0) {
                done = 1;
                break;
            }
        }
        if (!done) {
            return CERTCORE_ERR_OID; /* 途中で終わるアーク */
        }
        sb_putc(&s, '.');
        sb_putu(&s, arc);
    }
    sb_finish(&s);
    return CERTCORE_OK;
}

struct oid_name {
    const char *oid;
    const char *name;
};

static const struct oid_name SIG_ALGS[] = {
    {"1.2.840.113549.1.1.4", "md5WithRSAEncryption"},
    {"1.2.840.113549.1.1.5", "sha1WithRSAEncryption"},
    {"1.2.840.113549.1.1.10", "RSASSA-PSS"},
    {"1.2.840.113549.1.1.11", "sha256WithRSAEncryption"},
    {"1.2.840.113549.1.1.12", "sha384WithRSAEncryption"},
    {"1.2.840.113549.1.1.13", "sha512WithRSAEncryption"},
    {"1.2.840.113549.1.1.14", "sha224WithRSAEncryption"},
    {"1.2.840.10045.4.1", "ecdsa-with-SHA1"},
    {"1.2.840.10045.4.3.1", "ecdsa-with-SHA224"},
    {"1.2.840.10045.4.3.2", "ecdsa-with-SHA256"},
    {"1.2.840.10045.4.3.3", "ecdsa-with-SHA384"},
    {"1.2.840.10045.4.3.4", "ecdsa-with-SHA512"},
    {"1.2.840.10040.4.3", "id-dsa-with-sha1"},
    {"2.16.840.1.101.3.4.3.1", "id-dsa-with-sha224"},
    {"2.16.840.1.101.3.4.3.2", "id-dsa-with-sha256"},
    {"1.3.101.112", "Ed25519"},
    {"1.3.101.113", "Ed448"},
    {"2.16.840.1.101.3.4.3.17", "ML-DSA-44"},
    {"2.16.840.1.101.3.4.3.18", "ML-DSA-65"},
    {"2.16.840.1.101.3.4.3.19", "ML-DSA-87"},
};

static const struct oid_name KEY_ALGS[] = {
    {"1.2.840.113549.1.1.1", "RSA"},
    {"1.2.840.113549.1.1.10", "RSASSA-PSS"},
    {"1.2.840.10045.2.1", "EC"},
    {"1.2.840.10040.4.1", "DSA"},
    {"1.3.101.112", "Ed25519"},
    {"1.3.101.113", "Ed448"},
    {"1.3.101.110", "X25519"},
    {"1.3.101.111", "X448"},
    {"2.16.840.1.101.3.4.3.17", "ML-DSA-44"},
    {"2.16.840.1.101.3.4.3.18", "ML-DSA-65"},
    {"2.16.840.1.101.3.4.3.19", "ML-DSA-87"},
    {"2.16.840.1.101.3.4.4.1", "ML-KEM-512"},
    {"2.16.840.1.101.3.4.4.2", "ML-KEM-768"},
    {"2.16.840.1.101.3.4.4.3", "ML-KEM-1024"},
};

static const char *oid_lookup(const struct oid_name *tab,
                              size_t count, const char *oid) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(tab[i].oid, oid) == 0) {
            return tab[i].name;
        }
    }
    return "";
}

/* AlgorithmIdentifier から OID 文字列を取り出す。
 * params があればその要素 (タグ・値) も返す。 */
static int alg_oid(cur *c, char *oid, size_t cap,
                   uint8_t *param_tag, const uint8_t **param,
                   size_t *param_len) {
    cur alg;
    int rc = expect_seq(c, &alg);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    uint8_t tag;
    const uint8_t *val;
    size_t val_len;
    rc = tlv_read(&alg, &tag, &val, &val_len);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    if (tag != 0x06) {
        return CERTCORE_ERR_STRUCTURE;
    }
    rc = oid_format(val, val_len, oid, cap);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    *param_tag = 0;
    *param = NULL;
    *param_len = 0;
    if (alg.len > 0) {
        rc = tlv_read(&alg, param_tag, param, param_len);
        if (rc != CERTCORE_OK) {
            return rc;
        }
    }
    return CERTCORE_OK;
}

/* ---- 識別名 (DN) ---- */

static const struct oid_name ATTR_NAMES[] = {
    {"2.5.4.3", "CN"},   {"2.5.4.4", "surname"},
    {"2.5.4.5", "serialNumber"}, {"2.5.4.6", "C"},
    {"2.5.4.7", "L"},    {"2.5.4.8", "ST"},
    {"2.5.4.9", "street"}, {"2.5.4.10", "O"},
    {"2.5.4.11", "OU"},  {"2.5.4.12", "title"},
    {"2.5.4.17", "postalCode"}, {"2.5.4.42", "givenName"},
    {"2.5.4.97", "organizationIdentifier"},
    {"0.9.2342.19200300.100.1.1", "UID"},
    {"0.9.2342.19200300.100.1.25", "DC"},
    {"1.2.840.113549.1.9.1", "emailAddress"},
};

static void sb_put_utf8(sb *s, uint32_t cp) {
    if (cp < 0x80) {
        sb_putc(s, (char)cp);
    } else if (cp < 0x800) {
        sb_putc(s, (char)(0xC0 | (cp >> 6)));
        sb_putc(s, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        sb_putc(s, (char)(0xE0 | (cp >> 12)));
        sb_putc(s, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sb_putc(s, (char)(0x80 | (cp & 0x3F)));
    } else {
        sb_putc(s, (char)(0xF0 | (cp >> 18)));
        sb_putc(s, (char)(0x80 | ((cp >> 12) & 0x3F)));
        sb_putc(s, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sb_putc(s, (char)(0x80 | (cp & 0x3F)));
    }
}

/* 文字列値を表示用に写す。制御文字は除き、区切りと
 * 紛れる文字はエスケープする。 */
static void dn_value(sb *s, uint8_t tag, const uint8_t *v,
                     size_t n) {
    if (tag == 0x1E) { /* BMPString: UTF-16BE */
        for (size_t i = 0; i + 1 < n; i += 2) {
            uint32_t cp = ((uint32_t)v[i] << 8) | v[i + 1];
            if (cp < 0x20 || cp == 0x7F ||
                (cp >= 0xD800 && cp <= 0xDFFF)) {
                sb_putc(s, '?');
            } else if (cp == ',' || cp == '+' || cp == '"' ||
                       cp == '\\' || cp == '<' || cp == '>' ||
                       cp == ';' || cp == '=') {
                sb_putc(s, '\\');
                sb_putc(s, (char)cp);
            } else {
                sb_put_utf8(s, cp);
            }
        }
        return;
    }
    if (tag == 0x1C) { /* UniversalString: UTF-32BE */
        for (size_t i = 0; i + 3 < n; i += 4) {
            uint32_t cp = ((uint32_t)v[i] << 24) |
                          ((uint32_t)v[i + 1] << 16) |
                          ((uint32_t)v[i + 2] << 8) | v[i + 3];
            if (cp < 0x20 || cp == 0x7F || cp > 0x10FFFF) {
                sb_putc(s, '?');
            } else {
                sb_put_utf8(s, cp);
            }
        }
        return;
    }
    /* UTF8 / Printable / IA5 / Visible / Teletex 等は
     * バイト列をそのまま (制御文字だけ除く)。 */
    for (size_t i = 0; i < n; i++) {
        uint8_t b = v[i];
        if (b < 0x20 || b == 0x7F) {
            continue;
        }
        if (b == ',' || b == '+' || b == '"' || b == '\\' ||
            b == '<' || b == '>' || b == ';' || b == '=' ||
            (i == 0 && (b == '#' || b == ' '))) {
            sb_putc(s, '\\');
        }
        sb_putc(s, (char)b);
    }
}

static int dn_format(cur *c, char *out, size_t cap) {
    cur name;
    int rc = expect_seq(c, &name);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    sb s = {out, cap, 0, 0};
    out[0] = '\0';
    int first = 1;
    while (name.len > 0) {
        uint8_t tag;
        const uint8_t *val;
        size_t val_len;
        rc = tlv_read(&name, &tag, &val, &val_len);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        if (tag != 0x31) { /* SET */
            return CERTCORE_ERR_STRUCTURE;
        }
        cur set = {val, val_len};
        int first_in_set = 1;
        while (set.len > 0) {
            cur atv;
            rc = expect_seq(&set, &atv);
            if (rc != CERTCORE_OK) {
                return rc;
            }
            uint8_t otag;
            const uint8_t *oval;
            size_t olen;
            rc = tlv_read(&atv, &otag, &oval, &olen);
            if (rc != CERTCORE_OK) {
                return rc;
            }
            if (otag != 0x06) {
                return CERTCORE_ERR_STRUCTURE;
            }
            char oid[CERTCORE_OID_CAP];
            rc = oid_format(oval, olen, oid, sizeof(oid));
            if (rc != CERTCORE_OK) {
                return rc;
            }
            uint8_t vtag;
            const uint8_t *vval;
            size_t vlen;
            rc = tlv_read(&atv, &vtag, &vval, &vlen);
            if (rc != CERTCORE_OK) {
                return rc;
            }
            if (!first) {
                sb_puts(&s, first_in_set ? ", " : "+");
            }
            first = 0;
            first_in_set = 0;
            const char *an = oid_lookup(
                ATTR_NAMES,
                sizeof(ATTR_NAMES) / sizeof(ATTR_NAMES[0]), oid);
            sb_puts(&s, an[0] != '\0' ? an : oid);
            sb_putc(&s, '=');
            dn_value(&s, vtag, vval, vlen);
        }
    }
    sb_finish(&s);
    return CERTCORE_OK;
}

/* ---- 有効期間 ---- */

static int is_leap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int days_in_month(int y, int m) {
    static const int dm[12] = {31, 28, 31, 30, 31, 30,
                               31, 31, 30, 31, 30, 31};
    if (m == 2 && is_leap(y)) {
        return 29;
    }
    return dm[m - 1];
}

/* 民間暦 -> 1970-01-01 からの日数 (整数演算のみ)。 */
static int64_t days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    uint32_t yoe = (uint32_t)(y - era * 400);
    uint32_t doy = (153u * (uint32_t)(m + (m > 2 ? -3 : 9)) + 2u) /
                       5u +
                   (uint32_t)d - 1u;
    uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static void civil_from_days(int64_t z, int *y, int *m, int *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u -
                    doe / 146096u) /
                   365u;
    int64_t yy = (int64_t)yoe + era * 400;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    *d = (int)(doy - (153u * mp + 2u) / 5u + 1u);
    *m = (int)(mp + (mp < 10u ? 3 : -9));
    *y = (int)(yy + (*m <= 2));
}

static int digits2(const uint8_t *v, size_t n, size_t *i,
                   int *out) {
    if (*i + 2 > n || v[*i] < '0' || v[*i] > '9' ||
        v[*i + 1] < '0' || v[*i + 1] > '9') {
        return -1;
    }
    *out = (v[*i] - '0') * 10 + (v[*i + 1] - '0');
    *i += 2;
    return 0;
}

/* UTCTime / GeneralizedTime を UTC の
 * "YYYY-MM-DD HH:MM:SS" にする。 */
static int time_format(uint8_t tag, const uint8_t *v, size_t n,
                       char *out, size_t cap) {
    size_t i = 0;
    int year, mon, day, hh, mm, ss = 0;
    if (tag == 0x17) { /* UTCTime */
        int yy;
        if (digits2(v, n, &i, &yy) != 0) {
            return CERTCORE_ERR_TIME;
        }
        year = yy < 50 ? 2000 + yy : 1900 + yy;
    } else if (tag == 0x18) { /* GeneralizedTime */
        int y1, y2;
        if (digits2(v, n, &i, &y1) != 0 ||
            digits2(v, n, &i, &y2) != 0) {
            return CERTCORE_ERR_TIME;
        }
        year = y1 * 100 + y2;
    } else {
        return CERTCORE_ERR_TIME;
    }
    if (digits2(v, n, &i, &mon) != 0 ||
        digits2(v, n, &i, &day) != 0 ||
        digits2(v, n, &i, &hh) != 0 ||
        digits2(v, n, &i, &mm) != 0) {
        return CERTCORE_ERR_TIME;
    }
    /* 秒は任意 (UTCTime では省略可)。 */
    if (i + 1 < n && v[i] >= '0' && v[i] <= '9' &&
        v[i + 1] >= '0' && v[i + 1] <= '9') {
        if (digits2(v, n, &i, &ss) != 0) {
            return CERTCORE_ERR_TIME;
        }
    }
    /* 小数秒 (GeneralizedTime)。 */
    if (i < n && (v[i] == '.' || v[i] == ',')) {
        i++;
        if (i >= n || v[i] < '0' || v[i] > '9') {
            return CERTCORE_ERR_TIME;
        }
        while (i < n && v[i] >= '0' && v[i] <= '9') {
            i++;
        }
    }
    int64_t offset_min = 0;
    if (i < n && v[i] == 'Z') {
        i++;
    } else if (i < n && (v[i] == '+' || v[i] == '-')) {
        int sign = v[i] == '+' ? 1 : -1;
        int oh, om;
        i++;
        if (digits2(v, n, &i, &oh) != 0 ||
            digits2(v, n, &i, &om) != 0 || oh > 23 || om > 59) {
            return CERTCORE_ERR_TIME;
        }
        offset_min = sign * (oh * 60 + om);
    } else {
        return CERTCORE_ERR_TIME; /* 帯域指定なしは拒否 */
    }
    if (i != n || mon < 1 || mon > 12 || day < 1 ||
        day > days_in_month(year, mon) || hh > 23 || mm > 59 ||
        ss > 60) {
        return CERTCORE_ERR_TIME;
    }
    if (ss == 60) {
        ss = 59; /* うるう秒は丸める */
    }
    int64_t total = days_from_civil(year, mon, day) * 1440 +
                    hh * 60 + mm - offset_min;
    int64_t days = total / 1440;
    int64_t rem = total % 1440;
    if (rem < 0) {
        rem += 1440;
        days--;
    }
    int y, mo, d;
    civil_from_days(days, &y, &mo, &d);
    sb s = {out, cap, 0, 0};
    out[0] = '\0';
    /* 年は 4 桁ゼロ埋め。 */
    char yb[8];
    int yi = 0;
    int yv = y;
    if (yv < 0) {
        sb_putc(&s, '-');
        yv = -yv;
    }
    do {
        yb[yi++] = (char)('0' + yv % 10);
        yv /= 10;
    } while (yv > 0);
    while (yi < 4) {
        yb[yi++] = '0';
    }
    while (yi > 0) {
        sb_putc(&s, yb[--yi]);
    }
    sb_putc(&s, '-');
    sb_putc(&s, (char)('0' + mo / 10));
    sb_putc(&s, (char)('0' + mo % 10));
    sb_putc(&s, '-');
    sb_putc(&s, (char)('0' + d / 10));
    sb_putc(&s, (char)('0' + d % 10));
    sb_putc(&s, ' ');
    int uh = (int)(rem / 60);
    int um = (int)(rem % 60);
    sb_putc(&s, (char)('0' + uh / 10));
    sb_putc(&s, (char)('0' + uh % 10));
    sb_putc(&s, ':');
    sb_putc(&s, (char)('0' + um / 10));
    sb_putc(&s, (char)('0' + um % 10));
    sb_putc(&s, ':');
    sb_putc(&s, (char)('0' + ss / 10));
    sb_putc(&s, (char)('0' + ss % 10));
    return CERTCORE_OK;
}

/* ---- 公開鍵の鍵長 ---- */

static uint32_t int_bits(const uint8_t *v, size_t n) {
    while (n > 0 && v[0] == 0) {
        v++;
        n--;
    }
    if (n == 0) {
        return 0;
    }
    uint32_t bits = (uint32_t)(n - 1) * 8u;
    uint8_t b = v[0];
    while (b != 0) {
        bits++;
        b = (uint8_t)(b >> 1);
    }
    return bits;
}

struct curve_name {
    const char *oid;
    const char *name;
    uint32_t bits;
};
static const struct curve_name CURVES[] = {
    {"1.2.840.10045.3.1.1", "P-192", 192},
    {"1.3.132.0.33", "P-224", 224},
    {"1.2.840.10045.3.1.7", "P-256", 256},
    {"1.3.132.0.34", "P-384", 384},
    {"1.3.132.0.35", "P-521", 521},
    {"1.3.132.0.10", "secp256k1", 256},
};

/* SPKI の中身から鍵長を求める (不明は 0)。 */
static void key_bits_of(certcore_info *info, uint8_t param_tag,
                        const uint8_t *param, size_t param_len,
                        const uint8_t *bits, size_t bits_len) {
    const char *oid = info->key_alg_oid;
    if (strcmp(oid, "1.2.840.113549.1.1.1") == 0 ||
        strcmp(oid, "1.2.840.113549.1.1.10") == 0) {
        /* RSA: BIT STRING の中は SEQUENCE { n, e }。 */
        if (bits_len < 1 || bits[0] != 0) {
            return;
        }
        cur c = {bits + 1, bits_len - 1};
        cur seq;
        if (expect_seq(&c, &seq) != CERTCORE_OK) {
            return;
        }
        uint8_t tag;
        const uint8_t *val;
        size_t val_len;
        if (tlv_read(&seq, &tag, &val, &val_len) != CERTCORE_OK ||
            tag != 0x02) {
            return;
        }
        info->key_bits = int_bits(val, val_len);
    } else if (strcmp(oid, "1.2.840.10045.2.1") == 0) {
        if (param_tag == 0x06 && param != NULL) {
            char coid[CERTCORE_OID_CAP];
            if (oid_format(param, param_len, coid,
                           sizeof(coid)) == CERTCORE_OK) {
                for (size_t i = 0;
                     i < sizeof(CURVES) / sizeof(CURVES[0]); i++) {
                    if (strcmp(CURVES[i].oid, coid) == 0) {
                        info->key_bits = CURVES[i].bits;
                        sb s = {info->key_alg,
                                sizeof(info->key_alg),
                                strlen(info->key_alg), 0};
                        sb_puts(&s, " (");
                        sb_puts(&s, CURVES[i].name);
                        sb_putc(&s, ')');
                        return;
                    }
                }
            }
        }
    } else if (strcmp(oid, "1.2.840.10040.4.1") == 0) {
        /* DSA: params は SEQUENCE { p, q, g }。 */
        if (param_tag == 0x30 && param != NULL) {
            cur c = {param, param_len};
            uint8_t tag;
            const uint8_t *val;
            size_t val_len;
            if (tlv_read(&c, &tag, &val, &val_len) ==
                    CERTCORE_OK &&
                tag == 0x02) {
                info->key_bits = int_bits(val, val_len);
            }
        }
    } else if (strcmp(oid, "1.3.101.112") == 0 ||
               strcmp(oid, "1.3.101.110") == 0) {
        info->key_bits = 256;
    } else if (strcmp(oid, "1.3.101.113") == 0) {
        info->key_bits = 456;
    } else if (strcmp(oid, "1.3.101.111") == 0) {
        info->key_bits = 448;
    } else if (strcmp(oid, "2.16.840.1.101.3.4.3.17") == 0) {
        info->key_bits = 1312 * 8u; /* ML-DSA-44 公開鍵長 */
    } else if (strcmp(oid, "2.16.840.1.101.3.4.3.18") == 0) {
        info->key_bits = 1952 * 8u;
    } else if (strcmp(oid, "2.16.840.1.101.3.4.3.19") == 0) {
        info->key_bits = 2592 * 8u;
    }
}

/* ---- 拡張 (SAN / basicConstraints) ---- */

static void san_format(const uint8_t *v, size_t n,
                       certcore_info *info) {
    cur top = {v, n};
    cur seq;
    if (expect_seq(&top, &seq) != CERTCORE_OK) {
        return;
    }
    sb s = {info->san, sizeof(info->san), 0, 0};
    info->san[0] = '\0';
    int first = 1;
    while (seq.len > 0) {
        uint8_t tag;
        const uint8_t *val;
        size_t val_len;
        if (tlv_read(&seq, &tag, &val, &val_len) != CERTCORE_OK) {
            break;
        }
        if (!first) {
            sb_puts(&s, ", ");
        }
        first = 0;
        if (tag == 0x82 || tag == 0x81 || tag == 0x86) {
            sb_puts(&s, tag == 0x82 ? "DNS:" :
                        tag == 0x81 ? "email:" : "URI:");
            for (size_t i = 0; i < val_len; i++) {
                if (val[i] >= 0x20 && val[i] != 0x7F) {
                    sb_putc(&s, (char)val[i]);
                }
            }
        } else if (tag == 0x87 && val_len == 4) {
            sb_puts(&s, "IP:");
            for (int i = 0; i < 4; i++) {
                if (i > 0) {
                    sb_putc(&s, '.');
                }
                sb_putu(&s, val[i]);
            }
        } else if (tag == 0x87 && val_len == 16) {
            sb_puts(&s, "IP:");
            static const char hexd[] = "0123456789abcdef";
            for (int i = 0; i < 16; i += 2) {
                if (i > 0) {
                    sb_putc(&s, ':');
                }
                sb_putc(&s, hexd[val[i] >> 4]);
                sb_putc(&s, hexd[val[i] & 0xF]);
                sb_putc(&s, hexd[val[i + 1] >> 4]);
                sb_putc(&s, hexd[val[i + 1] & 0xF]);
            }
        } else {
            sb_puts(&s, "other[");
            sb_putu(&s, tag & 0x1F);
            sb_putc(&s, ']');
        }
    }
    sb_finish(&s);
}

static void extensions_parse(cur exts, certcore_info *info) {
    /* [3] の中は SEQUENCE OF Extension。 */
    cur seq;
    if (expect_seq(&exts, &seq) != CERTCORE_OK) {
        return;
    }
    while (seq.len > 0) {
        cur ext;
        if (expect_seq(&seq, &ext) != CERTCORE_OK) {
            return;
        }
        uint8_t tag;
        const uint8_t *val;
        size_t val_len;
        if (tlv_read(&ext, &tag, &val, &val_len) != CERTCORE_OK ||
            tag != 0x06) {
            return;
        }
        char oid[CERTCORE_OID_CAP];
        if (oid_format(val, val_len, oid, sizeof(oid)) !=
            CERTCORE_OK) {
            return;
        }
        /* 任意の critical BOOLEAN を飛ばす。 */
        cur peek = ext;
        if (tlv_read(&peek, &tag, &val, &val_len) ==
                CERTCORE_OK &&
            tag == 0x01) {
            ext = peek;
        }
        if (tlv_read(&ext, &tag, &val, &val_len) != CERTCORE_OK ||
            tag != 0x04) {
            return;
        }
        if (strcmp(oid, "2.5.29.17") == 0) {
            san_format(val, val_len, info);
        } else if (strcmp(oid, "2.5.29.19") == 0) {
            cur top = {val, val_len};
            cur bc;
            info->is_ca = 0;
            if (expect_seq(&top, &bc) == CERTCORE_OK &&
                bc.len > 0) {
                uint8_t btag;
                const uint8_t *bval;
                size_t blen;
                if (tlv_read(&bc, &btag, &bval, &blen) ==
                        CERTCORE_OK &&
                    btag == 0x01 && blen == 1 && bval[0] != 0) {
                    info->is_ca = 1;
                }
            }
        }
    }
}

static int der_looks_like_private_key(const uint8_t *der,
                                      size_t len);

/* ---- 証明書本体 ---- */

static void hex_encode(const uint8_t *v, size_t n, char *out,
                       size_t cap) {
    static const char hexd[] = "0123456789ABCDEF";
    sb s = {out, cap, 0, 0};
    out[0] = '\0';
    for (size_t i = 0; i < n; i++) {
        sb_putc(&s, hexd[v[i] >> 4]);
        sb_putc(&s, hexd[v[i] & 0xF]);
    }
    sb_finish(&s);
}

int certcore_parse_der(const uint8_t *der, size_t len,
                       certcore_info *out) {
    if (der == NULL || out == NULL || len == 0) {
        return CERTCORE_ERR_TRUNCATED;
    }
    if (len > CERTCORE_MAX_INPUT) {
        return CERTCORE_ERR_TOO_LARGE;
    }
    memset(out, 0, sizeof(*out));
    out->is_ca = -1;
    out->version = 1;
    out->der_len = (uint32_t)len;

    cur whole = {der, len};
    int elements = 0;
    int rc = der_walk(whole, 0, &elements);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    if (der_looks_like_private_key(der, len)) {
        return CERTCORE_PRIVATE_KEY;
    }

    cur top = {der, len};
    cur cert;
    rc = expect_seq(&top, &cert);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    if (top.len != 0) {
        return CERTCORE_ERR_STRUCTURE; /* 後ろに余分なデータ */
    }
    cur tbs;
    rc = expect_seq(&cert, &tbs);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    /* 外側の署名アルゴリズムと署名値の存在確認。 */
    {
        cur rest = cert;
        char oid[CERTCORE_OID_CAP];
        uint8_t ptag;
        const uint8_t *param;
        size_t plen;
        rc = alg_oid(&rest, oid, sizeof(oid), &ptag, &param,
                     &plen);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        uint8_t tag;
        const uint8_t *val;
        size_t val_len;
        rc = tlv_read(&rest, &tag, &val, &val_len);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        if (tag != 0x03 || rest.len != 0) {
            return CERTCORE_ERR_STRUCTURE;
        }
    }

    uint8_t tag;
    const uint8_t *val;
    size_t val_len;
    /* 任意の [0] version。 */
    {
        cur peek = tbs;
        if (tlv_read(&peek, &tag, &val, &val_len) ==
                CERTCORE_OK &&
            tag == 0xA0) {
            cur vin = {val, val_len};
            uint8_t itag;
            const uint8_t *ival;
            size_t ilen;
            rc = tlv_read(&vin, &itag, &ival, &ilen);
            if (rc != CERTCORE_OK || itag != 0x02 || ilen != 1 ||
                ival[0] > 2) {
                return CERTCORE_ERR_STRUCTURE;
            }
            out->version = ival[0] + 1;
            tbs = peek;
        }
    }
    /* serial */
    rc = tlv_read(&tbs, &tag, &val, &val_len);
    if (rc != CERTCORE_OK) {
        return rc;
    }
    if (tag != 0x02 || val_len == 0) {
        return CERTCORE_ERR_STRUCTURE;
    }
    {
        const uint8_t *sv = val;
        size_t sn = val_len;
        while (sn > 1 && sv[0] == 0) {
            sv++;
            sn--;
        }
        hex_encode(sv, sn, out->serial, sizeof(out->serial));
    }
    /* signature (tbs 内) */
    {
        uint8_t ptag;
        const uint8_t *param;
        size_t plen;
        rc = alg_oid(&tbs, out->sig_alg_oid,
                     sizeof(out->sig_alg_oid), &ptag, &param,
                     &plen);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        copy_str(out->sig_alg, sizeof(out->sig_alg),
                 oid_lookup(SIG_ALGS,
                            sizeof(SIG_ALGS) / sizeof(SIG_ALGS[0]),
                            out->sig_alg_oid));
    }
    /* issuer */
    rc = dn_format(&tbs, out->issuer, sizeof(out->issuer));
    if (rc != CERTCORE_OK) {
        return rc;
    }
    /* validity */
    {
        cur validity;
        rc = expect_seq(&tbs, &validity);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        rc = tlv_read(&validity, &tag, &val, &val_len);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        rc = time_format(tag, val, val_len, out->not_before,
                         sizeof(out->not_before));
        if (rc != CERTCORE_OK) {
            return rc;
        }
        rc = tlv_read(&validity, &tag, &val, &val_len);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        rc = time_format(tag, val, val_len, out->not_after,
                         sizeof(out->not_after));
        if (rc != CERTCORE_OK) {
            return rc;
        }
    }
    /* subject */
    rc = dn_format(&tbs, out->subject, sizeof(out->subject));
    if (rc != CERTCORE_OK) {
        return rc;
    }
    /* subjectPublicKeyInfo */
    {
        cur spki;
        rc = expect_seq(&tbs, &spki);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        uint8_t ptag;
        const uint8_t *param;
        size_t plen;
        rc = alg_oid(&spki, out->key_alg_oid,
                     sizeof(out->key_alg_oid), &ptag, &param,
                     &plen);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        copy_str(out->key_alg, sizeof(out->key_alg),
                 oid_lookup(KEY_ALGS,
                            sizeof(KEY_ALGS) / sizeof(KEY_ALGS[0]),
                            out->key_alg_oid));
        rc = tlv_read(&spki, &tag, &val, &val_len);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        if (tag != 0x03 || val_len < 1) {
            return CERTCORE_ERR_STRUCTURE;
        }
        key_bits_of(out, ptag, param, plen, val, val_len);
    }
    /* 任意要素: [1]/[2] 一意 ID、[3] 拡張。 */
    while (tbs.len > 0) {
        rc = tlv_read(&tbs, &tag, &val, &val_len);
        if (rc != CERTCORE_OK) {
            return rc;
        }
        if (tag == 0xA3) {
            cur exts = {val, val_len};
            extensions_parse(exts, out);
        } else if (tag != 0x81 && tag != 0x82) {
            return CERTCORE_ERR_STRUCTURE;
        }
    }
    uint8_t digest[32];
    crypto_sha256(der, len, digest);
    hex_encode(digest, sizeof(digest), out->fingerprint,
               sizeof(out->fingerprint));
    return CERTCORE_OK;
}

/* DER 秘密鍵の形だけを見分ける (中身は出さない)。
 * PKCS#8: SEQ { INTEGER 0, AlgorithmIdentifier,
 * OCTET STRING } / SEC1: SEQ { INTEGER 1, OCTET
 * STRING, ... } / PKCS#1: SEQ { INTEGER, INTEGER x8+ }。 */
static int der_looks_like_private_key(const uint8_t *der,
                                      size_t len) {
    cur top = {der, len};
    cur seq;
    if (expect_seq(&top, &seq) != CERTCORE_OK || top.len != 0) {
        return 0;
    }
    uint8_t tag;
    const uint8_t *val;
    size_t val_len;
    if (tlv_read(&seq, &tag, &val, &val_len) != CERTCORE_OK ||
        tag != 0x02 || val_len != 1) {
        return 0;
    }
    int version = val[0];
    if (tlv_read(&seq, &tag, &val, &val_len) != CERTCORE_OK) {
        return 0;
    }
    if (version == 0 && tag == 0x30) {
        /* PKCS#8: 次が OCTET STRING なら秘密鍵。 */
        return tlv_read(&seq, &tag, &val, &val_len) ==
                   CERTCORE_OK &&
               tag == 0x04;
    }
    if (version == 1 && tag == 0x04) {
        return 1; /* SEC1 */
    }
    if (tag == 0x02) {
        /* PKCS#1: INTEGER が続く。 */
        int ints = 2;
        while (seq.len > 0 &&
               tlv_read(&seq, &tag, &val, &val_len) ==
                   CERTCORE_OK &&
               tag == 0x02) {
            ints++;
        }
        return ints >= 9 && seq.len == 0;
    }
    return 0;
}

/* ---- PEM ---- */

static int b64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int starts_with_at(const char *text, size_t len, size_t i,
                          const char *prefix) {
    size_t n = strlen(prefix);
    return i + n <= len && memcmp(text + i, prefix, n) == 0;
}

int certcore_parse_pem(const char *text, size_t len,
                       uint8_t *der_buf, size_t der_cap,
                       certcore_info *out) {
    if (text == NULL || der_buf == NULL || out == NULL) {
        return CERTCORE_ERR_PEM;
    }
    if (len > CERTCORE_MAX_INPUT) {
        return CERTCORE_ERR_TOO_LARGE;
    }
    /* 最初の BEGIN 行を探す。 */
    size_t i = 0;
    int found = 0;
    while (i < len) {
        if ((i == 0 || text[i - 1] == '\n') &&
            starts_with_at(text, len, i, "-----BEGIN ")) {
            found = 1;
            break;
        }
        i++;
    }
    if (!found) {
        return CERTCORE_ERR_PEM;
    }
    i += 11; /* "-----BEGIN " */
    char label[48];
    size_t li = 0;
    while (i < len && text[i] != '-' && text[i] != '\n' &&
           text[i] != '\r') {
        char c = text[i++];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == ' ')) {
            return CERTCORE_ERR_PEM;
        }
        if (li + 1 >= sizeof(label)) {
            return CERTCORE_ERR_PEM_LABEL;
        }
        label[li++] = c;
    }
    label[li] = '\0';
    if (!starts_with_at(text, len, i, "-----")) {
        return CERTCORE_ERR_PEM;
    }
    i += 5;
    /* 秘密鍵は中身に触れず種別だけ返す。 */
    if (strstr(label, "PRIVATE KEY") != NULL) {
        return CERTCORE_PRIVATE_KEY;
    }
    if (strcmp(label, "CERTIFICATE") != 0) {
        return CERTCORE_ERR_PEM_LABEL;
    }
    /* Base64 本体を END 行まで読む。 */
    size_t der_len = 0;
    int acc = 0;
    int acc_bits = 0;
    int padding = 0;
    int saw_end = 0;
    while (i < len) {
        if ((i == 0 || text[i - 1] == '\n') &&
            starts_with_at(text, len, i,
                           "-----END CERTIFICATE-----")) {
            saw_end = 1;
            break;
        }
        char c = text[i++];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            continue;
        }
        if (c == '=') {
            padding++;
            if (padding > 2) {
                return CERTCORE_ERR_PEM;
            }
            continue;
        }
        int v = b64_value(c);
        if (v < 0 || padding > 0) {
            return CERTCORE_ERR_PEM;
        }
        acc = (acc << 6) | v;
        acc_bits += 6;
        if (acc_bits >= 8) {
            acc_bits -= 8;
            if (der_len >= der_cap) {
                return CERTCORE_ERR_TOO_LARGE;
            }
            der_buf[der_len++] =
                (uint8_t)((acc >> acc_bits) & 0xFF);
        }
    }
    if (!saw_end || der_len == 0) {
        return CERTCORE_ERR_PEM;
    }
    /* 末尾の余りビットはゼロでなければならない。 */
    if (acc_bits >= 6 ||
        (acc_bits > 0 && (acc & ((1 << acc_bits) - 1)) != 0)) {
        return CERTCORE_ERR_PEM;
    }
    return certcore_parse_der(der_buf, der_len, out);
}

int certcore_name_is_cert(const char *name) {
    size_t n = strlen(name);
    if (n < 5) {
        return 0;
    }
    const char *ext = name + n - 4;
    return strcmp(ext, ".pem") == 0 || strcmp(ext, ".der") == 0 ||
           strcmp(ext, ".crt") == 0 || strcmp(ext, ".PEM") == 0 ||
           strcmp(ext, ".DER") == 0 || strcmp(ext, ".CRT") == 0;
}

/* ---- ピン一覧 ---- */

/* 1 行が有効なピン行か。host と指紋の範囲を返す。 */
static int pin_line_parse(const char *line, size_t n,
                          size_t *host_len, size_t *fp_off) {
    size_t i = 0;
    while (i < n && line[i] != ' ' && line[i] != '\t') {
        if ((uint8_t)line[i] < 0x21 || (uint8_t)line[i] == 0x7F) {
            return 0;
        }
        i++;
    }
    if (i == 0 || i >= n) {
        return 0;
    }
    *host_len = i;
    while (i < n && (line[i] == ' ' || line[i] == '\t')) {
        i++;
    }
    if (n - i != 64) {
        return 0;
    }
    for (size_t j = i; j < n; j++) {
        char c = line[j];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) {
            return 0;
        }
    }
    *fp_off = i;
    return 1;
}

int certcore_pin_count(const char *text, size_t len) {
    int count = 0;
    size_t i = 0;
    while (i < len) {
        size_t ls = i;
        while (i < len && text[i] != '\n') {
            i++;
        }
        size_t hl, fo;
        if (pin_line_parse(text + ls, i - ls, &hl, &fo)) {
            count++;
        }
        i++; /* 改行を飛ばす (末尾でも安全: ループ条件) */
    }
    return count;
}

int certcore_pin_get(const char *text, size_t len, int index,
                     char *host, size_t host_cap, char *fp,
                     size_t fp_cap) {
    int count = 0;
    size_t i = 0;
    while (i < len) {
        size_t ls = i;
        while (i < len && text[i] != '\n') {
            i++;
        }
        size_t hl, fo;
        if (pin_line_parse(text + ls, i - ls, &hl, &fo)) {
            if (count == index) {
                if (hl + 1 > host_cap || 65 > fp_cap) {
                    return -1;
                }
                memcpy(host, text + ls, hl);
                host[hl] = '\0';
                memcpy(fp, text + ls + fo, 64);
                fp[64] = '\0';
                return 0;
            }
            count++;
        }
        i++;
    }
    return -1;
}

/* 行単位の取り除き共通処理。drop(i, line, n) が真の
 * 行を除いて out へ写す。 */
typedef int (*line_drop_fn)(const char *line, size_t n,
                            const char *arg);

static int remove_lines(const char *text, size_t len,
                        line_drop_fn drop, const char *arg,
                        char *out, size_t out_cap,
                        size_t *out_len) {
    size_t p = 0;
    size_t i = 0;
    int removed = 0;
    while (i < len) {
        size_t ls = i;
        while (i < len && text[i] != '\n') {
            i++;
        }
        size_t line_len = i - ls;
        int has_nl = i < len;
        if (drop(text + ls, line_len, arg)) {
            removed = 1;
        } else {
            size_t need = line_len + (has_nl ? 1 : 0);
            if (p + need >= out_cap) {
                return -2;
            }
            memcpy(out + p, text + ls, line_len);
            p += line_len;
            if (has_nl) {
                out[p++] = '\n';
            }
        }
        i++;
    }
    if (p >= out_cap) {
        return -2;
    }
    out[p] = '\0';
    *out_len = p;
    return removed ? 0 : -1;
}

static int drop_pin_line(const char *line, size_t n,
                         const char *host) {
    size_t hl, fo;
    if (!pin_line_parse(line, n, &hl, &fo)) {
        return 0;
    }
    return strlen(host) == hl && memcmp(line, host, hl) == 0;
}

int certcore_pin_remove(const char *text, size_t len,
                        const char *host, char *out,
                        size_t out_cap, size_t *out_len) {
    return remove_lines(text, len, drop_pin_line, host, out,
                        out_cap, out_len);
}

static int drop_config_line(const char *line, size_t n,
                            const char *key) {
    size_t kl = strlen(key);
    return n > kl && memcmp(line, key, kl) == 0 && line[kl] == '=';
}

int certcore_config_remove_key(const char *text, size_t len,
                               const char *key, char *out,
                               size_t out_cap, size_t *out_len) {
    return remove_lines(text, len, drop_config_line, key, out,
                        out_cap, out_len);
}
