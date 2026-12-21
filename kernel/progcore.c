/* PrismOS — プログラミング学習の純粋ロジック (実装) */
#include "progcore.h"

static const prog_lesson LESSONS[PROG_LESSONS] = {
    {"Hello", "はじめの一歩",
     "Print the word hello", "hello と表示しよう",
     "print \"hello\"\n", "hello\n"},
    {"Variables", "変数",
     "Let x be 7, then print x + 5", "x に 7 を入れて x + 5 を表示",
     "let x = 7\nprint x\n", "12\n"},
    {"Arithmetic", "計算",
     "Print (3 + 4) * 2 - 1", "(3 + 4) * 2 - 1 を表示",
     "print 3 + 4\n", "13\n"},
    {"Repeat", "くり返し",
     "Print 1, 2, 3 using repeat and a variable",
     "repeat と変数で 1, 2, 3 を表示",
     "let i = 1\nrepeat 3\nprint i\nlet i = i + 1\nend\n",
     "1\n2\n3\n"},
    {"Branch", "条件分岐",
     "If x is over 10 print big, else print small (x = 20)",
     "x が 10 より大きければ big、そうでなければ small (x = 20)",
     "let x = 20\nif x > 10\nprint \"big\"\nelse\nprint \"small\"\nend\n",
     "big\n"},
    {"Sum loop", "合計",
     "Print the sum of 1 to 10", "1 から 10 までの合計を表示",
     "let s = 0\nlet i = 1\nrepeat 10\nlet s = s + i\nlet i = i + 1\nend\nprint s\n",
     "55\n"},
};

const prog_lesson *prog_lesson_get(int index) {
    if (index < 0 || index >= PROG_LESSONS) {
        index = 0;
    }
    return &LESSONS[index];
}

int prog_lesson_count(void) {
    return PROG_LESSONS;
}

/* ---- インタプリタ ---- */

#define PROG_VARS 32
#define PROG_LINES 128
#define PROG_STEPS 100000

typedef struct {
    char name[16];
    int64_t value;
} prog_var;

typedef struct {
    const char *lines[PROG_LINES];
    int line_len[PROG_LINES];
    int nlines;
    prog_var vars[PROG_VARS];
    int nvars;
    char *out;
    size_t out_cap;
    size_t out_len;
    char *err;
    size_t err_cap;
    int steps;
    int failed;
} prog_ctx;

static int str_len_n(const char *s, int max) {
    int n = 0;
    while (n < max && s[n] != '\0') n++;
    return n;
}

