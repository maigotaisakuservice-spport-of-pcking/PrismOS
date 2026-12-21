/* PrismOS — 正規表現エンジン (110 本プログラム第 22 弾)
 *
 * 構文と上限は kernel/regex.h のコメント参照。
 * パーサで構文木を作り、命令列へ変換して、優先度
 * 付きスレッド列の NFA シミュレーションで実行する。
 * 貪欲/非貪欲と選択の優先順位はスレッドの並び順で
 * 表すため、通常の左端優先の意味論になる。指数的な
 * バックトラックは起きず、ステップ上限は安全弁。
 */
#include "regex.h"

/* 命令の種別。 */
enum {
    I_CHAR = 1,
    I_ANY,
    I_CLASS,
    I_SPLIT, /* x を優先して試す */
    I_JMP,
    I_SAVE,
    I_BOL,
    I_EOL,
    I_ABOL, /* \A */
    I_AEOL, /* \z */
    I_WB,   /* \b */
    I_NWB,  /* \B */
    I_MATCH,
};

/* 構文木のノード種別。 */
enum {
    N_EMPTY = 1,
    N_CHAR,
    N_ANY,
    N_CLASS,
    N_BOL,
    N_EOL,
    N_ABOL,
    N_AEOL,
    N_WB,
    N_NWB,
    N_GROUP,
    N_CONCAT,
    N_ALT,
    N_REPEAT,
};

#define MAX_DEPTH 48
#define NCAPS (2 * (REGEX_MAX_GROUPS + 1))

/* ---- 文字の小物 ---- */

/* UTF-8 を 1 文字読む。不正なバイト列は 1 バイトを
 * そのまま 1 文字として返す。戻り値はバイト数。 */
static int u8_decode(const char *s, int len, uint32_t *cp) {
    if (len <= 0) {
        *cp = 0;
        return 0;
    }
    uint8_t c = (uint8_t)s[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    int need;
    uint32_t v;
    if ((c & 0xE0) == 0xC0) {
        need = 2;
        v = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        need = 3;
        v = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        need = 4;
        v = c & 0x07;
    } else {
        *cp = c;
        return 1;
    }
    if (len < need) {
        *cp = c;
        return 1;
    }
    for (int i = 1; i < need; i++) {
        uint8_t t = (uint8_t)s[i];
        if ((t & 0xC0) != 0x80) {
            *cp = c;
            return 1;
        }
        v = (v << 6) | (uint32_t)(t & 0x3F);
    }
    *cp = v;
    return need;
}

static uint32_t fold_cp(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') {
        return cp + ('a' - 'A');
    }
    return cp;
}

static int is_digit_cp(uint32_t cp) {
    return cp >= '0' && cp <= '9';
}

static int is_word_cp(uint32_t cp) {
    return (cp >= 'A' && cp <= 'Z') ||
           (cp >= 'a' && cp <= 'z') || is_digit_cp(cp) ||
           cp == '_' || cp >= 0x80;
}

static int is_space_cp(uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' ||
           cp == '\r' || cp == '\f' || cp == '\v' ||
           cp == 0x3000;
}

/* 種別クラス: 0 = \d、1 = \w、2 = \s。 */
static int builtin_match(int kind, uint32_t cp) {
    if (kind == 0) {
        return is_digit_cp(cp);
    }
    if (kind == 1) {
        return is_word_cp(cp);
    }
    return is_space_cp(cp);
}

static int class_match(const regex_class *cls, uint32_t cp,
                       int icase) {
    int base = 0;
    uint32_t folded = fold_cp(cp);
    for (int i = 0; i < cls->nranges && !base; i++) {
        if (cp >= cls->ranges[i][0] &&
            cp <= cls->ranges[i][1]) {
            base = 1;
        } else if (icase && folded != cp &&
                   folded >= cls->ranges[i][0] &&
                   folded <= cls->ranges[i][1]) {
            base = 1;
        } else if (icase && cp >= 'a' && cp <= 'z') {
            uint32_t up = cp - ('a' - 'A');
            if (up >= cls->ranges[i][0] &&
                up <= cls->ranges[i][1]) {
                base = 1;
            }
        }
    }
    for (int i = 0; i < cls->nbuiltins && !base; i++) {
        int kind = cls->builtins[i] & 0x0F;
        int neg = (cls->builtins[i] >> 4) & 1;
        if (builtin_match(kind, cp) != neg) {
            base = 1;
        }
    }
    return base != cls->negated;
}

/* ---- パーサ ---- */

typedef struct {
    regex_t *re;
    const char *pat;
    int len;
    int pos;
    int err;     /* REGEX_ERR_* */
    int detail;  /* REGEX_DET_* */
    int err_pos;
    int depth;
} parser;

static int parse_alt(parser *p);

static void set_err(parser *p, int err, int detail, int pos) {
    if (p->err == REGEX_OK) {
        p->err = err;
        p->detail = detail;
        p->err_pos = pos;
    }
}

static int new_node(parser *p, int type) {
    regex_t *re = p->re;
    if (re->node_count >= REGEX_MAX_NODES) {
        set_err(p, REGEX_ERR_TOO_BIG, REGEX_DET_TOO_BIG,
                p->pos);
        return -1;
    }
    int idx = re->node_count++;
    regex_node *n = &re->nodes[idx];
    n->type = type;
    n->cp = 0;
    n->cls = -1;
    n->group = 0;
    n->child = -1;
    n->next = -1;
    n->min = 0;
    n->max = 0;
    n->greedy = 1;
    return idx;
}

