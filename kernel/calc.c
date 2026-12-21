/* PrismOS — 電卓の純粋ロジック (kernel/calc.h 参照) */
#include "calc.h"

/* ---- 128 ビット補助 (64 ビット同士の積と割り算) ----
 * 浮動小数点も __int128 も使わない (ゲストは
 * libgcc なしでリンクするため)。積は 32 ビット
 * limb の筆算、割り算はビット単位の長除法。 */

typedef struct {
    uint64_t hi;
    uint64_t lo;
} u128;

/* a * b を 128 ビットで返す。 */
static u128 mul_u64(uint64_t a, uint64_t b) {
    uint64_t a0 = a & 0xFFFFFFFFu;
    uint64_t a1 = a >> 32;
    uint64_t b0 = b & 0xFFFFFFFFu;
    uint64_t b1 = b >> 32;
    uint64_t p00 = a0 * b0;
    uint64_t p01 = a0 * b1;
    uint64_t p10 = a1 * b0;
    uint64_t p11 = a1 * b1;
    /* 中間項を 32 ビットずらして足す。桁上がりを
     * 取りこぼさないよう順に積む。 */
    uint64_t mid = p01 + (p00 >> 32);
    uint64_t carry = mid < p01 ? (1ULL << 32) : 0;
    mid += p10;
    if (mid < p10) {
        carry += (1ULL << 32);
    }
    u128 r;
    r.lo = (mid << 32) | (p00 & 0xFFFFFFFFu);
    r.hi = p11 + (mid >> 32) + carry;
    return r;
}

/* 128 ビットを 64 ビットで割り、商 (128 ビット) と
 * 余りを返す。d != 0 が前提。32 ビット limb ごとの
 * 長除法 (余りは常に d 未満に保たれる)。 */
static u128 div_u128_u64(u128 n, uint64_t d, uint64_t *rem) {
    /* ビット単位の長除法 (128 回)。電卓の速度では
     * 十分で、桁あふれの心配がない。 */
    u128 quot;
    quot.hi = 0;
    quot.lo = 0;
    uint64_t r = 0;
    for (int i = 127; i >= 0; i--) {
        uint64_t bit;
        if (i >= 64) {
            bit = (n.hi >> (i - 64)) & 1u;
        } else {
            bit = (n.lo >> i) & 1u;
        }
        /* r = r * 2 + bit。r < d <= CALC_MAX < 2^63
         * なので r * 2 + 1 は 64 ビットに収まる。 */
        r = (r << 1) | bit;
        if (r >= d) {
            r -= d;
            if (i >= 64) {
                quot.hi |= 1ULL << (i - 64);
            } else {
                quot.lo |= 1ULL << i;
            }
        }
    }
    if (rem != NULL) {
        *rem = r;
    }
    return quot;
}

static uint64_t abs64(int64_t v) {
    return v < 0 ? (uint64_t)(-(v + 1)) + 1u : (uint64_t)v;
}

/* 絶対値と符号から値を組み立てる。範囲外は
 * CALC_ERR_OVERFLOW。 */
static int make_value(uint64_t mag, int neg, int64_t *out) {
    if (mag > (uint64_t)CALC_MAX) {
        return CALC_ERR_OVERFLOW;
    }
    *out = neg ? -(int64_t)mag : (int64_t)mag;
    return CALC_OK;
}

int calc_add(int64_t a, int64_t b, int64_t *out) {
    /* |a|, |b| <= CALC_MAX < 2^63 / 2 なので
     * 和は int64 に収まる。 */
    int64_t r = a + b;
    if (r > CALC_MAX || r < -CALC_MAX) {
        return CALC_ERR_OVERFLOW;
    }
    *out = r;
    return CALC_OK;
}

int calc_sub(int64_t a, int64_t b, int64_t *out) {
    return calc_add(a, -b, out);
}

int calc_mul(int64_t a, int64_t b, int64_t *out) {
    int neg = (a < 0) != (b < 0);
    u128 p = mul_u64(abs64(a), abs64(b));
    /* 倍率で割って戻す。四捨五入は余りで判定。 */
    uint64_t rem = 0;
    u128 q = div_u128_u64(p, (uint64_t)CALC_SCALE, &rem);
    if (rem * 2 >= (uint64_t)CALC_SCALE) {
        q.lo += 1;
        if (q.lo == 0) {
            q.hi += 1;
        }
    }
    if (q.hi != 0) {
        return CALC_ERR_OVERFLOW;
    }
    return make_value(q.lo, neg, out);
}

int calc_div(int64_t a, int64_t b, int64_t *out) {
    if (b == 0) {
        return CALC_ERR_DIV0;
    }
    int neg = (a < 0) != (b < 0);
    /* a に倍率を掛けてから割る。 */
    u128 n = mul_u64(abs64(a), (uint64_t)CALC_SCALE);
    uint64_t rem = 0;
    u128 q = div_u128_u64(n, abs64(b), &rem);
    if (rem * 2 >= abs64(b)) {
        q.lo += 1;
        if (q.lo == 0) {
            q.hi += 1;
        }
    }
    if (q.hi != 0) {
        return CALC_ERR_OVERFLOW;
    }
    return make_value(q.lo, neg, out);
}