static void set_err(prog_ctx *ctx, int line, const char *msg) {
    if (ctx->failed) return;
    ctx->failed = 1;
    if (ctx->err == NULL || ctx->err_cap == 0) return;
    size_t p = 0;
    const char *pre = "line ";
    while (*pre != '\0' && p + 1 < ctx->err_cap) {
        ctx->err[p++] = *pre++;
    }
    char tmp[12];
    int t = 0;
    int v = line + 1;
    if (v == 0) tmp[t++] = '0';
    while (v > 0) {
        tmp[t++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (t > 0 && p + 1 < ctx->err_cap) {
        ctx->err[p++] = tmp[--t];
    }
    if (p + 1 < ctx->err_cap) ctx->err[p++] = ':';
    if (p + 1 < ctx->err_cap) ctx->err[p++] = ' ';
    while (*msg != '\0' && p + 1 < ctx->err_cap) {
        ctx->err[p++] = *msg++;
    }
    ctx->err[p] = '\0';
}

static void out_append(prog_ctx *ctx, const char *s, int n) {
    for (int i = 0; i < n; i++) {
        if (ctx->out_len + 1 < ctx->out_cap) {
            ctx->out[ctx->out_len++] = s[i];
        }
    }
    if (ctx->out_cap > 0) {
        ctx->out[ctx->out_len] = '\0';
    }
}

static void out_int(prog_ctx *ctx, int64_t v) {
    char tmp[24];
    int t = 0;
    if (v == 0) {
        out_append(ctx, "0\n", 2);
        return;
    }
    int neg = v < 0;
    uint64_t u = neg ? (uint64_t)(-(v + 1)) + 1 : (uint64_t)v;
    while (u > 0) {
        tmp[t++] = (char)('0' + (int)(u % 10));
        u /= 10;
    }
    if (neg) out_append(ctx, "-", 1);
    while (t > 0) {
        char c = tmp[--t];
        out_append(ctx, &c, 1);
    }
    out_append(ctx, "\n", 1);
}

typedef struct {
    const char *p;
    const char *end;
    prog_ctx *ctx;
    int line;
} prog_parser;

static void skip_ws(prog_parser *ps) {
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t')) {
        ps->p++;
    }
}

static int64_t parse_expr(prog_parser *ps);

static int64_t var_get(prog_parser *ps, const char *name, int n) {
    prog_ctx *ctx = ps->ctx;
    for (int i = 0; i < ctx->nvars; i++) {
        if (str_len_n(ctx->vars[i].name, 16) == n) {
            int same = 1;
            for (int j = 0; j < n; j++) {
                if (ctx->vars[i].name[j] != name[j]) same = 0;
            }
            if (same) return ctx->vars[i].value;
        }
    }
    set_err(ctx, ps->line, "unknown variable");
    return 0;
}

static void var_set(prog_ctx *ctx, const char *name, int n,
                    int64_t value, int line) {
    if (n >= 16) n = 15;
    for (int i = 0; i < ctx->nvars; i++) {
        if (str_len_n(ctx->vars[i].name, 16) == n) {
            int same = 1;
            for (int j = 0; j < n; j++) {
                if (ctx->vars[i].name[j] != name[j]) same = 0;
            }
            if (same) {
                ctx->vars[i].value = value;
                return;
            }
        }
    }
    if (ctx->nvars >= PROG_VARS) {
        set_err(ctx, line, "too many variables");
        return;
    }
    prog_var *v = &ctx->vars[ctx->nvars++];
    for (int j = 0; j < n; j++) v->name[j] = name[j];
    v->name[n] = '\0';
    v->value = value;
}

static int is_alpha(int c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           c == '_';
}
static int is_alnum(int c) {
    return is_alpha(c) || (c >= '0' && c <= '9');
}

static int64_t parse_factor(prog_parser *ps) {
    skip_ws(ps);
    if (ps->p >= ps->end) {
        set_err(ps->ctx, ps->line, "missing value");
        return 0;
    }
    char c = *ps->p;
    if (c == '-') {
        ps->p++;
        return -parse_factor(ps);
    }
    if (c == '(') {
        ps->p++;
        int64_t v = parse_expr(ps);
        skip_ws(ps);
        if (ps->p < ps->end && *ps->p == ')') {
            ps->p++;
        } else {
            set_err(ps->ctx, ps->line, "missing )");
        }
        return v;
    }
    if (c >= '0' && c <= '9') {
        int64_t v = 0;
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') {
            v = v * 10 + (*ps->p - '0');
            ps->p++;
        }
        return v;
    }
    if (is_alpha((uint8_t)c)) {
        const char *start = ps->p;
        while (ps->p < ps->end && is_alnum((uint8_t)*ps->p)) {
            ps->p++;
        }
        return var_get(ps, start, (int)(ps->p - start));
    }
    set_err(ps->ctx, ps->line, "unexpected character");
    ps->p++;
    return 0;
}

static int64_t parse_term(prog_parser *ps) {
    int64_t v = parse_factor(ps);
    for (;;) {
        skip_ws(ps);
        if (ps->p >= ps->end) return v;
        char c = *ps->p;
        if (c != '*' && c != '/' && c != '%') return v;
        ps->p++;
        int64_t r = parse_factor(ps);
        if (c == '*') {
            v = v * r;
        } else {
            if (r == 0) {
                set_err(ps->ctx, ps->line, "division by zero");
                return 0;
            }
            v = (c == '/') ? v / r : v % r;
        }
    }
}