static int new_class(parser *p) {
    regex_t *re = p->re;
    if (re->class_count >= REGEX_MAX_CLASSES) {
        set_err(p, REGEX_ERR_TOO_BIG, REGEX_DET_TOO_BIG,
                p->pos);
        return -1;
    }
    int idx = re->class_count++;
    regex_class *c = &re->classes[idx];
    c->negated = 0;
    c->nranges = 0;
    c->nbuiltins = 0;
    return idx;
}

static int hex_val(char c) {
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

static int is_ascii_punct(char c) {
    return (c >= 33 && c <= 47) || (c >= 58 && c <= 64) ||
           (c >= 91 && c <= 96) || (c >= 123 && c <= 126);
}

/* \xHH / \uHHHH / \u{H...} を読む。p->pos は x/u の
 * 次を指す。成功したら 1 で *cp に入る。 */
static int parse_hex_escape(parser *p, char kind,
                            uint32_t *cp, int esc_pos) {
    if (kind == 'x') {
        if (p->pos + 2 > p->len ||
            hex_val(p->pat[p->pos]) < 0 ||
            hex_val(p->pat[p->pos + 1]) < 0) {
            set_err(p, REGEX_ERR_SYNTAX,
                    REGEX_DET_BAD_ESCAPE, esc_pos);
            return 0;
        }
        *cp = (uint32_t)(hex_val(p->pat[p->pos]) * 16 +
                         hex_val(p->pat[p->pos + 1]));
        p->pos += 2;
        return 1;
    }
    /* \u */
    if (p->pos < p->len && p->pat[p->pos] == '{') {
        p->pos++;
        uint32_t v = 0;
        int digits = 0;
        while (p->pos < p->len &&
               hex_val(p->pat[p->pos]) >= 0) {
            v = v * 16u + (uint32_t)hex_val(p->pat[p->pos]);
            digits++;
            p->pos++;
            if (v > 0x10FFFFu) {
                set_err(p, REGEX_ERR_SYNTAX,
                        REGEX_DET_BAD_ESCAPE, esc_pos);
                return 0;
            }
        }
        if (digits == 0 || p->pos >= p->len ||
            p->pat[p->pos] != '}') {
            set_err(p, REGEX_ERR_SYNTAX,
                    REGEX_DET_BAD_ESCAPE, esc_pos);
            return 0;
        }
        p->pos++;
        *cp = v;
        return 1;
    }
    if (p->pos + 4 > p->len) {
        set_err(p, REGEX_ERR_SYNTAX, REGEX_DET_BAD_ESCAPE,
                esc_pos);
        return 0;
    }
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val(p->pat[p->pos + i]);
        if (h < 0) {
            set_err(p, REGEX_ERR_SYNTAX,
                    REGEX_DET_BAD_ESCAPE, esc_pos);
            return 0;
        }
        v = v * 16u + (uint32_t)h;
    }
    p->pos += 4;
    *cp = v;
    return 1;
}

/* エスケープ 1 つを読む。p->pos は \ の次を指す。
 * 戻り値: 1 = 1 文字 (*cp)、2 = 種別クラス
 * (*kind と *neg)、3 = 特殊 (*special にノード種別)、
 * 0 = エラー。in_class は文字クラスの中かどうか
 * (\b が後退文字になる等)。 */
static int parse_escape(parser *p, int in_class,
                        uint32_t *cp, int *kind, int *neg,
                        int *special) {
    int esc_pos = p->pos - 1;
    if (p->pos >= p->len) {
        set_err(p, REGEX_ERR_SYNTAX,
                REGEX_DET_TRAILING_ESCAPE, esc_pos);
        return 0;
    }
    char c = p->pat[p->pos++];
    switch (c) {
    case 'd':
    case 'w':
    case 's':
        *kind = c == 'd' ? 0 : c == 'w' ? 1 : 2;
        *neg = 0;
        return 2;
    case 'D':
    case 'W':
    case 'S':
        *kind = c == 'D' ? 0 : c == 'W' ? 1 : 2;
        *neg = 1;
        return 2;
    case 'n':
        *cp = '\n';
        return 1;
    case 'r':
        *cp = '\r';
        return 1;
    case 't':
        *cp = '\t';
        return 1;
    case 'f':
        *cp = '\f';
        return 1;
    case 'v':
        *cp = '\v';
        return 1;
    case '0':
        *cp = 0;
        return 1;
    case 'x':
    case 'u':
        return parse_hex_escape(p, c, cp, esc_pos) ? 1 : 0;
    case 'b':
        if (in_class) {
            *cp = 0x08;
            return 1;
        }
        *special = N_WB;
        return 3;
    case 'B':
        if (in_class) {
            break;
        }
        *special = N_NWB;
        return 3;
    case 'A':
        if (in_class) {
            break;
        }
        *special = N_ABOL;
        return 3;
    case 'z':
        if (in_class) {
            break;
        }
        *special = N_AEOL;
        return 3;
    default:
        break;
    }
    if (c >= '1' && c <= '9') {
        /* 後方参照は未対応。 */
        set_err(p, REGEX_ERR_UNSUPPORTED,
                REGEX_DET_UNSUPPORTED, esc_pos);
        return 0;
    }
    if (c == 'k' || c == 'p' || c == 'P') {
        /* 名前付き後方参照 / Unicode プロパティ。 */
        set_err(p, REGEX_ERR_UNSUPPORTED,
                REGEX_DET_UNSUPPORTED, esc_pos);
        return 0;
    }
    if (is_ascii_punct(c)) {
        *cp = (uint8_t)c;
        return 1;
    }
    set_err(p, REGEX_ERR_SYNTAX, REGEX_DET_BAD_ESCAPE,
            esc_pos);
    return 0;
}

