/* PrismOS - 認証アプリの純粋ロジック (totpcore.h 参照)。 */
#include "totpcore.h"

#include "seccore.h"
#include "string.h"
#include "totp.h"

/* ---- コード生成 ---- */

uint32_t totpapp_code(const totpapp_entry *e, uint64_t unix_time) {
    uint32_t period = e->period ? e->period : 30;
    int digits = (e->digits == 8) ? 8 : 6;
    uint64_t counter = unix_time / period;
    if (e->algo != TOTPAPP_ALGO_SHA256) {
        return hotp_code(e->secret, e->secret_len, counter, digits);
    }
    uint8_t msg[8];
    for (int i = 0; i < 8; i++) {
        msg[i] = (uint8_t)(counter >> (56 - i * 8));
    }
    uint8_t mac[32];
    sec_hmac_sha256(e->secret, e->secret_len, msg, 8, mac);
    int off = mac[31] & 0x0F;
    uint32_t bin = ((uint32_t)(mac[off] & 0x7F) << 24) |
                   ((uint32_t)mac[off + 1] << 16) |
                   ((uint32_t)mac[off + 2] << 8) |
                   (uint32_t)mac[off + 3];
    uint32_t mod = 1;
    for (int i = 0; i < digits; i++) {
        mod *= 10u;
    }
    memset(mac, 0, sizeof(mac));
    return bin % mod;
}

uint32_t totpapp_remaining(const totpapp_entry *e,
                           uint64_t unix_time) {
    uint32_t period = e->period ? e->period : 30;
    return period - (uint32_t)(unix_time % period);
}

/* ---- 小さなヘルパー ---- */

static int field_ok(const char *s) {
    for (size_t i = 0; s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F) {
            return 0;
        }
    }
    return 1;
}

static int ci_equal(const char *a, const char *b) {
    while (*a && *b) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static int starts_with_ci(const char *s, const char *prefix) {
    while (*prefix) {
        char x = *s, y = *prefix;
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
        s++;
        prefix++;
    }
    return 1;
}

/* ---- シークレット (Base32) ---- */

int totpapp_secret_parse(const char *text, uint8_t *out,
                         size_t cap) {
    /* まず文字集合と長さを厳密に見る。totp.c の
     * base32_decode は緩い (不正な長さでも切り捨てて
     * 成功する) ので、登録時はここで弾く。 */
    size_t sig = 0; /* 有効文字 (A-Z2-7) の数 */
    int padding = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        char c = text[i];
        if (c == ' ' || c == '-') {
            continue;
        }
        if (c == '=') {
            padding = 1;
            continue;
        }
        if (padding) {
            memset(out, 0, cap);
            return -TOTPAPP_ERR_SECRET_B32;
        }
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '2' && c <= '7')) {
            sig++;
        } else {
            memset(out, 0, cap);
            return -TOTPAPP_ERR_SECRET_B32;
        }
    }
    /* Base32 の有効長 mod 8 は 0,2,4,5,7 のみ。 */
    size_t rem = sig % 8;
    if (sig == 0 || rem == 1 || rem == 3 || rem == 6) {
        memset(out, 0, cap);
        return -TOTPAPP_ERR_SECRET_B32;
    }
    int n = base32_decode(text, out, cap);
    if (n < 0) {
        memset(out, 0, cap);
        return -TOTPAPP_ERR_TOO_LONG;
    }
    if (n < TOTPAPP_SECRET_MIN) {
        memset(out, 0, cap);
        return -TOTPAPP_ERR_SECRET_SHORT;
    }
    return n;
}

static int entry_finish(totpapp_entry *out) {
    if (!field_ok(out->issuer) || !field_ok(out->account)) {
        return TOTPAPP_ERR_FIELD;
    }
    if (out->issuer[0] == '\0' && out->account[0] == '\0') {
        return TOTPAPP_ERR_LABEL;
    }
    if (out->digits != 6 && out->digits != 8) {
        return TOTPAPP_ERR_DIGITS;
    }
    if (out->period < 5 || out->period > 300) {
        return TOTPAPP_ERR_PERIOD;
    }
    return TOTPAPP_OK;
}

