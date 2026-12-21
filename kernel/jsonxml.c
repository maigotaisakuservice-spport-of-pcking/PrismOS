/* PrismOS — JSON / XML パーサの純粋ロジック
 * (110 本プログラム第 23 弾)
 *
 * 仕様と上限は jsonxml.h を参照。浮動小数点は
 * 使わない。再帰はネスト上限 (64 段) で止まる。
 */
#include "jsonxml.h"

typedef struct {
    jx_doc *doc;
    const char *s;
    size_t len;
    size_t pos;
} parser;

/* ---- エラーとプール ---- */

static int fail(parser *p, int detail, size_t pos) {
    p->doc->err_code =
        (detail == JX_DET_TOO_BIG ||
         detail == JX_DET_TOO_DEEP ||
         detail == JX_DET_TOO_MANY_NODES ||
         detail == JX_DET_POOL_FULL)
            ? JX_ERR_LIMIT
            : JX_ERR_SYNTAX;
    p->doc->err_detail = detail;
    p->doc->err_pos = (int)pos;
    return -1;
}

static int pool_putc(parser *p, char c) {
    if (p->doc->pool_used >= JX_POOL_SIZE) {
        return fail(p, JX_DET_POOL_FULL, p->pos);
    }
    p->doc->pool[p->doc->pool_used++] = c;
    return 0;
}

static int pool_putn(parser *p, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (pool_putc(p, s[i]) != 0) {
            return -1;
        }
    }
    return 0;
}

/* コードポイントを UTF-8 でプールへ書く。 */
static int pool_put_cp(parser *p, uint32_t cp) {
    char buf[4];
    int n;
    if (cp < 0x80) {
        buf[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    return pool_putn(p, buf, (size_t)n);
}

static int new_node(parser *p, int kind, size_t src_pos) {
    if (p->doc->node_count >= JX_MAX_NODES) {
        return fail(p, JX_DET_TOO_MANY_NODES, src_pos);
    }
    int id = p->doc->node_count++;
    jx_node *nd = &p->doc->nodes[id];
    nd->kind = (uint8_t)kind;
    nd->flag = 0;
    nd->first_child = -1;
    nd->next_sibling = -1;
    nd->parent = -1;
    nd->str_off = p->doc->pool_used;
    nd->str_len = 0;
    nd->aux_off = p->doc->pool_used;
    nd->aux_len = 0;
    nd->src_pos = (int32_t)src_pos;
    return id;
}

static void add_child(parser *p, int parent, int child) {
    p->doc->nodes[child].parent = parent;
    int last = p->doc->nodes[parent].first_child;
    if (last < 0) {
        p->doc->nodes[parent].first_child = child;
        return;
    }
    while (p->doc->nodes[last].next_sibling >= 0) {
        last = p->doc->nodes[last].next_sibling;
    }
    p->doc->nodes[last].next_sibling = child;
}

/* ---- 文字の小物 ---- */

static int is_digit(char c) { return c >= '0' && c <= '9'; }

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* s[pos..] の UTF-8 1 文字を復号する。成功で
 * バイト数を返し cp に入れる。不正なら -1。 */
static int utf8_decode(const char *s, size_t len, size_t pos,
                       uint32_t *cp) {
    if (pos >= len) {
        return -1;
    }
    uint8_t c = (uint8_t)s[pos];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    int need;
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
        return -1;
    }
    if (pos + (size_t)need > len) {
        return -1;
    }
    for (int i = 1; i < need; i++) {
        uint8_t cc = (uint8_t)s[pos + (size_t)i];
        if ((cc & 0xC0) != 0x80) {
            return -1;
        }
        v = (v << 6) | (cc & 0x3F);
    }
    if (v < min_v || v > 0x10FFFF ||
        (v >= 0xD800 && v <= 0xDFFF)) {
        return -1;
    }
    *cp = v;
    return need;
}

static int xml_char_ok(uint32_t cp) {
    return cp == 0x9 || cp == 0xA || cp == 0xD ||
           (cp >= 0x20 && cp <= 0xD7FF) ||
           (cp >= 0xE000 && cp <= 0xFFFD) ||
           (cp >= 0x10000 && cp <= 0x10FFFF);
}

static int peek(parser *p) {
    return p->pos < p->len ? (uint8_t)p->s[p->pos] : -1;
}

static int starts_with(parser *p, const char *word) {
    size_t n = 0;
    while (word[n] != '\0') {
        n++;
    }
    if (p->pos + n > p->len) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (p->s[p->pos + i] != word[i]) {
            return 0;
        }
    }
    return 1;
}

void jx_line_col(const char *text, size_t len, int pos,
                 int *line, int *col) {
    int ln = 1;
    int cl = 1;
    size_t end = pos < 0 ? 0 : (size_t)pos;
    if (end > len) {
        end = len;
    }
    size_t i = 0;
    while (i < end) {
        if (text[i] == '\n') {
            ln++;
            cl = 1;
            i++;
            continue;
        }
        uint32_t cp = 0;
        int step = utf8_decode(text, len, i, &cp);
        if (step < 1) {
            step = 1;
        }
        i += (size_t)step;
        cl++;
    }
    *line = ln;
    *col = cl;
}

const char *jx_node_str(const jx_doc *doc, int node,
                        uint32_t *len) {
    if (node < 0 || node >= doc->node_count) {
        *len = 0;
        return "";
    }
    *len = doc->nodes[node].str_len;
    return doc->pool + doc->nodes[node].str_off;
}

const char *jx_node_aux(const jx_doc *doc, int node,
                        uint32_t *len) {
    if (node < 0 || node >= doc->node_count) {
        *len = 0;
        return "";
    }
    *len = doc->nodes[node].aux_len;
    return doc->pool + doc->nodes[node].aux_off;
}

/* ---- JSON ---- */

static void json_ws(parser *p) {
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            p->pos++;
        } else {
            break;
        }
    }
}

