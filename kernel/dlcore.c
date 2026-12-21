/* PrismOS - ダウンロードマネージャーの純粋ロジック。
 * 仕様は dlcore.h を参照。 */
#include "dlcore.h"

static size_t dl_slen(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int dl_lower(int c) {
    if (c >= 'A' && c <= 'Z') {
        return c + ('a' - 'A');
    }
    return c;
}

static int dl_eq_ci(const char *a, size_t an,
                    const char *b) {
    size_t bn = dl_slen(b);
    if (an != bn) {
        return 0;
    }
    for (size_t i = 0; i < an; i++) {
        if (dl_lower((uint8_t)a[i]) !=
            dl_lower((uint8_t)b[i])) {
            return 0;
        }
    }
    return 1;
}

static int dl_contains_ci(const char *a, size_t an,
                          const char *b) {
    size_t bn = dl_slen(b);
    if (bn == 0 || an < bn) {
        return 0;
    }
    for (size_t i = 0; i + bn <= an; i++) {
        if (dl_eq_ci(a + i, bn, b)) {
            return 1;
        }
    }
    return 0;
}

static int dl_name_char(int c) {
    return (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '.' ||
           c == '-' || c == '_';
}

static int dl_hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void dl_suggest_name(const char *path, char *out,
                     size_t cap) {
    if (cap == 0) {
        return;
    }
    out[0] = '\0';
    if (path == NULL) {
        path = "";
    }
    /* クエリとフラグメントを落とした末尾要素。 */
    const char *base = path;
    for (const char *p = path; *p != '\0' && *p != '?' &&
                              *p != '#';
         p++) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    size_t w = 0;
    for (const char *p = base;
         *p != '\0' && *p != '?' && *p != '#'; p++) {
        int c = (uint8_t)*p;
        if (c == '%' && dl_hexval((uint8_t)p[1]) >= 0 &&
            dl_hexval((uint8_t)p[2]) >= 0) {
            c = dl_hexval((uint8_t)p[1]) * 16 +
                dl_hexval((uint8_t)p[2]);
            p += 2;
        }
        if (!dl_name_char(c)) {
            c = '_';
        }
        if (w == 0 && c == '.') {
            continue; /* 先頭のドットは落とす */
        }
        if (w + 1 < cap && w < DL_NAME_MAX) {
            out[w++] = (char)c;
        }
    }
    while (w > 0 && out[w - 1] == '.') {
        w--;
    }
    out[w] = '\0';
    if (w == 0) {
        const char *d = "download.bin";
        size_t i = 0;
        while (d[i] != '\0' && i + 1 < cap) {
            out[i] = d[i];
            i++;
        }
        out[i] = '\0';
    }
}

int dl_name_ok(const char *name) {
    if (name == NULL) {
        return 0;
    }
    size_t n = dl_slen(name);
    if (n == 0 || n > DL_NAME_MAX) {
        return 0;
    }
    int c0 = (uint8_t)name[0];
    if (!((c0 >= 'a' && c0 <= 'z') ||
          (c0 >= 'A' && c0 <= 'Z') ||
          (c0 >= '0' && c0 <= '9'))) {
        return 0;
    }
    if (name[n - 1] == '.') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (!dl_name_char((uint8_t)name[i])) {
            return 0;
        }
    }
    return 1;
}

int dl_name_protected(const char *name) {
    /* compat_path_protected (shell/compat.c) と同じ
     * 集合。あちらが増えたらこちらも合わせる。 */
    static const char *const names[] = {
        ".account", "settings.txt", "allowlist.txt",
        "audit.log", "remote.conf", "remote.lock",
        "mail.conf", "bio.db", "pqkem.key", "pqsign.key",
        "security.baseline", "startup.txt",
        "schedule.txt", "vault.dat", "totp.dat",
        "wol.txt", "secnotes.dat", "fw.txt", ".usbkeys",
    };
    if (name == NULL) {
        return 1;
    }
    size_t n = dl_slen(name);
    for (size_t i = 0;
         i < sizeof(names) / sizeof(names[0]); i++) {
        if (dl_eq_ci(name, n, names[i])) {
            return 1;
        }
    }
    if (n >= 4 && dl_eq_ci(name + n - 4, 4, ".key")) {
        return 1; /* 秘密鍵ファイル全般 */
    }
    if (n >= 4 && dl_eq_ci(name + n - 4, 4, ".elf")) {
        return 1; /* 組み込みゲスト */
    }
    return 0;
}

static int dl_put(char *out, size_t cap, size_t *w,
                  const char *s) {
    size_t n = dl_slen(s);
    if (*w + n >= cap) {
        return -1;
    }
    for (size_t i = 0; i < n; i++) {
        out[(*w)++] = s[i];
    }
    return 0;
}

static int dl_put_u32(char *out, size_t cap, size_t *w,
                      uint32_t v) {
    char rev[12], t[12];
    int n = 0, p = 0;
    if (v == 0) {
        return dl_put(out, cap, w, "0");
    }
    while (v != 0) {
        rev[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    while (n > 0) {
        t[p++] = rev[--n];
    }
    t[p] = '\0';
    return dl_put(out, cap, w, t);
}

int dl_build_request(const api_url *u, uint32_t range_from,
                     char *out, size_t cap) {
    size_t w = 0;
    if (u == NULL || out == NULL || cap == 0) {
        return -1;
    }
    if (dl_put(out, cap, &w, "GET ") != 0 ||
        dl_put(out, cap, &w, u->path) != 0 ||
        dl_put(out, cap, &w, " HTTP/1.1\r\nHost: ") != 0 ||
        dl_put(out, cap, &w, u->host) != 0) {
        return -1;
    }
    int default_port = u->https ? 443 : 80;
    if (u->port != default_port) {
        if (dl_put(out, cap, &w, ":") != 0 ||
            dl_put_u32(out, cap, &w,
                       (uint32_t)u->port) != 0) {
            return -1;
        }
    }
    if (dl_put(out, cap, &w,
               "\r\nUser-Agent: PrismOS-Download/1.0\r\n"
               "Accept: */*\r\n") != 0) {
        return -1;
    }
    if (range_from > 0) {
        if (dl_put(out, cap, &w, "Range: bytes=") != 0 ||
            dl_put_u32(out, cap, &w, range_from) != 0 ||
            dl_put(out, cap, &w, "-\r\n") != 0) {
            return -1;
        }
    }
    if (dl_put(out, cap, &w,
               "Connection: close\r\n\r\n") != 0) {
        return -1;
    }
    out[w] = '\0';
    return (int)w;
}

/* ヘッダ終端 (\r\n\r\n または \n\n) の次位置。
 * 無ければ 0。 */
static size_t dl_header_end(const char *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (buf[i] == '\n') {
            size_t j = i + 1;
            if (j < len && buf[j] == '\r') {
                j++;
            }
            if (j < len && buf[j] == '\n') {
                return j + 1;
            }
        }
    }
    return 0;
}

/* 非負整数を読み取る。読めなければ -1。 */
static int64_t dl_parse_num(const char *s, size_t n,
                            size_t *used) {
    int64_t v = 0;
    size_t i = 0;
    if (n == 0 || s[0] < '0' || s[0] > '9') {
        return -1;
    }
    while (i < n && s[i] >= '0' && s[i] <= '9') {
        v = v * 10 + (s[i] - '0');
        if (v > (int64_t)1024 * 1024 * 1024) {
            return -1;
        }
        i++;
    }
    if (used != NULL) {
        *used = i;
    }
    return v;
}

/* "bytes START-END/TOTAL" を読む。TOTAL は '*' 可。 */
static void dl_parse_content_range(const char *s, size_t n,
                                   dl_head *out) {
    size_t i = 0;
    while (i < n && s[i] == ' ') {
        i++;
    }
    if (!dl_eq_ci(s + i, n - i >= 5 ? 5 : n - i,
                  "bytes")) {
        return;
    }
    i += 5;
    while (i < n && s[i] == ' ') {
        i++;
    }
    size_t used = 0;
    int64_t start = dl_parse_num(s + i, n - i, &used);
    if (start < 0) {
        return;
    }
    i += used;
    if (i >= n || s[i] != '-') {
        return;
    }
    i++;
    int64_t end = dl_parse_num(s + i, n - i, &used);
    if (end < 0) {
        return;
    }
    i += used;
    if (i >= n || s[i] != '/') {
        return;
    }
    i++;
    out->range_start = start;
    out->range_end = end;
    if (i < n && s[i] == '*') {
        out->range_total = -1;
    } else {
        out->range_total =
            dl_parse_num(s + i, n - i, NULL);
    }
}

int dl_parse_head(const char *buf, size_t len,
                  dl_head *out) {
    if (buf == NULL || out == NULL) {
        return -1;
    }
    size_t base = 0;
    for (;;) {
        if (len - base < 12) {
            /* 途中まででも "HTTP/1.x NNN" の形に
             * 合わなければ壊れていると判定する。 */
            static const char pat[] = "http/1.";
            size_t avail = len - base;
            for (size_t k = 0; k < avail && k < 7; k++) {
                if (dl_lower((uint8_t)buf[base + k]) !=
                    pat[k]) {
                    return -1;
                }
            }
            if (avail > 7 &&
                (buf[base + 7] < '0' ||
                 buf[base + 7] > '9')) {
                return -1;
            }
            if (avail > 8 && buf[base + 8] != ' ') {
                return -1;
            }
            for (size_t k = 9; k < avail && k < 12; k++) {
                if (buf[base + k] < '0' ||
                    buf[base + k] > '9') {
                    return -1;
                }
            }
            return 1; /* 状態行すら揃っていない */
        }
        if (!dl_eq_ci(buf + base, 5, "http/") ||
            buf[base + 5] != '1' || buf[base + 6] != '.' ||
            buf[base + 7] < '0' || buf[base + 7] > '9' ||
            buf[base + 8] != ' ') {
            return -1;
        }
        int status = 0;
        for (int k = 0; k < 3; k++) {
            char c = buf[base + 9 + k];
            if (c < '0' || c > '9') {
                return -1;
            }
            status = status * 10 + (c - '0');
        }
        size_t hend = dl_header_end(buf + base, len - base);
        if (hend == 0) {
            return 1;
        }
        if (status >= 100 && status < 200 &&
            status != 101) {
            base += hend; /* 中間応答を読み飛ばす */
            continue;
        }
        out->status = status;
        out->header_len = base + hend;
        out->content_length = -1;
        out->chunked = 0;
        out->accept_ranges = 0;
        out->content_encoded = 0;
        out->range_start = -1;
        out->range_end = -1;
        out->range_total = -1;
        out->location[0] = '\0';
        size_t i = base;
        while (i < base + hend && buf[i] != '\n') {
            i++;
        }
        i++;
        while (i < base + hend) {
            size_t ls = i;
            while (i < base + hend && buf[i] != '\n') {
                i++;
            }
            size_t llen = i - ls;
            if (llen > 0 && buf[ls + llen - 1] == '\r') {
                llen--;
            }
            i++;
            if (llen == 0) {
                break;
            }
            const char *line = buf + ls;
            size_t colon = 0;
            while (colon < llen && line[colon] != ':') {
                colon++;
            }
            if (colon >= llen || colon == 0) {
                continue; /* 読めない行は無視する */
            }
            size_t vo = colon + 1;
            while (vo < llen &&
                   (line[vo] == ' ' || line[vo] == '\t')) {
                vo++;
            }
            size_t vl = llen - vo;
            while (vl > 0 &&
                   (line[vo + vl - 1] == ' ' ||
                    line[vo + vl - 1] == '\t')) {
                vl--;
            }
            const char *val = line + vo;
            if (dl_eq_ci(line, colon, "content-length")) {
                size_t used = 0;
                int64_t v = dl_parse_num(val, vl, &used);
                if (v >= 0 && used == vl) {
                    out->content_length = v;
                }
            } else if (dl_eq_ci(line, colon,
                                "transfer-encoding")) {
                if (dl_contains_ci(val, vl, "chunked")) {
                    out->chunked = 1;
                }
            } else if (dl_eq_ci(line, colon,
                                "accept-ranges")) {
                if (dl_contains_ci(val, vl, "bytes")) {
                    out->accept_ranges = 1;
                }
            } else if (dl_eq_ci(line, colon,
                                "content-encoding")) {
                if (!dl_eq_ci(val, vl, "identity")) {
                    out->content_encoded = 1;
                }
            } else if (dl_eq_ci(line, colon,
                                "content-range")) {
                dl_parse_content_range(val, vl, out);
            } else if (dl_eq_ci(line, colon, "location")) {
                size_t n = vl;
                if (n >= sizeof(out->location)) {
                    n = sizeof(out->location) - 1;
                }
                for (size_t k = 0; k < n; k++) {
                    out->location[k] = val[k];
                }
                out->location[n] = '\0';
            }
        }
        return 0;
    }
}

int dl_resolve_redirect(const api_url *base,
                        const char *location, char *out,
                        size_t cap) {
    if (base == NULL || location == NULL || out == NULL ||
        cap == 0) {
        return -1;
    }
    /* 制御文字 (CR/LF 注入含む) は受け付けない。 */
    for (size_t i = 0; location[i] != '\0'; i++) {
        uint8_t c = (uint8_t)location[i];
        if (c < 0x20 || c == 0x7F) {
            return -1;
        }
    }
    /* http/https 以外のスキーム付きは拒否する
     * (相対パスとして解釈させない)。 */
    for (size_t i = 0; location[i] != '\0'; i++) {
        char c = location[i];
        if (c == ':') {
            if (!dl_eq_ci(location,
                          dl_slen(location) >= 7 ? 7 : 0,
                          "http://") &&
                !dl_eq_ci(location,
                          dl_slen(location) >= 8 ? 8 : 0,
                          "https://")) {
                return -1;
            }
            break;
        }
        if (c == '/' || c == '?' || c == '#') {
            break;
        }
    }
    size_t w = 0;
    if (dl_eq_ci(location, dl_slen(location) >= 7 ? 7 : 0,
                 "http://") ||
        dl_eq_ci(location, dl_slen(location) >= 8 ? 8 : 0,
                 "https://")) {
        if (dl_put(out, cap, &w, location) != 0) {
            return -1;
        }
    } else {
        if (dl_put(out, cap, &w,
                   base->https ? "https://" : "http://") !=
                0 ||
            dl_put(out, cap, &w, base->host) != 0) {
            return -1;
        }
        int default_port = base->https ? 443 : 80;
        if (location[0] == '/' && location[1] == '/') {
            /* スキーム相対: 権限部ごと差し替える。 */
            w = 0;
            if (dl_put(out, cap, &w,
                       base->https ? "https:" : "http:") !=
                    0 ||
                dl_put(out, cap, &w, location) != 0) {
                return -1;
            }
        } else {
            if (base->port != default_port) {
                if (dl_put(out, cap, &w, ":") != 0 ||
                    dl_put_u32(out, cap, &w,
                               (uint32_t)base->port) != 0) {
                    return -1;
                }
            }
            if (location[0] == '/') {
                if (dl_put(out, cap, &w, location) != 0) {
                    return -1;
                }
            } else if (location[0] == '?') {
                /* パスはそのまま、クエリだけ差し替え。 */
                size_t plen = 0;
                while (base->path[plen] != '\0' &&
                       base->path[plen] != '?') {
                    plen++;
                }
                for (size_t k = 0; k < plen; k++) {
                    if (w + 1 >= cap) {
                        return -1;
                    }
                    out[w++] = base->path[k];
                }
                if (dl_put(out, cap, &w, location) != 0) {
                    return -1;
                }
            } else if (location[0] != '\0') {
                /* 相対パス: 末尾要素を差し替える。 */
                size_t plen = dl_slen(base->path);
                while (plen > 0 &&
                       base->path[plen - 1] != '/') {
                    plen--;
                }
                if (plen == 0) {
                    plen = 1; /* "/" を残す */
                }
                for (size_t k = 0; k < plen; k++) {
                    if (w + 1 >= cap) {
                        return -1;
                    }
                    out[w++] = base->path[k];
                }
                if (dl_put(out, cap, &w, location) != 0) {
                    return -1;
                }
            } else {
                return -1;
            }
        }
    }
    out[w] = '\0';
    api_url check;
    if (api_url_parse(out, &check) != API_OK) {
        return -1;
    }
    return 0;
}

void dl_chunk_init(dl_chunk *s) {
    s->state = 0;
    s->chunk_left = 0;
    s->line_len = 0;
    s->saw_cr = 0;
}

/* サイズ行を解釈する。0 = 読めた、-1 = 壊れている。 */
static int dl_chunk_size(const char *line, size_t n,
                         uint32_t *out) {
    uint32_t v = 0;
    size_t i = 0;
    int digits = 0;
    while (i < n) {
        int h = dl_hexval((uint8_t)line[i]);
        if (h < 0) {
            break;
        }
        v = v * 16u + (uint32_t)h;
        if (v > DL_MAX_FILE + 1024u) {
            return -1;
        }
        digits = 1;
        i++;
    }
    if (!digits) {
        return -1;
    }
    /* 拡張 (";name=value") は読み飛ばす。 */
    if (i < n && line[i] != ';' && line[i] != ' ' &&
        line[i] != '\t') {
        return -1;
    }
    *out = v;
    return 0;
}

int dl_chunk_feed(dl_chunk *s, const uint8_t *in,
                  size_t len, uint8_t *out, size_t cap,
                  size_t *consumed, size_t *produced) {
    size_t ci = 0, po = 0;
    *consumed = 0;
    *produced = 0;
    if (s->state == 4) {
        return 1;
    }
    while (ci < len) {
        if (s->state == 0 || s->state == 3) {
            /* 行を読む (サイズ行 / トレーラ行)。 */
            uint8_t c = in[ci++];
            if (c == '\n') {
                size_t n = s->line_len;
                if (n > 0 && s->line[n - 1] == '\r') {
                    n--;
                }
                if (s->state == 0) {
                    uint32_t size = 0;
                    if (dl_chunk_size(s->line, n,
                                      &size) != 0) {
                        *consumed = ci;
                        *produced = po;
                        return -1;
                    }
                    s->line_len = 0;
                    if (size == 0) {
                        s->state = 3;
                    } else {
                        s->chunk_left = size;
                        s->state = 1;
                    }
                } else {
                    s->line_len = 0;
                    if (n == 0) {
                        s->state = 4;
                        *consumed = ci;
                        *produced = po;
                        return 1;
                    }
                }
            } else {
                if (s->line_len + 1 >= sizeof(s->line)) {
                    *consumed = ci;
                    *produced = po;
                    return -1;
                }
                s->line[s->line_len++] = (char)c;
            }
        } else if (s->state == 1) {
            size_t avail = len - ci;
            size_t room = cap - po;
            size_t n = avail;
            if (n > s->chunk_left) {
                n = s->chunk_left;
            }
            if (n > room) {
                n = room;
            }
            if (n == 0) {
                break; /* 出力先が満杯 */
            }
            for (size_t k = 0; k < n; k++) {
                out[po++] = in[ci++];
            }
            s->chunk_left -= (uint32_t)n;
            if (s->chunk_left == 0) {
                s->state = 2;
                s->saw_cr = 0;
            }
        } else if (s->state == 2) {
            /* 本文の後の CRLF (LF のみも受ける)。 */
            uint8_t c = in[ci++];
            if (c == '\r' && !s->saw_cr) {
                s->saw_cr = 1;
            } else if (c == '\n') {
                s->state = 0;
                s->line_len = 0;
            } else {
                *consumed = ci;
                *produced = po;
                return -1;
            }
        }
    }
    *consumed = ci;
    *produced = po;
    return s->state == 4 ? 1 : 0;
}

int dl_percent(uint32_t received, int64_t total) {
    if (total <= 0) {
        return -1;
    }
    uint64_t p = (uint64_t)received * 100u /
                 (uint64_t)total;
    if (p > 100) {
        p = 100;
    }
    return (int)p;
}

size_t dl_format_bytes(uint64_t v, char *out, size_t cap) {
    static const char *const units[4] = {"B", "KB", "MB",
                                         "GB"};
    int unit = 0;
    uint64_t scaled = v;
    while (unit < 3 && scaled >= 1024u) {
        scaled /= 1024u;
        unit++;
    }
    char tmp[32];
    size_t w = 0;
    if (unit == 0) {
        char rev[24];
        int n = 0;
        uint64_t x = v;
        if (x == 0) {
            rev[n++] = '0';
        }
        while (x != 0) {
            rev[n++] = (char)('0' + x % 10u);
            x /= 10u;
        }
        while (n > 0) {
            tmp[w++] = rev[--n];
        }
    } else {
        uint64_t div = 1;
        for (int i = 0; i < unit; i++) {
            div *= 1024u;
        }
        uint64_t whole = v / div;
        uint64_t frac = (v % div) * 10u / div;
        char rev[24];
        int n = 0;
        if (whole == 0) {
            rev[n++] = '0';
        }
        while (whole != 0) {
            rev[n++] = (char)('0' + whole % 10u);
            whole /= 10u;
        }
        while (n > 0) {
            tmp[w++] = rev[--n];
        }
        tmp[w++] = '.';
        tmp[w++] = (char)('0' + frac);
    }
    tmp[w++] = ' ';
    const char *u = units[unit];
    for (size_t i = 0; u[i] != '\0'; i++) {
        tmp[w++] = u[i];
    }
    tmp[w] = '\0';
    size_t n = 0;
    while (tmp[n] != '\0' && n + 1 < cap) {
        out[n] = tmp[n];
        n++;
    }
    if (cap > 0) {
        out[n] = '\0';
    }
    return n;
}
