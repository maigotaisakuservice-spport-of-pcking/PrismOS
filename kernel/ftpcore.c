/* PrismOS - FTP クライアントの純粋ロジック。
 * 仕様は ftpcore.h を参照。 */
#include "ftpcore.h"

int ftp_reply_code(const char *line, int *final_out) {
    if (line == NULL) return -1;
    for (int i = 0; i < 3; i++) {
        if (line[i] < '0' || line[i] > '9') return -1;
    }
    int code = (line[0] - '0') * 100 + (line[1] - '0') * 10 +
               (line[2] - '0');
    if (final_out != NULL) {
        *final_out = (line[3] == ' ' || line[3] == '\0');
    }
    return code;
}

int ftp_parse_pasv(const char *line, char *host_out,
                   size_t host_cap, uint16_t *port_out) {
    if (line == NULL || host_out == NULL || port_out == NULL) {
        return -1;
    }
    const char *p = line;
    while (*p != '\0' && *p != '(') p++;
    if (*p != '(') return -1;
    p++;
    int vals[6];
    for (int i = 0; i < 6; i++) {
        if (*p < '0' || *p > '9') return -1;
        int v = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10 + (*p - '0');
            if (v > 255) return -1;
            p++;
        }
        vals[i] = v;
        if (i < 5) {
            if (*p != ',') return -1;
            p++;
        }
    }
    if (*p != ')') return -1;
    /* "h1.h2.h3.h4" を組み立てる。 */
    size_t pos = 0;
    for (int i = 0; i < 4; i++) {
        if (i > 0) {
            if (pos + 1 >= host_cap) return -1;
            host_out[pos++] = '.';
        }
        char rev[4];
        int n = 0;
        int v = vals[i];
        if (v == 0) rev[n++] = '0';
        while (v > 0) {
            rev[n++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (n > 0) {
            if (pos + 1 >= host_cap) return -1;
            host_out[pos++] = rev[--n];
        }
    }
    host_out[pos] = '\0';
    *port_out = (uint16_t)(vals[4] * 256 + vals[5]);
    if (*port_out == 0) return -1;
    return 0;
}

static const char *skip_spaces(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

/* 空白区切りのトークンを 1 つ飛ばす。 */
static const char *skip_token(const char *p) {
    p = skip_spaces(p);
    while (*p != '\0' && *p != ' ' && *p != '\t') p++;
    return p;
}

static int copy_name(const char *p, ftp_row *out) {
    p = skip_spaces(p);
    /* シンボリックリンク "name -> target" は名前だけ。 */
    size_t n = 0;
    while (p[n] != '\0' && n + 1 < sizeof(out->name)) {
        if (p[n] == ' ' && p[n + 1] == '-' && p[n + 2] == '>') {
            break;
        }
        out->name[n] = p[n];
        n++;
    }
    while (n > 0 && (out->name[n - 1] == ' ' ||
                     out->name[n - 1] == '\r')) {
        n--;
    }
    out->name[n] = '\0';
    if (n == 0) return -1;
    if ((n == 1 && out->name[0] == '.') ||
        (n == 2 && out->name[0] == '.' &&
         out->name[1] == '.')) {
        return -2;
    }
    return 0;
}

int ftp_parse_list_line(const char *line, ftp_row *out) {
    if (line == NULL || out == NULL) return -1;
    out->name[0] = '\0';
    out->size = 0;
    out->is_dir = 0;
    const char *p = skip_spaces(line);
    if (*p == '\0') return -1;
    /* DOS 形式: MM-DD-YY  hh:mmAM <DIR> name
     *            MM-DD-YY  hh:mmPM 12345 name */
    if (p[0] >= '0' && p[0] <= '9' && p[2] == '-') {
        p = skip_token(p); /* 日付 */
        p = skip_token(p); /* 時刻 */
        p = skip_spaces(p);
        if (p[0] == '<') {
            out->is_dir = 1;
            p = skip_token(p);
        } else {
            uint32_t v = 0;
            int any = 0;
            while (*p >= '0' && *p <= '9') {
                v = v * 10u + (uint32_t)(*p - '0');
                p++;
                any = 1;
            }
            if (!any) return -1;
            out->size = v;
        }
        return copy_name(p, out);
    }
    /* Unix 形式: 権限 リンク数 所有者 グループ サイズ
     * 月 日 時刻/年 名前 */
    if (*p == 'd' || *p == '-' || *p == 'l') {
        out->is_dir = (*p == 'd');
        p = skip_token(p); /* 権限 */
        p = skip_token(p); /* リンク数 */
        p = skip_token(p); /* 所有者 */
        p = skip_token(p); /* グループ */
        p = skip_spaces(p);
        uint32_t v = 0;
        int any = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10u + (uint32_t)(*p - '0');
            p++;
            any = 1;
        }
        if (!any) return -1;
        out->size = v;
        p = skip_token(p); /* 月 */
        p = skip_token(p); /* 日 */
        p = skip_token(p); /* 時刻/年 */
        return copy_name(p, out);
    }
    return -1;
}

int ftp_name_ok(const char *name) {
    if (name == NULL || name[0] == '\0' || name[0] == '-') {
        return 0;
    }
    size_t n = 0;
    for (size_t i = 0; name[i] != '\0'; i++) {
        uint8_t c = (uint8_t)name[i];
        if (c < 0x20 || c == 0x7F) return 0;
        n++;
    }
    return n < FTP_NAME_CAP;
}

int ftp_local_name_ok(const char *name) {
    if (!ftp_name_ok(name)) return 0;
    size_t n = 0;
    for (size_t i = 0; name[i] != '\0'; i++) {
        if (name[i] == '/' || name[i] == '\\') return 0;
        n++;
    }
    if (n > 31) return 0;
    if (n == 1 && name[0] == '.') return 0;
    if (n == 2 && name[0] == '.' && name[1] == '.') return 0;
    return 1;
}

int ftp_parse_target(const char *text, char *host_out,
                     size_t host_cap, uint16_t *port_out) {
    if (text == NULL || host_out == NULL || host_cap < 2 ||
        port_out == NULL) {
        return -1;
    }
    size_t i = 0;
    while (text[i] == ' ' || text[i] == '\t') i++;
    size_t start = i;
    size_t colon = (size_t)-1;
    for (; text[i] != '\0'; i++) {
        char c = text[i];
        if (c == ' ' || c == '\t') break;
        if (c == ':') colon = i;
    }
    size_t end = i;
    while (text[i] == ' ' || text[i] == '\t') i++;
    if (text[i] != '\0' || end == start) return -1;
    size_t host_end = (colon == (size_t)-1) ? end : colon;
    if (host_end == start || host_end - start + 1 > host_cap) {
        return -1;
    }
    for (size_t k = start; k < host_end; k++) {
        char c = text[k];
        int ok = (c >= 'a' && c <= 'z') ||
                 (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '.' ||
                 c == '-' || c == '_';
        if (!ok) return -1;
        host_out[k - start] = c;
    }
    host_out[host_end - start] = '\0';
    *port_out = 21;
    if (colon != (size_t)-1) {
        if (colon + 1 >= end) return -1;
        uint32_t v = 0;
        for (size_t k = colon + 1; k < end; k++) {
            if (text[k] < '0' || text[k] > '9') return -1;
            v = v * 10u + (uint32_t)(text[k] - '0');
            if (v > 65535u) return -1;
        }
        if (v == 0) return -1;
        *port_out = (uint16_t)v;
    }
    return 0;
}
