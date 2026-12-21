/* PrismOS - 通信量モニターの純粋ロジック。 */
#include "trafficcore.h"

int traffic_classify(const uint8_t *frame, size_t len) {
    if (frame == NULL || len < 14) {
        return TRAFFIC_OTHER;
    }
    uint16_t ethertype =
        (uint16_t)(((uint16_t)frame[12] << 8) | frame[13]);
    uint8_t proto;
    if (ethertype == 0x0800) { /* IPv4 */
        if (len < 14 + 20 || (frame[14] >> 4) != 4) {
            return TRAFFIC_OTHER;
        }
        proto = frame[14 + 9];
        if (proto == 1) return TRAFFIC_ICMP;
    } else if (ethertype == 0x86DD) { /* IPv6 */
        if (len < 14 + 40 || (frame[14] >> 4) != 6) {
            return TRAFFIC_OTHER;
        }
        proto = frame[14 + 6];
        if (proto == 58) return TRAFFIC_ICMP;
    } else {
        return TRAFFIC_OTHER; /* ARP など */
    }
    if (proto == 6) return TRAFFIC_TCP;
    if (proto == 17) return TRAFFIC_UDP;
    return TRAFFIC_OTHER;
}

uint64_t traffic_rate_bps(uint64_t delta_bytes, uint64_t ms) {
    if (ms == 0) {
        return 0;
    }
    /* delta_bytes * 8 * 1000 / ms。桁あふれを避けるため
     * 先に割る: バイト/秒を求めてから 8 倍する。 */
    uint64_t bytes_per_sec = delta_bytes * 1000u / ms;
    return bytes_per_sec * 8u;
}

static size_t fmt_scaled(uint64_t value, uint64_t base,
                         const char *const *units, int n_units,
                         char *out, size_t cap) {
    if (out == NULL || cap == 0) {
        return 0;
    }
    int u = 0;
    uint64_t v = value;
    while (u + 1 < n_units && v >= base) {
        v /= base;
        u++;
    }
    /* 小数 1 桁: value を base^u で割った余りから求める。 */
    uint64_t scale = 1;
    for (int i = 0; i < u; i++) {
        scale *= base;
    }
    uint64_t whole = value / scale;
    uint64_t tenth = (value % scale) * 10u / scale;

    char rev[24];
    int n = 0;
    if (whole == 0) {
        rev[n++] = '0';
    }
    while (whole != 0) {
        rev[n++] = (char)('0' + whole % 10u);
        whole /= 10u;
    }
    size_t w = 0;
    while (n > 0 && w + 1 < cap) {
        out[w++] = rev[--n];
    }
    if (u > 0 && w + 1 < cap) {
        out[w++] = '.';
        if (w + 1 < cap) {
            out[w++] = (char)('0' + tenth);
        }
    }
    const char *unit = units[u];
    if (w + 1 < cap) {
        out[w++] = ' ';
    }
    for (size_t i = 0; unit[i] != '\0' && w + 1 < cap; i++) {
        out[w++] = unit[i];
    }
    out[w] = '\0';
    return w;
}

size_t traffic_format_bytes(uint64_t bytes, char *out,
                            size_t cap) {
    static const char *const units[] = {"B", "KB", "MB", "GB",
                                        "TB"};
    return fmt_scaled(bytes, 1024, units, 5, out, cap);
}

size_t traffic_format_bps(uint64_t bps, char *out, size_t cap) {
    static const char *const units[] = {"bps", "Kbps", "Mbps",
                                        "Gbps"};
    return fmt_scaled(bps, 1000, units, 4, out, cap);
}
