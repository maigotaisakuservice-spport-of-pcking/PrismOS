/* PrismOS — 関数グラフの純粋ロジック (84/110)。
 * Q16.16 固定小数点のみ。浮動小数点は使わない。 */
#include "graphcore.h"

#define Q GRAPH_ONE
#define PI_Q GRAPH_PI
#define HALF_PI_Q 102944 /* pi/2 * 65536 */
#define LN2_Q 45426      /* ln2 * 65536 */
#define LN10_Q 150902    /* ln10 * 65536 */

static int32_t q_mul(int32_t a, int32_t b, int *err) {
    int64_t r = (int64_t)a * (int64_t)b / Q;
    if (r > 2147483647LL || r < -2147483647LL - 1) {
        *err = GRAPH_ERR_OVERFLOW;
        return 0;
    }
    return (int32_t)r;
}
static int32_t q_div(int32_t a, int32_t b, int *err) {
    if (b == 0) {
        *err = GRAPH_ERR_DOMAIN;
        return 0;
    }
    int64_t r = (int64_t)a * Q / b;
    if (r > 2147483647LL || r < -2147483647LL - 1) {
        *err = GRAPH_ERR_OVERFLOW;
        return 0;
    }
    return (int32_t)r;
}
static int32_t q_add(int32_t a, int32_t b, int *err) {
    int64_t r = (int64_t)a + b;
    if (r > 2147483647LL || r < -2147483647LL - 1) {
        *err = GRAPH_ERR_OVERFLOW;
        return 0;
    }
    return (int32_t)r;
}

/* sin: [-pi, pi] へ落としてテイラー級数。 */
static int32_t q_sin(int32_t x) {
    int64_t v = x;
    const int64_t two_pi = 2LL * PI_Q;
    v %= two_pi;
    if (v > PI_Q) v -= two_pi;
    if (v < -PI_Q) v += two_pi;
    if (v > HALF_PI_Q) v = PI_Q - v;
    if (v < -HALF_PI_Q) v = -PI_Q - v;
    int32_t t = (int32_t)v;
    int err = 0;
    int32_t t2 = q_mul(t, t, &err);
    int32_t term = t;
    int64_t sum = t;
    for (int k = 1; k <= 6; k++) {
        term = q_mul(term, t2, &err);
        term = (int32_t)(-(int64_t)term / ((2 * k) * (2 * k + 1)));
        sum += term;
    }
    return (int32_t)sum;
}
static int32_t q_cos(int32_t x) {
    return q_sin((int32_t)((int64_t)x + HALF_PI_Q));
}

/* ln: 2 の冪で [1,2) へ寄せ、atanh 級数。x>0 前提。 */
static int32_t q_ln(int32_t x, int *err) {
    if (x <= 0) {
        *err = GRAPH_ERR_DOMAIN;
        return 0;
    }
    int k = 0;
    int64_t m = x;
    while (m >= 2LL * Q) {
        m /= 2;
        k++;
    }
    while (m < Q) {
        m *= 2;
        k--;
    }
    int32_t z = q_div((int32_t)(m - Q), (int32_t)(m + Q), err);
    int32_t z2 = q_mul(z, z, err);
    int32_t term = z;
    int64_t sum = z;
    for (int i = 1; i <= 7; i++) {
        term = q_mul(term, z2, err);
        sum += term / (2 * i + 1);
    }
    return (int32_t)(2 * sum + (int64_t)k * LN2_Q);
}

/* exp: k*ln2 + r へ分けてテイラー級数。 */
static int32_t q_exp(int32_t x, int *err) {
    if (x > 11 * Q) {
        *err = GRAPH_ERR_OVERFLOW;
        return 0;
    }
    if (x < -20 * Q) {
        return 0;
    }
    int k = (int)((int64_t)x / LN2_Q);
    if (x < 0 && (int64_t)x % LN2_Q != 0) {
        k--;
    }
    int32_t r = (int32_t)((int64_t)x - (int64_t)k * LN2_Q);
    int32_t term = Q;
    int64_t sum = Q;
    for (int i = 1; i <= 10; i++) {
        term = q_mul(term, r, err);
        term /= i;
        sum += term;
    }
    int64_t v = sum;
    if (k >= 0) {
        v <<= k;
    } else {
        v >>= -k;
    }
    if (v > 2147483647LL) {
        *err = GRAPH_ERR_OVERFLOW;
        return 0;
    }
    return (int32_t)v;
}