/* 種別クラスだけのクラスノードを作る。 */
static int builtin_node(parser *p, int kind, int neg) {
    int ci = new_class(p);
    if (ci < 0) {
        return -1;
    }
    regex_class *cls = &p->re->classes[ci];
    cls->builtins[0] = (uint8_t)(kind | (neg << 4));
    cls->nbuiltins = 1;
    int n = new_node(p, N_CLASS);
    if (n >= 0) {
        p->re->nodes[n].cls = ci;
    }
    return n;
}

/* 文字クラス [...] を読む。p->pos は [ の次。 */
static int parse_class(parser *p, int start_pos) {
    int ci = new_class(p);
    if (ci < 0) {
        return -1;
    }
    regex_class *cls = &p->re->classes[ci];
    if (p->pos < p->len && p->pat[p->pos] == '^') {
        cls->negated = 1;
        p->pos++;
    }
    int first = 1;
    for (;;) {
        if (p->pos >= p->len) {
            set_err(p, REGEX_ERR_SYNTAX,
                    REGEX_DET_UNBALANCED_CLASS, start_pos);
            return -1;
        }
        if (p->pat[p->pos] == ']' && !first) {
            p->pos++;
            break;
        }
        if (p->pat[p->pos] == '[' && p->pos + 1 < p->len &&
            p->pat[p->pos + 1] == ':') {
            /* POSIX クラスは未対応。 */
            set_err(p, REGEX_ERR_UNSUPPORTED,
                    REGEX_DET_UNSUPPORTED, p->pos);
            return -1;
        }
        /* 項目 1 つ。 */
        uint32_t lo = 0;
        int is_builtin = 0;
        int kind = 0;
        int neg = 0;
        if (p->pat[p->pos] == '\\') {
            p->pos++;
            uint32_t cp = 0;
            int special = 0;
            int r = parse_escape(p, 1, &cp, &kind, &neg,
                                 &special);
            if (r == 0) {
                return -1;
            }
            if (r == 2) {
                is_builtin = 1;
            } else {
                lo = cp;
            }
        } else {
            int step = u8_decode(p->pat + p->pos,
                                 p->len - p->pos, &lo);
            p->pos += step;
        }
        first = 0;
        if (is_builtin) {
            if (cls->nbuiltins >= REGEX_CLASS_BUILTINS) {
                set_err(p, REGEX_ERR_TOO_BIG,
                        REGEX_DET_TOO_BIG, start_pos);
                return -1;
            }
            cls->builtins[cls->nbuiltins++] =
                (uint8_t)(kind | (neg << 4));
            continue;
        }
        /* 範囲か。- の次が ] や末尾なら - はリテラル。 */
        uint32_t hi = lo;
        if (p->pos < p->len && p->pat[p->pos] == '-' &&
            p->pos + 1 < p->len &&
            p->pat[p->pos + 1] != ']') {
            int dash_pos = p->pos;
            p->pos++;
            if (p->pat[p->pos] == '\\') {
                p->pos++;
                uint32_t cp = 0;
                int k2 = 0;
                int n2 = 0;
                int special = 0;
                int r = parse_escape(p, 1, &cp, &k2, &n2,
                                     &special);
                if (r == 0) {
                    return -1;
                }
                if (r == 2) {
                    set_err(p, REGEX_ERR_SYNTAX,
                            REGEX_DET_BAD_CLASS_RANGE,
                            dash_pos);
                    return -1;
                }
                hi = cp;
            } else {
                int step = u8_decode(p->pat + p->pos,
                                     p->len - p->pos, &hi);
                p->pos += step;
            }
            if (hi < lo) {
                set_err(p, REGEX_ERR_SYNTAX,
                        REGEX_DET_BAD_CLASS_RANGE, dash_pos);
                return -1;
            }
        }
        if (cls->nranges >= REGEX_CLASS_RANGES) {
            set_err(p, REGEX_ERR_TOO_BIG, REGEX_DET_TOO_BIG,
                    start_pos);
            return -1;
        }
        cls->ranges[cls->nranges][0] = lo;
        cls->ranges[cls->nranges][1] = hi;
        cls->nranges++;
    }
    int n = new_node(p, N_CLASS);
    if (n >= 0) {
        p->re->nodes[n].cls = ci;
    }
    return n;
}

static int parse_atom(parser *p) {
    if (p->pos >= p->len) {
        set_err(p, REGEX_ERR_SYNTAX, REGEX_DET_UNEXPECTED,
                p->pos);
        return -1;
    }
    int start = p->pos;
    char c = p->pat[p->pos];
    if (c == '(') {
        p->pos++;
        int group = 0;
        if (p->pos < p->len && p->pat[p->pos] == '?') {
            if (p->pos + 1 < p->len &&
                p->pat[p->pos + 1] == ':') {
                p->pos += 2;
            } else {
                /* 先読み・後読み・名前付き・原子・
                 * インラインフラグは未対応。 */
                set_err(p, REGEX_ERR_UNSUPPORTED,
                        REGEX_DET_UNSUPPORTED, start);
                return -1;
            }
        } else {
            group = ++p->re->group_count;
            if (group > REGEX_MAX_GROUPS) {
                set_err(p, REGEX_ERR_TOO_BIG,
                        REGEX_DET_TOO_MANY_GROUPS, start);
                return -1;
            }
        }
        if (++p->depth > MAX_DEPTH) {
            set_err(p, REGEX_ERR_TOO_BIG, REGEX_DET_NESTING,
                    start);
            return -1;
        }
        int inner = parse_alt(p);
        p->depth--;
        if (inner < 0) {
            return -1;
        }
        if (p->pos >= p->len || p->pat[p->pos] != ')') {
            set_err(p, REGEX_ERR_SYNTAX,
                    REGEX_DET_UNBALANCED_PAREN, start);
            return -1;
        }
        p->pos++;
        int n = new_node(p, N_GROUP);
        if (n >= 0) {
            p->re->nodes[n].group = group;
            p->re->nodes[n].child = inner;
        }
        return n;
    }
    if (c == '[') {
        p->pos++;
        return parse_class(p, start);
    }
    if (c == '.') {
        p->pos++;
        return new_node(p, N_ANY);
    }
    if (c == '^') {
        p->pos++;
        return new_node(p, N_BOL);
    }
    if (c == '$') {
        p->pos++;
        return new_node(p, N_EOL);
    }
    if (c == '\\') {
        p->pos++;
        uint32_t cp = 0;
        int kind = 0;
        int neg = 0;
        int special = 0;
        int r = parse_escape(p, 0, &cp, &kind, &neg,
                             &special);
        if (r == 0) {
            return -1;
        }
        if (r == 2) {
            return builtin_node(p, kind, neg);
        }
        if (r == 3) {
            return new_node(p, special);
        }
        int n = new_node(p, N_CHAR);
        if (n >= 0) {
            p->re->nodes[n].cp = cp;
        }
        return n;
    }
    if (c == '*' || c == '+' || c == '?') {
        set_err(p, REGEX_ERR_SYNTAX, REGEX_DET_BAD_REPEAT,
                start);
        return -1;
    }
    uint32_t cp = 0;
    int step = u8_decode(p->pat + p->pos, p->len - p->pos,
                         &cp);
    p->pos += step;
    int n = new_node(p, N_CHAR);
    if (n >= 0) {
        p->re->nodes[n].cp = cp;
    }
    return n;
}