static int64_t parse_expr(prog_parser *ps) {
    int64_t v = parse_term(ps);
    for (;;) {
        skip_ws(ps);
        if (ps->p >= ps->end) return v;
        char c = *ps->p;
        if (c != '+' && c != '-') return v;
        ps->p++;
        int64_t r = parse_term(ps);
        v = (c == '+') ? v + r : v - r;
    }
}

/* 行頭キーワード判定。残りへのポインタを返す (無ければ NULL)。 */
static const char *line_keyword(const char *p, const char *end,
                                const char *kw) {
    int n = 0;
    while (kw[n] != '\0') n++;
    if (end - p < n) return NULL;
    for (int i = 0; i < n; i++) {
        if (p[i] != kw[i]) return NULL;
    }
    if (p + n < end && is_alnum((uint8_t)p[n])) return NULL;
    return p + n;
}

static void exec_block(prog_ctx *ctx, int start, int end);

static int find_block_end(prog_ctx *ctx, int start, int end,
                          int *else_line) {
    int depth = 0;
    *else_line = -1;
    for (int i = start; i < end; i++) {
        const char *p = ctx->lines[i];
        const char *e = p + ctx->line_len[i];
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (line_keyword(p, e, "if") != NULL ||
            line_keyword(p, e, "repeat") != NULL) {
            depth++;
        } else if (line_keyword(p, e, "end") != NULL) {
            if (depth == 0) return i;
            depth--;
        } else if (depth == 0 &&
                   line_keyword(p, e, "else") != NULL) {
            *else_line = i;
        }
    }
    return -1;
}

static void exec_line(prog_ctx *ctx, int i, int end, int *next) {
    const char *p = ctx->lines[i];
    const char *e = p + ctx->line_len[i];
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    *next = i + 1;
    if (p >= e || *p == '#') return;
    const char *rest;
    if ((rest = line_keyword(p, e, "let")) != NULL) {
        prog_parser ps = {rest, e, ctx, i};
        skip_ws(&ps);
        const char *name = ps.p;
        while (ps.p < e && is_alnum((uint8_t)*ps.p)) ps.p++;
        int n = (int)(ps.p - name);
        if (n == 0 || !is_alpha((uint8_t)name[0])) {
            set_err(ctx, i, "bad variable name");
            return;
        }
        skip_ws(&ps);
        if (ps.p >= e || *ps.p != '=') {
            set_err(ctx, i, "missing =");
            return;
        }
        ps.p++;
        int64_t v = parse_expr(&ps);
        if (!ctx->failed) var_set(ctx, name, n, v, i);
        return;
    }
    if ((rest = line_keyword(p, e, "print")) != NULL) {
        prog_parser ps = {rest, e, ctx, i};
        skip_ws(&ps);
        if (ps.p < e && *ps.p == '"') {
            ps.p++;
            const char *start = ps.p;
            while (ps.p < e && *ps.p != '"') ps.p++;
            if (ps.p >= e) {
                set_err(ctx, i, "missing closing quote");
                return;
            }
            out_append(ctx, start, (int)(ps.p - start));
            out_append(ctx, "\n", 1);
            return;
        }
        int64_t v = parse_expr(&ps);
        if (!ctx->failed) out_int(ctx, v);
        return;
    }
    if ((rest = line_keyword(p, e, "if")) != NULL) {
        int else_line;
        int block_end = find_block_end(ctx, i + 1, end, &else_line);
        if (block_end < 0) {
            set_err(ctx, i, "missing end");
            return;
        }
        prog_parser ps = {rest, e, ctx, i};
        int64_t lhs = parse_expr(&ps);
        skip_ws(&ps);
        int op = 0; /* 1== 2!= 3< 4<= 5> 6>= */
        if (ps.p + 1 < e && ps.p[0] == '=' && ps.p[1] == '=') {
            op = 1; ps.p += 2;
        } else if (ps.p + 1 < e && ps.p[0] == '!' && ps.p[1] == '=') {
            op = 2; ps.p += 2;
        } else if (ps.p + 1 < e && ps.p[0] == '<' && ps.p[1] == '=') {
            op = 4; ps.p += 2;
        } else if (ps.p + 1 < e && ps.p[0] == '>' && ps.p[1] == '=') {
            op = 6; ps.p += 2;
        } else if (ps.p < e && *ps.p == '<') {
            op = 3; ps.p++;
        } else if (ps.p < e && *ps.p == '>') {
            op = 5; ps.p++;
        } else {
            set_err(ctx, i, "missing comparison");
            return;
        }
        int64_t rhs = parse_expr(&ps);
        int cond = 0;
        if (op == 1) cond = lhs == rhs;
        if (op == 2) cond = lhs != rhs;
        if (op == 3) cond = lhs < rhs;
        if (op == 4) cond = lhs <= rhs;
        if (op == 5) cond = lhs > rhs;
        if (op == 6) cond = lhs >= rhs;
        if (cond) {
            exec_block(ctx, i + 1,
                       else_line >= 0 ? else_line : block_end);
        } else if (else_line >= 0) {
            exec_block(ctx, else_line + 1, block_end);
        }
        *next = block_end + 1;
        return;
    }
    if ((rest = line_keyword(p, e, "repeat")) != NULL) {
        int else_line;
        int block_end = find_block_end(ctx, i + 1, end, &else_line);
        if (block_end < 0) {
            set_err(ctx, i, "missing end");
            return;
        }
        prog_parser ps = {rest, e, ctx, i};
        int64_t count = parse_expr(&ps);
        if (count < 0) count = 0;
        if (count > 10000) count = 10000;
        for (int64_t k = 0; k < count && !ctx->failed; k++) {
            exec_block(ctx, i + 1, block_end);
        }
        *next = block_end + 1;
        return;
    }
    if (line_keyword(p, e, "else") != NULL ||
        line_keyword(p, e, "end") != NULL) {
        set_err(ctx, i, "unexpected else/end");
        return;
    }
    set_err(ctx, i, "unknown statement");
}