static uint64_t isqrt64(uint64_t v) {
    uint64_t r = 0;
    uint64_t bit = 1ULL << 62;
    while (bit > v) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}
static int32_t q_sqrt(int32_t x, int *err) {
    if (x < 0) {
        *err = GRAPH_ERR_DOMAIN;
        return 0;
    }
    return (int32_t)isqrt64((uint64_t)(uint32_t)x << 16);
}

static int32_t q_atan(int32_t x, int *err);
static int32_t q_asin(int32_t x, int *err) {
    if (x > Q || x < -Q) {
        *err = GRAPH_ERR_DOMAIN;
        return 0;
    }
    if (x == Q) return HALF_PI_Q;
    if (x == -Q) return -HALF_PI_Q;
    int32_t d = q_sqrt(Q - q_mul(x, x, err), err);
    return q_atan(q_div(x, d, err), err);
}
static int32_t q_atan(int32_t x, int *err) {
    int neg = 0;
    int64_t v = x;
    if (v < 0) {
        neg = 1;
        v = -v;
    }
    if (v > Q) {
        int32_t inv = q_div(Q, (int32_t)v, err);
        int32_t r = HALF_PI_Q - q_atan(inv, err);
        return neg ? -r : r;
    }
    int32_t t = (int32_t)v;
    int halvings = 0;
    while (t > Q / 4 && halvings < 4) {
        int32_t d = Q + q_sqrt(Q + q_mul(t, t, err), err);
        t = q_div(t, d, err);
        halvings++;
    }
    int32_t t2 = q_mul(t, t, err);
    int32_t term = t;
    int64_t sum = t;
    for (int i = 1; i <= 6; i++) {
        term = q_mul(term, t2, err);
        int32_t add_t = term / (2 * i + 1);
        sum += (i % 2) ? -add_t : add_t;
    }
    int64_t r = sum << halvings;
    return neg ? -(int32_t)r : (int32_t)r;
}

static int32_t q_pow(int32_t a, int32_t b, int *err) {
    if (b % Q == 0) {
        int n = b / Q;
        if (n == 0) return Q;
        if (a == 0) {
            if (n < 0) {
                *err = GRAPH_ERR_DOMAIN;
                return 0;
            }
            return 0;
        }
        int neg = n < 0;
        if (neg) n = -n;
        if (n > 64) {
            *err = GRAPH_ERR_OVERFLOW;
            return 0;
        }
        int32_t r = Q;
        int32_t base = a;
        while (n > 0) {
            if (n & 1) r = q_mul(r, base, err);
            n >>= 1;
            if (n) base = q_mul(base, base, err);
            if (*err) return 0;
        }
        if (neg) {
            return q_div(Q, r, err);
        }
        return r;
    }
    if (a < 0) {
        *err = GRAPH_ERR_DOMAIN;
        return 0;
    }
    if (a == 0) {
        if (b < 0) {
            *err = GRAPH_ERR_DOMAIN;
            return 0;
        }
        return 0;
    }
    int32_t l = q_ln(a, err);
    if (*err) return 0;
    return q_exp(q_mul(b, l, err), err);
}

/* ---- 式パーサ (再帰下降) ---- */

typedef struct {
    const char *p;
    int32_t x;
    int err;
    int depth;
} parser;

static int32_t parse_expr(parser *ps);

static void skip_ws(parser *ps) {
    while (*ps->p == ' ' || *ps->p == '\t') {
        ps->p++;
    }
}

static int match_word(parser *ps, const char *w) {
    const char *p = ps->p;
    while (*w != '\0') {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != *w) return 0;
        p++;
        w++;
    }
    char c = *p;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
        return 0;
    }
    ps->p = p;
    return 1;
}