/* {n} {n,} {n,m} の形かどうか調べる。p->pos は { の
 * 位置。形でなければ 0 (リテラルとして扱う)、形なら
 * 1 で min/max と進めた位置を返す。形だが不正なら
 * -1 でエラー設定済み。 */
static int try_brace(parser *p, int *min, int *max) {
    int i = p->pos;
    if (i + 1 >= p->len || p->pat[i + 1] < '0' ||
        p->pat[i + 1] > '9') {
        return 0;
    }
    i++;
    long n = 0;
    while (i < p->len && p->pat[i] >= '0' &&
           p->pat[i] <= '9') {
        n = n * 10 + (p->pat[i] - '0');
        if (n > 100000) {
            set_err(p, REGEX_ERR_TOO_BIG,
                    REGEX_DET_REPEAT_RANGE, p->pos);
            return -1;
        }
        i++;
    }
    long m;
    if (i < p->len && p->pat[i] == '}') {
        m = n;
        i++;
    } else if (i < p->len && p->pat[i] == ',') {
        i++;
        if (i < p->len && p->pat[i] == '}') {
            m = -1;
            i++;
        } else {
            m = 0;
            int digits = 0;
            while (i < p->len && p->pat[i] >= '0' &&
                   p->pat[i] <= '9') {
                m = m * 10 + (p->pat[i] - '0');
                if (m > 100000) {
                    set_err(p, REGEX_ERR_TOO_BIG,
                            REGEX_DET_REPEAT_RANGE, p->pos);
                    return -1;
                }
                digits++;
                i++;
            }
            if (digits == 0 || i >= p->len ||
                p->pat[i] != '}') {
                set_err(p, REGEX_ERR_SYNTAX,
                        REGEX_DET_BAD_REPEAT, p->pos);
                return -1;
            }
            i++;
        }
    } else {
        set_err(p, REGEX_ERR_SYNTAX, REGEX_DET_BAD_REPEAT,
                p->pos);
        return -1;
    }
    if (m >= 0 && m < n) {
        set_err(p, REGEX_ERR_SYNTAX,
                REGEX_DET_REPEAT_RANGE, p->pos);
        return -1;
    }
    if (n > REGEX_MAX_REPEAT || m > REGEX_MAX_REPEAT) {
        set_err(p, REGEX_ERR_TOO_BIG,
                REGEX_DET_REPEAT_RANGE, p->pos);
        return -1;
    }
    *min = (int)n;
    *max = (int)m;
    p->pos = i;
    return 1;
}

static int is_anchor_type(int type) {
    return type == N_BOL || type == N_EOL ||
           type == N_ABOL || type == N_AEOL ||
           type == N_WB || type == N_NWB;
}

static int parse_repeat(parser *p) {
    int atom = parse_atom(p);
    if (atom < 0 || p->pos >= p->len) {
        return atom;
    }
    int qpos = p->pos;
    char c = p->pat[p->pos];
    int min;
    int max;
    if (c == '*') {
        min = 0;
        max = -1;
        p->pos++;
    } else if (c == '+') {
        min = 1;
        max = -1;
        p->pos++;
    } else if (c == '?') {
        min = 0;
        max = 1;
        p->pos++;
    } else if (c == '{') {
        int r = try_brace(p, &min, &max);
        if (r == 0) {
            return atom;
        }
        if (r < 0) {
            return -1;
        }
    } else {
        return atom;
    }
    if (is_anchor_type(p->re->nodes[atom].type)) {
        set_err(p, REGEX_ERR_SYNTAX, REGEX_DET_BAD_REPEAT,
                qpos);
        return -1;
    }
    int greedy = 1;
    if (p->pos < p->len && p->pat[p->pos] == '?') {
        greedy = 0;
        p->pos++;
    }
    /* 量指定子の重なり。+ は所有量指定子として
     * 未対応、それ以外は構文エラー。 */
    if (p->pos < p->len) {
        char d = p->pat[p->pos];
        if (d == '+') {
            set_err(p, REGEX_ERR_UNSUPPORTED,
                    REGEX_DET_UNSUPPORTED, p->pos);
            return -1;
        }
        if (d == '*' || d == '?') {
            set_err(p, REGEX_ERR_SYNTAX,
                    REGEX_DET_BAD_REPEAT, p->pos);
            return -1;
        }
        if (d == '{') {
            int save = p->pos;
            int mn;
            int mx;
            int r = try_brace(p, &mn, &mx);
            if (r != 0) {
                if (r > 0) {
                    set_err(p, REGEX_ERR_SYNTAX,
                            REGEX_DET_BAD_REPEAT, save);
                }
                return -1;
            }
            p->pos = save;
        }
    }
    int n = new_node(p, N_REPEAT);
    if (n >= 0) {
        p->re->nodes[n].child = atom;
        p->re->nodes[n].min = min;
        p->re->nodes[n].max = max;
        p->re->nodes[n].greedy = greedy;
    }
    return n;
}

