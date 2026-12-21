/* RSS フィードの走査。 */
#include "podcastcore.h"

static int starts(const char *p, const char *end,
                  const char *s) {
    while (*s) {
        if (p >= end || *p != *s) return 0;
        p++; s++;
    }
    return 1;
}
static const char *find_str(const char *p, const char *end,
                            const char *s) {
    for (; p < end; p++) {
        if (starts(p, end, s)) return p;
    }
    return NULL;
}
/* 実体参照を解きながら写す。 */
static void copy_text(char *dst, size_t cap, const char *p,
                      const char *end) {
    size_t o = 0;
    if (starts(p, end, "<![CDATA[")) {
        p += 9;
        const char *e = find_str(p, end, "]]>");
        if (e) end = e;
    }
    while (p < end && o + 1 < cap) {
        if (*p == '&') {
            if (starts(p, end, "&amp;")) {
                dst[o++] = '&'; p += 5; continue;
            }
            if (starts(p, end, "&lt;")) {
                dst[o++] = '<'; p += 4; continue;
            }
            if (starts(p, end, "&gt;")) {
                dst[o++] = '>'; p += 4; continue;
            }
            if (starts(p, end, "&quot;")) {
                dst[o++] = '"'; p += 6; continue;
            }
            if (starts(p, end, "&apos;")) {
                dst[o++] = '\''; p += 6; continue;
            }
        }
        if (*p == '<') break;
        dst[o++] = *p++;
    }
    dst[o] = '\0';
    /* 前後の空白を落とす。 */
    size_t b = 0;
    while (dst[b] == ' ' || dst[b] == '\n' || dst[b] == '\r' ||
           dst[b] == '\t') b++;
    if (b) {
        size_t i = 0;
        while (dst[b + i]) { dst[i] = dst[b + i]; i++; }
        dst[i] = '\0';
        o = i;
    }
    while (o > 0 && (dst[o - 1] == ' ' || dst[o - 1] == '\n' ||
                     dst[o - 1] == '\r' || dst[o - 1] == '\t')) {
        dst[--o] = '\0';
    }
}
/* 属性値 name="..." を写す。 */
static int attr(const char *p, const char *end,
                const char *name, char *dst, size_t cap) {
    const char *q = find_str(p, end, name);
    if (!q) return 0;
    q += 0;
    while (*name) { q++; name++; }
    if (q >= end || *q != '=') return 0;
    q++;
    if (q >= end || (*q != '"' && *q != '\'')) return 0;
    char quote = *q++;
    const char *e = q;
    while (e < end && *e != quote) e++;
    copy_text(dst, cap, q, e);
    return 1;
}

int pod_parse_feed(const char *xml, size_t len,
                   char *feed_title, size_t title_cap,
                   pod_episode *eps, int max_eps) {
    const char *end = xml + len;
    if (feed_title && title_cap) {
        feed_title[0] = '\0';
        const char *t = find_str(xml, end, "<title>");
        if (t) {
            const char *e = find_str(t, end, "</title>");
            if (e) copy_text(feed_title, title_cap, t + 7, e);
        }
    }
    int count = 0;
    const char *p = xml;
    while (count < max_eps) {
        const char *item = find_str(p, end, "<item");
        if (!item) break;
        const char *item_end = find_str(item, end, "</item>");
        if (!item_end) item_end = end;
        pod_episode *ep = &eps[count];
        ep->title[0] = ep->url[0] = ep->type[0] = '\0';
        const char *t = find_str(item, item_end, "<title>");
        if (t) {
            const char *e = find_str(t, item_end, "</title>");
            if (e) {
                copy_text(ep->title, sizeof(ep->title), t + 7, e);
            }
        }
        const char *enc = find_str(item, item_end, "<enclosure");
        if (enc) {
            const char *tag_end = find_str(enc, item_end, ">");
            if (!tag_end) tag_end = item_end;
            (void)attr(enc, tag_end, "url", ep->url,
                       sizeof(ep->url));
            (void)attr(enc, tag_end, "type", ep->type,
                       sizeof(ep->type));
        }
        if (ep->url[0]) count++;
        p = item_end + 7;
        if (p > end) break;
    }
    return count;
}

int pod_url_playable(const char *url) {
    size_t n = 0;
    while (url[n]) n++;
    /* クエリを除いた末尾が .wav か。 */
    size_t e = n;
    for (size_t i = 0; i < n; i++) {
        if (url[i] == '?' || url[i] == '#') { e = i; break; }
    }
    if (e < 4) return 0;
    const char *s = url + e - 4;
    return s[0] == '.' &&
           (s[1] == 'w' || s[1] == 'W') &&
           (s[2] == 'a' || s[2] == 'A') &&
           (s[3] == 'v' || s[3] == 'V');
}
