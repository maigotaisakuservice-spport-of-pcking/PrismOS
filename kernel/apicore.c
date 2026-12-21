/* PrismOS — API クライアントの純粋ロジック
 * (apicore.h)。外部関数に頼らず自前で書く
 * (分離ゲストへそのまま取り込むため)。 */
#include "apicore.h"

const char *const API_METHOD_NAMES[API_METHOD_COUNT] = {
    "GET", "POST", "PUT", "PATCH",
    "DELETE", "HEAD", "OPTIONS",
};

static size_t api_slen(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static char api_lower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return c;
}

/* 大小文字を区別しない一致 (a は長さ len、b は
 * NUL 終端の小文字)。 */
static int api_eq_ci(const char *a, size_t len,
                     const char *b) {
    size_t i = 0;
    while (b[i] != '\0') {
        if (i >= len || api_lower(a[i]) != b[i]) {
            return 0;
        }
        i++;
    }
    return i == len;
}

static int api_contains_ci(const char *a, size_t len,
                           const char *word) {
    size_t wl = api_slen(word);
    if (wl == 0 || len < wl) {
        return 0;
    }
    for (size_t i = 0; i + wl <= len; i++) {
        if (api_eq_ci(a + i, wl, word)) {
            return 1;
        }
    }
    return 0;
}

int api_method_id(const char *s, size_t len) {
    for (int i = 0; i < API_METHOD_COUNT; i++) {
        if (api_slen(API_METHOD_NAMES[i]) != len) {
            continue;
        }
        int same = 1;
        for (size_t k = 0; k < len; k++) {
            if (api_lower(s[k]) !=
                api_lower(API_METHOD_NAMES[i][k])) {
                same = 0;
            }
        }
        if (same) {
            return i;
        }
    }
    return -1;
}

/* ---- URL 解析 ---- */

static int api_host_char(char c) {
    return (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.' ||
           c == '_';
}

static int api_path_needs_escape(uint8_t c) {
    if (c >= 0x80 || c <= 0x20 || c == 0x7F) {
        return 1;
    }
    switch (c) {
    case '"':
    case '<':
    case '>':
    case '\\':
    case '^':
    case '`':
    case '{':
    case '|':
    case '}':
        return 1;
    default:
        return 0;
    }
}

int api_url_parse(const char *url, api_url *out) {
    if (url == NULL || out == NULL) {
        return API_ERR_SCHEME;
    }
    out->https = 0;
    out->host[0] = '\0';
    out->port = 80;
    out->path[0] = '\0';
    size_t len = api_slen(url);
    if (len == 0 || len >= API_URL_MAX) {
        return API_ERR_TOO_LONG;
    }
    for (size_t i = 0; i < len; i++) {
        uint8_t c = (uint8_t)url[i];
        if (c < 0x20 || c == 0x7F) {
            return API_ERR_BAD_CHAR;
        }
    }
    const char *p = url;
    if (len >= 7 && api_eq_ci(p, 7, "http://")) {
        out->https = 0;
        out->port = 80;
        p += 7;
    } else if (len >= 8 && api_eq_ci(p, 8, "https://")) {
        out->https = 1;
        out->port = 443;
        p += 8;
    } else {
        return API_ERR_SCHEME;
    }
    if (*p == '[') {
        return API_ERR_IPV6;
    }
    /* 権限部 (ホスト[:ポート]) は / ? # まで。 */
    const char *auth = p;
    while (*p != '\0' && *p != '/' && *p != '?' &&
           *p != '#') {
        if (*p == '@') {
            return API_ERR_USERINFO;
        }
        p++;
    }
    size_t auth_len = (size_t)(p - auth);
    if (auth_len == 0) {
        return API_ERR_HOST;
    }
    /* ポート分離 (最後のコロン)。 */
    size_t host_len = auth_len;
    const char *colon = NULL;
    for (size_t i = 0; i < auth_len; i++) {
        if (auth[i] == ':') {
            colon = auth + i;
            host_len = i;
        }
    }
    if (colon != NULL) {
        const char *ps = colon + 1;
        size_t plen = auth_len - host_len - 1;
        if (plen == 0 || plen > 5) {
            return API_ERR_PORT;
        }
        int port = 0;
        for (size_t i = 0; i < plen; i++) {
            if (ps[i] < '0' || ps[i] > '9') {
                return API_ERR_PORT;
            }
            port = port * 10 + (ps[i] - '0');
        }
        if (port < 1 || port > 65535) {
            return API_ERR_PORT;
        }
        out->port = port;
    }
    if (host_len == 0 || host_len >= API_HOST_MAX) {
        return API_ERR_HOST;
    }
    for (size_t i = 0; i < host_len; i++) {
        if (!api_host_char(auth[i])) {
            return API_ERR_HOST;
        }
    }
    if (auth[0] == '.' || auth[0] == '-' ||
        auth[host_len - 1] == '.' ||
        auth[host_len - 1] == '-') {
        return API_ERR_HOST;
    }
    for (size_t i = 1; i < host_len; i++) {
        if (auth[i] == '.' && auth[i - 1] == '.') {
            return API_ERR_HOST;
        }
    }
    for (size_t i = 0; i < host_len; i++) {
        out->host[i] = auth[i];
    }
    out->host[host_len] = '\0';
    /* パス+クエリ。無ければ "/"、"?" 始まりなら
     * "/?..." にする。フラグメントは落とす。 */
    static const char hexd[] = "0123456789ABCDEF";
    size_t w = 0;
    if (*p == '\0' || *p == '#') {
        out->path[w++] = '/';
    } else {
        if (*p == '?') {
            out->path[w++] = '/';
        }
        while (*p != '\0' && *p != '#') {
            uint8_t c = (uint8_t)*p;
            if (api_path_needs_escape(c)) {
                if (w + 3 >= API_PATH_MAX) {
                    return API_ERR_TOO_LONG;
                }
                out->path[w++] = '%';
                out->path[w++] = hexd[c >> 4];
                out->path[w++] = hexd[c & 15];
            } else {
                if (w + 1 >= API_PATH_MAX) {
                    return API_ERR_TOO_LONG;
                }
                out->path[w++] = (char)c;
            }
            p++;
        }
    }
    out->path[w] = '\0';
    return API_OK;
}

/* ---- ヘッダ欄の走査 ---- */

/* 次の行を取り出す。line/len は行の中身 (改行と
 * 末尾の CR を除く)。戻り値は次の開始位置、
 * もう無ければ NULL。 */
static const char *api_next_line(const char *p,
                                 const char **line,
                                 size_t *len) {
    if (p == NULL || *p == '\0') {
        return NULL;
    }
    const char *e = p;
    while (*e != '\0' && *e != '\n') {
        e++;
    }
    size_t n = (size_t)(e - p);
    if (n > 0 && p[n - 1] == '\r') {
        n--;
    }
    *line = p;
    *len = n;
    return *e == '\n' ? e + 1 : e;
}

static int api_token_char(char c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9')) {
        return 1;
    }
    switch (c) {
    case '!': case '#': case '$': case '%': case '&':
    case '\'': case '*': case '+': case '-': case '.':
    case '^': case '_': case '`': case '|': case '~':
        return 1;
    default:
        return 0;
    }
}