static int parse_concat(parser *p) {
    int head = -1;
    int tail = -1;
    while (p->pos < p->len && p->pat[p->pos] != ')' &&
           p->pat[p->pos] != '|') {
        int n = parse_repeat(p);
        if (n < 0) {
            return -1;
        }
        if (head < 0) {
            head = n;
        } else {
            p->re->nodes[tail].next = n;
        }
        tail = n;
    }
    if (head < 0) {
        return new_node(p, N_EMPTY);
    }
    if (p->re->nodes[head].next < 0) {
        return head;
    }
    int n = new_node(p, N_CONCAT);
    if (n >= 0) {
        p->re->nodes[n].child = head;
    }
    return n;
}

static int parse_alt(parser *p) {
    int first = parse_concat(p);
    if (first < 0) {
        return -1;
    }
    if (p->pos >= p->len || p->pat[p->pos] != '|') {
        return first;
    }
    int head = first;
    int tail = first;
    while (p->pos < p->len && p->pat[p->pos] == '|') {
        p->pos++;
        int branch = parse_concat(p);
        if (branch < 0) {
            return -1;
        }
        p->re->nodes[tail].next = branch;
        tail = branch;
    }
    int n = new_node(p, N_ALT);
    if (n >= 0) {
        p->re->nodes[n].child = head;
    }
    return n;
}

/* ---- 命令列への変換 ---- */

typedef struct {
    regex_t *re;
    int err;
    int patch_top;
} emitter;

static int emit_inst(emitter *e, int op, int x, int y,
                     uint32_t cp) {
    regex_t *re = e->re;
    if (re->prog_len >= REGEX_MAX_PROG) {
        e->err = 1;
        return -1;
    }
    int idx = re->prog_len++;
    re->prog[idx].op = (uint8_t)op;
    re->prog[idx].x = x;
    re->prog[idx].y = y;
    re->prog[idx].cp = cp;
    return idx;
}

static void emit_node(emitter *e, int idx);

static void emit_alt(emitter *e, int branches) {
    regex_t *re = e->re;
    int base = e->patch_top;
    int njmps = 0;
    int branch = branches;
    while (branch >= 0 && !e->err) {
        int next = re->nodes[branch].next;
        if (next < 0) {
            emit_node(e, branch);
            break;
        }
        int split = emit_inst(e, I_SPLIT, 0, 0, 0);
        if (split < 0) {
            break;
        }
        re->prog[split].x = re->prog_len; /* 本体 */
        emit_node(e, branch);
        int jmp = emit_inst(e, I_JMP, 0, 0, 0);
        if (jmp < 0) {
            break;
        }
        if (base + njmps >= REGEX_MAX_PROG) {
            e->err = 1;
            break;
        }
        re->patch[base + njmps++] = jmp;
        e->patch_top = base + njmps;
        re->prog[split].y = re->prog_len; /* 次の選択肢 */
        branch = next;
    }
    for (int i = 0; i < njmps; i++) {
        re->prog[re->patch[base + i]].x = re->prog_len;
    }
    e->patch_top = base;
}

static void emit_repeat(emitter *e, const regex_node *n) {
    regex_t *re = e->re;
    for (int i = 0; i < n->min && !e->err; i++) {
        emit_node(e, n->child);
    }
    if (e->err) {
        return;
    }
    if (n->max < 0) {
        /* 星: 分岐で本体へ戻る。 */
        int split = emit_inst(e, I_SPLIT, 0, 0, 0);
        if (split < 0) {
            return;
        }
        int body = re->prog_len;
        emit_node(e, n->child);
        if (emit_inst(e, I_JMP, split, 0, 0) < 0) {
            return;
        }
        int after = re->prog_len;
        re->prog[split].x = n->greedy ? body : after;
        re->prog[split].y = n->greedy ? after : body;
        return;
    }
    /* 任意回: 分岐付きの複写を並べ、どれも飛ばせる。 */
    int extra = n->max - n->min;
    int base = e->patch_top;
    int nsplit = 0;
    for (int i = 0; i < extra && !e->err; i++) {
        int split = emit_inst(e, I_SPLIT, 0, 0, 0);
        if (split < 0) {
            break;
        }
        if (base + nsplit >= REGEX_MAX_PROG) {
            e->err = 1;
            break;
        }
        re->patch[base + nsplit++] = split;
        e->patch_top = base + nsplit;
        re->prog[split].x = re->prog_len; /* 本体 */
        emit_node(e, n->child);
        if (!n->greedy) {
            /* 非貪欲は分岐の優先を入れ替える。飛び先は
             * 後でまとめて入れる。 */
            re->prog[split].y = re->prog[split].x;
            re->prog[split].x = -1;
        }
    }
    int after = re->prog_len;
    for (int i = 0; i < nsplit; i++) {
        regex_inst *in = &re->prog[re->patch[base + i]];
        if (n->greedy) {
            in->y = after;
        } else {
            in->x = after;
        }
    }
    e->patch_top = base;
}