static int32_t apply_func(parser *ps, int fn, int32_t v) {
    int err = 0;
    int32_t r = 0;
    switch (fn) {
    case 0: r = q_sin(v); break;
    case 1: r = q_cos(v); break;
    case 2: {
        int32_t c = q_cos(v);
        if (c > -64 && c < 64) {
            err = GRAPH_ERR_DOMAIN;
        } else {
            r = q_div(q_sin(v), c, &err);
        }
        break;
    }
    case 3: r = q_asin(v, &err); break;
    case 4: r = HALF_PI_Q - q_asin(v, &err); break;
    case 5: r = q_atan(v, &err); break;
    case 6: r = q_div(q_ln(v, &err), LN10_Q, &err); break;
    case 7: r = q_ln(v, &err); break;
    case 8: r = q_sqrt(v, &err); break;
    case 9: r = q_exp(v, &err); break;
    case 10: r = v < 0 ? -v : v; break;
    default: err = GRAPH_ERR_SYNTAX; break;
    }
    if (err && !ps->err) {
        ps->err = err;
    }
    return r;
}

static const char *const FUNC_NAMES[] = {
    "sin", "cos", "tan", "asin", "acos", "atan",
    "log", "ln",  "sqrt", "exp", "abs"
};

static int32_t parse_primary(parser *ps) {
    skip_ws(ps);
    if (ps->err) return 0;
    char c = *ps->p;
    if (c == '(') {
        ps->p++;
        if (++ps->depth > 32) {
            ps->err = GRAPH_ERR_SYNTAX;
            return 0;
        }
        int32_t v = parse_expr(ps);
        ps->depth--;
        skip_ws(ps);
        if (*ps->p != ')') {
            ps->err = GRAPH_ERR_SYNTAX;
            return 0;
        }
        ps->p++;
        return v;
    }
    if ((c >= '0' && c <= '9') || c == '.') {
        int64_t ip = 0;
        int digits = 0;
        while (*ps->p >= '0' && *ps->p <= '9') {
            ip = ip * 10 + (*ps->p - '0');
            if (ip > 32767) {
                ps->err = GRAPH_ERR_OVERFLOW;
                return 0;
            }
            ps->p++;
            digits++;
        }
        int64_t frac = 0;
        int64_t scale = 1;
        if (*ps->p == '.') {
            ps->p++;
            while (*ps->p >= '0' && *ps->p <= '9') {
                if (scale <= 100000) {
                    frac = frac * 10 + (*ps->p - '0');
                    scale *= 10;
                }
                ps->p++;
                digits++;
            }
        }
        if (digits == 0) {
            ps->err = GRAPH_ERR_SYNTAX;
            return 0;
        }
        return (int32_t)(ip * Q + frac * Q / scale);
    }
    if (c == 'x' || c == 'X') {
        ps->p++;
        return ps->x;
    }
    for (int i = 0; i < 11; i++) {
        const char *save = ps->p;
        if (match_word(ps, FUNC_NAMES[i])) {
            skip_ws(ps);
            if (*ps->p != '(') {
                ps->err = GRAPH_ERR_SYNTAX;
                return 0;
            }
            ps->p++;
            if (++ps->depth > 32) {
                ps->err = GRAPH_ERR_SYNTAX;
                return 0;
            }
            int32_t v = parse_expr(ps);
            ps->depth--;
            skip_ws(ps);
            if (*ps->p != ')') {
                ps->err = GRAPH_ERR_SYNTAX;
                return 0;
            }
            ps->p++;
            if (ps->err) return 0;
            return apply_func(ps, i, v);
        }
        ps->p = save;
    }
    if (match_word(ps, "pi")) {
        return PI_Q;
    }
    if (match_word(ps, "e")) {
        return GRAPH_E;
    }
    ps->err = GRAPH_ERR_SYNTAX;
    return 0;
}

static int32_t parse_unary(parser *ps);

static int32_t parse_power(parser *ps) {
    int32_t base = parse_primary(ps);
    if (ps->err) return 0;
    skip_ws(ps);
    if (*ps->p == '^') {
        ps->p++;
        int32_t ex = parse_unary(ps); /* 右結合 */
        if (ps->err) return 0;
        int err = 0;
        int32_t r = q_pow(base, ex, &err);
        if (err) ps->err = err;
        return r;
    }
    return base;
}