/* \uXXXX を 1 つ読む (pos は 'u' の次)。 */
static int json_hex4(parser *p, uint32_t *out) {
    if (p->pos + 4 > p->len) {
        return fail(p, JX_DET_BAD_UNICODE, p->pos);
    }
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val(p->s[p->pos + (size_t)i]);
        if (h < 0) {
            return fail(p, JX_DET_BAD_UNICODE,
                        p->pos + (size_t)i);
        }
        v = (v << 4) | (uint32_t)h;
    }
    p->pos += 4;
    *out = v;
    return 0;
}

/* 文字列を読み、復号結果をプールへ書く。pos は
 * 開き引用符。成功で 0、off/len に結果を入れる。 */
static int json_string(parser *p, uint32_t *off,
                       uint32_t *len) {
    size_t start = p->pos;
    p->pos++; /* 開き引用符 */
    *off = p->doc->pool_used;
    for (;;) {
        if (p->pos >= p->len) {
            return fail(p, JX_DET_BAD_STRING, start);
        }
        uint8_t c = (uint8_t)p->s[p->pos];
        if (c == '"') {
            p->pos++;
            break;
        }
        if (c < 0x20) {
            return fail(p, JX_DET_CONTROL_CHAR, p->pos);
        }
        if (c == '\\') {
            size_t esc_pos = p->pos;
            p->pos++;
            if (p->pos >= p->len) {
                return fail(p, JX_DET_BAD_STRING, start);
            }
            char e = p->s[p->pos++];
            char simple = 0;
            switch (e) {
            case '"': simple = '"'; break;
            case '\\': simple = '\\'; break;
            case '/': simple = '/'; break;
            case 'b': simple = '\b'; break;
            case 'f': simple = '\f'; break;
            case 'n': simple = '\n'; break;
            case 'r': simple = '\r'; break;
            case 't': simple = '\t'; break;
            case 'u': {
                uint32_t cp = 0;
                if (json_hex4(p, &cp) != 0) {
                    return -1;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    /* 上位サロゲート: 下位が続くはず。 */
                    if (p->pos + 2 > p->len ||
                        p->s[p->pos] != '\\' ||
                        p->s[p->pos + 1] != 'u') {
                        return fail(p, JX_DET_BAD_UNICODE,
                                    esc_pos);
                    }
                    p->pos += 2;
                    uint32_t lo = 0;
                    if (json_hex4(p, &lo) != 0) {
                        return -1;
                    }
                    if (lo < 0xDC00 || lo > 0xDFFF) {
                        return fail(p, JX_DET_BAD_UNICODE,
                                    esc_pos);
                    }
                    cp = 0x10000 +
                         ((cp - 0xD800) << 10) +
                         (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return fail(p, JX_DET_BAD_UNICODE,
                                esc_pos);
                }
                if (pool_put_cp(p, cp) != 0) {
                    return -1;
                }
                continue;
            }
            default:
                return fail(p, JX_DET_BAD_ESCAPE, esc_pos);
            }
            if (pool_putc(p, simple) != 0) {
                return -1;
            }
            continue;
        }
        if (c < 0x80) {
            if (pool_putc(p, (char)c) != 0) {
                return -1;
            }
            p->pos++;
        } else {
            uint32_t cp = 0;
            int step = utf8_decode(p->s, p->len, p->pos, &cp);
            if (step < 1) {
                return fail(p, JX_DET_BAD_STRING, p->pos);
            }
            if (pool_putn(p, p->s + p->pos,
                          (size_t)step) != 0) {
                return -1;
            }
            p->pos += (size_t)step;
        }
    }
    *len = p->doc->pool_used - *off;
    return 0;
}

static int json_number(parser *p, int node) {
    size_t start = p->pos;
    if (peek(p) == '-') {
        p->pos++;
    }
    if (peek(p) == '0') {
        p->pos++;
    } else if (peek(p) >= '1' && peek(p) <= '9') {
        while (is_digit((char)peek(p))) {
            p->pos++;
        }
    } else {
        return fail(p, JX_DET_BAD_NUMBER, start);
    }
    if (peek(p) == '.') {
        p->pos++;
        if (!is_digit((char)peek(p))) {
            return fail(p, JX_DET_BAD_NUMBER, p->pos);
        }
        while (is_digit((char)peek(p))) {
            p->pos++;
        }
    }
    if (peek(p) == 'e' || peek(p) == 'E') {
        p->pos++;
        if (peek(p) == '+' || peek(p) == '-') {
            p->pos++;
        }
        if (!is_digit((char)peek(p))) {
            return fail(p, JX_DET_BAD_NUMBER, p->pos);
        }
        while (is_digit((char)peek(p))) {
            p->pos++;
        }
    }
    /* 直後に英数字や '.' が続くのは文法違反。 */
    int c = peek(p);
    if (c == '.' || c == '+' || c == '-' ||
        (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
        (c >= 'A' && c <= 'Z')) {
        return fail(p, JX_DET_BAD_NUMBER, p->pos);
    }
    uint32_t off = p->doc->pool_used;
    if (pool_putn(p, p->s + start, p->pos - start) != 0) {
        return -1;
    }
    p->doc->nodes[node].str_off = off;
    p->doc->nodes[node].str_len =
        (uint32_t)(p->pos - start);
    return 0;
}

static int json_value(parser *p, int depth);

static int json_literal(parser *p, const char *word,
                        int kind, int flag) {
    size_t start = p->pos;
    if (!starts_with(p, word)) {
        return fail(p, JX_DET_BAD_LITERAL, start);
    }
    size_t n = 0;
    while (word[n] != '\0') {
        n++;
    }
    p->pos += n;
    int c = peek(p);
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9')) {
        return fail(p, JX_DET_BAD_LITERAL, start);
    }
    int node = new_node(p, kind, start);
    if (node < 0) {
        return -1;
    }
    p->doc->nodes[node].flag = (uint8_t)flag;
    return node;
}

static int json_value(parser *p, int depth) {
    json_ws(p);
    size_t start = p->pos;
    if (depth > JX_MAX_DEPTH) {
        return fail(p, JX_DET_TOO_DEEP, start);
    }
    int c = peek(p);
    if (c < 0) {
        return fail(p, JX_DET_EXPECT_VALUE, start);
    }
    if (c == '{') {
        p->pos++;
        int node = new_node(p, JX_OBJECT, start);
        if (node < 0) {
            return -1;
        }
        json_ws(p);
        if (peek(p) == '}') {
            p->pos++;
            return node;
        }
        for (;;) {
            json_ws(p);
            if (peek(p) != '"') {
                return fail(p, JX_DET_EXPECT_KEY, p->pos);
            }
            size_t key_pos = p->pos;
            uint32_t koff = 0;
            uint32_t klen = 0;
            if (json_string(p, &koff, &klen) != 0) {
                return -1;
            }
            json_ws(p);
            if (peek(p) != ':') {
                return fail(p, JX_DET_EXPECT_COLON, p->pos);
            }
            p->pos++;
            int member = new_node(p, JX_MEMBER, key_pos);
            if (member < 0) {
                return -1;
            }
            p->doc->nodes[member].str_off = koff;
            p->doc->nodes[member].str_len = klen;
            add_child(p, node, member);
            int val = json_value(p, depth + 1);
            if (val < 0) {
                return -1;
            }
            add_child(p, member, val);
            json_ws(p);
            if (peek(p) == ',') {
                p->pos++;
                continue;
            }
            if (peek(p) == '}') {
                p->pos++;
                return node;
            }
            return fail(p, JX_DET_EXPECT_COMMA, p->pos);
        }
    }
    if (c == '[') {
        p->pos++;
        int node = new_node(p, JX_ARRAY, start);
        if (node < 0) {
            return -1;
        }
        json_ws(p);
        if (peek(p) == ']') {
            p->pos++;
            return node;
        }
        for (;;) {
            int val = json_value(p, depth + 1);
            if (val < 0) {
                return -1;
            }
            add_child(p, node, val);
            json_ws(p);
            if (peek(p) == ',') {
                p->pos++;
                continue;
            }
            if (peek(p) == ']') {
                p->pos++;
                return node;
            }
            return fail(p, JX_DET_EXPECT_COMMA, p->pos);
        }
    }
    if (c == '"') {
        uint32_t off = 0;
        uint32_t len = 0;
        if (json_string(p, &off, &len) != 0) {
            return -1;
        }
        int node = new_node(p, JX_STRING, start);
        if (node < 0) {
            return -1;
        }
        p->doc->nodes[node].str_off = off;
        p->doc->nodes[node].str_len = len;
        return node;
    }
    if (c == 't') {
        return json_literal(p, "true", JX_BOOL, 1);
    }
    if (c == 'f') {
        return json_literal(p, "false", JX_BOOL, 0);
    }
    if (c == 'n') {
        return json_literal(p, "null", JX_NULL, 0);
    }
    if (c == '-' || is_digit((char)c)) {
        int node = new_node(p, JX_NUMBER, start);
        if (node < 0) {
            return -1;
        }
        if (json_number(p, node) != 0) {
            return -1;
        }
        return node;
    }
    return fail(p, JX_DET_EXPECT_VALUE, start);
}

static int parse_json(parser *p) {
    int root = json_value(p, 1);
    if (root < 0) {
        return -1;
    }
    json_ws(p);
    if (p->pos < p->len) {
        return fail(p, JX_DET_TRAILING, p->pos);
    }
    p->doc->root = root;
    return 0;
}

/* ---- XML ---- */

static int xml_is_ws(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int xml_skip_ws(parser *p) {
    int n = 0;
    while (p->pos < p->len && xml_is_ws((uint8_t)p->s[p->pos])) {
        p->pos++;
        n++;
    }
    return n;
}

static int xml_name_start(parser *p, size_t pos) {
    if (pos >= p->len) {
        return 0;
    }
    uint8_t c = (uint8_t)p->s[pos];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        c == '_' || c == ':') {
        return 1;
    }
    if (c >= 0x80) {
        uint32_t cp = 0;
        return utf8_decode(p->s, p->len, pos, &cp) > 0 &&
               xml_char_ok(cp);
    }
    return 0;
}

static int xml_name_char(parser *p, size_t pos) {
    if (pos >= p->len) {
        return 0;
    }
    uint8_t c = (uint8_t)p->s[pos];
    if (is_digit((char)c) || c == '-' || c == '.') {
        return 1;
    }
    return xml_name_start(p, pos);
}

/* 名前を読みプールへ書く。成功で 0。 */
static int xml_name(parser *p, uint32_t *off, uint32_t *len) {
    size_t start = p->pos;
    if (!xml_name_start(p, p->pos)) {
        return fail(p, JX_DET_BAD_NAME, p->pos);
    }
    while (p->pos < p->len && xml_name_char(p, p->pos)) {
        uint32_t cp = 0;
        int step = utf8_decode(p->s, p->len, p->pos, &cp);
        p->pos += (size_t)(step > 0 ? step : 1);
    }
    *off = p->doc->pool_used;
    if (pool_putn(p, p->s + start, p->pos - start) != 0) {
        return -1;
    }
    *len = (uint32_t)(p->pos - start);
    return 0;
}

/* 実体参照 &...; を復号してプールへ書く。pos は
 * '&'。成功で 0。 */
static int xml_entity(parser *p) {
    size_t start = p->pos;
    p->pos++; /* & */
    if (peek(p) == '#') {
        p->pos++;
        int hex = 0;
        if (peek(p) == 'x' || peek(p) == 'X') {
            hex = 1;
            p->pos++;
        }
        uint32_t v = 0;
        int digits = 0;
        for (;;) {
            int c = peek(p);
            int d = hex ? hex_val((char)c)
                        : (is_digit((char)c) ? c - '0' : -1);
            if (d < 0) {
                break;
            }
            v = v * (hex ? 16u : 10u) + (uint32_t)d;
            if (v > 0x10FFFF) {
                return fail(p, JX_DET_BAD_CHARREF, start);
            }
            digits++;
            p->pos++;
        }
        if (digits == 0 || peek(p) != ';') {
            return fail(p, JX_DET_BAD_CHARREF, start);
        }
        p->pos++;
        if (!xml_char_ok(v)) {
            return fail(p, JX_DET_BAD_CHARREF, start);
        }
        return pool_put_cp(p, v);
    }
    size_t name_start = p->pos;
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            is_digit(c)) {
            p->pos++;
        } else {
            break;
        }
    }
    if (p->pos == name_start || peek(p) != ';') {
        return fail(p, JX_DET_BAD_ENTITY, start);
    }
    size_t n = p->pos - name_start;
    p->pos++; /* ; */
    const char *nm = p->s + name_start;
    char decoded = 0;
    if (n == 3 && nm[0] == 'a' && nm[1] == 'm' && nm[2] == 'p') {
        decoded = '&';
    } else if (n == 2 && nm[0] == 'l' && nm[1] == 't') {
        decoded = '<';
    } else if (n == 2 && nm[0] == 'g' && nm[1] == 't') {
        decoded = '>';
    } else if (n == 4 && nm[0] == 'q' && nm[1] == 'u' &&
               nm[2] == 'o' && nm[3] == 't') {
        decoded = '"';
    } else if (n == 4 && nm[0] == 'a' && nm[1] == 'p' &&
               nm[2] == 'o' && nm[3] == 's') {
        decoded = '\'';
    } else {
        /* 未定義の実体は外部実体等であり得るため
         * 読み込まず理由付きで拒否する。 */
        return fail(p, JX_DET_UNKNOWN_ENTITY, start);
    }
    return pool_putc(p, decoded);
}