int totpapp_entry_manual(const char *issuer, const char *account,
                         const char *secret_b32,
                         totpapp_entry *out) {
    memset(out, 0, sizeof(*out));
    if (strlen(issuer) >= sizeof(out->issuer) ||
        strlen(account) >= sizeof(out->account)) {
        return TOTPAPP_ERR_TOO_LONG;
    }
    memcpy(out->issuer, issuer, strlen(issuer) + 1);
    memcpy(out->account, account, strlen(account) + 1);
    out->digits = 6;
    out->period = 30;
    out->algo = TOTPAPP_ALGO_SHA1;
    int rc = entry_finish(out);
    if (rc != TOTPAPP_OK) {
        memset(out, 0, sizeof(*out));
        return rc;
    }
    int n = totpapp_secret_parse(secret_b32, out->secret,
                                 sizeof(out->secret));
    if (n < 0) {
        memset(out, 0, sizeof(*out));
        return -n;
    }
    out->secret_len = (uint8_t)n;
    return TOTPAPP_OK;
}

/* ---- otpauth URI ---- */

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* [src, src+len) を %デコードして dst へ。plus_space が
 * 真なら '+' を空白にする (secret では使わない)。
 * 成功したら長さ、失敗したら負の理由。 */
static int pct_decode(const char *src, size_t len, char *dst,
                      size_t cap, int plus_space) {
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        char c = src[i];
        if (c == '%') {
            if (i + 2 >= len) return -TOTPAPP_ERR_ENCODING;
            int hi = hex_val(src[i + 1]);
            int lo = hex_val(src[i + 2]);
            if (hi < 0 || lo < 0) return -TOTPAPP_ERR_ENCODING;
            c = (char)(hi * 16 + lo);
            i += 2;
            if (c == '\0') return -TOTPAPP_ERR_ENCODING;
        } else if (c == '+' && plus_space) {
            c = ' ';
        }
        if (o + 1 >= cap) return -TOTPAPP_ERR_TOO_LONG;
        dst[o++] = c;
    }
    dst[o] = '\0';
    return (int)o;
}

static int parse_uint(const char *s, uint32_t *out) {
    if (*s == '\0') return -1;
    uint32_t v = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return -1;
        v = v * 10u + (uint32_t)(*s - '0');
        if (v > 100000u) return -1;
    }
    *out = v;
    return 0;
}

