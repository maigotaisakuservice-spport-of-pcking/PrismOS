/* PrismOS - ネットワーク速度測定の純粋ロジック。
 * 仕様は speedcore.h を参照。 */
#include "speedcore.h"

uint64_t speed_bps(uint64_t bytes, uint64_t ms) {
    if (ms == 0) return 0;
    uint64_t bits = bytes * 8u;
    return (bits / ms) * 1000u + (bits % ms) * 1000u / ms;
}

static size_t put_str(char *out, size_t cap, size_t pos,
                      const char *s) {
    while (*s != '\0' && pos + 1 < cap) {
        out[pos++] = *s++;
    }
    return pos;
}

static size_t put_u64(char *out, size_t cap, size_t pos,
                      uint64_t v) {
    char rev[24];
    int n = 0;
    if (v == 0) rev[n++] = '0';
    while (v > 0) {
        rev[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    while (n > 0 && pos + 1 < cap) {
        out[pos++] = rev[--n];
    }
    return pos;
}

size_t speed_format_bps(uint64_t bps, char *out, size_t cap) {
    if (out == NULL || cap < 2) return 0;
    static const char *const units[] = {"bps", "Kbps", "Mbps",
                                        "Gbps"};
    int unit = 0;
    uint64_t scaled = bps;
    while (unit < 3 && scaled >= 1000u) {
        scaled /= 1000u;
        unit++;
    }
    size_t pos = 0;
    if (unit == 0) {
        pos = put_u64(out, cap, pos, bps);
    } else {
        uint64_t div = 1;
        for (int i = 0; i < unit; i++) div *= 1000u;
        uint64_t whole = bps / div;
        uint64_t tenth = (bps % div) * 10u / div;
        pos = put_u64(out, cap, pos, whole);
        pos = put_str(out, cap, pos, ".");
        pos = put_u64(out, cap, pos, tenth);
    }
    pos = put_str(out, cap, pos, " ");
    pos = put_str(out, cap, pos, units[unit]);
    out[pos] = '\0';
    return pos;
}

int speed_parse_target(const char *text, char *host_out,
                       size_t host_cap, uint16_t *port_out,
                       uint16_t default_port) {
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
    *port_out = default_port;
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

int speed_path_ok(const char *path) {
    if (path == NULL || path[0] != '/') return 0;
    for (size_t i = 0; path[i] != '\0'; i++) {
        uint8_t c = (uint8_t)path[i];
        if (c <= 0x20 || c == 0x7F) return 0;
    }
    return 1;
}