/* ヘッダ行を名前と値に分ける。0 = 成功。 */
static int api_split_header(const char *line, size_t len,
                            size_t *name_len,
                            size_t *val_off,
                            size_t *val_len) {
    size_t i = 0;
    while (i < len && line[i] != ':') {
        if (!api_token_char(line[i])) {
            return -1;
        }
        i++;
    }
    if (i == 0 || i >= len) {
        return -1;
    }
    *name_len = i;
    i++; /* ':' */
    while (i < len && (line[i] == ' ' || line[i] == '\t')) {
        i++;
    }
    size_t end = len;
    while (end > i &&
           (line[end - 1] == ' ' || line[end - 1] == '\t')) {
        end--;
    }
    for (size_t k = i; k < end; k++) {
        uint8_t c = (uint8_t)line[k];
        if ((c < 0x20 && c != '\t') || c == 0x7F) {
            return -1;
        }
    }
    *val_off = i;
    *val_len = end - i;
    return 0;
}

int api_header_secret(const char *name, size_t len) {
    static const char *const exact[] = {
        "authorization", "proxy-authorization", "cookie",
        "x-api-key", "api-key", "x-auth-token",
        "x-access-token", "x-csrf-token", "x-session-id",
    };
    for (size_t i = 0;
         i < sizeof(exact) / sizeof(exact[0]); i++) {
        if (api_eq_ci(name, len, exact[i])) {
            return 1;
        }
    }
    return api_contains_ci(name, len, "token") ||
           api_contains_ci(name, len, "secret") ||
           api_contains_ci(name, len, "password") ||
           api_contains_ci(name, len, "apikey") ||
           api_contains_ci(name, len, "api-key");
}

int api_headers_secret_count(const char *headers) {
    int count = 0;
    const char *p = headers;
    const char *line;
    size_t len;
    while ((p = api_next_line(p, &line, &len)) != NULL) {
        size_t nl, vo, vl;
        if (len == 0) {
            continue;
        }
        if (api_split_header(line, len, &nl, &vo, &vl) ==
                0 &&
            api_header_secret(line, nl)) {
            count++;
        }
    }
    return count;
}

int api_headers_redact(const char *headers, char *out,
                       size_t cap) {
    size_t w = 0;
    int dropped = 0;
    const char *p = headers;
    const char *line;
    size_t len;
    if (cap == 0) {
        return -1;
    }
    out[0] = '\0';
    while ((p = api_next_line(p, &line, &len)) != NULL) {
        size_t nl, vo, vl;
        if (len > 0 &&
            api_split_header(line, len, &nl, &vo, &vl) ==
                0 &&
            api_header_secret(line, nl)) {
            dropped++;
            continue;
        }
        if (w + len + 2 > cap) {
            return -1;
        }
        for (size_t i = 0; i < len; i++) {
            out[w++] = line[i];
        }
        out[w++] = '\n';
        out[w] = '\0';
    }
    /* 末尾の改行は 1 個にそろえる (空なら空)。 */
    while (w > 0 && out[w - 1] == '\n' &&
           (w < 2 || out[w - 2] == '\n')) {
        out[--w] = '\0';
    }
    return dropped;
}

