/* PrismOS — EPUB 解析の純粋ロジック。 */
#include "epubcore.h"

static int starts_at(const char *s, size_t len, size_t pos,
                     const char *word) {
    size_t i = 0;
    while (word[i] != '\0') {
        if (pos + i >= len || s[pos + i] != word[i]) return 0;
        i++;
    }
    return 1;
}

static long find_str(const char *s, size_t len, size_t from,
                     const char *word) {
    for (size_t i = from; i < len; i++) {
        if (starts_at(s, len, i, word)) return (long)i;
    }
    return -1;
}

static void copy_range(char *out, size_t cap, const char *s,
                       size_t n) {
    if (cap == 0) return;
    if (n >= cap) n = cap - 1;
    for (size_t i = 0; i < n; i++) out[i] = s[i];
    out[n] = '\0';
}

/* 属性 name="value" の値を tag 範囲 [pos,end) から取る。 */
static int attr_value(const char *s, size_t pos, size_t end,
                      const char *name, char *out, size_t cap) {
    size_t nlen = 0;
    while (name[nlen] != '\0') nlen++;
    for (size_t i = pos; i + nlen < end; i++) {
        if (!starts_at(s, end, i, name)) continue;
        size_t j = i + nlen;
        while (j < end && (s[j] == ' ' || s[j] == '\t')) j++;
        if (j >= end || s[j] != '=') continue;
        j++;
        while (j < end && (s[j] == ' ' || s[j] == '\t')) j++;
        if (j >= end || (s[j] != '"' && s[j] != '\'')) {
            continue;
        }
        char quote = s[j++];
        size_t start = j;
        while (j < end && s[j] != quote) j++;
        copy_range(out, cap, s + start, j - start);
        return 0;
    }
    return -1;
}

int epub_find_opf(const char *xml, size_t len, char *out,
                  size_t cap) {
    long at = find_str(xml, len, 0, "full-path");
    if (at < 0) return -1;
    size_t end = (size_t)at;
    while (end < len && xml[end] != '>') end++;
    return attr_value(xml, (size_t)at, end, "full-path", out,
                      cap);
}

static int str_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

/* href の %XX と ../ ./ を解決して opf の置き場基準にする。 */
static void resolve_path(const char *opf_path, const char *href,
                         char *out, size_t cap) {
    char joined[EPUB_PATH_MAX * 2];
    size_t pos = 0;
    /* opf のディレクトリ部分。 */
    size_t dir_len = 0;
    for (size_t i = 0; opf_path[i] != '\0'; i++) {
        if (opf_path[i] == '/') dir_len = i + 1;
    }
    int absolute = href[0] == '/';
    if (!absolute) {
        for (size_t i = 0; i < dir_len &&
                           pos + 1 < sizeof(joined);
             i++) {
            joined[pos++] = opf_path[i];
        }
    }
    for (size_t i = absolute ? 1 : 0; href[i] != '\0' &&
                                      pos + 1 < sizeof(joined);
         i++) {
        if (href[i] == '%' && href[i + 1] != '\0' &&
            href[i + 2] != '\0') {
            int v = 0;
            int ok = 1;
            for (int k = 1; k <= 2; k++) {
                char c = href[i + k];
                v *= 16;
                if (c >= '0' && c <= '9') v += c - '0';
                else if (c >= 'a' && c <= 'f') v += c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') v += c - 'A' + 10;
                else ok = 0;
            }
            if (ok) {
                joined[pos++] = (char)v;
                i += 2;
                continue;
            }
        }
        if (href[i] == '#') break;
        joined[pos++] = href[i];
    }
    joined[pos] = '\0';
    /* ./ と ../ を畳む。 */
    char parts[16][EPUB_PATH_MAX];
    int count = 0;
    size_t i = 0;
    while (joined[i] != '\0' && count < 16) {
        size_t start = i;
        while (joined[i] != '\0' && joined[i] != '/') i++;
        size_t n = i - start;
        if (n == 2 && joined[start] == '.' &&
            joined[start + 1] == '.') {
            if (count > 0) count--;
        } else if (n > 0 &&
                   !(n == 1 && joined[start] == '.')) {
            copy_range(parts[count], EPUB_PATH_MAX,
                       joined + start, n);
            count++;
        }
        if (joined[i] == '/') i++;
    }
    size_t opos = 0;
    for (int k = 0; k < count; k++) {
        if (k > 0 && opos + 1 < cap) out[opos++] = '/';
        for (size_t j = 0; parts[k][j] != '\0' &&
                           opos + 1 < cap;
             j++) {
            out[opos++] = parts[k][j];
        }
    }
    if (cap > 0) out[opos] = '\0';
}

