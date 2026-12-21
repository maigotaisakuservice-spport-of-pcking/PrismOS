/* PrismOS — SVG 編集の純粋ロジック (71/110)。
 * 対応要素と制限は svgcore.h のとおり。整数のみ。 */
#include "svgcore.h"

static size_t svg_slen(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

const char *svg_shape_name(int type, int ja) {
    static const char *const en[6] = {"Rectangle", "Circle",
                                      "Ellipse", "Line",
                                      "Path", "Text"};
    static const char *const jp[6] = {"矩形", "円", "楕円",
                                      "線", "パス", "テキスト"};
    if (type < 0 || type > 5) {
        return "?";
    }
    return ja ? jp[type] : en[type];
}

/* ---- 書き出し ---- */

typedef struct {
    char *out;
    size_t cap;
    size_t pos;
    int err;
} svg_writer;

static void wput(svg_writer *w, const char *s) {
    size_t n = svg_slen(s);
    if (w->pos + n + 1 > w->cap) {
        w->err = 1;
        return;
    }
    for (size_t i = 0; i < n; i++) {
        w->out[w->pos++] = s[i];
    }
    w->out[w->pos] = '\0';
}

static void wnum(svg_writer *w, int v) {
    char buf[16];
    int p = 0;
    if (v < 0) {
        wput(w, "-");
        v = -v;
    }
    if (v == 0) {
        buf[p++] = '0';
    } else {
        char rev[12];
        int r = 0;
        while (v > 0) {
            rev[r++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (r > 0) {
            buf[p++] = rev[--r];
        }
    }
    buf[p] = '\0';
    wput(w, buf);
}

static void wcolor(svg_writer *w, uint32_t c) {
    static const char hexd[] = "0123456789ABCDEF";
    char buf[8];
    buf[0] = '#';
    for (int i = 0; i < 6; i++) {
        buf[1 + i] = hexd[(c >> (20 - 4 * i)) & 0xF];
    }
    buf[7] = '\0';
    wput(w, buf);
}

static void wesc(svg_writer *w, const char *s) {
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (s[i] == '&') {
            wput(w, "&amp;");
        } else if (s[i] == '<') {
            wput(w, "&lt;");
        } else if (s[i] == '>') {
            wput(w, "&gt;");
        } else {
            char one[2] = {s[i], '\0'};
            wput(w, one);
        }
    }
}

int svg_serialize(const svg_shape *shapes, int count,
                  int canvas_w, int canvas_h,
                  char *out, size_t cap) {
    svg_writer w;
    w.out = out;
    w.cap = cap;
    w.pos = 0;
    w.err = 0;
    if (cap > 0) {
        out[0] = '\0';
    }
    wput(&w, "<svg xmlns=\"http://www.w3.org/2000/svg\" "
             "width=\"");
    wnum(&w, canvas_w);
    wput(&w, "\" height=\"");
    wnum(&w, canvas_h);
    wput(&w, "\" viewBox=\"0 0 ");
    wnum(&w, canvas_w);
    wput(&w, " ");
    wnum(&w, canvas_h);
    wput(&w, "\">\n");
    for (int i = 0; i < count; i++) {
        const svg_shape *s = &shapes[i];
        switch (s->type) {
        case SVG_SHAPE_RECT:
            wput(&w, "<rect x=\"");
            wnum(&w, s->x);
            wput(&w, "\" y=\"");
            wnum(&w, s->y);
            wput(&w, "\" width=\"");
            wnum(&w, s->w);
            wput(&w, "\" height=\"");
            wnum(&w, s->h);
            wput(&w, "\" fill=\"");
            wcolor(&w, s->color);
            wput(&w, "\"/>\n");
            break;
        case SVG_SHAPE_CIRCLE:
            wput(&w, "<circle cx=\"");
            wnum(&w, s->x);
            wput(&w, "\" cy=\"");
            wnum(&w, s->y);
            wput(&w, "\" r=\"");
            wnum(&w, s->w);
            wput(&w, "\" fill=\"");
            wcolor(&w, s->color);
            wput(&w, "\"/>\n");
            break;
        case SVG_SHAPE_ELLIPSE:
            wput(&w, "<ellipse cx=\"");
            wnum(&w, s->x);
            wput(&w, "\" cy=\"");
            wnum(&w, s->y);
            wput(&w, "\" rx=\"");
            wnum(&w, s->w);
            wput(&w, "\" ry=\"");
            wnum(&w, s->h);
            wput(&w, "\" fill=\"");
            wcolor(&w, s->color);
            wput(&w, "\"/>\n");
            break;
        case SVG_SHAPE_LINE:
            wput(&w, "<line x1=\"");
            wnum(&w, s->x);
            wput(&w, "\" y1=\"");
            wnum(&w, s->y);
            wput(&w, "\" x2=\"");
            wnum(&w, s->x + s->w);
            wput(&w, "\" y2=\"");
            wnum(&w, s->y + s->h);
            wput(&w, "\" stroke=\"");
            wcolor(&w, s->color);
            wput(&w, "\" stroke-width=\"3\"/>\n");
            break;
        case SVG_SHAPE_POLYLINE:
            wput(&w, "<polyline points=\"");
            for (int p = 0; p < s->npts; p++) {
                if (p > 0) {
                    wput(&w, " ");
                }
                wnum(&w, s->pts[p][0]);
                wput(&w, ",");
                wnum(&w, s->pts[p][1]);
            }
            wput(&w, "\" fill=\"none\" stroke=\"");
            wcolor(&w, s->color);
            wput(&w, "\" stroke-width=\"3\"/>\n");
            break;
        case SVG_SHAPE_TEXT:
            wput(&w, "<text x=\"");
            wnum(&w, s->x);
            wput(&w, "\" y=\"");
            wnum(&w, s->y);
            wput(&w, "\" font-size=\"");
            wnum(&w, s->h > 0 ? s->h : 14);
            wput(&w, "\" fill=\"");
            wcolor(&w, s->color);
            wput(&w, "\">");
            wesc(&w, s->text);
            wput(&w, "</text>\n");
            break;
        default:
            break;
        }
    }
    wput(&w, "</svg>\n");
    if (w.err) {
        return -1;
    }
    return (int)w.pos;
}

/* ---- 読み込み ---- */

static int starts_with(const char *s, size_t len,
                       const char *prefix) {
    size_t n = svg_slen(prefix);
    if (len < n) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (s[i] != prefix[i]) {
            return 0;
        }
    }
    return 1;
}

/* 属性 name="..." の値を探す。見つかれば値の開始位置と
 * 長さを返す。属性名の直前が空白であることを要求して
 * 部分一致 (x と cx 等) を避ける。 */
static int find_attr(const char *tag, size_t len,
                     const char *name, const char **val,
                     size_t *vlen) {
    size_t n = svg_slen(name);
    for (size_t i = 0; i + n + 2 < len; i++) {
        if (i > 0 && tag[i - 1] != ' ' && tag[i - 1] != '\t' &&
            tag[i - 1] != '\n') {
            continue;
        }
        size_t j = 0;
        while (j < n && tag[i + j] == name[j]) {
            j++;
        }
        if (j != n || tag[i + n] != '=') {
            continue;
        }
        size_t q = i + n + 1;
        if (tag[q] != '"' && tag[q] != '\'') {
            continue;
        }
        char quote = tag[q];
        size_t start = q + 1;
        size_t e = start;
        while (e < len && tag[e] != quote) {
            e++;
        }
        *val = tag + start;
        *vlen = e - start;
        return 1;
    }
    return 0;
}

static int attr_int(const char *tag, size_t len,
                    const char *name, int dflt) {
    const char *v;
    size_t vl;
    if (!find_attr(tag, len, name, &v, &vl)) {
        return dflt;
    }
    size_t i = 0;
    int neg = 0;
    if (i < vl && v[i] == '-') {
        neg = 1;
        i++;
    }
    int num = 0;
    int any = 0;
    while (i < vl && v[i] >= '0' && v[i] <= '9') {
        num = num * 10 + (v[i] - '0');
        i++;
        any = 1;
    }
    if (!any) {
        return dflt;
    }
    /* 小数部は切り捨てる (整数座標のみ対応)。 */
    return neg ? -num : num;
}

static uint32_t attr_color(const char *tag, size_t len,
                           const char *name, uint32_t dflt) {
    const char *v;
    size_t vl;
    if (!find_attr(tag, len, name, &v, &vl)) {
        return dflt;
    }
    if (vl >= 4 && v[0] == 'n' && v[1] == 'o') {
        return dflt; /* none */
    }
    if (vl >= 7 && v[0] == '#') {
        uint32_t c = 0;
        for (int i = 1; i <= 6; i++) {
            char ch = v[i];
            int d;
            if (ch >= '0' && ch <= '9') {
                d = ch - '0';
            } else if (ch >= 'a' && ch <= 'f') {
                d = ch - 'a' + 10;
            } else if (ch >= 'A' && ch <= 'F') {
                d = ch - 'A' + 10;
            } else {
                return dflt;
            }
            c = (c << 4) | (uint32_t)d;
        }
        return c;
    }
    if (vl >= 4 && v[0] == '#') {
        /* #RGB 短縮形。 */
        uint32_t c = 0;
        for (int i = 1; i <= 3; i++) {
            char ch = v[i];
            int d;
            if (ch >= '0' && ch <= '9') {
                d = ch - '0';
            } else if (ch >= 'a' && ch <= 'f') {
                d = ch - 'a' + 10;
            } else if (ch >= 'A' && ch <= 'F') {
                d = ch - 'A' + 10;
            } else {
                return dflt;
            }
            c = (c << 8) | (uint32_t)(d * 17);
        }
        return c;
    }
    return dflt;
}

static void shape_clear(svg_shape *s) {
    for (size_t i = 0; i < sizeof(*s); i++) {
        ((uint8_t *)s)[i] = 0;
    }
}

int svg_parse(const char *text, size_t len,
              svg_shape *shapes, int max_shapes,
              int *canvas_w, int *canvas_h,
              int *unsupported_out) {
    int count = 0;
    int unsupported = 0;
    int saw_svg = 0;
    size_t i = 0;
    while (i < len) {
        if (text[i] != '<') {
            i++;
            continue;
        }
        /* タグの終わりまで。 */
        size_t e = i + 1;
        while (e < len && text[e] != '>') {
            e++;
        }
        if (e >= len) {
            break;
        }
        const char *tag = text + i + 1;
        size_t tlen = e - (i + 1);
        size_t next = e + 1;
        if (starts_with(tag, tlen, "svg ") ||
            starts_with(tag, tlen, "svg>") ||
            (tlen == 3 && starts_with(tag, tlen, "svg"))) {
            saw_svg = 1;
            if (canvas_w != NULL) {
                int v = attr_int(tag, tlen, "width", 0);
                if (v > 0) {
                    *canvas_w = v;
                }
            }
            if (canvas_h != NULL) {
                int v = attr_int(tag, tlen, "height", 0);
                if (v > 0) {
                    *canvas_h = v;
                }
            }
        } else if (starts_with(tag, tlen, "/") ||
                   starts_with(tag, tlen, "?") ||
                   starts_with(tag, tlen, "!")) {
            /* 終了・宣言・コメントは数えない。 */
        } else {
            svg_shape s;
            shape_clear(&s);
            int known = 1;
            if (starts_with(tag, tlen, "rect")) {
                s.type = SVG_SHAPE_RECT;
                s.x = attr_int(tag, tlen, "x", 0);
                s.y = attr_int(tag, tlen, "y", 0);
                s.w = attr_int(tag, tlen, "width", 0);
                s.h = attr_int(tag, tlen, "height", 0);
                s.color = attr_color(tag, tlen, "fill", 0);
            } else if (starts_with(tag, tlen, "circle")) {
                s.type = SVG_SHAPE_CIRCLE;
                s.x = attr_int(tag, tlen, "cx", 0);
                s.y = attr_int(tag, tlen, "cy", 0);
                s.w = attr_int(tag, tlen, "r", 0);
                s.h = s.w;
                s.color = attr_color(tag, tlen, "fill", 0);
            } else if (starts_with(tag, tlen, "ellipse")) {
                s.type = SVG_SHAPE_ELLIPSE;
                s.x = attr_int(tag, tlen, "cx", 0);
                s.y = attr_int(tag, tlen, "cy", 0);
                s.w = attr_int(tag, tlen, "rx", 0);
                s.h = attr_int(tag, tlen, "ry", 0);
                s.color = attr_color(tag, tlen, "fill", 0);
            } else if (starts_with(tag, tlen, "line")) {
                s.type = SVG_SHAPE_LINE;
                s.x = attr_int(tag, tlen, "x1", 0);
                s.y = attr_int(tag, tlen, "y1", 0);
                s.w = attr_int(tag, tlen, "x2", 0) - s.x;
                s.h = attr_int(tag, tlen, "y2", 0) - s.y;
                s.color = attr_color(tag, tlen, "stroke", 0);
            } else if (starts_with(tag, tlen, "polyline")) {
                s.type = SVG_SHAPE_POLYLINE;
                s.color = attr_color(tag, tlen, "stroke", 0);
                const char *v;
                size_t vl;
                if (find_attr(tag, tlen, "points", &v, &vl)) {
                    size_t p = 0;
                    while (p < vl && s.npts < SVG_MAX_POINTS) {
                        int vals[2];
                        int got = 0;
                        while (got < 2 && p < vl) {
                            while (p < vl &&
                                   (v[p] == ' ' || v[p] == ',' ||
                                    v[p] == '\t')) {
                                p++;
                            }
                            int neg = 0;
                            if (p < vl && v[p] == '-') {
                                neg = 1;
                                p++;
                            }
                            int num = 0;
                            int any = 0;
                            while (p < vl && v[p] >= '0' &&
                                   v[p] <= '9') {
                                num = num * 10 + (v[p] - '0');
                                p++;
                                any = 1;
                            }
                            if (!any) {
                                break;
                            }
                            vals[got++] = neg ? -num : num;
                        }
                        if (got == 2) {
                            s.pts[s.npts][0] = vals[0];
                            s.pts[s.npts][1] = vals[1];
                            s.npts++;
                        } else {
                            break;
                        }
                    }
                }
                if (s.npts > 0) {
                    s.x = s.pts[0][0];
                    s.y = s.pts[0][1];
                }
            } else if (starts_with(tag, tlen, "text")) {
                s.type = SVG_SHAPE_TEXT;
                s.x = attr_int(tag, tlen, "x", 0);
                s.y = attr_int(tag, tlen, "y", 0);
                s.h = attr_int(tag, tlen, "font-size", 14);
                s.color = attr_color(tag, tlen, "fill", 0);
                /* 次の '<' までが本文。 */
                size_t p = next;
                size_t o = 0;
                while (p < len && text[p] != '<' &&
                       o + 1 < SVG_TEXT_CAP) {
                    if (starts_with(text + p, len - p,
                                    "&amp;")) {
                        s.text[o++] = '&';
                        p += 5;
                    } else if (starts_with(text + p, len - p,
                                           "&lt;")) {
                        s.text[o++] = '<';
                        p += 4;
                    } else if (starts_with(text + p, len - p,
                                           "&gt;")) {
                        s.text[o++] = '>';
                        p += 4;
                    } else {
                        s.text[o++] = text[p++];
                    }
                }
                s.text[o] = '\0';
            } else {
                known = 0;
                unsupported++;
            }
            if (known && count < max_shapes) {
                shapes[count++] = s;
            }
        }
        i = next;
    }
    if (unsupported_out != NULL) {
        *unsupported_out = unsupported;
    }
    if (!saw_svg) {
        return -1;
    }
    return count;
}

/* ---- ラスタライズ ---- */

static void svg_put_px(uint8_t *rgb, int w, int h, int x, int y,
                   uint32_t c) {
    if (x < 0 || y < 0 || x >= w || y >= h) {
        return;
    }
    uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
    p[0] = (uint8_t)(c >> 16);
    p[1] = (uint8_t)(c >> 8);
    p[2] = (uint8_t)c;
}

static void draw_line_px(uint8_t *rgb, int w, int h, int x0,
                         int y0, int x1, int y1, uint32_t c,
                         int thick) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    int steps = adx > ady ? adx : ady;
    if (steps == 0) {
        steps = 1;
    }
    for (int i = 0; i <= steps; i++) {
        int x = x0 + dx * i / steps;
        int y = y0 + dy * i / steps;
        for (int oy = 0; oy < thick; oy++) {
            for (int ox = 0; ox < thick; ox++) {
                svg_put_px(rgb, w, h, x + ox, y + oy, c);
            }
        }
    }
}