static int api_query_secret_name(const char *name,
                                 size_t len) {
    static const char *const exact[] = {
        "key", "api_key", "apikey", "api-key", "token",
        "access_token", "auth", "secret", "password",
        "passwd", "session", "signature", "sig",
    };
    for (size_t i = 0;
         i < sizeof(exact) / sizeof(exact[0]); i++) {
        if (api_eq_ci(name, len, exact[i])) {
            return 1;
        }
    }
    return api_contains_ci(name, len, "token") ||
           api_contains_ci(name, len, "secret") ||
           api_contains_ci(name, len, "password");
}

int api_url_redact_secrets(const char *url, char *out,
                           size_t cap) {
    size_t len = api_slen(url);
    if (len + 1 > cap) {
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        out[i] = url[i];
    }
    out[len] = '\0';
    /* クエリ開始位置。 */
    size_t q = 0;
    while (q < len && out[q] != '?') {
        q++;
    }
    if (q >= len) {
        return 0;
    }
    int redacted = 0;
    /* 後ろから書き換えると位置がずれないよう、
     * 作業用に組み直す。 */
    char tmp[API_URL_MAX + 64];
    if (len + 1 > sizeof(tmp)) {
        return -1;
    }
    size_t w = 0;
    size_t i = 0;
    while (i <= q && i < len) {
        tmp[w++] = out[i++];
    }
    while (i < len) {
        size_t name_start = i;
        while (i < len && out[i] != '=' && out[i] != '&' &&
               out[i] != '#') {
            i++;
        }
        size_t name_len = i - name_start;
        int secret =
            api_query_secret_name(out + name_start, name_len);
        for (size_t k = name_start; k < i; k++) {
            if (w + 1 >= sizeof(tmp)) {
                return -1;
            }
            tmp[w++] = out[k];
        }
        if (i < len && out[i] == '=') {
            if (w + 1 >= sizeof(tmp)) {
                return -1;
            }
            tmp[w++] = '=';
            i++;
            size_t val_start = i;
            while (i < len && out[i] != '&' &&
                   out[i] != '#') {
                i++;
            }
            if (secret && i > val_start) {
                const char *rep = "REDACTED";
                for (size_t k = 0; rep[k] != '\0'; k++) {
                    if (w + 1 >= sizeof(tmp)) {
                        return -1;
                    }
                    tmp[w++] = rep[k];
                }
                redacted++;
            } else {
                for (size_t k = val_start; k < i; k++) {
                    if (w + 1 >= sizeof(tmp)) {
                        return -1;
                    }
                    tmp[w++] = out[k];
                }
            }
        }
        if (i < len && (out[i] == '&' || out[i] == '#')) {
            if (w + 1 >= sizeof(tmp)) {
                return -1;
            }
            tmp[w++] = out[i++];
            if (tmp[w - 1] == '#') {
                while (i < len) {
                    if (w + 1 >= sizeof(tmp)) {
                        return -1;
                    }
                    tmp[w++] = out[i++];
                }
            }
        }
    }
    if (w + 1 > cap) {
        return -1;
    }
    for (size_t k = 0; k < w; k++) {
        out[k] = tmp[k];
    }
    out[w] = '\0';
    return redacted;
}

/* ---- リクエスト構築 ---- */

typedef struct {
    char *out;
    size_t cap;
    size_t w;
    int over;
} api_writer;

static void api_put(api_writer *wr, const char *s,
                    size_t len) {
    if (wr->w + len > wr->cap) {
        wr->over = 1;
        return;
    }
    for (size_t i = 0; i < len; i++) {
        wr->out[wr->w++] = s[i];
    }
}

static void api_puts(api_writer *wr, const char *s) {
    api_put(wr, s, api_slen(s));
}