static void emit_node(emitter *e, int idx) {
    if (idx < 0 || e->err) {
        return;
    }
    regex_t *re = e->re;
    const regex_node *n = &re->nodes[idx];
    switch (n->type) {
    case N_EMPTY:
        break;
    case N_CHAR:
        (void)emit_inst(e, I_CHAR, 0, 0, n->cp);
        break;
    case N_ANY:
        (void)emit_inst(e, I_ANY, 0, 0, 0);
        break;
    case N_CLASS:
        (void)emit_inst(e, I_CLASS, n->cls, 0, 0);
        break;
    case N_BOL:
        (void)emit_inst(e, I_BOL, 0, 0, 0);
        break;
    case N_EOL:
        (void)emit_inst(e, I_EOL, 0, 0, 0);
        break;
    case N_ABOL:
        (void)emit_inst(e, I_ABOL, 0, 0, 0);
        break;
    case N_AEOL:
        (void)emit_inst(e, I_AEOL, 0, 0, 0);
        break;
    case N_WB:
        (void)emit_inst(e, I_WB, 0, 0, 0);
        break;
    case N_NWB:
        (void)emit_inst(e, I_NWB, 0, 0, 0);
        break;
    case N_GROUP:
        if (n->group > 0) {
            (void)emit_inst(e, I_SAVE, 2 * n->group, 0, 0);
            emit_node(e, n->child);
            (void)emit_inst(e, I_SAVE, 2 * n->group + 1, 0,
                            0);
        } else {
            emit_node(e, n->child);
        }
        break;
    case N_CONCAT: {
        int child = n->child;
        while (child >= 0 && !e->err) {
            int next = re->nodes[child].next;
            emit_node(e, child);
            child = next;
        }
        break;
    }
    case N_ALT:
        emit_alt(e, n->child);
        break;
    case N_REPEAT:
        emit_repeat(e, n);
        break;
    default:
        e->err = 1;
        break;
    }
}

int regex_compile(regex_t *re, const char *pattern,
                  uint32_t flags, int *err_pos) {
    if (re == NULL || pattern == NULL) {
        return REGEX_ERR_BAD_ARG;
    }
    re->flags = flags;
    re->group_count = 0;
    re->prog_len = 0;
    re->node_count = 0;
    re->class_count = 0;
    re->err_detail = REGEX_DET_NONE;
    re->step_limit = REGEX_DEFAULT_STEP_LIMIT;
    re->steps_used = 0;
    re->aborted = 0;
    re->visit_gen = 0;
    for (int i = 0; i < REGEX_MAX_PROG; i++) {
        re->visited[i] = 0;
    }
    parser p;
    p.re = re;
    p.pat = pattern;
    p.len = 0;
    while (pattern[p.len] != '\0') {
        p.len++;
    }
    p.pos = 0;
    p.err = REGEX_OK;
    p.detail = REGEX_DET_NONE;
    p.err_pos = 0;
    p.depth = 0;
    int root = parse_alt(&p);
    if (root >= 0 && p.err == REGEX_OK && p.pos < p.len) {
        /* 余った ) など。 */
        set_err(&p, REGEX_ERR_SYNTAX, REGEX_DET_UNEXPECTED,
                p.pos);
    }
    if (p.err != REGEX_OK) {
        re->err_detail = p.detail;
        if (err_pos != NULL) {
            *err_pos = p.err_pos;
        }
        return p.err;
    }
    emitter e;
    e.re = re;
    e.err = 0;
    e.patch_top = 0;
    (void)emit_inst(&e, I_SAVE, 0, 0, 0);
    emit_node(&e, root);
    (void)emit_inst(&e, I_SAVE, 1, 0, 0);
    (void)emit_inst(&e, I_MATCH, 0, 0, 0);
    if (e.err) {
        re->err_detail = REGEX_DET_TOO_BIG;
        if (err_pos != NULL) {
            *err_pos = 0;
        }
        return REGEX_ERR_TOO_BIG;
    }
    if (err_pos != NULL) {
        *err_pos = -1;
    }
    return REGEX_OK;
}

void regex_set_step_limit(regex_t *re, uint32_t limit) {
    if (re != NULL) {
        re->step_limit =
            limit == 0 ? REGEX_DEFAULT_STEP_LIMIT : limit;
    }
}

uint32_t regex_steps_used(const regex_t *re) {
    return re == NULL ? 0 : re->steps_used;
}

int regex_error_detail(const regex_t *re) {
    return re == NULL ? REGEX_DET_NONE : re->err_detail;
}

int regex_group_count(const regex_t *re) {
    return re == NULL ? 0 : re->group_count;
}

/* ---- NFA シミュレーション ---- */

static int step_tick(regex_t *re) {
    re->steps_used++;
    if (re->steps_used > re->step_limit) {
        re->aborted = 1;
        return 0;
    }
    return 1;
}

static void caps_copy(int *dst, const int *src) {
    for (int i = 0; i < NCAPS; i++) {
        dst[i] = src[i];
    }
}

/* pos の直前の文字 (無ければ have=0)。 */
static uint32_t prev_cp(const char *text, int pos, int *have) {
    if (pos <= 0) {
        *have = 0;
        return 0;
    }
    int start = pos - 1;
    int back = 0;
    while (start > 0 && back < 3 &&
           ((uint8_t)text[start] & 0xC0) == 0x80) {
        start--;
        back++;
    }
    uint32_t cp = 0;
    int step = u8_decode(text + start, pos - start, &cp);
    *have = 1;
    if (start + step != pos) {
        return (uint8_t)text[pos - 1];
    }
    return cp;
}