int totpapp_parse_uri(const char *uri, totpapp_entry *out) {
    memset(out, 0, sizeof(*out));
    out->digits = 6;
    out->period = 30;
    out->algo = TOTPAPP_ALGO_SHA1;
    if (!starts_with_ci(uri, "otpauth://")) {
        return TOTPAPP_ERR_SCHEME;
    }
    const char *p = uri + 10;
    /* 種別: 次の '/' まで。 */
    const char *slash = p;
    while (*slash && *slash != '/') slash++;
    if (*slash != '/') {
        return TOTPAPP_ERR_TYPE;
    }
    char type[16];
    if ((size_t)(slash - p) >= sizeof(type)) {
        return TOTPAPP_ERR_TYPE;
    }
    memcpy(type, p, (size_t)(slash - p));
    type[slash - p] = '\0';
    if (!ci_equal(type, "totp")) {
        return TOTPAPP_ERR_TYPE;
    }
    p = slash + 1;
    /* ラベル: '?' まで。 */
    const char *q = p;
    while (*q && *q != '?') q++;
    char label[TOTPAPP_ISSUER_CAP + TOTPAPP_ACCOUNT_CAP + 2];
    int ln = pct_decode(p, (size_t)(q - p), label, sizeof(label),
                        1);
    if (ln < 0) {
        memset(out, 0, sizeof(*out));
        return -ln;
    }
    /* ラベルは「発行者:アカウント」または「アカウント」。 */
    char *colon = NULL;
    for (int i = 0; label[i]; i++) {
        if (label[i] == ':') {
            colon = label + i;
            break;
        }
    }
    const char *label_issuer = "";
    const char *label_account = label;
    if (colon != NULL) {
        *colon = '\0';
        label_issuer = label;
        label_account = colon + 1;
        while (*label_account == ' ') label_account++;
    }
    if (strlen(label_issuer) >= sizeof(out->issuer) ||
        strlen(label_account) >= sizeof(out->account)) {
        memset(out, 0, sizeof(*out));
        return TOTPAPP_ERR_TOO_LONG;
    }
    memcpy(out->issuer, label_issuer, strlen(label_issuer) + 1);
    memcpy(out->account, label_account,
           strlen(label_account) + 1);

    char secret_text[160];
    secret_text[0] = '\0';
    int have_secret = 0;
    if (*q == '?') {
        const char *cur = q + 1;
        while (*cur) {
            const char *amp = cur;
            while (*amp && *amp != '&') amp++;
            const char *eq = cur;
            while (eq < amp && *eq != '=') eq++;
            if (eq < amp) {
                char key[24];
                char val[192];
                int kn = pct_decode(cur, (size_t)(eq - cur), key,
                                    sizeof(key), 0);
                int is_secret = kn >= 0 && ci_equal(key, "secret");
                int vn = pct_decode(eq + 1,
                                    (size_t)(amp - eq - 1), val,
                                    sizeof(val), !is_secret);
                if (kn < 0 || vn < 0) {
                    memset(out, 0, sizeof(*out));
                    memset(secret_text, 0, sizeof(secret_text));
                    return -(kn < 0 ? kn : vn);
                }
                if (is_secret) {
                    if ((size_t)vn >= sizeof(secret_text)) {
                        memset(out, 0, sizeof(*out));
                        memset(secret_text, 0,
                               sizeof(secret_text));
                        return TOTPAPP_ERR_TOO_LONG;
                    }
                    memcpy(secret_text, val, (size_t)vn + 1);
                    have_secret = 1;
                } else if (ci_equal(key, "issuer")) {
                    if ((size_t)vn >= sizeof(out->issuer)) {
                        memset(out, 0, sizeof(*out));
                        memset(secret_text, 0,
                               sizeof(secret_text));
                        return TOTPAPP_ERR_TOO_LONG;
                    }
                    /* issuer パラメータがラベルより優先。 */
                    memcpy(out->issuer, val, (size_t)vn + 1);
                } else if (ci_equal(key, "digits")) {
                    uint32_t v;
                    if (parse_uint(val, &v) != 0 ||
                        (v != 6 && v != 8)) {
                        memset(out, 0, sizeof(*out));
                        memset(secret_text, 0,
                               sizeof(secret_text));
                        return TOTPAPP_ERR_DIGITS;
                    }
                    out->digits = (uint8_t)v;
                } else if (ci_equal(key, "period")) {
                    uint32_t v;
                    if (parse_uint(val, &v) != 0 || v < 5 ||
                        v > 300) {
                        memset(out, 0, sizeof(*out));
                        memset(secret_text, 0,
                               sizeof(secret_text));
                        return TOTPAPP_ERR_PERIOD;
                    }
                    out->period = (uint16_t)v;
                } else if (ci_equal(key, "algorithm")) {
                    if (ci_equal(val, "SHA1")) {
                        out->algo = TOTPAPP_ALGO_SHA1;
                    } else if (ci_equal(val, "SHA256")) {
                        out->algo = TOTPAPP_ALGO_SHA256;
                    } else {
                        memset(out, 0, sizeof(*out));
                        memset(secret_text, 0,
                               sizeof(secret_text));
                        return TOTPAPP_ERR_ALGO;
                    }
                }
                /* 未知のパラメータは無視する。 */
                memset(val, 0, sizeof(val));
            }
            cur = (*amp == '&') ? amp + 1 : amp;
        }
    }
    if (!have_secret || secret_text[0] == '\0') {
        memset(out, 0, sizeof(*out));
        memset(secret_text, 0, sizeof(secret_text));
        return TOTPAPP_ERR_NO_SECRET;
    }
    int rc = entry_finish(out);
    if (rc != TOTPAPP_OK) {
        memset(out, 0, sizeof(*out));
        memset(secret_text, 0, sizeof(secret_text));
        return rc;
    }
    int n = totpapp_secret_parse(secret_text, out->secret,
                                 sizeof(out->secret));
    memset(secret_text, 0, sizeof(secret_text));
    if (n < 0) {
        memset(out, 0, sizeof(*out));
        return -n;
    }
    out->secret_len = (uint8_t)n;
    return TOTPAPP_OK;
}