static void api_put_num(api_writer *wr, long v) {
    char rev[24];
    int n = 0;
    if (v == 0) {
        api_puts(wr, "0");
        return;
    }
    if (v < 0) {
        api_puts(wr, "-");
        v = -v;
    }
    while (v > 0 && n < 23) {
        rev[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) {
        char c = rev[--n];
        api_put(wr, &c, 1);
    }
}

static int api_managed_header(const char *name, size_t len) {
    return api_eq_ci(name, len, "host") ||
           api_eq_ci(name, len, "content-length") ||
           api_eq_ci(name, len, "connection") ||
           api_eq_ci(name, len, "transfer-encoding");
}

int api_build_request(int method, const api_url *u,
                      const char *headers,
                      const char *body, size_t body_len,
                      char *out, size_t cap,
                      int *err_line) {
    if (err_line != NULL) {
        *err_line = 0;
    }
    if (method < 0 || method >= API_METHOD_COUNT ||
        u == NULL) {
        return API_ERR_HEADER;
    }
    /* 先にヘッダ欄を全部検証する (途中まで書いて
     * 失敗しない)。 */
    int has_ua = 0;
    int has_accept = 0;
    const char *p = headers;
    const char *line;
    size_t len;
    int lineno = 0;
    while ((p = api_next_line(p, &line, &len)) != NULL) {
        lineno++;
        if (len == 0) {
            continue;
        }
        size_t nl, vo, vl;
        if (api_split_header(line, len, &nl, &vo, &vl) !=
            0) {
            if (err_line != NULL) {
                *err_line = lineno;
            }
            return API_ERR_HEADER;
        }
        if (api_managed_header(line, nl)) {
            if (err_line != NULL) {
                *err_line = lineno;
            }
            return API_ERR_MANAGED;
        }
        if (api_eq_ci(line, nl, "user-agent")) {
            has_ua = 1;
        }
        if (api_eq_ci(line, nl, "accept")) {
            has_accept = 1;
        }
    }
    api_writer wr = {out, cap, 0, 0};
    api_puts(&wr, API_METHOD_NAMES[method]);
    api_puts(&wr, " ");
    api_puts(&wr, u->path);
    api_puts(&wr, " HTTP/1.1\r\nHost: ");
    api_puts(&wr, u->host);
    int default_port = u->https ? 443 : 80;
    if (u->port != default_port) {
        api_puts(&wr, ":");
        api_put_num(&wr, u->port);
    }
    api_puts(&wr, "\r\n");
    if (!has_ua) {
        api_puts(&wr, "User-Agent: PrismOS-API-Client\r\n");
    }
    if (!has_accept) {
        api_puts(&wr, "Accept: */*\r\n");
    }
    p = headers;
    while ((p = api_next_line(p, &line, &len)) != NULL) {
        if (len == 0) {
            continue;
        }
        size_t nl, vo, vl;
        (void)api_split_header(line, len, &nl, &vo, &vl);
        api_put(&wr, line, nl);
        api_puts(&wr, ": ");
        api_put(&wr, line + vo, vl);
        api_puts(&wr, "\r\n");
    }
    int want_length = body_len > 0 || method == 1 ||
                      method == 2 || method == 3;
    if (want_length) {
        api_puts(&wr, "Content-Length: ");
        api_put_num(&wr, (long)body_len);
        api_puts(&wr, "\r\n");
    }
    api_puts(&wr, "Connection: close\r\n\r\n");
    if (body_len > 0 && body != NULL) {
        api_put(&wr, body, body_len);
    }
    if (wr.over) {
        return API_ERR_TOO_BIG;
    }
    return (int)wr.w;
}

/* ---- 送信前検証 (シェル側) ---- */

int api_validate_request(const char *req, size_t len,
                         const char *host, int port,
                         int https) {
    /* 1 行目: METHOD SP /path SP HTTP/1.1 CRLF */
    size_t i = 0;
    while (i < len && req[i] != ' ') {
        i++;
    }
    if (i == 0 || i >= len ||
        api_method_id(req, i) < 0) {
        return API_ERR_HEADER;
    }
    /* メソッドは大文字の正規形だけ。 */
    int mid = api_method_id(req, i);
    if (api_slen(API_METHOD_NAMES[mid]) != i) {
        return API_ERR_HEADER;
    }
    for (size_t k = 0; k < i; k++) {
        if (req[k] != API_METHOD_NAMES[mid][k]) {
            return API_ERR_HEADER;
        }
    }
    i++; /* SP */
    size_t path_start = i;
    while (i < len && req[i] != ' ') {
        uint8_t c = (uint8_t)req[i];
        if (c <= 0x20 || c == 0x7F) {
            return API_ERR_HEADER;
        }
        i++;
    }
    if (i >= len || i == path_start ||
        req[path_start] != '/') {
        return API_ERR_HEADER;
    }
    i++; /* SP */
    if (i + 10 > len ||
        !api_eq_ci(req + i, 8, "http/1.1") ||
        req[i + 8] != '\r' || req[i + 9] != '\n') {
        return API_ERR_HEADER;
    }
    i += 10;
    int host_seen = 0;
    long content_length = -1;
    size_t body_off = 0;
    for (;;) {
        if (i + 2 <= len && req[i] == '\r' &&
            req[i + 1] == '\n') {
            body_off = i + 2;
            break;
        }
        size_t ls = i;
        while (i + 1 < len &&
               !(req[i] == '\r' && req[i + 1] == '\n')) {
            if (req[i] == '\n' || req[i] == '\r') {
                return API_ERR_HEADER; /* 裸の改行 */
            }
            i++;
        }
        if (i + 1 >= len) {
            return API_ERR_HEADER;
        }
        size_t llen = i - ls;
        i += 2;
        size_t nl, vo, vl;
        if (api_split_header(req + ls, llen, &nl, &vo,
                             &vl) != 0) {
            return API_ERR_HEADER;
        }
        const char *name = req + ls;
        const char *val = req + ls + vo;
        if (api_eq_ci(name, nl, "host")) {
            host_seen++;
            /* 値は host か host:port (宛先と一致)。 */
            size_t hl = api_slen(host);
            int ok = 0;
            if (vl == hl &&
                api_eq_ci(val, vl, host)) {
                ok = 1;
            } else if (vl > hl + 1 && val[hl] == ':' &&
                       api_eq_ci(val, hl, host)) {
                long pv = 0;
                int digits = 1;
                for (size_t k = hl + 1; k < vl; k++) {
                    if (val[k] < '0' || val[k] > '9') {
                        digits = 0;
                        break;
                    }
                    pv = pv * 10 + (val[k] - '0');
                }
                if (digits && pv == port) {
                    ok = 1;
                }
            }
            if (!ok) {
                return API_ERR_HOST;
            }
        } else if (api_eq_ci(name, nl,
                             "content-length")) {
            if (content_length >= 0 || vl == 0) {
                return API_ERR_HEADER;
            }
            long v = 0;
            for (size_t k = 0; k < vl; k++) {
                if (val[k] < '0' || val[k] > '9') {
                    return API_ERR_HEADER;
                }
                v = v * 10 + (val[k] - '0');
                if (v > 1024 * 1024) {
                    return API_ERR_TOO_BIG;
                }
            }
            content_length = v;
        } else if (api_eq_ci(name, nl,
                             "transfer-encoding")) {
            return API_ERR_MANAGED;
        }
    }
    (void)https;
    if (host_seen != 1) {
        return API_ERR_HOST;
    }
    size_t body_len = len - body_off;
    if (content_length >= 0 &&
        (size_t)content_length != body_len) {
        return API_ERR_HEADER;
    }
    if (content_length < 0 && body_len > 0) {
        return API_ERR_HEADER;
    }
    return API_OK;
}

/* ---- レスポンス解析 ---- */

/* ヘッダ終端 (\r\n\r\n または \n\n) の位置。
 * 戻り値は終端の直後、無ければ 0。 */
static size_t api_header_end(const char *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (i + 4 <= len && buf[i] == '\r' &&
            buf[i + 1] == '\n' && buf[i + 2] == '\r' &&
            buf[i + 3] == '\n') {
            return i + 4;
        }
        if (i + 2 <= len && buf[i] == '\n' &&
            buf[i + 1] == '\n') {
            return i + 2;
        }
    }
    return 0;
}

