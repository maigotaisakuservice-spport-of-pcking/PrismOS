/* PrismOS - DNS ルックアップの純粋ロジック。 */
#include "dnslookcore.h"

static int eq_ci(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x = (char)(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z') y = (char)(y - 'a' + 'A');
        if (x != y) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

uint16_t dns_type_from_name(const char *name) {
    if (name == NULL) return 0;
    if (eq_ci(name, "A")) return 1;
    if (eq_ci(name, "NS")) return 2;
    if (eq_ci(name, "CNAME")) return 5;
    if (eq_ci(name, "SOA")) return 6;
    if (eq_ci(name, "PTR")) return 12;
    if (eq_ci(name, "MX")) return 15;
    if (eq_ci(name, "TXT")) return 16;
    if (eq_ci(name, "AAAA")) return 28;
    if (eq_ci(name, "SRV")) return 33;
    return 0;
}

const char *dns_type_name(uint16_t type) {
    switch (type) {
    case 1: return "A";
    case 2: return "NS";
    case 5: return "CNAME";
    case 6: return "SOA";
    case 12: return "PTR";
    case 15: return "MX";
    case 16: return "TXT";
    case 28: return "AAAA";
    case 33: return "SRV";
    default: return "TYPE";
    }
}

int dns_name_ok(const char *name) {
    if (name == NULL) return 0;
    size_t total = 0;
    int label = 0;
    for (size_t i = 0; name[i] != '\0'; i++) {
        char c = name[i];
        if (c == '.') {
            if (label == 0) return 0;
            label = 0;
        } else if ((c >= 'a' && c <= 'z') ||
                   (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '-' ||
                   c == '_') {
            if (++label > 63) return 0;
        } else {
            return 0;
        }
        if (++total > 253) return 0;
    }
    return total > 0 && label > 0;
}

int dns_reverse_name(const char *ipv4, char *out,
                     size_t cap) {
    if (ipv4 == NULL || out == NULL || cap < 32) return -1;
    uint32_t part[4];
    const char *p = ipv4;
    for (int i = 0; i < 4; i++) {
        if (*p < '0' || *p > '9') return -1;
        uint32_t v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10u + (uint32_t)(*p - '0');
            if (v > 255u || ++digits > 3) return -1;
            p++;
        }
        part[i] = v;
        if (i < 3) {
            if (*p != '.') return -1;
            p++;
        }
    }
    if (*p != '\0') return -1;
    size_t w = 0;
    for (int i = 3; i >= 0; i--) {
        char rev[4];
        int n = 0;
        uint32_t v = part[i];
        if (v == 0) rev[n++] = '0';
        while (v != 0) {
            rev[n++] = (char)('0' + v % 10u);
            v /= 10u;
        }
        while (n > 0) out[w++] = rev[--n];
        out[w++] = '.';
    }
    const char *suffix = "in-addr.arpa";
    for (size_t i = 0; suffix[i] != '\0'; i++) {
        out[w++] = suffix[i];
    }
    out[w] = '\0';
    return 0;
}

size_t dns_build_query(uint8_t *out, size_t cap,
                       const char *name, uint16_t type,
                       uint16_t id) {
    if (out == NULL || !dns_name_ok(name) || type == 0 ||
        cap < 64) {
        return 0;
    }
    out[0] = (uint8_t)(id >> 8);
    out[1] = (uint8_t)id;
    out[2] = 0x01; /* RD */
    out[3] = 0x00;
    out[4] = 0; out[5] = 1; /* QDCOUNT */
    out[6] = 0; out[7] = 0;
    out[8] = 0; out[9] = 0;
    out[10] = 0; out[11] = 0;
    size_t w = 12;
    const char *p = name;
    while (*p != '\0') {
        const char *dot = p;
        while (*dot != '\0' && *dot != '.') dot++;
        size_t label = (size_t)(dot - p);
        if (w + label + 6 > cap) return 0;
        out[w++] = (uint8_t)label;
        for (size_t i = 0; i < label; i++) {
            out[w++] = (uint8_t)p[i];
        }
        p = *dot == '.' ? dot + 1 : dot;
    }
    out[w++] = 0;
    out[w++] = (uint8_t)(type >> 8);
    out[w++] = (uint8_t)type;
    out[w++] = 0;
    out[w++] = 1; /* IN */
    return w;
}

/* ---- 応答解析 ---- */

static uint16_t rd16(const uint8_t *d, size_t off) {
    return (uint16_t)((d[off] << 8) | d[off + 1]);
}
static uint32_t rd32(const uint8_t *d, size_t off) {
    return ((uint32_t)d[off] << 24) |
           ((uint32_t)d[off + 1] << 16) |
           ((uint32_t)d[off + 2] << 8) | d[off + 3];
}

static void app(char *out, size_t cap, size_t *w,
                const char *s) {
    while (*s != '\0' && *w + 1 < cap) out[(*w)++] = *s++;
    out[*w] = '\0';
}
static void app_num(char *out, size_t cap, size_t *w,
                    uint32_t v) {
    char rev[12], t[12];
    int n = 0, p = 0;
    if (v == 0) {
        app(out, cap, w, "0");
        return;
    }
    while (v != 0) {
        rev[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    while (n > 0) t[p++] = rev[--n];
    t[p] = '\0';
    app(out, cap, w, t);
}
static void app_hex16(char *out, size_t cap, size_t *w,
                      uint16_t v) {
    static const char hexd[] = "0123456789abcdef";
    char t[5];
    int p = 0;
    int started = 0;
    for (int shift = 12; shift >= 0; shift -= 4) {
        int d = (v >> shift) & 0xF;
        if (d != 0 || started || shift == 0) {
            t[p++] = hexd[d];
            started = 1;
        }
    }
    t[p] = '\0';
    app(out, cap, w, t);
}

/* 名前を読む。戻り値は名前の直後の位置 (圧縮時は
 * ポインタの直後)、失敗 -1。out へドット区切りで書く
 * (out が NULL なら読み飛ばしだけ)。 */
static int read_name(const uint8_t *d, size_t len, size_t off,
                     char *out, size_t cap) {
    size_t w = 0;
    size_t pos = off;
    int jumped = 0;
    size_t after = 0;
    int hops = 0;
    if (out != NULL && cap > 0) out[0] = '\0';
    for (;;) {
        if (pos >= len) return -1;
        uint8_t l = d[pos];
        if (l == 0) {
            if (!jumped) after = pos + 1;
            break;
        }
        if ((l & 0xC0) == 0xC0) {
            if (pos + 1 >= len) return -1;
            size_t target =
                ((size_t)(l & 0x3F) << 8) | d[pos + 1];
            if (!jumped) after = pos + 2;
            jumped = 1;
            if (++hops > 16 || target >= len) return -1;
            pos = target;
            continue;
        }
        if ((l & 0xC0) != 0 || pos + 1 + l > len) return -1;
        if (out != NULL) {
            if (w > 0 && w + 1 < cap) out[w++] = '.';
            for (size_t i = 0; i < l && w + 1 < cap; i++) {
                char c = (char)d[pos + 1 + i];
                out[w++] = (c >= 0x21 && c < 0x7F) ? c : '?';
            }
            out[w] = '\0';
        }
        pos += 1 + l;
    }
    return (int)after;
}

int dns_parse_response(const uint8_t *data, size_t len,
                       uint16_t id, char *out, size_t cap,
                       int *rcode_out) {
    if (data == NULL || out == NULL || cap < 64 || len < 12) {
        return -1;
    }
    out[0] = '\0';
    if (rd16(data, 0) != id) return -1;
    uint16_t flags = rd16(data, 2);
    if ((flags & 0x8000) == 0) return -1; /* QR */
    int rcode = flags & 0xF;
    if (rcode_out != NULL) *rcode_out = rcode;
    uint16_t qd = rd16(data, 4);
    uint16_t an = rd16(data, 6);
    size_t pos = 12;
    for (uint16_t i = 0; i < qd; i++) {
        int next = read_name(data, len, pos, NULL, 0);
        if (next < 0 || (size_t)next + 4 > len) return -1;
        pos = (size_t)next + 4;
    }
    size_t w = 0;
    int count = 0;
    for (uint16_t i = 0; i < an; i++) {
        char name[256];
        int next = read_name(data, len, pos, name,
                             sizeof(name));
        if (next < 0 || (size_t)next + 10 > len) return -1;
        pos = (size_t)next;
        uint16_t type = rd16(data, pos);
        uint32_t ttl = rd32(data, pos + 4);
        uint16_t rdlen = rd16(data, pos + 8);
        size_t rdata = pos + 10;
        if (rdata + rdlen > len) return -1;
        app(out, cap, &w, name);
        app(out, cap, &w, " ");
        app(out, cap, &w, dns_type_name(type));
        if (type != 1 && type != 2 && type != 5 &&
            type != 6 && type != 12 && type != 15 &&
            type != 16 && type != 28 && type != 33) {
            app_num(out, cap, &w, type);
        }
        app(out, cap, &w, " ttl=");
        app_num(out, cap, &w, ttl);
        app(out, cap, &w, " ");
        char target[256];
        switch (type) {
        case 1:
            if (rdlen != 4) return -1;
            for (int k = 0; k < 4; k++) {
                if (k > 0) app(out, cap, &w, ".");
                app_num(out, cap, &w, data[rdata + k]);
            }
            break;
        case 28:
            if (rdlen != 16) return -1;
            for (int k = 0; k < 8; k++) {
                if (k > 0) app(out, cap, &w, ":");
                app_hex16(out, cap, &w,
                          rd16(data, rdata + 2 * k));
            }
            break;
        case 2:
        case 5:
        case 12:
            if (read_name(data, len, rdata, target,
                          sizeof(target)) < 0) {
                return -1;
            }
            app(out, cap, &w, target);
            break;
        case 15:
            if (rdlen < 3) return -1;
            app_num(out, cap, &w, rd16(data, rdata));
            app(out, cap, &w, " ");
            if (read_name(data, len, rdata + 2, target,
                          sizeof(target)) < 0) {
                return -1;
            }
            app(out, cap, &w, target);
            break;
        case 16: {
            size_t p = rdata;
            size_t end = rdata + rdlen;
            int first = 1;
            while (p < end) {
                uint8_t sl = data[p++];
                if (p + sl > end) return -1;
                if (!first) app(out, cap, &w, " ");
                first = 0;
                app(out, cap, &w, "\"");
                for (size_t k = 0; k < sl; k++) {
                    char c = (char)data[p + k];
                    char one[2];
                    one[0] = (c >= 0x20 && c < 0x7F) ? c : '?';
                    one[1] = '\0';
                    app(out, cap, &w, one);
                }
                app(out, cap, &w, "\"");
                p += sl;
            }
            break;
        }
        case 6: {
            int n1 = read_name(data, len, rdata, target,
                               sizeof(target));
            if (n1 < 0) return -1;
            app(out, cap, &w, target);
            char rname[256];
            int n2 = read_name(data, len, (size_t)n1, rname,
                               sizeof(rname));
            if (n2 < 0 || (size_t)n2 + 20 > len) return -1;
            app(out, cap, &w, " ");
            app(out, cap, &w, rname);
            app(out, cap, &w, " serial=");
            app_num(out, cap, &w, rd32(data, (size_t)n2));
            break;
        }
        case 33:
            if (rdlen < 7) return -1;
            app_num(out, cap, &w, rd16(data, rdata));
            app(out, cap, &w, " ");
            app_num(out, cap, &w, rd16(data, rdata + 2));
            app(out, cap, &w, " ");
            app_num(out, cap, &w, rd16(data, rdata + 4));
            app(out, cap, &w, " ");
            if (read_name(data, len, rdata + 6, target,
                          sizeof(target)) < 0) {
                return -1;
            }
            app(out, cap, &w, target);
            break;
        default:
            app(out, cap, &w, "(");
            app_num(out, cap, &w, rdlen);
            app(out, cap, &w, " bytes)");
            break;
        }
        app(out, cap, &w, "\n");
        count++;
        pos = rdata + rdlen;
    }
    return count;
}