int calc_sqrt(int64_t a, int64_t *out) {
    if (a < 0) {
        return CALC_ERR_DOMAIN;
    }
    /* sqrt(a / SCALE) * SCALE = sqrt(a * SCALE)。
     * a * SCALE は 128 ビットで持ち、整数平方根を
     * 二分探索で求める (上限は sqrt(CALC_MAX *
     * SCALE) < 2^40)。最後に四捨五入する。 */
    u128 n = mul_u64((uint64_t)a, (uint64_t)CALC_SCALE);
    uint64_t lo = 0;
    uint64_t hi = 1ULL << 40;
    while (lo + 1 < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        u128 sq = mul_u64(mid, mid);
        if (sq.hi < n.hi ||
            (sq.hi == n.hi && sq.lo <= n.lo)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    /* (lo + 0.5)^2 <= n なら切り上げる。
     * (2*lo + 1)^2 <= 4n と等価。 */
    u128 lhs = mul_u64(2 * lo + 1, 2 * lo + 1);
    u128 rhs;
    rhs.hi = (n.hi << 2) | (n.lo >> 62);
    rhs.lo = n.lo << 2;
    if (lhs.hi < rhs.hi ||
        (lhs.hi == rhs.hi && lhs.lo <= rhs.lo)) {
        lo += 1;
    }
    return make_value(lo, 0, out);
}

int calc_format(int64_t value, char *buf, size_t cap) {
    if (cap < 24) {
        return -1;
    }
    int p = 0;
    uint64_t mag = abs64(value);
    if (value < 0) {
        buf[p++] = '-';
    }
    uint64_t ip = mag / (uint64_t)CALC_SCALE;
    uint64_t fp = mag % (uint64_t)CALC_SCALE;
    char rev[20];
    int n = 0;
    if (ip == 0) {
        rev[n++] = '0';
    }
    while (ip > 0) {
        rev[n++] = (char)('0' + (int)(ip % 10u));
        ip /= 10u;
    }
    while (n > 0) {
        buf[p++] = rev[--n];
    }
    if (fp != 0) {
        buf[p++] = '.';
        char frac[6];
        for (int i = 5; i >= 0; i--) {
            frac[i] = (char)('0' + (int)(fp % 10u));
            fp /= 10u;
        }
        int last = 5;
        while (last > 0 && frac[last] == '0') {
            last--;
        }
        for (int i = 0; i <= last; i++) {
            buf[p++] = frac[i];
        }
    }
    buf[p] = '\0';
    return p;
}

/* ---- 式の評価 (再帰下降) ---- */

typedef struct {
    const char *s;
    int err;
    int depth;
} parser;

static int64_t parse_expr(parser *p);

static void skip_ws(parser *p) {
    while (*p->s == ' ' || *p->s == '\t') {
        p->s++;
    }
}

static int eat(parser *p, char c) {
    skip_ws(p);
    if (*p->s == c) {
        p->s++;
        return 1;
    }
    return 0;
}

/* 数値リテラル。小数部は 6 桁まで保持し、7 桁目で
 * 四捨五入する。 */
static int64_t parse_number(parser *p) {
    uint64_t ip = 0;
    int digits = 0;
    while (*p->s >= '0' && *p->s <= '9') {
        ip = ip * 10u + (uint64_t)(*p->s - '0');
        digits++;
        p->s++;
        if (ip > 999999999999ULL) {
            p->err = CALC_ERR_OVERFLOW;
            return 0;
        }
    }
    uint64_t fp = 0;
    int fdigits = 0;
    int round_up = 0;
    if (*p->s == '.') {
        p->s++;
        while (*p->s >= '0' && *p->s <= '9') {
            if (fdigits < 6) {
                fp = fp * 10u + (uint64_t)(*p->s - '0');
                fdigits++;
            } else if (fdigits == 6 && *p->s >= '5') {
                round_up = 1;
                fdigits++;
            } else {
                fdigits++;
            }
            digits++;
            p->s++;
        }
    }
    if (digits == 0) {
        p->err = CALC_ERR_SYNTAX;
        return 0;
    }
    while (fdigits < 6) {
        fp *= 10u;
        fdigits++;
    }
    uint64_t mag = ip * (uint64_t)CALC_SCALE + fp +
                   (round_up ? 1u : 0u);
    int64_t v = 0;
    int rc = make_value(mag, 0, &v);
    if (rc != CALC_OK) {
        p->err = rc;
        return 0;
    }
    return v;
}

static int word_eq(const char *s, const char *word, int len) {
    for (int i = 0; i < len; i++) {
        if (s[i] != word[i]) {
            return 0;
        }
    }
    return 1;
}

static int64_t parse_primary(parser *p) {
    skip_ws(p);
    char c = *p->s;
    if (c == '(') {
        p->s++;
        int64_t v = parse_expr(p);
        if (p->err == CALC_OK && !eat(p, ')')) {
            p->err = CALC_ERR_SYNTAX;
        }
        return v;
    }
    if ((c >= '0' && c <= '9') || c == '.') {
        return parse_number(p);
    }
    /* 定数と関数。長い名前から先に見る。 */
    if (word_eq(p->s, "sqrt", 4)) {
        p->s += 4;
        if (!eat(p, '(')) {
            p->err = CALC_ERR_SYNTAX;
            return 0;
        }
        int64_t v = parse_expr(p);
        if (p->err == CALC_OK && !eat(p, ')')) {
            p->err = CALC_ERR_SYNTAX;
            return 0;
        }
        if (p->err != CALC_OK) {
            return 0;
        }
        int64_t r = 0;
        p->err = calc_sqrt(v, &r);
        return r;
    }
    if (word_eq(p->s, "inv", 3)) {
        p->s += 3;
        if (!eat(p, '(')) {
            p->err = CALC_ERR_SYNTAX;
            return 0;
        }
        int64_t v = parse_expr(p);
        if (p->err == CALC_OK && !eat(p, ')')) {
            p->err = CALC_ERR_SYNTAX;
            return 0;
        }
        if (p->err != CALC_OK) {
            return 0;
        }
        int64_t r = 0;
        p->err = calc_div(CALC_SCALE, v, &r);
        return r;
    }
    if (word_eq(p->s, "sq", 2)) {
        p->s += 2;
        if (!eat(p, '(')) {
            p->err = CALC_ERR_SYNTAX;
            return 0;
        }
        int64_t v = parse_expr(p);
        if (p->err == CALC_OK && !eat(p, ')')) {
            p->err = CALC_ERR_SYNTAX;
            return 0;
        }
        if (p->err != CALC_OK) {
            return 0;
        }
        int64_t r = 0;
        p->err = calc_mul(v, v, &r);
        return r;
    }
    if (word_eq(p->s, "pi", 2)) {
        p->s += 2;
        return 3141593LL; /* 3.141593 (6 桁で四捨五入) */
    }
    if (c == 'e') {
        p->s++;
        return 2718282LL; /* 2.718282 */
    }
    p->err = CALC_ERR_SYNTAX;
    return 0;
}

static int64_t parse_postfix(parser *p) {
    int64_t v = parse_primary(p);
    for (;;) {
        if (p->err != CALC_OK) {
            return 0;
        }
        skip_ws(p);
        if (*p->s == '%') {
            p->s++;
            int64_t r = 0;
            p->err = calc_div(v, 100LL * CALC_SCALE, &r);
            v = r;
        } else if (p->s[0] == '^' && p->s[1] == '2') {
            p->s += 2;
            int64_t r = 0;
            p->err = calc_mul(v, v, &r);
            v = r;
        } else {
            return v;
        }
    }
}

static int64_t parse_factor(parser *p) {
    if (++p->depth > 64) {
        p->err = CALC_ERR_SYNTAX;
        return 0;
    }
    skip_ws(p);
    int64_t v;
    if (*p->s == '-') {
        p->s++;
        v = -parse_factor(p);
    } else if (*p->s == '+') {
        p->s++;
        v = parse_factor(p);
    } else {
        v = parse_postfix(p);
    }
    p->depth--;
    return v;
}

static int64_t parse_term(parser *p) {
    int64_t v = parse_factor(p);
    for (;;) {
        if (p->err != CALC_OK) {
            return 0;
        }
        skip_ws(p);
        char c = *p->s;
        if (c != '*' && c != '/') {
            return v;
        }
        p->s++;
        int64_t rhs = parse_factor(p);
        if (p->err != CALC_OK) {
            return 0;
        }
        int64_t r = 0;
        p->err = c == '*' ? calc_mul(v, rhs, &r)
                          : calc_div(v, rhs, &r);
        v = r;
    }
}

static int64_t parse_expr(parser *p) {
    int64_t v = parse_term(p);
    for (;;) {
        if (p->err != CALC_OK) {
            return 0;
        }
        skip_ws(p);
        char c = *p->s;
        if (c != '+' && c != '-') {
            return v;
        }
        p->s++;
        int64_t rhs = parse_term(p);
        if (p->err != CALC_OK) {
            return 0;
        }
        int64_t r = 0;
        p->err = c == '+' ? calc_add(v, rhs, &r)
                          : calc_sub(v, rhs, &r);
        v = r;
    }
}

int calc_eval(const char *expr, int64_t *out) {
    if (expr == NULL || out == NULL) {
        return CALC_ERR_SYNTAX;
    }
    parser p;
    p.s = expr;
    p.err = CALC_OK;
    p.depth = 0;
    int64_t v = parse_expr(&p);
    if (p.err != CALC_OK) {
        return p.err;
    }
    skip_ws(&p);
    if (*p.s != '\0') {
        return CALC_ERR_SYNTAX;
    }
    *out = v;
    return CALC_OK;
}