static int assertion_ok(regex_t *re, int op,
                        const char *text, int len, int pos) {
    int multiline = (re->flags & REGEX_F_MULTILINE) != 0;
    switch (op) {
    case I_BOL:
        return pos == 0 ||
               (multiline && pos > 0 && text[pos - 1] == '\n');
    case I_ABOL:
        return pos == 0;
    case I_EOL:
        return pos == len ||
               (multiline && pos < len && text[pos] == '\n');
    case I_AEOL:
        return pos == len;
    case I_WB:
    case I_NWB: {
        int have_prev = 0;
        uint32_t pc = prev_cp(text, pos, &have_prev);
        int before = have_prev && is_word_cp(pc);
        int after = 0;
        if (pos < len) {
            uint32_t nc = 0;
            (void)u8_decode(text + pos, len - pos, &nc);
            after = is_word_cp(nc);
        }
        int boundary = before != after;
        return op == I_WB ? boundary : !boundary;
    }
    default:
        return 0;
    }
}

/* イプシロン遷移をたどって、文字消費か一致の命令を
 * 優先順に list へ入れる。同じ命令は世代印で 1 回
 * だけ (空ループでも止まる)。 */
static void add_thread(regex_t *re, regex_thread *list,
                       int *count, int gen, int pc, int pos,
                       const char *text, int len,
                       const int *caps) {
    int sp = 0;
    regex_thread *stack = re->closure;
    stack[sp].pc = pc;
    caps_copy(stack[sp].caps, caps);
    sp++;
    while (sp > 0 && !re->aborted) {
        sp--;
        regex_thread cur = stack[sp];
        if (!step_tick(re)) {
            return;
        }
        if (cur.pc < 0 || cur.pc >= re->prog_len) {
            continue;
        }
        if (re->visited[cur.pc] == gen) {
            continue;
        }
        re->visited[cur.pc] = gen;
        const regex_inst *in = &re->prog[cur.pc];
        switch (in->op) {
        case I_JMP:
            stack[sp].pc = in->x;
            caps_copy(stack[sp].caps, cur.caps);
            sp++;
            break;
        case I_SPLIT:
            /* 優先度の低い方を先に積む。 */
            stack[sp].pc = in->y;
            caps_copy(stack[sp].caps, cur.caps);
            sp++;
            stack[sp].pc = in->x;
            caps_copy(stack[sp].caps, cur.caps);
            sp++;
            break;
        case I_SAVE:
            stack[sp].pc = cur.pc + 1;
            caps_copy(stack[sp].caps, cur.caps);
            if (in->x >= 0 && in->x < NCAPS) {
                stack[sp].caps[in->x] = pos;
            }
            sp++;
            break;
        case I_BOL:
        case I_EOL:
        case I_ABOL:
        case I_AEOL:
        case I_WB:
        case I_NWB:
            if (assertion_ok(re, in->op, text, len, pos)) {
                stack[sp].pc = cur.pc + 1;
                caps_copy(stack[sp].caps, cur.caps);
                sp++;
            }
            break;
        default: /* CHAR / ANY / CLASS / MATCH */
            if (*count < REGEX_MAX_PROG) {
                list[*count].pc = cur.pc;
                caps_copy(list[*count].caps, cur.caps);
                (*count)++;
            }
            break;
        }
    }
}

static int next_gen(regex_t *re) {
    re->visit_gen++;
    if (re->visit_gen > 1000000000) {
        for (int i = 0; i < REGEX_MAX_PROG; i++) {
            re->visited[i] = 0;
        }
        re->visit_gen = 1;
    }
    return re->visit_gen;
}

static int inst_matches(regex_t *re, const regex_inst *in,
                        uint32_t cp) {
    int icase = (re->flags & REGEX_F_ICASE) != 0;
    switch (in->op) {
    case I_CHAR:
        if (icase) {
            return fold_cp(cp) == fold_cp(in->cp);
        }
        return cp == in->cp;
    case I_ANY:
        return cp != '\n';
    case I_CLASS:
        if (in->x < 0 || in->x >= re->class_count) {
            return 0;
        }
        return class_match(&re->classes[in->x], cp, icase);
    default:
        return 0;
    }
}

/* 検索の本体。reset_steps が真ならステップ数を
 * 数え直す (全件検索/置換は共有する)。 */
static int search_inner(regex_t *re, const char *text,
                        int len, int start, regex_match *out,
                        int reset_steps) {
    if (reset_steps) {
        re->steps_used = 0;
        re->aborted = 0;
    }
    regex_thread *clist = re->clist;
    regex_thread *nlist = re->nlist;
    int clist_n = 0;
    int cgen = next_gen(re);
    int matched = 0;
    int match_caps[NCAPS];
    for (int i = 0; i < NCAPS; i++) {
        match_caps[i] = -1;
    }
    int pos = start;
    for (;;) {
        if (!matched) {
            int caps[NCAPS];
            for (int i = 0; i < NCAPS; i++) {
                caps[i] = -1;
            }
            add_thread(re, clist, &clist_n, cgen, 0, pos,
                       text, len, caps);
            if (re->aborted) {
                return REGEX_ERR_STEPS;
            }
        }
        uint32_t cp = 0;
        int step = 0;
        if (pos < len) {
            step = u8_decode(text + pos, len - pos, &cp);
        }
        int nlist_n = 0;
        int ngen = next_gen(re);
        for (int i = 0; i < clist_n; i++) {
            if (!step_tick(re)) {
                return REGEX_ERR_STEPS;
            }
            const regex_inst *in = &re->prog[clist[i].pc];
            if (in->op == I_MATCH) {
                caps_copy(match_caps, clist[i].caps);
                matched = 1;
                break; /* 低優先度は切り捨てる */
            }
            if (pos < len && inst_matches(re, in, cp)) {
                add_thread(re, nlist, &nlist_n, ngen,
                           clist[i].pc + 1, pos + step, text,
                           len, clist[i].caps);
                if (re->aborted) {
                    return REGEX_ERR_STEPS;
                }
            }
        }
        /* 列を入れ替える。 */
        regex_thread *tmp = clist;
        clist = nlist;
        nlist = tmp;
        clist_n = nlist_n;
        cgen = ngen;
        if (pos >= len) {
            break;
        }
        pos += step;
        if (matched && clist_n == 0) {
            break;
        }
    }
    if (!matched) {
        return 0;
    }
    out->start = match_caps[0];
    out->end = match_caps[1];
    out->group_count = re->group_count;
    caps_copy(out->caps, match_caps);
    return 1;
}