int api_parse_response(const char *buf, size_t len,
                       api_response *out) {
    size_t base = 0;
    for (;;) {
        /* 状態行: HTTP/1.x NNN ... */
        if (len - base < 12 ||
            !api_eq_ci(buf + base, 5, "http/") ||
            buf[base + 5] != '1' || buf[base + 6] != '.' ||
            buf[base + 7] < '0' || buf[base + 7] > '9' ||
            buf[base + 8] != ' ') {
            return API_ERR_RESPONSE;
        }
        int status = 0;
        for (int k = 0; k < 3; k++) {
            char c = buf[base + 9 + k];
            if (c < '0' || c > '9') {
                return API_ERR_RESPONSE;
            }
            status = status * 10 + (c - '0');
        }
        size_t hend = api_header_end(buf + base, len - base);
        if (hend == 0) {
            return API_ERR_RESPONSE;
        }
        if (status >= 100 && status < 200 &&
            status != 101) {
            /* 中間応答を読み飛ばす。 */
            base += hend;
            continue;
        }
        out->status = status;
        out->header_len = base + hend;
        out->body_off = base + hend;
        out->content_length = -1;
        out->chunked = 0;
        out->content_type[0] = '\0';
        /* ヘッダ行を走査する (状態行の次から)。 */
        size_t i = base;
        while (i < base + hend && buf[i] != '\n') {
            i++;
        }
        i++; /* 状態行の改行 */
        while (i < base + hend) {
            size_t ls = i;
            while (i < base + hend && buf[i] != '\n') {
                i++;
            }
            size_t llen = i - ls;
            if (llen > 0 && buf[ls + llen - 1] == '\r') {
                llen--;
            }
            i++; /* 改行 */
            if (llen == 0) {
                break;
            }
            size_t nl, vo, vl;
            if (api_split_header(buf + ls, llen, &nl, &vo,
                                 &vl) != 0) {
                continue; /* 読めない行は表示だけに残す */
            }
            const char *name = buf + ls;
            const char *val = buf + ls + vo;
            if (api_eq_ci(name, nl, "content-length")) {
                long v = 0;
                int digits = vl > 0;
                for (size_t k = 0; k < vl; k++) {
                    if (val[k] < '0' || val[k] > '9') {
                        digits = 0;
                        break;
                    }
                    v = v * 10 + (val[k] - '0');
                    if (v > 64L * 1024 * 1024) {
                        digits = 0;
                        break;
                    }
                }
                if (digits) {
                    out->content_length = v;
                }
            } else if (api_eq_ci(name, nl,
                                 "transfer-encoding")) {
                if (api_contains_ci(val, vl, "chunked")) {
                    out->chunked = 1;
                }
            } else if (api_eq_ci(name, nl,
                                 "content-type")) {
                size_t n = vl;
                if (n >= sizeof(out->content_type)) {
                    n = sizeof(out->content_type) - 1;
                }
                for (size_t k = 0; k < n; k++) {
                    out->content_type[k] = val[k];
                }
                out->content_type[n] = '\0';
            }
        }
        return API_OK;
    }
}

/* chunked 本文の終端まで届いているか (壊さずに
 * 走査だけする)。1 = 完了、0 = 不足、負 = 破損。 */