/* 属性値を読む。pos は開き引用符。タブ・改行は
 * 空白へ正規化する (文字参照はそのまま)。 */
static int xml_attr_value(parser *p, uint32_t *off,
                          uint32_t *len) {
    int quote = peek(p);
    if (quote != '"' && quote != '\'') {
        return fail(p, JX_DET_BAD_ATTR, p->pos);
    }
    size_t start = p->pos;
    p->pos++;
    *off = p->doc->pool_used;
    for (;;) {
        if (p->pos >= p->len) {
            return fail(p, JX_DET_BAD_ATTR, start);
        }
        uint8_t c = (uint8_t)p->s[p->pos];
        if (c == quote) {
            p->pos++;
            break;
        }
        if (c == '<') {
            return fail(p, JX_DET_BAD_ATTR, p->pos);
        }
        if (c == '&') {
            if (xml_entity(p) != 0) {
                return -1;
            }
            continue;
        }
        if (c == '\t' || c == '\n' || c == '\r') {
            if (c == '\r' && p->pos + 1 < p->len &&
                p->s[p->pos + 1] == '\n') {
                p->pos++;
            }
            p->pos++;
            if (pool_putc(p, ' ') != 0) {
                return -1;
            }
            continue;
        }
        if (c < 0x20) {
            return fail(p, JX_DET_CONTROL_CHAR, p->pos);
        }
        uint32_t cp = 0;
        int step = utf8_decode(p->s, p->len, p->pos, &cp);
        if (step < 1 || !xml_char_ok(cp)) {
            return fail(p, JX_DET_BAD_ATTR, p->pos);
        }
        if (pool_putn(p, p->s + p->pos, (size_t)step) != 0) {
            return -1;
        }
        p->pos += (size_t)step;
    }
    *len = p->doc->pool_used - *off;
    return 0;
}

