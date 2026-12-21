/* PrismOS - ネットワーク接続一覧の純粋ロジック
 * (conncore.h 参照)。 */
#include "conncore.h"

static size_t append_str(char *out, size_t cap, size_t pos,
                         const char *s) {
    while (*s != '\0' && pos + 1 < cap) {
        out[pos++] = *s++;
    }
    if (cap > 0) {
        out[pos < cap ? pos : cap - 1] = '\0';
    }
    return pos;
}

static size_t append_u64(char *out, size_t cap, size_t pos,
                         uint64_t v) {
    char rev[24];
    int n = 0;
    if (v == 0) {
        return append_str(out, cap, pos, "0");
    }
    while (v != 0) {
        rev[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    char tmp[24];
    int p = 0;
    while (n > 0) {
        tmp[p++] = rev[--n];
    }
    tmp[p] = '\0';
    return append_str(out, cap, pos, tmp);
}

const char *conn_state_name(uint32_t state, int ja) {
    switch (state) {
    case CONN_ST_ESTABLISHED:
        return "ESTABLISHED";
    case CONN_ST_CLOSE_WAIT:
        return "CLOSE_WAIT";
    case CONN_ST_RESET:
        return "RESET";
    case CONN_ST_SYN_SENT:
        return "SYN_SENT";
    case CONN_ST_CLOSED:
        return "CLOSED";
    case CONN_ST_UDP_RECENT:
        return ja ? "直近の通信" : "recent";
    default:
        return "?";
    }
}

size_t conn_format_addr(const conn_entry *e, char *out,
                        size_t cap) {
    size_t pos = 0;
    if (cap > 0) {
        out[0] = '\0';
    }
    if (!e->v6) {
        for (int i = 0; i < 4; i++) {
            if (i > 0) {
                pos = append_str(out, cap, pos, ".");
            }
            pos = append_u64(out, cap, pos, e->peer[i]);
        }
        return pos;
    }
    /* IPv6: 16 ビット群 8 個。最長のゼロ列 (2 群以上)
     * を :: に圧縮する。 */
    uint16_t g[8];
    for (int i = 0; i < 8; i++) {
        g[i] = (uint16_t)((e->peer[2 * i] << 8) |
                          e->peer[2 * i + 1]);
    }
    int best_start = -1;
    int best_len = 0;
    for (int i = 0; i < 8;) {
        if (g[i] != 0) {
            i++;
            continue;
        }
        int j = i;
        while (j < 8 && g[j] == 0) {
            j++;
        }
        if (j - i > best_len) {
            best_len = j - i;
            best_start = i;
        }
        i = j;
    }
    if (best_len < 2) {
        best_start = -1;
    }
    static const char hexd[] = "0123456789abcdef";
    int i = 0;
    int need_colon = 0;
    while (i < 8) {
        if (i == best_start) {
            pos = append_str(out, cap, pos, "::");
            i += best_len;
            need_colon = 0;
            continue;
        }
        if (need_colon) {
            pos = append_str(out, cap, pos, ":");
        }
        uint16_t v = g[i];
        if (v == 0) {
            pos = append_str(out, cap, pos, "0");
        } else {
            char tmp[5];
            int p = 0;
            int started = 0;
            for (int s = 12; s >= 0; s -= 4) {
                int d = (v >> s) & 0xF;
                if (d != 0 || started) {
                    tmp[p++] = hexd[d];
                    started = 1;
                }
            }
            tmp[p] = '\0';
            pos = append_str(out, cap, pos, tmp);
        }
        need_colon = 1;
        i++;
    }
    if (pos == 0) {
        pos = append_str(out, cap, pos, "::");
    }
    return pos;
}

size_t conn_format_bytes(uint64_t bytes, char *out,
                         size_t cap) {
    static const char *const units[] = {"B", "KB", "MB",
                                        "GB"};
    size_t pos = 0;
    if (cap > 0) {
        out[0] = '\0';
    }
    uint64_t v = bytes;
    int u = 0;
    while (v >= 1024 && u < 3) {
        v /= 1024;
        u++;
    }
    if (u == 0) {
        pos = append_u64(out, cap, pos, bytes);
    } else {
        /* 小数 1 桁: 元の値を単位で割った余りから。 */
        uint64_t div = 1;
        for (int i = 0; i < u; i++) {
            div *= 1024;
        }
        uint64_t whole = bytes / div;
        uint64_t tenth = (bytes % div) * 10u / div;
        pos = append_u64(out, cap, pos, whole);
        pos = append_str(out, cap, pos, ".");
        pos = append_u64(out, cap, pos, tenth);
    }
    pos = append_str(out, cap, pos, " ");
    pos = append_str(out, cap, pos, units[u]);
    return pos;
}

size_t conn_format_age(uint32_t age_sec, int ja, char *out,
                       size_t cap) {
    size_t pos = 0;
    if (cap > 0) {
        out[0] = '\0';
    }
    if (age_sec < 60) {
        pos = append_u64(out, cap, pos, age_sec);
        pos = append_str(out, cap, pos,
                         ja ? "秒前" : "s ago");
    } else if (age_sec < 3600) {
        pos = append_u64(out, cap, pos, age_sec / 60u);
        pos = append_str(out, cap, pos,
                         ja ? "分前" : "m ago");
    } else {
        pos = append_u64(out, cap, pos, age_sec / 3600u);
        pos = append_str(out, cap, pos,
                         ja ? "時間前" : "h ago");
    }
    return pos;
}

size_t conn_format_line(const conn_entry *e, int ja,
                        char *out, size_t cap) {
    size_t pos = 0;
    if (cap > 0) {
        out[0] = '\0';
    }
    char tmp[64];
    pos = append_str(out, cap, pos,
                     e->proto == CONN_PROTO_UDP ? "UDP"
                                                 : "TCP");
    pos = append_str(out, cap, pos, " ");
    if (e->v6) {
        pos = append_str(out, cap, pos, "[");
    }
    conn_format_addr(e, tmp, sizeof(tmp));
    pos = append_str(out, cap, pos, tmp);
    if (e->v6) {
        pos = append_str(out, cap, pos, "]");
    }
    pos = append_str(out, cap, pos, ":");
    pos = append_u64(out, cap, pos, e->peer_port);
    pos = append_str(out, cap, pos,
                     ja ? "  自ポート " : "  local ");
    pos = append_u64(out, cap, pos, e->local_port);
    pos = append_str(out, cap, pos, "  ");
    pos = append_str(out, cap, pos,
                     conn_state_name(e->state, ja));
    if ((e->flags & CONN_FLAG_FORCED) != 0) {
        pos = append_str(out, cap, pos,
                         ja ? " (切断操作)" : " (by user)");
    }
    pos = append_str(out, cap, pos, "  rx ");
    conn_format_bytes(e->rx_bytes, tmp, sizeof(tmp));
    pos = append_str(out, cap, pos, tmp);
    pos = append_str(out, cap, pos, " tx ");
    conn_format_bytes(e->tx_bytes, tmp, sizeof(tmp));
    pos = append_str(out, cap, pos, tmp);
    if (e->proto == CONN_PROTO_UDP ||
        (e->flags & CONN_FLAG_HISTORY) != 0) {
        pos = append_str(out, cap, pos, "  ");
        conn_format_age(e->age_sec, ja, tmp, sizeof(tmp));
        pos = append_str(out, cap, pos, tmp);
    }
    return pos;
}

static uint16_t read16(const uint8_t *p) {
    return (uint16_t)((p[0] << 8) | p[1]);
}

int conn_udp_observe(const uint8_t *frame, size_t len,
                     int is_rx, conn_entry *out) {
    if (frame == NULL || out == NULL || len < 14 + 20 + 8) {
        return 0;
    }
    uint16_t et = read16(frame + 12);
    const uint8_t *ip = frame + 14;
    size_t ip_len = len - 14;
    const uint8_t *udp = NULL;
    size_t udp_len = 0;
    for (size_t i = 0; i < sizeof(*out); i++) {
        ((uint8_t *)out)[i] = 0;
    }
    out->proto = CONN_PROTO_UDP;
    out->state = CONN_ST_UDP_RECENT;
    if (et == 0x0800) {
        if ((ip[0] >> 4) != 4) {
            return 0;
        }
        size_t ihl = (size_t)(ip[0] & 0x0F) * 4u;
        if (ihl < 20 || ip_len < ihl + 8 || ip[9] != 17) {
            return 0;
        }
        /* フラグメントは相手を特定できないので除く。 */
        if ((read16(ip + 6) & 0x3FFF) != 0) {
            return 0;
        }
        const uint8_t *src = ip + 12;
        const uint8_t *dst = ip + 16;
        const uint8_t *peer = is_rx ? src : dst;
        for (int i = 0; i < 4; i++) {
            out->peer[i] = peer[i];
        }
        udp = ip + ihl;
        udp_len = ip_len - ihl;
    } else if (et == 0x86DD) {
        if (ip_len < 40 + 8 || (ip[0] >> 4) != 6 ||
            ip[6] != 17) {
            return 0;
        }
        out->v6 = 1;
        const uint8_t *src = ip + 8;
        const uint8_t *dst = ip + 24;
        const uint8_t *peer = is_rx ? src : dst;
        for (int i = 0; i < 16; i++) {
            out->peer[i] = peer[i];
        }
        udp = ip + 40;
        udp_len = ip_len - 40;
    } else {
        return 0;
    }
    uint16_t sport = read16(udp + 0);
    uint16_t dport = read16(udp + 2);
    uint16_t ulen = read16(udp + 4);
    if (ulen < 8 || (size_t)ulen > udp_len) {
        return 0;
    }
    out->peer_port = is_rx ? sport : dport;
    out->local_port = is_rx ? dport : sport;
    if (is_rx) {
        out->rx_bytes = (uint64_t)(ulen - 8);
        out->rx_pkts = 1;
    } else {
        out->tx_bytes = (uint64_t)(ulen - 8);
        out->tx_pkts = 1;
    }
    return 1;
}

int conn_key_equal(const conn_entry *a, const conn_entry *b) {
    if (a->proto != b->proto || a->v6 != b->v6 ||
        a->peer_port != b->peer_port ||
        a->local_port != b->local_port) {
        return 0;
    }
    int n = a->v6 ? 16 : 4;
    for (int i = 0; i < n; i++) {
        if (a->peer[i] != b->peer[i]) {
            return 0;
        }
    }
    return 1;
}

void conn_udp_table_update(conn_entry *table, int cap,
                           int *count,
                           const conn_entry *obs, int is_rx,
                           uint32_t now_sec) {
    if (table == NULL || count == NULL || obs == NULL ||
        cap <= 0) {
        return;
    }
    for (int i = 0; i < *count; i++) {
        if (conn_key_equal(&table[i], obs)) {
            if (is_rx) {
                table[i].rx_bytes += obs->rx_bytes;
                table[i].rx_pkts += obs->rx_pkts;
            } else {
                table[i].tx_bytes += obs->tx_bytes;
                table[i].tx_pkts += obs->tx_pkts;
            }
            table[i].last_sec = now_sec;
            return;
        }
    }
    int slot;
    if (*count < cap) {
        slot = (*count)++;
    } else {
        slot = 0;
        for (int i = 1; i < cap; i++) {
            if (table[i].last_sec < table[slot].last_sec) {
                slot = i;
            }
        }
    }
    table[slot] = *obs;
    table[slot].last_sec = now_sec;
}

static int conn_group(const conn_entry *e) {
    if ((e->flags & CONN_FLAG_HISTORY) != 0) {
        return 2;
    }
    return e->proto == CONN_PROTO_UDP ? 1 : 0;
}

static int conn_before(const conn_entry *a,
                       const conn_entry *b) {
    int ga = conn_group(a);
    int gb = conn_group(b);
    if (ga != gb) {
        return ga < gb;
    }
    if (ga == 0) {
        if (a->state != b->state) {
            return a->state < b->state;
        }
        return a->local_port < b->local_port;
    }
    return a->last_sec > b->last_sec;
}

void conn_sort(conn_entry *entries, int count) {
    for (int i = 1; i < count; i++) {
        conn_entry tmp = entries[i];
        int j = i - 1;
        while (j >= 0 && conn_before(&tmp, &entries[j])) {
            entries[j + 1] = entries[j];
            j--;
        }
        entries[j + 1] = tmp;
    }
}