static int api_chunked_complete(const char *buf, size_t len) {
    size_t i = 0;
    for (;;) {
        /* チャンクサイズ行。 */
        size_t ls = i;
        while (i < len && buf[i] != '\n') {
            i++;
        }
        if (i >= len) {
            return 0;
        }
        size_t llen = i - ls;
        if (llen > 0 && buf[ls + llen - 1] == '\r') {
            llen--;
        }
        i++; /* 改行 */
        long size = 0;
        int digits = 0;
        for (size_t k = 0; k < llen; k++) {
            char c = buf[ls + k];
            if (c == ';') {
                break; /* 拡張は読み飛ばす */
            }
            int v;
            if (c >= '0' && c <= '9') {
                v = c - '0';
            } else if (c >= 'a' && c <= 'f') {
                v = c - 'a' + 10;
            } else if (c >= 'A' && c <= 'F') {
                v = c - 'A' + 10;
            } else {
                return API_ERR_RESPONSE;
            }
            size = size * 16 + v;
            digits++;
            if (size > 64L * 1024 * 1024) {
                return API_ERR_RESPONSE;
            }
        }
        if (digits == 0) {
            return API_ERR_RESPONSE;
        }
        if (size == 0) {
            /* トレーラ行 (空行で終わる)。 */
            for (;;) {
                size_t ts = i;
                while (i < len && buf[i] != '\n') {
                    i++;
                }
                if (i >= len) {
                    return 0;
                }
                size_t tl = i - ts;
                if (tl > 0 && buf[ts + tl - 1] == '\r') {
                    tl--;
                }
                i++;
                if (tl == 0) {
                    return 1;
                }
            }
        }
        if (i + (size_t)size > len) {
            return 0;
        }
        i += (size_t)size;
        /* チャンク末尾の CRLF (または LF)。 */
        if (i < len && buf[i] == '\r') {
            i++;
        }
        if (i >= len) {
            return 0;
        }
        if (buf[i] != '\n') {
            return API_ERR_RESPONSE;
        }
        i++;
    }
}

int api_response_complete(const char *buf, size_t len,
                          int method) {
    api_response r;
    if (api_parse_response(buf, len, &r) != API_OK) {
        /* ヘッダがまだ全部届いていない可能性も
         * ある。状態行すら読めなければ破損寄り
         * だが、受信途中と区別できないので 0。 */
        return 0;
    }
    if (method == 5 || r.status == 204 ||
        r.status == 304) {
        return 1; /* HEAD / 本文なし */
    }
    size_t body = len - r.body_off;
    if (r.chunked) {
        return api_chunked_complete(buf + r.body_off,
                                    body);
    }
    if (r.content_length >= 0) {
        return body >= (size_t)r.content_length ? 1 : 0;
    }
    return 0; /* 接続終了まで分からない */
}

int api_decode_chunked(char *buf, size_t len,
                       size_t *out_len) {
    size_t r = 0;
    size_t w = 0;
    for (;;) {
        size_t ls = r;
        while (r < len && buf[r] != '\n') {
            r++;
        }
        if (r >= len) {
            return API_ERR_RESPONSE;
        }
        size_t llen = r - ls;
        if (llen > 0 && buf[ls + llen - 1] == '\r') {
            llen--;
        }
        r++;
        long size = 0;
        int digits = 0;
        for (size_t k = 0; k < llen; k++) {
            char c = buf[ls + k];
            if (c == ';') {
                break;
            }
            int v;
            if (c >= '0' && c <= '9') {
                v = c - '0';
            } else if (c >= 'a' && c <= 'f') {
                v = c - 'a' + 10;
            } else if (c >= 'A' && c <= 'F') {
                v = c - 'A' + 10;
            } else {
                return API_ERR_RESPONSE;
            }
            size = size * 16 + v;
            digits++;
            if (size > 64L * 1024 * 1024) {
                return API_ERR_RESPONSE;
            }
        }
        if (digits == 0) {
            return API_ERR_RESPONSE;
        }
        if (size == 0) {
            *out_len = w;
            return API_OK;
        }
        if (r + (size_t)size > len) {
            return API_ERR_RESPONSE;
        }
        for (long k = 0; k < size; k++) {
            buf[w++] = buf[r++];
        }
        if (r < len && buf[r] == '\r') {
            r++;
        }
        if (r >= len || buf[r] != '\n') {
            return API_ERR_RESPONSE;
        }
        r++;
    }
}

/* ---- 直列化 ----
 * 形式 (1 件):
 *   prism-api-entry 1\n
 *   name: <名前>\n
 *   method: POST\n
 *   status: 201\n
 *   secret: 0\n
 *   url: <URL>\n
 *   headers: <バイト数>\n<生バイト>\n
 *   body: <バイト数>\n<生バイト>\n
 *   end\n
 * ヘッダと本文は長さ付きなので中身に何があっても
 * 壊れない。 */

static void api_put_clean_line(api_writer *wr,
                               const char *s) {
    for (size_t i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (c == '\n' || c == '\r') {
            c = ' ';
        }
        api_put(wr, &c, 1);
    }
}