static int xml_comment(parser *p) {
    size_t start = p->pos;
    p->pos += 4; /* <!-- */
    size_t content_start = p->pos;
    for (;;) {
        if (p->pos + 2 >= p->len + 1 || p->pos >= p->len) {
            return fail(p, JX_DET_BAD_COMMENT, start);
        }
        if (p->s[p->pos] == '-' && p->pos + 1 < p->len &&
            p->s[p->pos + 1] == '-') {
            if (p->pos + 2 < p->len &&
                p->s[p->pos + 2] == '>') {
                int node = new_node(p, JX_COMMENT, start);
                if (node < 0) {
                    return -1;
                }
                uint32_t off = p->doc->pool_used;
                if (pool_putn(p, p->s + content_start,
                              p->pos - content_start) != 0) {
                    return -1;
                }
                p->doc->nodes[node].str_off = off;
                p->doc->nodes[node].str_len =
                    (uint32_t)(p->pos - content_start);
                p->pos += 3;
                return node;
            }
            return fail(p, JX_DET_BAD_COMMENT, p->pos);
        }
        uint32_t cp = 0;
        int step = utf8_decode(p->s, p->len, p->pos, &cp);
        if (step < 1 || !xml_char_ok(cp)) {
            return fail(p, JX_DET_BAD_COMMENT, p->pos);
        }
        p->pos += (size_t)step;
    }
}

static int xml_cdata(parser *p) {
    size_t start = p->pos;
    p->pos += 9; /* <![CDATA[ */
    size_t content_start = p->pos;
    for (;;) {
        if (p->pos >= p->len) {
            return fail(p, JX_DET_BAD_CDATA, start);
        }
        if (starts_with(p, "]]>")) {
            int node = new_node(p, JX_CDATA, start);
            if (node < 0) {
                return -1;
            }
            uint32_t off = p->doc->pool_used;
            if (pool_putn(p, p->s + content_start,
                          p->pos - content_start) != 0) {
                return -1;
            }
            p->doc->nodes[node].str_off = off;
            p->doc->nodes[node].str_len =
                (uint32_t)(p->pos - content_start);
            p->pos += 3;
            return node;
        }
        uint32_t cp = 0;
        int step = utf8_decode(p->s, p->len, p->pos, &cp);
        if (step < 1 || !xml_char_ok(cp)) {
            return fail(p, JX_DET_BAD_CDATA, p->pos);
        }
        p->pos += (size_t)step;
    }
}

/* 処理命令 <?対象 データ?>。XML 宣言もここで読む。
 * at_start は入力先頭 (BOM の直後) のとき真。 */