static void exec_block(prog_ctx *ctx, int start, int end) {
    int i = start;
    while (i < end && !ctx->failed) {
        if (++ctx->steps > PROG_STEPS) {
            set_err(ctx, i, "too many steps");
            return;
        }
        int next;
        exec_line(ctx, i, end, &next);
        i = next;
    }
}

int prog_run(const char *src, char *out, size_t out_cap,
             char *err, size_t err_cap) {
    prog_ctx ctx;
    for (size_t i = 0; i < sizeof(ctx); i++) {
        ((uint8_t *)&ctx)[i] = 0;
    }
    ctx.out = out;
    ctx.out_cap = out_cap;
    ctx.err = err;
    ctx.err_cap = err_cap;
    if (out_cap > 0) out[0] = '\0';
    if (err_cap > 0) err[0] = '\0';
    const char *p = src;
    while (*p != '\0' && ctx.nlines < PROG_LINES) {
        const char *e = p;
        while (*e != '\0' && *e != '\n') e++;
        ctx.lines[ctx.nlines] = p;
        ctx.line_len[ctx.nlines] = (int)(e - p);
        ctx.nlines++;
        p = (*e == '\n') ? e + 1 : e;
    }
    exec_block(&ctx, 0, ctx.nlines);
    return ctx.failed ? -1 : 0;
}

int prog_output_matches(const char *out, const char *expected) {
    int i = 0;
    while (out[i] != '\0' && expected[i] != '\0') {
        if (out[i] != expected[i]) return 0;
        i++;
    }
    while (out[i] == '\n' || out[i] == ' ' || out[i] == '\t') i++;
    int j = i;
    while (expected[j] == '\n' || expected[j] == ' ' ||
           expected[j] == '\t') {
        j++;
    }
    return out[i] == '\0' && expected[j] == '\0';
}