int api_entry_serialize(const api_entry *e,
                        int include_secrets, char *out,
                        size_t cap) {
    char headers[API_HEADERS_MAX];
    char url[API_URL_MAX + 64];
    int secret = 0;
    if (include_secrets) {
        size_t n = api_slen(e->headers);
        if (n >= sizeof(headers)) {
            return API_ERR_TOO_BIG;
        }
        for (size_t i = 0; i <= n; i++) {
            headers[i] = e->headers[i];
        }
        size_t un = api_slen(e->url);
        if (un >= sizeof(url)) {
            return API_ERR_TOO_BIG;
        }
        for (size_t i = 0; i <= un; i++) {
            url[i] = e->url[i];
        }
        secret = api_headers_secret_count(e->headers) > 0;
    } else {
        if (api_headers_redact(e->headers, headers,
                               sizeof(headers)) < 0) {
            return API_ERR_TOO_BIG;
        }
        if (api_url_redact_secrets(e->url, url,
                                   sizeof(url)) < 0) {
            return API_ERR_TOO_BIG;
        }
    }
    api_writer wr = {out, cap, 0, 0};
    api_puts(&wr, "prism-api-entry 1\nname: ");
    api_put_clean_line(&wr, e->name);
    api_puts(&wr, "\nmethod: ");
    if (e->method >= 0 && e->method < API_METHOD_COUNT) {
        api_puts(&wr, API_METHOD_NAMES[e->method]);
    } else {
        api_puts(&wr, "GET");
    }
    api_puts(&wr, "\nstatus: ");
    api_put_num(&wr, e->status);
    api_puts(&wr, "\nsecret: ");
    api_put_num(&wr, secret);
    api_puts(&wr, "\nurl: ");
    api_put_clean_line(&wr, url);
    api_puts(&wr, "\nheaders: ");
    api_put_num(&wr, (long)api_slen(headers));
    api_puts(&wr, "\n");
    api_puts(&wr, headers);
    api_puts(&wr, "\nbody: ");
    api_put_num(&wr, (long)e->body_len);
    api_puts(&wr, "\n");
    api_put(&wr, e->body, e->body_len);
    api_puts(&wr, "\nend\n");
    if (wr.over) {
        return API_ERR_TOO_BIG;
    }
    return (int)wr.w;
}

/* 1 件分の範囲 [start, end) を求める。壊れていれば
 * -1。 */
static int api_entry_span(const char *text, size_t len,
                          size_t start, size_t *end_out) {
    static const char magic[] = "prism-api-entry 1\n";
    size_t ml = api_slen(magic);
    if (start + ml > len) {
        return -1;
    }
    for (size_t i = 0; i < ml; i++) {
        if (text[start + i] != magic[i]) {
            return -1;
        }
    }
    size_t i = start + ml;
    /* headers: N / body: N を順に読み飛ばし、end 行
     * で終わる。行単位で進む。 */
    int stage = 0; /* 0=ヘッダ前 1=本文前 2=end待ち */
    while (i < len) {
        size_t ls = i;
        while (i < len && text[i] != '\n') {
            i++;
        }
        if (i >= len) {
            return -1;
        }
        size_t llen = i - ls;
        i++; /* 改行 */
        if (stage < 2 &&
            ((stage == 0 && llen > 9 &&
              api_eq_ci(text + ls, 9, "headers: ")) ||
             (stage == 1 && llen > 6 &&
              api_eq_ci(text + ls, 6, "body: ")))) {
            size_t num_off = stage == 0 ? 9 : 6;
            long n = 0;
            int digits = 0;
            for (size_t k = num_off; k < llen; k++) {
                char c = text[ls + k];
                if (c < '0' || c > '9') {
                    return -1;
                }
                n = n * 10 + (c - '0');
                digits++;
                if (n > 1024 * 1024) {
                    return -1;
                }
            }
            if (digits == 0) {
                return -1;
            }
            /* 生バイト n + 改行 1。 */
            if (i + (size_t)n + 1 > len ||
                text[i + (size_t)n] != '\n') {
                return -1;
            }
            i += (size_t)n + 1;
            stage++;
            continue;
        }
        if (stage == 2 && llen == 3 &&
            api_eq_ci(text + ls, 3, "end")) {
            *end_out = i;
            return 0;
        }
    }
    return -1;
}

int api_store_count(const char *text, size_t len) {
    int count = 0;
    size_t i = 0;
    while (i < len) {
        size_t end;
        if (api_entry_span(text, len, i, &end) != 0) {
            break;
        }
        count++;
        i = end;
    }
    return count;
}

static long api_parse_num_line(const char *line, size_t len,
                               size_t off) {
    long v = 0;
    int digits = 0;
    int neg = 0;
    size_t i = off;
    if (i < len && line[i] == '-') {
        neg = 1;
        i++;
    }
    for (; i < len; i++) {
        if (line[i] < '0' || line[i] > '9') {
            break;
        }
        v = v * 10 + (line[i] - '0');
        digits++;
    }
    if (digits == 0) {
        return 0;
    }
    return neg ? -v : v;
}