static int xml_pi(parser *p, int at_start) {
    size_t start = p->pos;
    p->pos += 2; /* <? */
    uint32_t toff = 0;
    uint32_t tlen = 0;
    if (xml_name(p, &toff, &tlen) != 0) {
        return -1;
    }
    const char *target = p->doc->pool + toff;
    int is_xml = tlen == 3 && target[0] == 'x' &&
                 target[1] == 'm' && target[2] == 'l';
    int xml_like = tlen == 3 &&
                   (target[0] == 'x' || target[0] == 'X') &&
                   (target[1] == 'm' || target[1] == 'M') &&
                   (target[2] == 'l' || target[2] == 'L');
    if (xml_like && !(is_xml && at_start)) {
        return fail(p, JX_DET_BAD_PI, start);
    }
    size_t data_start = p->pos;
    if (!starts_with(p, "?>")) {
        if (xml_skip_ws(p) == 0) {
            return fail(p, JX_DET_BAD_PI, p->pos);
        }
        data_start = p->pos;
        while (p->pos < p->len && !starts_with(p, "?>")) {
            uint32_t cp = 0;
            int step = utf8_decode(p->s, p->len, p->pos, &cp);
            if (step < 1 || !xml_char_ok(cp)) {
                return fail(p, JX_DET_BAD_PI, p->pos);
            }
            p->pos += (size_t)step;
        }
        if (p->pos >= p->len) {
            return fail(p, JX_DET_BAD_PI, start);
        }
    }
    size_t data_end = p->pos;
    p->pos += 2; /* ?> */
    /* XML 宣言の文字コード宣言を確かめる。 */
    if (is_xml) {
        const char *d = p->s + data_start;
        size_t dn = data_end - data_start;
        for (size_t i = 0; i + 8 <= dn; i++) {
            if (d[i] == 'e' && d[i + 1] == 'n' &&
                d[i + 2] == 'c' && d[i + 3] == 'o' &&
                d[i + 4] == 'd' && d[i + 5] == 'i' &&
                d[i + 6] == 'n' && d[i + 7] == 'g') {
                size_t j = i + 8;
                while (j < dn && xml_is_ws((uint8_t)d[j])) {
                    j++;
                }
                if (j >= dn || d[j] != '=') {
                    return fail(p, JX_DET_BAD_PI, start);
                }
                j++;
                while (j < dn && xml_is_ws((uint8_t)d[j])) {
                    j++;
                }
                if (j >= dn || (d[j] != '"' && d[j] != '\'')) {
                    return fail(p, JX_DET_BAD_PI, start);
                }
                int q = d[j++];
                size_t vs = j;
                while (j < dn && d[j] != q) {
                    j++;
                }
                /* utf-8 / us-ascii (大小無視) のみ。 */
                char enc[16];
                size_t en = j - vs;
                if (en >= sizeof(enc)) {
                    return fail(p, JX_DET_ENCODING, start);
                }
                for (size_t k = 0; k < en; k++) {
                    char ch = d[vs + k];
                    if (ch >= 'A' && ch <= 'Z') {
                        ch = (char)(ch - 'A' + 'a');
                    }
                    enc[k] = ch;
                }
                enc[en] = '\0';
                int ok = 0;
                const char *names[2] = {"utf-8", "us-ascii"};
                for (int t = 0; t < 2; t++) {
                    size_t k = 0;
                    while (names[t][k] != '\0' &&
                           enc[k] == names[t][k]) {
                        k++;
                    }
                    if (names[t][k] == '\0' && enc[k] == '\0') {
                        ok = 1;
                    }
                }
                if (!ok) {
                    return fail(p, JX_DET_ENCODING, start);
                }
                break;
            }
        }
    }
    int node = new_node(p, JX_PI, start);
    if (node < 0) {
        return -1;
    }
    p->doc->nodes[node].str_off = toff;
    p->doc->nodes[node].str_len = tlen;
    uint32_t doff = p->doc->pool_used;
    if (pool_putn(p, p->s + data_start,
                  data_end - data_start) != 0) {
        return -1;
    }
    p->doc->nodes[node].aux_off = doff;
    p->doc->nodes[node].aux_len =
        (uint32_t)(data_end - data_start);
    return node;
}

/* DOCTYPE。外部参照と実体宣言は読み込まず拒否する。
 * 単純な <!DOCTYPE 名前> だけノードにする。 */
static int xml_doctype(parser *p) {
    size_t start = p->pos;
    p->pos += 9; /* <!DOCTYPE */
    if (xml_skip_ws(p) == 0) {
        return fail(p, JX_DET_BAD_MARKUP, p->pos);
    }
    uint32_t noff = 0;
    uint32_t nlen = 0;
    if (xml_name(p, &noff, &nlen) != 0) {
        return -1;
    }
    xml_skip_ws(p);
    if (starts_with(p, "SYSTEM") || starts_with(p, "PUBLIC")) {
        return fail(p, JX_DET_EXTERNAL_DTD, start);
    }
    if (peek(p) == '[') {
        /* 内部サブセット: 実体宣言とパラメータ実体
         * 参照があれば拒否し、他は読み飛ばす。 */
        p->pos++;
        int quote = 0;
        for (;;) {
            if (p->pos >= p->len) {
                return fail(p, JX_DET_BAD_MARKUP, start);
            }
            char c = p->s[p->pos];
            if (quote != 0) {
                if (c == quote) {
                    quote = 0;
                }
                p->pos++;
                continue;
            }
            if (c == '"' || c == '\'') {
                quote = c;
                p->pos++;
                continue;
            }
            if (c == ']') {
                p->pos++;
                break;
            }
            if (c == '%') {
                return fail(p, JX_DET_EXTERNAL_DTD, p->pos);
            }
            if (starts_with(p, "<!ENTITY")) {
                return fail(p, JX_DET_EXTERNAL_DTD, p->pos);
            }
            p->pos++;
        }
        xml_skip_ws(p);
    }
    if (peek(p) != '>') {
        return fail(p, JX_DET_BAD_MARKUP, p->pos);
    }
    p->pos++;
    int node = new_node(p, JX_DOCTYPE, start);
    if (node < 0) {
        return -1;
    }
    p->doc->nodes[node].str_off = noff;
    p->doc->nodes[node].str_len = nlen;
    return node;
}

/* テキスト run を読み TEXT ノードにする。'<' の
 * 手前まで。改行は \n へ正規化する。 */