int epub_parse_opf(const char *opf, size_t len,
                   const char *opf_path, epub_book *book) {
    book->title[0] = '\0';
    book->chapter_count = 0;
    /* dc:title (名前空間接頭辞は問わない)。 */
    long t = find_str(opf, len, 0, ":title");
    if (t < 0) t = find_str(opf, len, 0, "<title");
    if (t >= 0) {
        long gt = find_str(opf, len, (size_t)t, ">");
        long lt = gt >= 0 ? find_str(opf, len, (size_t)gt, "<")
                          : -1;
        if (gt >= 0 && lt > gt) {
            char raw[EPUB_TITLE_MAX];
            copy_range(raw, sizeof(raw), opf + gt + 1,
                       (size_t)(lt - gt - 1));
            size_t rl = 0;
            while (raw[rl] != '\0') rl++;
            epub_xhtml_text(raw, rl, book->title,
                            EPUB_TITLE_MAX);
        }
    }
    /* manifest: id -> href。 */
    static char ids[EPUB_MAX_CHAPTERS][48];
    static char hrefs[EPUB_MAX_CHAPTERS][EPUB_PATH_MAX];
    int manifest = 0;
    size_t pos = 0;
    while (manifest < EPUB_MAX_CHAPTERS) {
        long at = find_str(opf, len, pos, "<item ");
        if (at < 0) at = find_str(opf, len, pos, "<item\t");
        if (at < 0) break;
        size_t end = (size_t)at;
        while (end < len && opf[end] != '>') end++;
        char id[48];
        char href[EPUB_PATH_MAX];
        if (attr_value(opf, (size_t)at, end, "id", id,
                       sizeof(id)) == 0 &&
            attr_value(opf, (size_t)at, end, "href", href,
                       sizeof(href)) == 0) {
            copy_range(ids[manifest], 48, id, sizeof(id));
            copy_range(hrefs[manifest], EPUB_PATH_MAX, href,
                       sizeof(href));
            manifest++;
        }
        pos = end + 1;
    }
    /* spine: itemref の順に章を並べる。 */
    pos = 0;
    while (book->chapter_count < EPUB_MAX_CHAPTERS) {
        long at = find_str(opf, len, pos, "<itemref");
        if (at < 0) break;
        size_t end = (size_t)at;
        while (end < len && opf[end] != '>') end++;
        char idref[48];
        if (attr_value(opf, (size_t)at, end, "idref", idref,
                       sizeof(idref)) == 0) {
            for (int i = 0; i < manifest; i++) {
                if (str_eq(ids[i], idref)) {
                    resolve_path(
                        opf_path, hrefs[i],
                        book->chapters[book->chapter_count],
                        EPUB_PATH_MAX);
                    book->chapter_count++;
                    break;
                }
            }
        }
        pos = end + 1;
    }
    if (book->chapter_count == 0) {
        /* spine が無ければ manifest の XHTML 順。 */
        for (int i = 0; i < manifest &&
                        book->chapter_count < EPUB_MAX_CHAPTERS;
             i++) {
            resolve_path(opf_path, hrefs[i],
                         book->chapters[book->chapter_count],
                         EPUB_PATH_MAX);
            book->chapter_count++;
        }
    }
    return book->chapter_count > 0 ? 0 : -1;
}