void svg_rasterize(const svg_shape *shapes, int count,
                   uint8_t *rgb, int w, int h, uint32_t bg) {
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            svg_put_px(rgb, w, h, x, y, bg);
        }
    }
    for (int i = 0; i < count; i++) {
        const svg_shape *s = &shapes[i];
        switch (s->type) {
        case SVG_SHAPE_RECT:
            for (int y = s->y; y < s->y + s->h; y++) {
                for (int x = s->x; x < s->x + s->w; x++) {
                    svg_put_px(rgb, w, h, x, y, s->color);
                }
            }
            break;
        case SVG_SHAPE_CIRCLE:
        case SVG_SHAPE_ELLIPSE: {
            int rx = s->w > 0 ? s->w : 1;
            int ry = (s->type == SVG_SHAPE_CIRCLE ? s->w
                                                  : s->h);
            if (ry <= 0) {
                ry = 1;
            }
            for (int y = s->y - ry; y <= s->y + ry; y++) {
                for (int x = s->x - rx; x <= s->x + rx; x++) {
                    int ddx = x - s->x;
                    int ddy = y - s->y;
                    /* (dx/rx)^2 + (dy/ry)^2 <= 1 を整数で。 */
                    int64_t lhs = (int64_t)ddx * ddx * ry * ry +
                                  (int64_t)ddy * ddy * rx * rx;
                    int64_t rhs = (int64_t)rx * rx * ry * ry;
                    if (lhs <= rhs) {
                        svg_put_px(rgb, w, h, x, y, s->color);
                    }
                }
            }
            break;
        }
        case SVG_SHAPE_LINE:
            draw_line_px(rgb, w, h, s->x, s->y, s->x + s->w,
                         s->y + s->h, s->color, 3);
            break;
        case SVG_SHAPE_POLYLINE:
            for (int p = 1; p < s->npts; p++) {
                draw_line_px(rgb, w, h, s->pts[p - 1][0],
                             s->pts[p - 1][1], s->pts[p][0],
                             s->pts[p][1], s->color, 3);
            }
            break;
        default:
            break; /* text は呼び出し側 */
        }
    }
}