int api_store_get(const char *text, size_t len, int index,
                  api_entry *out) {
    size_t i = 0;
    for (int n = 0;; n++) {
        size_t end;
        if (i >= len ||
            api_entry_span(text, len, i, &end) != 0) {
            return API_ERR_STORE;
        }
        if (n == index) {
            break;
        }
        i = end;
    }
    size_t span_end;
    (void)api_entry_span(text, len, i, &span_end);
    out->name[0] = '\0';
    out->method = 0;
    out->url[0] = '\0';
    out->headers[0] = '\0';
    out->body[0] = '\0';
    out->body_len = 0;
    out->status = 0;
    out->has_secret = 0;
    /* magic 行を飛ばして行単位で読む。 */
    while (i < span_end && text[i] != '\n') {
        i++;
    }
    i++;
    int stage = 0;
    while (i < span_end) {
        size_t ls = i;
        while (i < span_end && text[i] != '\n') {
            i++;
        }
        size_t llen = i - ls;
        i++;
        const char *line = text + ls;
        if (stage == 0 && llen > 9 &&
            api_eq_ci(line, 9, "headers: ")) {
            long n = api_parse_num_line(line, llen, 9);
            if (n < 0 || n >= API_HEADERS_MAX) {
                return API_ERR_STORE;
            }
            for (long k = 0; k < n; k++) {
                out->headers[k] = text[i + (size_t)k];
            }
            out->headers[n] = '\0';
            i += (size_t)n + 1;
            stage = 1;
            continue;
        }
        if (stage == 1 && llen > 6 &&
            api_eq_ci(line, 6, "body: ")) {
            long n = api_parse_num_line(line, llen, 6);
            if (n < 0 || n >= API_BODY_MAX) {
                return API_ERR_STORE;
            }
            for (long k = 0; k < n; k++) {
                out->body[k] = text[i + (size_t)k];
            }
            out->body[n] = '\0';
            out->body_len = (size_t)n;
            i += (size_t)n + 1;
            stage = 2;
            continue;
        }
        if (llen >= 6 && api_eq_ci(line, 6, "name: ")) {
            size_t n = llen - 6;
            if (n >= API_NAME_MAX) {
                n = API_NAME_MAX - 1;
            }
            for (size_t k = 0; k < n; k++) {
                out->name[k] = line[6 + k];
            }
            out->name[n] = '\0';
        } else if (llen >= 8 &&
                   api_eq_ci(line, 8, "method: ")) {
            int mid = api_method_id(line + 8, llen - 8);
            out->method = mid >= 0 ? mid : 0;
        } else if (llen >= 8 &&
                   api_eq_ci(line, 8, "status: ")) {
            out->status =
                (int)api_parse_num_line(line, llen, 8);
        } else if (llen >= 8 &&
                   api_eq_ci(line, 8, "secret: ")) {
            out->has_secret =
                api_parse_num_line(line, llen, 8) != 0;
        } else if (llen >= 5 &&
                   api_eq_ci(line, 5, "url: ")) {
            size_t n = llen - 5;
            if (n >= API_URL_MAX) {
                n = API_URL_MAX - 1;
            }
            for (size_t k = 0; k < n; k++) {
                out->url[k] = line[5 + k];
            }
            out->url[n] = '\0';
        }
    }
    /* secret: 0 と書いてあっても実際に認証系
     * ヘッダがあれば秘密ありとして扱う。 */
    if (api_headers_secret_count(out->headers) > 0) {
        out->has_secret = 1;
    }
    return API_OK;
}

int api_store_delete(char *text, size_t len, int index,
                     size_t *new_len) {
    size_t i = 0;
    for (int n = 0;; n++) {
        size_t end;
        if (i >= len ||
            api_entry_span(text, len, i, &end) != 0) {
            return API_ERR_STORE;
        }
        if (n == index) {
            size_t w = i;
            for (size_t k = end; k < len; k++) {
                text[w++] = text[k];
            }
            *new_len = w;
            if (w < len) {
                text[w] = '\0';
            }
            return API_OK;
        }
        i = end;
    }
}

int api_store_append(char *text, size_t cap, size_t *len_io,
                     const api_entry *e,
                     int include_secrets, int max_entries) {
    /* 直列化先は作業領域 (本文+ヘッダ+余白)。 */
    static char ser[API_HEADERS_MAX + API_BODY_MAX +
                    API_URL_MAX + 256];
    int slen = api_entry_serialize(e, include_secrets, ser,
                                   sizeof(ser));
    if (slen < 0) {
        return slen;
    }
    size_t len = *len_io;
    /* 壊れた末尾があれば切り落とす。 */
    int count = api_store_count(text, len);
    size_t valid = 0;
    size_t i = 0;
    for (int n = 0; n < count; n++) {
        size_t end;
        if (api_entry_span(text, len, i, &end) != 0) {
            break;
        }
        valid = end;
        i = end;
    }
    len = valid;
    /* 件数と容量に収まるまで最古を落とす。作業は
     * 写しに対して行い、失敗したら元を変えない
     * ため、まず落とす件数を決める。 */
    int drop = 0;
    if (max_entries > 0 && count >= max_entries) {
        drop = count - max_entries + 1;
    }
    size_t drop_bytes = 0;
    i = 0;
    for (int n = 0; n < drop; n++) {
        size_t end;
        (void)api_entry_span(text, len, i, &end);
        drop_bytes = end;
        i = end;
    }
    while (len - drop_bytes + (size_t)slen > cap &&
           drop < count) {
        size_t end;
        if (api_entry_span(text, len, drop_bytes, &end) !=
            0) {
            break;
        }
        drop_bytes = end;
        drop++;
    }
    if (len - drop_bytes + (size_t)slen > cap) {
        return API_ERR_TOO_BIG;
    }
    size_t w = 0;
    for (size_t k = drop_bytes; k < len; k++) {
        text[w++] = text[k];
    }
    for (int k = 0; k < slen; k++) {
        text[w++] = ser[k];
    }
    if (w < cap) {
        text[w] = '\0';
    }
    *len_io = w;
    return API_OK;
}