static int xml_text(parser *p) {
    size_t start = p->pos;
    uint32_t off = p->doc->pool_used;
    while (p->pos < p->len && p->s[p->pos] != '<') {
        if (starts_with(p, "]]>")) {
            return fail(p, JX_DET_BAD_MARKUP, p->pos);
        }
        uint8_t c = (uint8_t)p->s[p->pos];
        if (c == '&') {
            if (xml_entity(p) != 0) {
                return -1;
            }
            continue;
        }
        if (c == '\r') {
            p->pos++;
            if (peek(p) == '\n') {
                p->pos++;
            }
            if (pool_putc(p, '\n') != 0) {
                return -1;
            }
            continue;
        }
        if (c < 0x20 && c != '\t' && c != '\n') {
            return fail(p, JX_DET_CONTROL_CHAR, p->pos);
        }
        uint32_t cp = 0;
        int step = utf8_decode(p->s, p->len, p->pos, &cp);
        if (step < 1 || !xml_char_ok(cp)) {
            return fail(p, JX_DET_BAD_MARKUP, p->pos);
        }
        if (pool_putn(p, p->s + p->pos, (size_t)step) != 0) {
            return -1;
        }
        p->pos += (size_t)step;
    }
    int node = new_node(p, JX_TEXT, start);
    if (node < 0) {
        return -1;
    }
    p->doc->nodes[node].str_off = off;
    p->doc->nodes[node].str_len = p->doc->pool_used - off;
    return node;
}

static int xml_element(parser *p, int depth) {
    size_t start = p->pos;
    if (depth > JX_MAX_DEPTH) {
        return fail(p, JX_DET_TOO_DEEP, start);
    }
    p->pos++; /* < */
    uint32_t noff = 0;
    uint32_t nlen = 0;
    if (xml_name(p, &noff, &nlen) != 0) {
        return -1;
    }
    int node = new_node(p, JX_ELEMENT, start);
    if (node < 0) {
        return -1;
    }
    p->doc->nodes[node].str_off = noff;
    p->doc->nodes[node].str_len = nlen;
    /* 属性。 */
    for (;;) {
        int had_ws = xml_skip_ws(p);
        if (starts_with(p, "/>")) {
            p->pos += 2;
            return node;
        }
        if (peek(p) == '>') {
            p->pos++;
            break;
        }
        if (p->pos >= p->len) {
            return fail(p, JX_DET_UNCLOSED_TAG, start);
        }
        if (!had_ws) {
            return fail(p, JX_DET_BAD_ATTR, p->pos);
        }
        size_t attr_pos = p->pos;
        uint32_t aoff = 0;
        uint32_t alen = 0;
        if (xml_name(p, &aoff, &alen) != 0) {
            return -1;
        }
        /* 重複属性の検査。 */
        for (int ch = p->doc->nodes[node].first_child;
             ch >= 0; ch = p->doc->nodes[ch].next_sibling) {
            const jx_node *an = &p->doc->nodes[ch];
            if (an->kind != JX_ATTR || an->str_len != alen) {
                continue;
            }
            int same = 1;
            for (uint32_t i = 0; i < alen; i++) {
                if (p->doc->pool[an->str_off + i] !=
                    p->doc->pool[aoff + i]) {
                    same = 0;
                    break;
                }
            }
            if (same) {
                return fail(p, JX_DET_DUP_ATTR, attr_pos);
            }
        }
        xml_skip_ws(p);
        if (peek(p) != '=') {
            return fail(p, JX_DET_BAD_ATTR, p->pos);
        }
        p->pos++;
        xml_skip_ws(p);
        uint32_t voff = 0;
        uint32_t vlen = 0;
        if (xml_attr_value(p, &voff, &vlen) != 0) {
            return -1;
        }
        int attr = new_node(p, JX_ATTR, attr_pos);
        if (attr < 0) {
            return -1;
        }
        p->doc->nodes[attr].str_off = aoff;
        p->doc->nodes[attr].str_len = alen;
        p->doc->nodes[attr].aux_off = voff;
        p->doc->nodes[attr].aux_len = vlen;
        add_child(p, node, attr);
    }
    /* 内容。 */
    for (;;) {
        if (p->pos >= p->len) {
            return fail(p, JX_DET_UNCLOSED_TAG, start);
        }
        if (starts_with(p, "</")) {
            size_t end_pos = p->pos;
            p->pos += 2;
            uint32_t eoff = 0;
            uint32_t elen = 0;
            if (xml_name(p, &eoff, &elen) != 0) {
                return -1;
            }
            xml_skip_ws(p);
            if (peek(p) != '>') {
                return fail(p, JX_DET_BAD_MARKUP, p->pos);
            }
            p->pos++;
            if (elen != nlen) {
                return fail(p, JX_DET_MISMATCH_TAG, end_pos);
            }
            for (uint32_t i = 0; i < nlen; i++) {
                if (p->doc->pool[noff + i] !=
                    p->doc->pool[eoff + i]) {
                    return fail(p, JX_DET_MISMATCH_TAG,
                                end_pos);
                }
            }
            return node;
        }
        int child;
        if (starts_with(p, "<!--")) {
            child = xml_comment(p);
        } else if (starts_with(p, "<![CDATA[")) {
            child = xml_cdata(p);
        } else if (starts_with(p, "<?")) {
            child = xml_pi(p, 0);
        } else if (starts_with(p, "<!")) {
            return fail(p, JX_DET_BAD_MARKUP, p->pos);
        } else if (peek(p) == '<') {
            child = xml_element(p, depth + 1);
        } else {
            child = xml_text(p);
        }
        if (child < 0) {
            return -1;
        }
        add_child(p, node, child);
    }
}

static int parse_xml(parser *p, size_t bom_len) {
    int doc_node = new_node(p, JX_DOCUMENT, 0);
    if (doc_node < 0) {
        return -1;
    }
    int root_seen = 0;
    int doctype_seen = 0;
    for (;;) {
        /* ルート要素の外の空白は捨てる。 */
        size_t save = p->pos;
        xml_skip_ws(p);
        if (p->pos >= p->len) {
            break;
        }
        if (peek(p) != '<') {
            return fail(p, JX_DET_TEXT_OUTSIDE, p->pos);
        }
        int child;
        if (starts_with(p, "<!--")) {
            child = xml_comment(p);
        } else if (starts_with(p, "<?")) {
            child = xml_pi(p, save == bom_len && p->pos == bom_len);
        } else if (starts_with(p, "<!DOCTYPE")) {
            if (doctype_seen || root_seen) {
                return fail(p, JX_DET_BAD_MARKUP, p->pos);
            }
            doctype_seen = 1;
            child = xml_doctype(p);
        } else if (starts_with(p, "<!")) {
            return fail(p, JX_DET_BAD_MARKUP, p->pos);
        } else if (starts_with(p, "</")) {
            return fail(p, JX_DET_MISMATCH_TAG, p->pos);
        } else {
            if (root_seen) {
                return fail(p, JX_DET_MULTI_ROOT, p->pos);
            }
            root_seen = 1;
            child = xml_element(p, 1);
        }
        if (child < 0) {
            return -1;
        }
        add_child(p, doc_node, child);
    }
    if (!root_seen) {
        return fail(p, JX_DET_NO_ROOT, p->len);
    }
    p->doc->root = doc_node;
    return 0;
}