static int put_utf8(char *out, size_t cap, int pos, int cp) {
    char tmp[4];
    int n = 0;
    if (cp < 0x80) {
        tmp[n++] = (char)cp;
    } else if (cp < 0x800) {
        tmp[n++] = (char)(0xC0 | (cp >> 6));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        tmp[n++] = (char)(0xE0 | (cp >> 12));
        tmp[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    } else {
        tmp[n++] = (char)(0xF0 | (cp >> 18));
        tmp[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    }
    for (int i = 0; i < n; i++) {
        if (pos + 1 < (int)cap) out[pos] = tmp[i];
        pos++;
    }
    return pos;
}

static int is_block_tag(const char *tag) {
    static const char *names[] = {
        "p", "div", "br", "h1", "h2", "h3", "h4", "h5",
        "h6", "li", "tr", "blockquote", "section",
        "article", "hr", NULL};
    for (int i = 0; names[i] != NULL; i++) {
        if (str_eq(tag, names[i])) return 1;
    }
    return 0;
}

int epub_xhtml_text(const char *xhtml, size_t len, char *out,
                    size_t cap) {
    int pos = 0;
    size_t i = 0;
    int skip_depth = 0; /* head/style/script の中 */
    int last_space = 1;
    while (i < len) {
        if (xhtml[i] == '<') {
            /* コメントと宣言を飛ばす。 */
            if (starts_at(xhtml, len, i, "<!--")) {
                long e = find_str(xhtml, len, i, "-->");
                i = e >= 0 ? (size_t)e + 3 : len;
                continue;
            }
            size_t end = i;
            while (end < len && xhtml[end] != '>') end++;
            /* タグ名を取り出す。 */
            size_t j = i + 1;
            int closing = 0;
            if (j < end && xhtml[j] == '/') {
                closing = 1;
                j++;
            }
            char tag[24];
            size_t tn = 0;
            while (j < end && tn + 1 < sizeof(tag) &&
                   ((xhtml[j] >= 'a' && xhtml[j] <= 'z') ||
                    (xhtml[j] >= 'A' && xhtml[j] <= 'Z') ||
                    (xhtml[j] >= '0' && xhtml[j] <= '9'))) {
                char c = xhtml[j++];
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
                tag[tn++] = c;
            }
            tag[tn] = '\0';
            if (str_eq(tag, "head") || str_eq(tag, "style") ||
                str_eq(tag, "script") || str_eq(tag, "title")) {
                if (closing) {
                    if (skip_depth > 0) skip_depth--;
                } else if (end == 0 || xhtml[end - 1] != '/') {
                    skip_depth++;
                }
            } else if (skip_depth == 0 && is_block_tag(tag)) {
                if (pos > 0 && !last_space) {
                    if (pos + 1 < (int)cap) out[pos] = '\n';
                    pos++;
                    last_space = 1;
                }
            }
            i = end + 1;
            continue;
        }
        if (skip_depth > 0) {
            i++;
            continue;
        }
        if (xhtml[i] == '&') {
            long semi = -1;
            for (size_t k = i + 1; k < len && k < i + 12; k++) {
                if (xhtml[k] == ';') {
                    semi = (long)k;
                    break;
                }
            }
            if (semi > 0) {
                char ent[12];
                copy_range(ent, sizeof(ent), xhtml + i + 1,
                           (size_t)semi - i - 1);
                int cp = -1;
                if (str_eq(ent, "amp")) cp = '&';
                else if (str_eq(ent, "lt")) cp = '<';
                else if (str_eq(ent, "gt")) cp = '>';
                else if (str_eq(ent, "quot")) cp = '"';
                else if (str_eq(ent, "apos")) cp = '\'';
                else if (str_eq(ent, "nbsp")) cp = ' ';
                else if (ent[0] == '#') {
                    int v = 0;
                    int hex = ent[1] == 'x' || ent[1] == 'X';
                    int ok = 1;
                    for (size_t k = hex ? 2 : 1;
                         ent[k] != '\0'; k++) {
                        char c = ent[k];
                        v *= hex ? 16 : 10;
                        if (c >= '0' && c <= '9') v += c - '0';
                        else if (hex && c >= 'a' && c <= 'f') {
                            v += c - 'a' + 10;
                        } else if (hex && c >= 'A' && c <= 'F') {
                            v += c - 'A' + 10;
                        } else ok = 0;
                    }
                    if (ok && v > 0 && v < 0x110000) cp = v;
                }
                if (cp >= 0) {
                    pos = put_utf8(out, cap, pos, cp);
                    last_space = cp == ' ';
                    i = (size_t)semi + 1;
                    continue;
                }
            }
        }
        unsigned char c = (unsigned char)xhtml[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!last_space) {
                if (pos + 1 < (int)cap) out[pos] = ' ';
                pos++;
                last_space = 1;
            }
            i++;
            continue;
        }
        if (pos + 1 < (int)cap) out[pos] = (char)c;
        pos++;
        last_space = 0;
        i++;
    }
    if (cap > 0) {
        out[pos < (int)cap ? pos : (int)cap - 1] = '\0';
    }
    return pos;
}