static int32_t parse_unary(parser *ps) {
    skip_ws(ps);
    if (*ps->p == '-') {
        ps->p++;
        if (++ps->depth > 32) {
            ps->err = GRAPH_ERR_SYNTAX;
            return 0;
        }
        int32_t v = parse_unary(ps);
        ps->depth--;
        return -v;
    }
    if (*ps->p == '+') {
        ps->p++;
        return parse_unary(ps);
    }
    return parse_power(ps);
}

static int32_t parse_term(parser *ps) {
    int32_t v = parse_unary(ps);
    for (;;) {
        if (ps->err) return 0;
        skip_ws(ps);
        char c = *ps->p;
        if (c != '*' && c != '/') {
            return v;
        }
        ps->p++;
        int32_t w = parse_unary(ps);
        if (ps->err) return 0;
        int err = 0;
        v = (c == '*') ? q_mul(v, w, &err) : q_div(v, w, &err);
        if (err) {
            ps->err = err;
            return 0;
        }
    }
}

static int32_t parse_expr(parser *ps) {
    int32_t v = parse_term(ps);
    for (;;) {
        if (ps->err) return 0;
        skip_ws(ps);
        char c = *ps->p;
        if (c != '+' && c != '-') {
            return v;
        }
        ps->p++;
        int32_t w = parse_term(ps);
        if (ps->err) return 0;
        int err = 0;
        v = q_add(v, c == '+' ? w : -w, &err);
        if (err) {
            ps->err = err;
            return 0;
        }
    }
}

int graph_eval(const char *expr, int32_t x, int32_t *out) {
    parser ps;
    ps.p = expr;
    ps.x = x;
    ps.err = 0;
    ps.depth = 0;
    skip_ws(&ps);
    if (*ps.p == '\0') {
        return GRAPH_ERR_SYNTAX;
    }
    int32_t v = parse_expr(&ps);
    if (ps.err) {
        return ps.err;
    }
    skip_ws(&ps);
    if (*ps.p != '\0') {
        return GRAPH_ERR_SYNTAX;
    }
    *out = v;
    return GRAPH_OK;
}

int graph_check(const char *expr) {
    int32_t v;
    return graph_eval(expr, Q, &v);
}

int graph_format(int32_t v, char *buf, size_t cap) {
    char tmp[32];
    int i = 0;
    uint32_t u;
    if (v < 0) {
        tmp[i++] = '-';
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    uint32_t ip = u >> 16;
    uint32_t frac = u & 0xFFFFu;
    uint32_t f4 = (frac * 10000u + 32768u) >> 16;
    if (f4 >= 10000u) {
        f4 = 0;
        ip++;
    }
    char rev[16];
    int r = 0;
    if (ip == 0) {
        rev[r++] = '0';
    }
    while (ip > 0) {
        rev[r++] = (char)('0' + (int)(ip % 10u));
        ip /= 10u;
    }
    while (r > 0) {
        tmp[i++] = rev[--r];
    }
    if (f4 > 0) {
        char fd[5];
        fd[0] = (char)('0' + (int)(f4 / 1000u));
        fd[1] = (char)('0' + (int)(f4 / 100u % 10u));
        fd[2] = (char)('0' + (int)(f4 / 10u % 10u));
        fd[3] = (char)('0' + (int)(f4 % 10u));
        fd[4] = '\0';
        int last = 3;
        while (last > 0 && fd[last] == '0') {
            fd[last--] = '\0';
        }
        tmp[i++] = '.';
        for (int k = 0; fd[k] != '\0'; k++) {
            tmp[i++] = fd[k];
        }
    }
    tmp[i] = '\0';
    size_t n = 0;
    while (tmp[n] != '\0' && n + 1 < cap) {
        buf[n] = tmp[n];
        n++;
    }
    if (cap > 0) {
        buf[n] = '\0';
    }
    return (int)n;
}

int graph_parse_number(const char *s, int32_t *out) {
    parser ps;
    ps.p = s;
    ps.x = 0;
    ps.err = 0;
    ps.depth = 0;
    skip_ws(&ps);
    int neg = 0;
    if (*ps.p == '-') {
        neg = 1;
        ps.p++;
    } else if (*ps.p == '+') {
        ps.p++;
    }
    int32_t v = parse_primary(&ps);
    if (ps.err) return 0;
    skip_ws(&ps);
    if (*ps.p != '\0') return 0;
    *out = neg ? -v : v;
    return 1;
}