int jx_parse(jx_doc *doc, const char *text, size_t len,
             int format) {
    doc->node_count = 0;
    doc->pool_used = 0;
    doc->root = -1;
    doc->format = JX_FMT_AUTO;
    doc->err_code = JX_OK;
    doc->err_detail = JX_DET_NONE;
    doc->err_pos = 0;
    doc->err_line = 1;
    doc->err_col = 1;
    parser p;
    p.doc = doc;
    p.s = text;
    p.len = len;
    p.pos = 0;
    if (len > JX_MAX_INPUT) {
        fail(&p, JX_DET_TOO_BIG, JX_MAX_INPUT);
        jx_line_col(text, len, doc->err_pos, &doc->err_line,
                    &doc->err_col);
        return doc->err_code;
    }
    /* BOM を読み飛ばす。 */
    size_t bom_len = 0;
    if (len >= 3 && (uint8_t)text[0] == 0xEF &&
        (uint8_t)text[1] == 0xBB && (uint8_t)text[2] == 0xBF) {
        bom_len = 3;
        p.pos = 3;
    }
    /* 空かどうかと形式の自動判定。 */
    size_t probe = p.pos;
    while (probe < len &&
           (text[probe] == ' ' || text[probe] == '\t' ||
            text[probe] == '\n' || text[probe] == '\r')) {
        probe++;
    }
    if (probe >= len) {
        fail(&p, JX_DET_EMPTY, probe);
        jx_line_col(text, len, doc->err_pos, &doc->err_line,
                    &doc->err_col);
        return doc->err_code;
    }
    int fmt = format;
    if (fmt == JX_FMT_AUTO) {
        fmt = text[probe] == '<' ? JX_FMT_XML : JX_FMT_JSON;
    }
    doc->format = fmt;
    int rc = fmt == JX_FMT_XML ? parse_xml(&p, bom_len)
                               : parse_json(&p);
    if (rc != 0) {
        jx_line_col(text, len, doc->err_pos, &doc->err_line,
                    &doc->err_col);
        return doc->err_code;
    }
    return JX_OK;
}

/* ---- 整形・圧縮の出力 ---- */

typedef struct {
    const jx_doc *doc;
    char *out;
    size_t cap;
    size_t len;
    int overflow;
    int pretty;
} writer;

static void w_putc(writer *w, char c) {
    if (w->len + 1 >= w->cap) {
        w->overflow = 1;
        return;
    }
    w->out[w->len++] = c;
}

static void w_putn(writer *w, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        w_putc(w, s[i]);
    }
}

static void w_puts(writer *w, const char *s) {
    while (*s != '\0') {
        w_putc(w, *s++);
    }
}

static void w_indent(writer *w, int depth) {
    for (int i = 0; i < depth * 2; i++) {
        w_putc(w, ' ');
    }
}

static void w_json_string(writer *w, const char *s,
                          uint32_t n) {
    static const char hexd[] = "0123456789abcdef";
    w_putc(w, '"');
    for (uint32_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)s[i];
        switch (c) {
        case '"': w_puts(w, "\\\""); break;
        case '\\': w_puts(w, "\\\\"); break;
        case '\b': w_puts(w, "\\b"); break;
        case '\f': w_puts(w, "\\f"); break;
        case '\n': w_puts(w, "\\n"); break;
        case '\r': w_puts(w, "\\r"); break;
        case '\t': w_puts(w, "\\t"); break;
        default:
            if (c < 0x20) {
                w_puts(w, "\\u00");
                w_putc(w, hexd[(c >> 4) & 0xF]);
                w_putc(w, hexd[c & 0xF]);
            } else {
                w_putc(w, (char)c);
            }
            break;
        }
    }
    w_putc(w, '"');
}

static void fmt_json(writer *w, int node, int depth) {
    const jx_node *nd = &w->doc->nodes[node];
    uint32_t n = 0;
    const char *s = jx_node_str(w->doc, node, &n);
    switch (nd->kind) {
    case JX_NULL:
        w_puts(w, "null");
        return;
    case JX_BOOL:
        w_puts(w, nd->flag ? "true" : "false");
        return;
    case JX_NUMBER:
        w_putn(w, s, n);
        return;
    case JX_STRING:
        w_json_string(w, s, n);
        return;
    case JX_ARRAY:
    case JX_OBJECT: {
        int is_obj = nd->kind == JX_OBJECT;
        w_putc(w, is_obj ? '{' : '[');
        int first = 1;
        for (int ch = nd->first_child; ch >= 0;
             ch = w->doc->nodes[ch].next_sibling) {
            if (!first) {
                w_putc(w, ',');
            }
            first = 0;
            if (w->pretty) {
                w_putc(w, '\n');
                w_indent(w, depth + 1);
            }
            if (is_obj) {
                uint32_t kn = 0;
                const char *ks =
                    jx_node_str(w->doc, ch, &kn);
                w_json_string(w, ks, kn);
                w_putc(w, ':');
                if (w->pretty) {
                    w_putc(w, ' ');
                }
                int val = w->doc->nodes[ch].first_child;
                if (val >= 0) {
                    fmt_json(w, val, depth + 1);
                }
            } else {
                fmt_json(w, ch, depth + 1);
            }
        }
        if (!first && w->pretty) {
            w_putc(w, '\n');
            w_indent(w, depth);
        }
        w_putc(w, is_obj ? '}' : ']');
        return;
    }
    default:
        return;
    }
}