/* ---- 直列化 ---- */

static size_t cat_str(char *out, size_t cap, size_t p,
                      const char *s) {
    while (*s && p + 1 < cap) {
        out[p++] = *s++;
    }
    return p;
}

static size_t cat_uint(char *out, size_t cap, size_t p,
                       uint32_t v) {
    char rev[12];
    int n = 0;
    if (v == 0) {
        rev[n++] = '0';
    }
    while (v) {
        rev[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    while (n > 0 && p + 1 < cap) {
        out[p++] = rev[--n];
    }
    return p;
}

size_t totpapp_serialize(const totpapp_entry *entries, int count,
                         char *out, size_t cap) {
    size_t p = 0;
    for (int i = 0; i < count; i++) {
        const totpapp_entry *e = &entries[i];
        char b32[112];
        int bn = base32_encode(e->secret, e->secret_len, b32,
                               sizeof(b32));
        if (bn < 0) {
            return 0;
        }
        size_t need = strlen(e->issuer) + strlen(e->account) +
                      (size_t)bn + 24;
        if (p + need + 1 > cap) {
            memset(b32, 0, sizeof(b32));
            return 0;
        }
        p = cat_str(out, cap, p, e->issuer);
        p = cat_str(out, cap, p, "\t");
        p = cat_str(out, cap, p, e->account);
        p = cat_str(out, cap, p, "\t");
        p = cat_str(out, cap, p, b32);
        p = cat_str(out, cap, p, "\t");
        p = cat_uint(out, cap, p, e->digits);
        p = cat_str(out, cap, p, "\t");
        p = cat_uint(out, cap, p, e->period);
        p = cat_str(out, cap, p, "\t");
        p = cat_uint(out, cap, p, e->algo);
        p = cat_str(out, cap, p, "\n");
        memset(b32, 0, sizeof(b32));
    }
    if (p < cap) {
        out[p] = '\0';
    }
    return p;
}

int totpapp_parse(const char *text, size_t len,
                  totpapp_entry *entries, int cap) {
    int count = 0;
    size_t i = 0;
    while (i < len && count < cap) {
        size_t line_start = i;
        while (i < len && text[i] != '\n') i++;
        size_t line_len = i - line_start;
        if (i < len) i++; /* 改行を飛ばす */
        if (line_len == 0) continue;
        char line[384];
        if (line_len >= sizeof(line)) continue;
        memcpy(line, text + line_start, line_len);
        line[line_len] = '\0';
        /* タブで 6 フィールドへ分ける。 */
        char *fields[6];
        int nf = 0;
        fields[nf++] = line;
        for (size_t k = 0; line[k] && nf < 6; k++) {
            if (line[k] == '\t') {
                line[k] = '\0';
                fields[nf++] = line + k + 1;
            }
        }
        if (nf != 6) {
            memset(line, 0, sizeof(line));
            continue;
        }
        totpapp_entry e;
        memset(&e, 0, sizeof(e));
        uint32_t digits, period, algo;
        int ok = strlen(fields[0]) < sizeof(e.issuer) &&
                 strlen(fields[1]) < sizeof(e.account) &&
                 parse_uint(fields[3], &digits) == 0 &&
                 parse_uint(fields[4], &period) == 0 &&
                 parse_uint(fields[5], &algo) == 0 &&
                 algo <= TOTPAPP_ALGO_SHA256;
        if (ok) {
            memcpy(e.issuer, fields[0], strlen(fields[0]) + 1);
            memcpy(e.account, fields[1], strlen(fields[1]) + 1);
            e.digits = (uint8_t)digits;
            e.period = (uint16_t)period;
            e.algo = (uint8_t)algo;
            int n = totpapp_secret_parse(fields[2], e.secret,
                                         sizeof(e.secret));
            ok = n > 0 && entry_finish(&e) == TOTPAPP_OK;
            if (ok) {
                e.secret_len = (uint8_t)n;
                entries[count++] = e;
            }
        }
        memset(&e, 0, sizeof(e));
        memset(line, 0, sizeof(line));
    }
    return count;
}
