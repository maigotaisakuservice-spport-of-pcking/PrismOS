/* PrismOS - 共有フォルダー管理の純粋ロジック。 */
#include "sharecore.h"

int share_parse_request(const char *line, char *path_out,
                        size_t path_cap, char *token_out,
                        size_t token_cap) {
    if (line == NULL || path_out == NULL || path_cap < 2 ||
        token_out == NULL || token_cap < 2) {
        return -1;
    }
    path_out[0] = '\0';
    token_out[0] = '\0';
    if (line[0] != 'G' || line[1] != 'E' || line[2] != 'T' ||
        line[3] != ' ') {
        return -1;
    }
    const char *p = line + 4;
    if (*p != '/') return -1;
    p++;
    size_t w = 0;
    while (*p != '\0' && *p != ' ' && *p != '?') {
        if (*p < 0x21 || *p >= 0x7F) return -1;
        if (w + 1 >= path_cap) return -1;
        path_out[w++] = *p++;
    }
    path_out[w] = '\0';
    if (*p == '?') {
        p++;
        while (*p != '\0' && *p != ' ') {
            /* k=value を探す */
            if (p[0] == 'k' && p[1] == '=') {
                p += 2;
                size_t tw = 0;
                while (*p != '\0' && *p != ' ' && *p != '&') {
                    if (tw + 1 >= token_cap) return -1;
                    token_out[tw++] = *p++;
                }
                token_out[tw] = '\0';
                break;
            }
            while (*p != '\0' && *p != ' ' && *p != '&') p++;
            if (*p == '&') p++;
        }
    }
    return 0;
}

int share_name_ok(const char *name) {
    if (name == NULL) return 0;
    size_t n = 0;
    for (size_t i = 0; name[i] != '\0'; i++) {
        char c = name[i];
        if (c <= ' ' || c >= 0x7F || c == '/' || c == '\\' ||
            c == '?' || c == '&' || c == '%') {
            return 0;
        }
        if (c == '.' && name[i + 1] == '.') return 0;
        n++;
    }
    return n >= 1 && n <= 31 && name[0] != '.';
}

static int ends_with(const char *s, const char *suffix) {
    size_t n = 0, m = 0;
    while (s[n] != '\0') n++;
    while (suffix[m] != '\0') m++;
    if (n < m) return 0;
    for (size_t i = 0; i < m; i++) {
        char a = s[n - m + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

const char *share_content_type(const char *name) {
    if (name == NULL) return "application/octet-stream";
    if (ends_with(name, ".txt") || ends_with(name, ".md")) {
        return "text/plain; charset=utf-8";
    }
    if (ends_with(name, ".html") || ends_with(name, ".htm")) {
        return "text/html; charset=utf-8";
    }
    if (ends_with(name, ".png")) return "image/png";
    if (ends_with(name, ".jpg") || ends_with(name, ".jpeg")) {
        return "image/jpeg";
    }
    if (ends_with(name, ".gif")) return "image/gif";
    if (ends_with(name, ".pdf")) return "application/pdf";
    if (ends_with(name, ".zip")) return "application/zip";
    if (ends_with(name, ".json")) return "application/json";
    return "application/octet-stream";
}

int share_token_eq(const char *a, const char *b) {
    if (a == NULL || b == NULL) return 0;
    size_t na = 0, nb = 0;
    while (a[na] != '\0') na++;
    while (b[nb] != '\0') nb++;
    uint32_t diff = (uint32_t)(na ^ nb);
    size_t n = na > nb ? na : nb;
    for (size_t i = 0; i < n; i++) {
        char ca = i < na ? a[i] : 0;
        char cb = i < nb ? b[i] : 0;
        diff |= (uint32_t)(ca ^ cb);
    }
    return diff == 0;
}