static int check_args(regex_t *re, const char *text,
                      size_t len) {
    if (re == NULL || text == NULL || re->prog_len == 0) {
        return 0;
    }
    if (len > 0x7FFFFFFFu) {
        return 0;
    }
    return 1;
}

int regex_search(regex_t *re, const char *text, size_t len,
                 size_t start, regex_match *out) {
    if (!check_args(re, text, len) || out == NULL ||
        start > len) {
        return REGEX_ERR_BAD_ARG;
    }
    return search_inner(re, text, (int)len, (int)start, out,
                        1);
}

int regex_find_all(regex_t *re, const char *text, size_t len,
                   regex_match *matches, int max_matches,
                   int *truncated) {
    if (truncated != NULL) {
        *truncated = 0;
    }
    if (!check_args(re, text, len) || matches == NULL ||
        max_matches <= 0) {
        return REGEX_ERR_BAD_ARG;
    }
    re->steps_used = 0;
    re->aborted = 0;
    int ilen = (int)len;
    int pos = 0;
    int count = 0;
    while (pos <= ilen) {
        regex_match m;
        int rc = search_inner(re, text, ilen, pos, &m, 0);
        if (rc < 0) {
            return rc;
        }
        if (rc == 0) {
            break;
        }
        if (count >= max_matches) {
            if (truncated != NULL) {
                *truncated = 1;
            }
            break;
        }
        matches[count++] = m;
        if (m.end > m.start) {
            pos = m.end;
        } else if (m.end < ilen) {
            uint32_t cp = 0;
            pos = m.end +
                  u8_decode(text + m.end, ilen - m.end, &cp);
        } else {
            break;
        }
    }
    return count;
}

/* ---- 置換 ---- */

typedef struct {
    char *out;
    size_t cap;
    size_t pos;
    int truncated;
} outbuf;

static void out_append(outbuf *b, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (b->pos + 1 < b->cap) {
            b->out[b->pos++] = s[i];
        } else {
            b->truncated = 1;
        }
    }
}

static void expand_repl(regex_t *re, const char *text,
                        const regex_match *m,
                        const char *repl, outbuf *b) {
    size_t i = 0;
    while (repl[i] != '\0') {
        if (repl[i] != '$' || repl[i + 1] == '\0') {
            out_append(b, repl + i, 1);
            i++;
            continue;
        }
        char d = repl[i + 1];
        if (d == '$') {
            out_append(b, "$", 1);
            i += 2;
            continue;
        }
        if (d == '&') {
            out_append(b, text + m->start,
                       (size_t)(m->end - m->start));
            i += 2;
            continue;
        }
        int group = -1;
        size_t adv = 0;
        if (d >= '1' && d <= '9') {
            group = d - '0';
            adv = 2;
        } else if (d == '{') {
            size_t j = i + 2;
            int v = 0;
            int digits = 0;
            while (repl[j] >= '0' && repl[j] <= '9') {
                v = v * 10 + (repl[j] - '0');
                digits++;
                j++;
                if (v > 1000) {
                    break;
                }
            }
            if (digits > 0 && repl[j] == '}' && v >= 1) {
                group = v;
                adv = j - i + 1;
            }
        }
        if (group < 0 || group > re->group_count) {
            /* 対応するグループが無ければそのまま出す。 */
            out_append(b, repl + i, 1);
            i++;
            continue;
        }
        int gs = m->caps[2 * group];
        int ge = m->caps[2 * group + 1];
        if (gs >= 0 && ge >= gs) {
            out_append(b, text + gs, (size_t)(ge - gs));
        }
        i += adv;
    }
}

int regex_replace_all(regex_t *re, const char *text,
                      size_t len, const char *repl, char *out,
                      size_t out_cap, int *truncated) {
    if (truncated != NULL) {
        *truncated = 0;
    }
    if (!check_args(re, text, len) || repl == NULL ||
        out == NULL || out_cap == 0) {
        return REGEX_ERR_BAD_ARG;
    }
    re->steps_used = 0;
    re->aborted = 0;
    outbuf b;
    b.out = out;
    b.cap = out_cap;
    b.pos = 0;
    b.truncated = 0;
    out[0] = '\0';
    int ilen = (int)len;
    int pos = 0;
    int count = 0;
    while (pos <= ilen) {
        regex_match m;
        int rc = search_inner(re, text, ilen, pos, &m, 0);
        if (rc < 0) {
            out[b.pos] = '\0';
            if (truncated != NULL) {
                *truncated = b.truncated;
            }
            return rc;
        }
        if (rc == 0) {
            out_append(&b, text + pos, (size_t)(ilen - pos));
            break;
        }
        out_append(&b, text + pos, (size_t)(m.start - pos));
        expand_repl(re, text, &m, repl, &b);
        count++;
        if (m.end > m.start) {
            pos = m.end;
        } else if (m.end < ilen) {
            uint32_t cp = 0;
            int step =
                u8_decode(text + m.end, ilen - m.end, &cp);
            out_append(&b, text + m.end, (size_t)step);
            pos = m.end + step;
        } else {
            break;
        }
    }
    out[b.pos] = '\0';
    if (truncated != NULL) {
        *truncated = b.truncated;
    }
    return count;
}