static void w_xml_text(writer *w, const char *s, uint32_t n,
                       int attr) {
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '&') {
            w_puts(w, "&amp;");
        } else if (c == '<') {
            w_puts(w, "&lt;");
        } else if (c == '>' && !attr) {
            w_puts(w, "&gt;");
        } else if (c == '"' && attr) {
            w_puts(w, "&quot;");
        } else if (c == '\r') {
            w_puts(w, "&#13;");
        } else if (c == '\t' && attr) {
            w_puts(w, "&#9;");
        } else if (c == '\n' && attr) {
            w_puts(w, "&#10;");
        } else {
            w_putc(w, c);
        }
    }
}

static int text_is_ws(const jx_doc *doc, int node) {
    uint32_t n = 0;
    const char *s = jx_node_str(doc, node, &n);
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            return 0;
        }
    }
    return 1;
}

/* inline_mode: 混合内容の中では空白を足さない。 */
static void fmt_xml(writer *w, int node, int depth,
                    int inline_mode) {
    const jx_node *nd = &w->doc->nodes[node];
    uint32_t n = 0;
    const char *s = jx_node_str(w->doc, node, &n);
    uint32_t an = 0;
    const char *aux = jx_node_aux(w->doc, node, &an);
    switch (nd->kind) {
    case JX_DOCUMENT: {
        int first = 1;
        for (int ch = nd->first_child; ch >= 0;
             ch = w->doc->nodes[ch].next_sibling) {
            if (!first && w->pretty) {
                w_putc(w, '\n');
            }
            first = 0;
            fmt_xml(w, ch, 0, 0);
        }
        return;
    }
    case JX_DOCTYPE:
        w_puts(w, "<!DOCTYPE ");
        w_putn(w, s, n);
        w_putc(w, '>');
        return;
    case JX_COMMENT:
        w_puts(w, "<!--");
        w_putn(w, s, n);
        w_puts(w, "-->");
        return;
    case JX_CDATA:
        w_puts(w, "<![CDATA[");
        w_putn(w, s, n);
        w_puts(w, "]]>");
        return;
    case JX_PI:
        w_puts(w, "<?");
        w_putn(w, s, n);
        if (an > 0) {
            w_putc(w, ' ');
            w_putn(w, aux, an);
        }
        w_puts(w, "?>");
        return;
    case JX_TEXT:
        w_xml_text(w, s, n, 0);
        return;
    case JX_ELEMENT: {
        /* 内容の性質を調べる。 */
        int has_content = 0;
        int has_text = 0;
        for (int ch = nd->first_child; ch >= 0;
             ch = w->doc->nodes[ch].next_sibling) {
            int k = w->doc->nodes[ch].kind;
            if (k == JX_ATTR) {
                continue;
            }
            if (k == JX_TEXT && text_is_ws(w->doc, ch)) {
                continue;
            }
            has_content = 1;
            if (k == JX_TEXT || k == JX_CDATA) {
                has_text = 1;
            }
        }
        w_putc(w, '<');
        w_putn(w, s, n);
        for (int ch = nd->first_child; ch >= 0;
             ch = w->doc->nodes[ch].next_sibling) {
            const jx_node *at = &w->doc->nodes[ch];
            if (at->kind != JX_ATTR) {
                continue;
            }
            uint32_t kn = 0;
            const char *ks = jx_node_str(w->doc, ch, &kn);
            uint32_t vn = 0;
            const char *vs = jx_node_aux(w->doc, ch, &vn);
            w_putc(w, ' ');
            w_putn(w, ks, kn);
            w_puts(w, "=\"");
            w_xml_text(w, vs, vn, 1);
            w_putc(w, '"');
        }
        if (!has_content) {
            /* 空白だけのテキストは中身として残す
             * (圧縮でも落とさない)。 */
            int ws_child = -1;
            for (int ch = nd->first_child; ch >= 0;
                 ch = w->doc->nodes[ch].next_sibling) {
                if (w->doc->nodes[ch].kind == JX_TEXT) {
                    ws_child = ch;
                    break;
                }
            }
            if (ws_child < 0) {
                w_puts(w, "/>");
                return;
            }
            w_putc(w, '>');
            fmt_xml(w, ws_child, depth + 1, 1);
            w_puts(w, "</");
            w_putn(w, s, n);
            w_putc(w, '>');
            return;
        }
        w_putc(w, '>');
        int block = w->pretty && !inline_mode && !has_text;
        for (int ch = nd->first_child; ch >= 0;
             ch = w->doc->nodes[ch].next_sibling) {
            int k = w->doc->nodes[ch].kind;
            if (k == JX_ATTR) {
                continue;
            }
            if (k == JX_TEXT && text_is_ws(w->doc, ch) &&
                (block || !has_text)) {
                /* 要素間の空白だけのテキストは落とす。 */
                continue;
            }
            if (block) {
                w_putc(w, '\n');
                w_indent(w, depth + 1);
            }
            fmt_xml(w, ch, depth + 1,
                    inline_mode || has_text || !w->pretty);
        }
        if (block) {
            w_putc(w, '\n');
            w_indent(w, depth);
        }
        w_puts(w, "</");
        w_putn(w, s, n);
        w_putc(w, '>');
        return;
    }
    default:
        return;
    }
}

static int format_common(const jx_doc *doc, char *out,
                         size_t cap, int pretty) {
    if (cap == 0 || doc->root < 0) {
        return -1;
    }
    writer w;
    w.doc = doc;
    w.out = out;
    w.cap = cap;
    w.len = 0;
    w.overflow = 0;
    w.pretty = pretty;
    if (doc->format == JX_FMT_XML) {
        fmt_xml(&w, doc->root, 0, 0);
    } else {
        fmt_json(&w, doc->root, 0);
    }
    out[w.len] = '\0';
    if (w.overflow) {
        return -1;
    }
    return (int)w.len;
}

int jx_format_pretty(const jx_doc *doc, char *out,
                     size_t cap) {
    return format_common(doc, out, cap, 1);
}

int jx_format_minified(const jx_doc *doc, char *out,
                       size_t cap) {
    return format_common(doc, out, cap, 0);
}
