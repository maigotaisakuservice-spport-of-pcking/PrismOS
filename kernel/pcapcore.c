/* PrismOS — パケットキャプチャ解析 (pcapcore.h 参照)。
 * 浮動小数点は使わない。範囲検査を全ての読み取りに
 * 入れ、切り捨て・破損は明示して読める範囲だけ
 * 解析する。 */
#include "pcapcore.h"

/* ---- 小物 ---- */

static void mem_zero(void *dst, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) {
        d[i] = 0;
    }
}

static void mem_copy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
}

static int str_len(const char *s) {
    int n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int ch_lower(int c) {
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static void copy_trunc(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void append_str(char *dst, size_t cap, const char *src) {
    size_t p = (size_t)str_len(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_u32(char *dst, size_t cap, uint32_t v) {
    char rev[12];
    int n = 0;
    if (v == 0) {
        append_str(dst, cap, "0");
        return;
    }
    while (v > 0 && n < 11) {
        rev[n++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    char out[12];
    int i = 0;
    while (n > 0) {
        out[i++] = rev[--n];
    }
    out[i] = '\0';
    append_str(dst, cap, out);
}

static void append_hex(char *dst, size_t cap, uint32_t v,
                       int digits) {
    static const char hexd[] = "0123456789abcdef";
    char out[10];
    int i = 0;
    out[i++] = '0';
    out[i++] = 'x';
    for (int k = digits - 1; k >= 0; k--) {
        out[i++] = hexd[(v >> (k * 4)) & 0xF];
    }
    out[i] = '\0';
    append_str(dst, cap, out);
}

static int contains_ci(const char *hay, const char *needle) {
    int hn = str_len(hay);
    int nn = str_len(needle);
    if (nn == 0) {
        return 1;
    }
    for (int i = 0; i + nn <= hn; i++) {
        int j = 0;
        while (j < nn &&
               ch_lower((uint8_t)hay[i + j]) ==
                   ch_lower((uint8_t)needle[j])) {
            j++;
        }
        if (j == nn) {
            return 1;
        }
    }
    return 0;
}

static uint16_t rd16be(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t rd32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* 1 の補数和。奇数長は末尾を上位バイトとして扱う。 */
static uint32_t cksum_sum(const uint8_t *p, size_t len,
                          uint32_t sum) {
    size_t i = 0;
    while (i + 1 < len) {
        sum += rd16be(p + i);
        i += 2;
    }
    if (i < len) {
        sum += (uint32_t)p[i] << 8;
    }
    return sum;
}

static int cksum_ok(uint32_t sum) {
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return sum == 0xFFFF;
}

static void set_malformed(pcap_pkt *pkt, const char *why) {
    if (pkt->malformed[0] == '\0') {
        copy_trunc(pkt->malformed, sizeof(pkt->malformed),
                   why);
    }
}

/* ---- 名前と整形 ---- */

const char *pcap_proto_name(int proto) {
    static const char *const names[PCAP_PROTO_COUNT] = {
        "OTHER", "ETH",  "ARP",  "IPv4", "IPv6",
        "ICMP",  "ICMPv6", "TCP", "UDP",  "DNS",
        "HTTP",  "TLS",  "DHCP",
    };
    if (proto < 0 || proto >= PCAP_PROTO_COUNT) {
        return "OTHER";
    }
    return names[proto];
}

void pcap_format_mac(const uint8_t mac[6], char *out,
                     size_t cap) {
    static const char hexd[] = "0123456789abcdef";
    if (cap == 0) {
        return;
    }
    out[0] = '\0';
    for (int i = 0; i < 6; i++) {
        char part[4];
        part[0] = hexd[mac[i] >> 4];
        part[1] = hexd[mac[i] & 0xF];
        part[2] = i < 5 ? ':' : '\0';
        part[3] = '\0';
        append_str(out, cap, part);
    }
}

void pcap_format_ipv4(const uint8_t ip[4], char *out,
                      size_t cap) {
    if (cap == 0) {
        return;
    }
    out[0] = '\0';
    for (int i = 0; i < 4; i++) {
        if (i > 0) {
            append_str(out, cap, ".");
        }
        append_u32(out, cap, ip[i]);
    }
}

void pcap_format_ipv6(const uint8_t ip[16], char *out,
                      size_t cap) {
    if (cap == 0) {
        return;
    }
    out[0] = '\0';
    /* 最長の 0 連続 (2 グループ以上) を :: にする。 */
    int best_start = -1;
    int best_len = 0;
    int cur_start = -1;
    int cur_len = 0;
    for (int i = 0; i < 8; i++) {
        if (rd16be(ip + i * 2) == 0) {
            if (cur_start < 0) {
                cur_start = i;
                cur_len = 1;
            } else {
                cur_len++;
            }
            if (cur_len > best_len) {
                best_len = cur_len;
                best_start = cur_start;
            }
        } else {
            cur_start = -1;
            cur_len = 0;
        }
    }
    if (best_len < 2) {
        best_start = -1;
    }
    int i = 0;
    int need_colon = 0;
    while (i < 8) {
        if (i == best_start) {
            append_str(out, cap, "::");
            i += best_len;
            need_colon = 0;
            if (i >= 8) {
                break;
            }
            continue;
        }
        if (need_colon) {
            append_str(out, cap, ":");
        }
        uint16_t g = rd16be(ip + i * 2);
        static const char hexd[] = "0123456789abcdef";
        char part[5];
        int n = 0;
        if (g == 0) {
            part[n++] = '0';
        } else {
            char rev[4];
            int rn = 0;
            while (g > 0) {
                rev[rn++] = hexd[g & 0xF];
                g = (uint16_t)(g >> 4);
            }
            while (rn > 0) {
                part[n++] = rev[--rn];
            }
        }
        part[n] = '\0';
        append_str(out, cap, part);
        need_colon = 1;
        i++;
    }
    if (out[0] == '\0') {
        copy_trunc(out, cap, "::");
    }
}

const char *pcap_dns_type_name(uint16_t type) {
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
    case 41: return "OPT";
    case 65: return "HTTPS";
    case 255: return "ANY";
    default: return "?";
    }
}

const char *pcap_icmp_name(int v6, uint8_t type) {
    if (v6) {
        switch (type) {
        case 1: return "Destination Unreachable";
        case 2: return "Packet Too Big";
        case 3: return "Time Exceeded";
        case 4: return "Parameter Problem";
        case 128: return "Echo Request";
        case 129: return "Echo Reply";
        case 133: return "Router Solicitation";
        case 134: return "Router Advertisement";
        case 135: return "Neighbor Solicitation";
        case 136: return "Neighbor Advertisement";
        default: return "ICMPv6";
        }
    }
    switch (type) {
    case 0: return "Echo Reply";
    case 3: return "Destination Unreachable";
    case 5: return "Redirect";
    case 8: return "Echo Request";
    case 11: return "Time Exceeded";
    case 12: return "Parameter Problem";
    default: return "ICMP";
    }
}

/* ---- 全体ヘッダとレコード ---- */

static uint32_t rd32_file(const uint8_t *p, int swapped) {
    if (swapped) {
        return ((uint32_t)p[3] << 24) |
               ((uint32_t)p[2] << 16) |
               ((uint32_t)p[1] << 8) | (uint32_t)p[0];
    }
    return rd32be(p);
}

static uint16_t rd16_file(const uint8_t *p, int swapped) {
    if (swapped) {
        return (uint16_t)(((uint16_t)p[1] << 8) | p[0]);
    }
    return rd16be(p);
}

int pcap_parse_header(const uint8_t *buf, size_t len,
                      pcap_info *info) {
    if (buf == NULL || info == NULL) {
        return PCAP_ERR_ARG;
    }
    mem_zero(info, sizeof(*info));
    if (len < 24) {
        return PCAP_ERR_FORMAT;
    }
    uint32_t magic = rd32be(buf);
    if (magic == 0xA1B2C3D4u) {
        info->swapped = 0;
        info->nano = 0;
    } else if (magic == 0xD4C3B2A1u) {
        info->swapped = 1;
        info->nano = 0;
    } else if (magic == 0xA1B23C4Du) {
        info->swapped = 0;
        info->nano = 1;
    } else if (magic == 0x4D3CB2A1u) {
        info->swapped = 1;
        info->nano = 1;
    } else {
        return PCAP_ERR_FORMAT;
    }
    info->ver_major = rd16_file(buf + 4, info->swapped);
    info->ver_minor = rd16_file(buf + 6, info->swapped);
    info->thiszone =
        (int32_t)rd32_file(buf + 8, info->swapped);
    info->snaplen = rd32_file(buf + 16, info->swapped);
    info->linktype = rd32_file(buf + 20, info->swapped);
    if (info->linktype != PCAP_LINK_ETHERNET &&
        info->linktype != PCAP_LINK_RAW &&
        info->linktype != PCAP_LINK_NULL) {
        return PCAP_ERR_LINK;
    }
    return PCAP_OK;
}

int pcap_next(const uint8_t *buf, size_t len, pcap_info *info,
              size_t *pos, pcap_pkt *pkt) {
    if (buf == NULL || info == NULL || pos == NULL ||
        pkt == NULL) {
        return 0;
    }
    if (*pos >= len) {
        return 0;
    }
    if (len - *pos < 16) {
        info->truncated_recs++;
        *pos = len;
        return 0;
    }
    const uint8_t *rec = buf + *pos;
    uint32_t ts_sec = rd32_file(rec, info->swapped);
    uint32_t ts_frac = rd32_file(rec + 4, info->swapped);
    uint32_t incl = rd32_file(rec + 8, info->swapped);
    uint32_t orig = rd32_file(rec + 12, info->swapped);
    /* 1 パケットが 16MB を超える記録は壊れていると
     * みなして打ち切る (巨大長で暴走しない)。 */
    if (incl > 16777216u || orig > 16777216u) {
        info->bad_recs++;
        *pos = len;
        return 0;
    }
    size_t avail = len - *pos - 16;
    uint32_t caplen = incl;
    int cut = 0;
    if ((size_t)caplen > avail) {
        caplen = (uint32_t)avail;
        cut = 1;
        info->truncated_recs++;
    }
    mem_zero(pkt, sizeof(*pkt));
    pkt->index = info->count + 1;
    pkt->file_off = (uint32_t)*pos;
    pkt->data_off = (uint32_t)(*pos + 16);
    pkt->ts_sec = ts_sec;
    pkt->ts_frac = ts_frac;
    pkt->caplen = caplen;
    pkt->wirelen = orig > incl ? orig : incl;
    pkt->vlan = -1;
    pkt->frag_off = -1;
    pkt->cksum_ip = -1;
    pkt->cksum_l4 = -1;
    if (cut || incl < orig) {
        pkt->truncated = 1;
    }
    pcap_decode(info->linktype, buf + *pos + 16, caplen,
                pkt->wirelen, pkt);
    info->count++;
    info->total_bytes += pkt->wirelen;
    *pos = *pos + 16 + incl;
    if (*pos > len) {
        *pos = len;
    }
    return 1;
}

/* ---- アプリ層 ---- */

/* DNS 名を読む。圧縮ポインタは循環検出つきで辿る。
 * 戻り値は名前の直後の位置 (失敗は 0)。 */
static uint32_t dns_read_name(const uint8_t *msg, uint32_t len,
                              uint32_t pos, char *out,
                              size_t cap) {
    uint32_t next = 0;
    uint32_t p = pos;
    int jumps = 0;
    size_t used = 0;
    if (cap > 0) {
        out[0] = '\0';
    }
    for (;;) {
        if (p >= len) {
            return 0;
        }
        uint8_t l = msg[p];
        if (l == 0) {
            if (next == 0) {
                next = p + 1;
            }
            break;
        }
        if ((l & 0xC0) == 0xC0) {
            if (p + 1 >= len) {
                return 0;
            }
            uint32_t target =
                ((uint32_t)(l & 0x3F) << 8) | msg[p + 1];
            if (next == 0) {
                next = p + 2;
            }
            if (++jumps > 16 || target >= len) {
                return 0;
            }
            p = target;
            continue;
        }
        if (l > 63 || p + 1 + l > len) {
            return 0;
        }
        if (used > 0 && used + 1 < cap) {
            out[used++] = '.';
            out[used] = '\0';
        }
        for (uint32_t i = 0; i < l; i++) {
            uint8_t c = msg[p + 1 + i];
            if (used + 1 < cap) {
                out[used++] =
                    (c >= 32 && c < 127) ? (char)c : '?';
                out[used] = '\0';
            }
        }
        p += 1 + l;
    }
    return next;
}

static int decode_dns(pcap_pkt *pkt, const uint8_t *msg,
                      uint32_t len) {
    if (len < 12) {
        return 0;
    }
    uint16_t flags = rd16be(msg + 2);
    uint16_t qd = rd16be(msg + 4);
    /* DNS らしくないものは弾く (オペコードと Z ビット)。 */
    if (((flags >> 11) & 0xF) > 2 || (flags & 0x0040)) {
        return 0;
    }
    if (qd > 16) {
        return 0;
    }
    pkt->proto = PCAP_PROTO_DNS;
    pkt->dns_id = rd16be(msg);
    pkt->dns_qr = (flags >> 15) & 1;
    pkt->dns_rcode = flags & 0xF;
    pkt->dns_qd = qd;
    pkt->dns_an = rd16be(msg + 6);
    pkt->dns_ns = rd16be(msg + 8);
    pkt->dns_ar = rd16be(msg + 10);
    if (qd >= 1) {
        uint32_t after = dns_read_name(
            msg, len, 12, pkt->dns_qname,
            sizeof(pkt->dns_qname));
        if (after == 0) {
            set_malformed(pkt, "DNS name broken");
            return 1;
        }
        if (after + 4 <= len) {
            pkt->dns_qtype = rd16be(msg + after);
        }
    }
    pkt->proto = PCAP_PROTO_DNS;
    pkt->info[0] = '\0';
    append_str(pkt->info, sizeof(pkt->info),
               pkt->dns_qr ? "response " : "query ");
    append_str(pkt->info, sizeof(pkt->info),
               pcap_dns_type_name(pkt->dns_qtype));
    append_str(pkt->info, sizeof(pkt->info), " ");
    append_str(pkt->info, sizeof(pkt->info), pkt->dns_qname);
    if (pkt->dns_qr) {
        append_str(pkt->info, sizeof(pkt->info), " answers=");
        append_u32(pkt->info, sizeof(pkt->info), pkt->dns_an);
        if (pkt->dns_rcode != 0) {
            append_str(pkt->info, sizeof(pkt->info),
                       " rcode=");
            append_u32(pkt->info, sizeof(pkt->info),
                       (uint32_t)pkt->dns_rcode);
        }
    }
    return 1;
}

static int starts_with(const uint8_t *p, uint32_t len,
                       const char *word) {
    uint32_t n = (uint32_t)str_len(word);
    if (len < n) {
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (p[i] != (uint8_t)word[i]) {
            return 0;
        }
    }
    return 1;
}

static int decode_http(pcap_pkt *pkt, const uint8_t *p,
                       uint32_t len) {
    static const char *const methods[] = {
        "GET ", "POST ", "PUT ", "DELETE ", "HEAD ",
        "OPTIONS ", "PATCH ", "CONNECT ", "TRACE ",
    };
    int kind = 0;
    for (size_t i = 0;
         i < sizeof(methods) / sizeof(methods[0]); i++) {
        if (starts_with(p, len, methods[i])) {
            kind = 1;
            break;
        }
    }
    if (kind == 0 && starts_with(p, len, "HTTP/")) {
        kind = 2;
    }
    if (kind == 0) {
        return 0;
    }
    pkt->http_kind = kind;
    uint32_t n = 0;
    while (n < len && p[n] != '\r' && p[n] != '\n' &&
           n + 1 < sizeof(pkt->http_line)) {
        uint8_t c = p[n];
        pkt->http_line[n] =
            (c >= 32 && c < 127) ? (char)c : '?';
        n++;
    }
    pkt->http_line[n] = '\0';
    pkt->proto = PCAP_PROTO_HTTP;
    copy_trunc(pkt->info, sizeof(pkt->info), pkt->http_line);
    return 1;
}

/* TLS ClientHello から SNI を拾う。 */
static int decode_tls(pcap_pkt *pkt, const uint8_t *p,
                      uint32_t len) {
    if (len < 6 || p[0] != 0x16 || p[1] != 0x03) {
        return 0;
    }
    pkt->proto = PCAP_PROTO_TLS;
    copy_trunc(pkt->info, sizeof(pkt->info), "ClientHello");
    /* record(5) + handshake(4) + version(2) + random(32) */
    uint32_t pos = 5 + 4 + 2 + 32;
    if (p[5] != 0x01 || pos >= len) {
        copy_trunc(pkt->info, sizeof(pkt->info),
                   "TLS handshake");
        return 1;
    }
    uint32_t sid_len = p[pos];
    pos += 1 + sid_len;
    if (pos + 2 > len) {
        return 1;
    }
    uint32_t cs_len = rd16be(p + pos);
    pos += 2 + cs_len;
    if (pos >= len) {
        return 1;
    }
    uint32_t comp_len = p[pos];
    pos += 1 + comp_len;
    if (pos + 2 > len) {
        return 1;
    }
    uint32_t ext_total = rd16be(p + pos);
    pos += 2;
    uint32_t ext_end = pos + ext_total;
    if (ext_end > len) {
        ext_end = len;
    }
    while (pos + 4 <= ext_end) {
        uint16_t etype = rd16be(p + pos);
        uint32_t elen = rd16be(p + pos + 2);
        pos += 4;
        if (pos + elen > ext_end) {
            break;
        }
        if (etype == 0 && elen >= 5) {
            /* server_name_list(2) + type(1) + len(2) */
            uint32_t name_len = rd16be(p + pos + 3);
            uint32_t avail = elen - 5;
            if (name_len > avail) {
                name_len = avail;
            }
            uint32_t n = 0;
            while (n < name_len &&
                   n + 1 < sizeof(pkt->tls_sni)) {
                uint8_t c = p[pos + 5 + n];
                pkt->tls_sni[n] =
                    (c >= 32 && c < 127) ? (char)c : '?';
                n++;
            }
            pkt->tls_sni[n] = '\0';
            append_str(pkt->info, sizeof(pkt->info), " ");
            append_str(pkt->info, sizeof(pkt->info),
                       pkt->tls_sni);
            break;
        }
        pos += elen;
    }
    return 1;
}

static int decode_dhcp(pcap_pkt *pkt, const uint8_t *p,
                       uint32_t len) {
    if (len < 240) {
        return 0;
    }
    /* magic cookie 99.130.83.99 */
    if (p[236] != 99 || p[237] != 130 || p[238] != 83 ||
        p[239] != 99) {
        return 0;
    }
    uint32_t pos = 240;
    int type = 0;
    while (pos < len) {
        uint8_t code = p[pos++];
        if (code == 255) {
            break;
        }
        if (code == 0) {
            continue;
        }
        if (pos >= len) {
            break;
        }
        uint32_t olen = p[pos++];
        if (pos + olen > len) {
            break;
        }
        if (code == 53 && olen >= 1) {
            type = p[pos];
        }
        pos += olen;
    }
    pkt->dhcp_type = type;
    pkt->proto = PCAP_PROTO_DHCP;
    static const char *const names[] = {
        "", "Discover", "Offer", "Request", "Decline",
        "ACK", "NAK", "Release", "Inform",
    };
    copy_trunc(pkt->info, sizeof(pkt->info), "DHCP ");
    if (type >= 1 && type <= 8) {
        append_str(pkt->info, sizeof(pkt->info), names[type]);
    } else {
        append_str(pkt->info, sizeof(pkt->info), "type=");
        append_u32(pkt->info, sizeof(pkt->info),
                   (uint32_t)type);
    }
    return 1;
}

/* ---- トランスポート層 ---- */

static void tcp_flags_str(uint8_t flags, char *out,
                          size_t cap) {
    out[0] = '\0';
    append_str(out, cap, "[");
    if (flags & 0x02) append_str(out, cap, "SYN");
    if (flags & 0x10) {
        if (str_len(out) > 1) append_str(out, cap, ",");
        append_str(out, cap, "ACK");
    }
    if (flags & 0x01) {
        if (str_len(out) > 1) append_str(out, cap, ",");
        append_str(out, cap, "FIN");
    }
    if (flags & 0x04) {
        if (str_len(out) > 1) append_str(out, cap, ",");
        append_str(out, cap, "RST");
    }
    if (flags & 0x08) {
        if (str_len(out) > 1) append_str(out, cap, ",");
        append_str(out, cap, "PSH");
    }
    if (flags & 0x20) {
        if (str_len(out) > 1) append_str(out, cap, ",");
        append_str(out, cap, "URG");
    }
    append_str(out, cap, "]");
}

/* 疑似ヘッダ込みのチェックサム検証。seg は
 * トランスポートヘッダ先頭、seg_len は IP ペイロード
 * のうち実際に残っている長さ。 */
static int l4_cksum(pcap_pkt *pkt, const uint8_t *seg,
                    uint32_t seg_len) {
    uint32_t sum = 0;
    if (pkt->ip_ver == 4) {
        sum = cksum_sum(pkt->src_ip, 4, sum);
        sum = cksum_sum(pkt->dst_ip, 4, sum);
        sum += pkt->ip_proto;
        sum += seg_len;
    } else if (pkt->ip_ver == 6) {
        sum = cksum_sum(pkt->src_ip, 16, sum);
        sum = cksum_sum(pkt->dst_ip, 16, sum);
        sum += (seg_len >> 16) & 0xFFFF;
        sum += seg_len & 0xFFFF;
        sum += pkt->ip_proto;
    } else {
        return -1;
    }
    sum = cksum_sum(seg, seg_len, sum);
    return cksum_ok(sum) ? 1 : 0;
}

static void decode_l4(pcap_pkt *pkt, const uint8_t *frame,
                      uint32_t caplen, uint32_t l4_off,
                      uint32_t l4_len) {
    pkt->l4_off = l4_off;
    if (l4_off > caplen) {
        set_malformed(pkt, "transport header cut off");
        return;
    }
    uint32_t avail = caplen - l4_off;
    if (l4_len > avail) {
        l4_len = avail;
        pkt->truncated = 1;
    }
    const uint8_t *seg = frame + l4_off;
    uint8_t proto = pkt->ip_proto;
    if (proto == 6) { /* TCP */
        pkt->proto = PCAP_PROTO_TCP;
        if (l4_len < 20) {
            set_malformed(pkt, "TCP header too short");
            copy_trunc(pkt->info, sizeof(pkt->info),
                       "TCP (short)");
            return;
        }
        pkt->src_port = rd16be(seg);
        pkt->dst_port = rd16be(seg + 2);
        pkt->tcp_seq = rd32be(seg + 4);
        pkt->tcp_ack = rd32be(seg + 8);
        uint32_t hlen = (uint32_t)(seg[12] >> 4) * 4;
        pkt->tcp_flags = seg[13];
        pkt->tcp_win = rd16be(seg + 14);
        if (hlen < 20 || hlen > l4_len) {
            set_malformed(pkt, "TCP header length bad");
            hlen = hlen < 20 ? 20 : l4_len;
        }
        pkt->cksum_l4 = l4_cksum(pkt, seg, l4_len);
        pkt->payload_off = l4_off + hlen;
        pkt->payload_len = l4_len - hlen;
        char fl[40];
        tcp_flags_str(pkt->tcp_flags, fl, sizeof(fl));
        pkt->info[0] = '\0';
        append_u32(pkt->info, sizeof(pkt->info),
                   pkt->src_port);
        append_str(pkt->info, sizeof(pkt->info), " -> ");
        append_u32(pkt->info, sizeof(pkt->info),
                   pkt->dst_port);
        append_str(pkt->info, sizeof(pkt->info), " ");
        append_str(pkt->info, sizeof(pkt->info), fl);
        append_str(pkt->info, sizeof(pkt->info), " seq=");
        append_u32(pkt->info, sizeof(pkt->info), pkt->tcp_seq);
        append_str(pkt->info, sizeof(pkt->info), " len=");
        append_u32(pkt->info, sizeof(pkt->info),
                   pkt->payload_len);
        if (pkt->payload_len > 0) {
            const uint8_t *app = frame + pkt->payload_off;
            if (!decode_http(pkt, app, pkt->payload_len) &&
                !decode_tls(pkt, app, pkt->payload_len)) {
                /* TCP のまま */
            }
        }
    } else if (proto == 17) { /* UDP */
        pkt->proto = PCAP_PROTO_UDP;
        if (l4_len < 8) {
            set_malformed(pkt, "UDP header too short");
            copy_trunc(pkt->info, sizeof(pkt->info),
                       "UDP (short)");
            return;
        }
        pkt->src_port = rd16be(seg);
        pkt->dst_port = rd16be(seg + 2);
        pkt->udp_len = rd16be(seg + 4);
        uint16_t cksum = rd16be(seg + 6);
        if (pkt->udp_len < 8) {
            set_malformed(pkt, "UDP length bad");
        }
        uint32_t seg_use = l4_len;
        if (pkt->udp_len >= 8 && pkt->udp_len < seg_use) {
            seg_use = pkt->udp_len;
        }
        if (cksum == 0 && pkt->ip_ver == 4) {
            pkt->cksum_l4 = -1; /* 省略可 */
        } else {
            pkt->cksum_l4 = l4_cksum(pkt, seg, seg_use);
        }
        pkt->payload_off = l4_off + 8;
        pkt->payload_len = seg_use > 8 ? seg_use - 8 : 0;
        pkt->info[0] = '\0';
        append_u32(pkt->info, sizeof(pkt->info),
                   pkt->src_port);
        append_str(pkt->info, sizeof(pkt->info), " -> ");
        append_u32(pkt->info, sizeof(pkt->info),
                   pkt->dst_port);
        append_str(pkt->info, sizeof(pkt->info), " len=");
        append_u32(pkt->info, sizeof(pkt->info),
                   pkt->payload_len);
        if (pkt->payload_len > 0) {
            const uint8_t *app = frame + pkt->payload_off;
            int done = 0;
            if (pkt->src_port == 53 || pkt->dst_port == 53 ||
                pkt->src_port == 5353 ||
                pkt->dst_port == 5353) {
                done = decode_dns(pkt, app,
                                  pkt->payload_len);
            }
            if (!done &&
                (pkt->src_port == 67 || pkt->dst_port == 67 ||
                 pkt->src_port == 68 ||
                 pkt->dst_port == 68)) {
                done = decode_dhcp(pkt, app,
                                   pkt->payload_len);
            }
            if (!done) {
                /* ポートによらず DNS らしいものも拾う。 */
                (void)decode_dns(pkt, app, pkt->payload_len);
            }
        }
    } else if (proto == 1 || proto == 58) { /* ICMP */
        int v6 = proto == 58;
        pkt->proto = v6 ? PCAP_PROTO_ICMP6 : PCAP_PROTO_ICMP;
        if (l4_len < 4) {
            set_malformed(pkt, "ICMP header too short");
            copy_trunc(pkt->info, sizeof(pkt->info),
                       "ICMP (short)");
            return;
        }
        pkt->icmp_type = seg[0];
        pkt->icmp_code = seg[1];
        if (v6) {
            pkt->cksum_l4 = l4_cksum(pkt, seg, l4_len);
        } else {
            pkt->cksum_l4 =
                cksum_ok(cksum_sum(seg, l4_len, 0)) ? 1 : 0;
        }
        pkt->payload_off = l4_off + 4;
        pkt->payload_len = l4_len > 4 ? l4_len - 4 : 0;
        pkt->info[0] = '\0';
        append_str(pkt->info, sizeof(pkt->info),
                   pcap_icmp_name(v6, pkt->icmp_type));
        append_str(pkt->info, sizeof(pkt->info), " code=");
        append_u32(pkt->info, sizeof(pkt->info),
                   pkt->icmp_code);
    } else {
        pkt->proto = pkt->ip_ver == 6 ? PCAP_PROTO_IPV6
                                      : PCAP_PROTO_IPV4;
        pkt->payload_off = l4_off;
        pkt->payload_len = l4_len;
        pkt->info[0] = '\0';
        append_str(pkt->info, sizeof(pkt->info),
                   "IP protocol ");
        append_u32(pkt->info, sizeof(pkt->info), proto);
        append_str(pkt->info, sizeof(pkt->info), " len=");
        append_u32(pkt->info, sizeof(pkt->info), l4_len);
    }
}

/* ---- IP 層 ---- */

static void decode_ipv4(pcap_pkt *pkt, const uint8_t *frame,
                        uint32_t caplen, uint32_t off) {
    pkt->ip_ver = 4;
    pkt->l3_off = off;
    pkt->proto = PCAP_PROTO_IPV4;
    if (off + 20 > caplen) {
        set_malformed(pkt, "IPv4 header cut off");
        copy_trunc(pkt->info, sizeof(pkt->info),
                   "IPv4 (short)");
        return;
    }
    const uint8_t *ip = frame + off;
    uint32_t hlen = (uint32_t)(ip[0] & 0xF) * 4;
    if ((ip[0] >> 4) != 4 || hlen < 20) {
        set_malformed(pkt, "IPv4 header bad");
        copy_trunc(pkt->info, sizeof(pkt->info), "IPv4 (?)");
        return;
    }
    if (off + hlen > caplen) {
        set_malformed(pkt, "IPv4 options cut off");
        hlen = caplen - off;
    }
    pkt->ip_len = rd16be(ip + 2);
    pkt->ip_id = rd16be(ip + 4);
    uint16_t frag = rd16be(ip + 6);
    pkt->more_frag = (frag & 0x2000) ? 1 : 0;
    int foff = frag & 0x1FFF;
    pkt->frag_off = (pkt->more_frag || foff > 0) ? foff : -1;
    pkt->ttl = ip[8];
    pkt->ip_proto = ip[9];
    mem_copy(pkt->src_ip, ip + 12, 4);
    mem_copy(pkt->dst_ip, ip + 16, 4);
    pcap_format_ipv4(pkt->src_ip, pkt->src_str,
                     sizeof(pkt->src_str));
    pcap_format_ipv4(pkt->dst_ip, pkt->dst_str,
                     sizeof(pkt->dst_str));
    pkt->cksum_ip =
        cksum_ok(cksum_sum(ip, hlen, 0)) ? 1 : 0;
    uint32_t total = pkt->ip_len;
    if (total < hlen) {
        set_malformed(pkt, "IPv4 total length bad");
        total = caplen - off;
    }
    if (off + total > caplen) {
        pkt->truncated = 1;
    }
    if (foff > 0) {
        /* 先頭でない断片はトランスポートを読めない。 */
        pkt->info[0] = '\0';
        append_str(pkt->info, sizeof(pkt->info),
                   "IPv4 fragment offset=");
        append_u32(pkt->info, sizeof(pkt->info),
                   (uint32_t)foff * 8);
        pkt->payload_off = off + hlen;
        pkt->payload_len =
            total > hlen ? total - hlen : 0;
        if (pkt->payload_off + pkt->payload_len > caplen) {
            pkt->payload_len =
                caplen > pkt->payload_off
                    ? caplen - pkt->payload_off
                    : 0;
        }
        return;
    }
    decode_l4(pkt, frame, caplen, off + hlen,
              total > hlen ? total - hlen : 0);
}

static void decode_ipv6(pcap_pkt *pkt, const uint8_t *frame,
                        uint32_t caplen, uint32_t off) {
    pkt->ip_ver = 6;
    pkt->l3_off = off;
    pkt->proto = PCAP_PROTO_IPV6;
    if (off + 40 > caplen) {
        set_malformed(pkt, "IPv6 header cut off");
        copy_trunc(pkt->info, sizeof(pkt->info),
                   "IPv6 (short)");
        return;
    }
    const uint8_t *ip = frame + off;
    if ((ip[0] >> 4) != 6) {
        set_malformed(pkt, "IPv6 header bad");
        copy_trunc(pkt->info, sizeof(pkt->info), "IPv6 (?)");
        return;
    }
    uint32_t plen = rd16be(ip + 4);
    pkt->ip_len = 40 + plen;
    pkt->ttl = ip[7];
    mem_copy(pkt->src_ip, ip + 8, 16);
    mem_copy(pkt->dst_ip, ip + 24, 16);
    pcap_format_ipv6(pkt->src_ip, pkt->src_str,
                     sizeof(pkt->src_str));
    pcap_format_ipv6(pkt->dst_ip, pkt->dst_str,
                     sizeof(pkt->dst_str));
    if (off + pkt->ip_len > caplen) {
        pkt->truncated = 1;
    }
    uint8_t next = ip[6];
    uint32_t pos = off + 40;
    uint32_t end = off + 40 + plen;
    if (end > caplen) {
        end = caplen;
    }
    /* 拡張ヘッダを上限つきで辿る。 */
    for (int hop = 0; hop < 8; hop++) {
        if (next == 0 || next == 43 || next == 60) {
            /* Hop-by-Hop / Routing / Destination */
            if (pos + 2 > end) {
                set_malformed(pkt, "IPv6 ext header cut");
                pkt->ip_proto = next;
                return;
            }
            uint8_t nn = frame[pos];
            uint32_t elen =
                ((uint32_t)frame[pos + 1] + 1) * 8;
            if (pos + elen > end) {
                set_malformed(pkt, "IPv6 ext header bad");
                pkt->ip_proto = next;
                return;
            }
            next = nn;
            pos += elen;
        } else if (next == 44) { /* Fragment */
            if (pos + 8 > end) {
                set_malformed(pkt, "IPv6 fragment cut");
                pkt->ip_proto = next;
                return;
            }
            uint16_t fv = rd16be(frame + pos + 2);
            int foff = (fv >> 3) & 0x1FFF;
            pkt->more_frag = fv & 1;
            pkt->frag_off =
                (pkt->more_frag || foff > 0) ? foff : -1;
            next = frame[pos];
            pos += 8;
            if (foff > 0) {
                pkt->ip_proto = next;
                pkt->info[0] = '\0';
                append_str(pkt->info, sizeof(pkt->info),
                           "IPv6 fragment offset=");
                append_u32(pkt->info, sizeof(pkt->info),
                           (uint32_t)foff * 8);
                pkt->payload_off = pos;
                pkt->payload_len = end > pos ? end - pos : 0;
                return;
            }
        } else if (next == 51) { /* AH */
            if (pos + 2 > end) {
                set_malformed(pkt, "IPv6 AH cut");
                pkt->ip_proto = next;
                return;
            }
            uint8_t nn = frame[pos];
            uint32_t elen =
                ((uint32_t)frame[pos + 1] + 2) * 4;
            if (pos + elen > end) {
                set_malformed(pkt, "IPv6 AH bad");
                pkt->ip_proto = next;
                return;
            }
            next = nn;
            pos += elen;
        } else {
            break;
        }
    }
    pkt->ip_proto = next;
    if (next == 59) { /* No Next Header */
        copy_trunc(pkt->info, sizeof(pkt->info),
                   "IPv6 no next header");
        return;
    }
    decode_l4(pkt, frame, caplen, pos,
              end > pos ? end - pos : 0);
}

static void decode_arp(pcap_pkt *pkt, const uint8_t *frame,
                       uint32_t caplen, uint32_t off) {
    pkt->proto = PCAP_PROTO_ARP;
    pkt->l3_off = off;
    if (off + 28 > caplen) {
        set_malformed(pkt, "ARP cut off");
        copy_trunc(pkt->info, sizeof(pkt->info), "ARP (short)");
        return;
    }
    const uint8_t *a = frame + off;
    uint16_t htype = rd16be(a);
    uint16_t ptype = rd16be(a + 2);
    pkt->arp_op = rd16be(a + 6);
    mem_copy(pkt->arp_sha, a + 8, 6);
    mem_copy(pkt->arp_spa, a + 14, 4);
    mem_copy(pkt->arp_tha, a + 18, 6);
    mem_copy(pkt->arp_tpa, a + 24, 4);
    char spa[20];
    char tpa[20];
    pcap_format_ipv4(pkt->arp_spa, spa, sizeof(spa));
    pcap_format_ipv4(pkt->arp_tpa, tpa, sizeof(tpa));
    copy_trunc(pkt->src_str, sizeof(pkt->src_str), spa);
    copy_trunc(pkt->dst_str, sizeof(pkt->dst_str), tpa);
    pkt->info[0] = '\0';
    if (htype != 1 || ptype != 0x0800) {
        append_str(pkt->info, sizeof(pkt->info), "ARP htype=");
        append_u32(pkt->info, sizeof(pkt->info), htype);
        append_str(pkt->info, sizeof(pkt->info), " ptype=");
        append_hex(pkt->info, sizeof(pkt->info), ptype, 4);
        return;
    }
    if (pkt->arp_op == 1) {
        append_str(pkt->info, sizeof(pkt->info), "Who has ");
        append_str(pkt->info, sizeof(pkt->info), tpa);
        append_str(pkt->info, sizeof(pkt->info), "? Tell ");
        append_str(pkt->info, sizeof(pkt->info), spa);
    } else if (pkt->arp_op == 2) {
        append_str(pkt->info, sizeof(pkt->info), spa);
        append_str(pkt->info, sizeof(pkt->info), " is at ");
        char mac[20];
        pcap_format_mac(pkt->arp_sha, mac, sizeof(mac));
        append_str(pkt->info, sizeof(pkt->info), mac);
    } else {
        append_str(pkt->info, sizeof(pkt->info), "ARP op=");
        append_u32(pkt->info, sizeof(pkt->info), pkt->arp_op);
    }
}

/* ---- フレーム ---- */

void pcap_decode(uint32_t linktype, const uint8_t *frame,
                 uint32_t caplen, uint32_t wirelen,
                 pcap_pkt *pkt) {
    (void)wirelen;
    pkt->proto = PCAP_PROTO_OTHER;
    pkt->info[0] = '\0';
    if (caplen == 0) {
        set_malformed(pkt, "empty frame");
        copy_trunc(pkt->info, sizeof(pkt->info), "(empty)");
        return;
    }
    if (linktype == PCAP_LINK_RAW) {
        int ver = frame[0] >> 4;
        if (ver == 4) {
            decode_ipv4(pkt, frame, caplen, 0);
        } else if (ver == 6) {
            decode_ipv6(pkt, frame, caplen, 0);
        } else {
            set_malformed(pkt, "raw IP version bad");
            copy_trunc(pkt->info, sizeof(pkt->info),
                       "raw IP (?)");
        }
        return;
    }
    if (linktype == PCAP_LINK_NULL) {
        if (caplen < 4) {
            set_malformed(pkt, "loopback header cut");
            copy_trunc(pkt->info, sizeof(pkt->info),
                       "loopback (short)");
            return;
        }
        /* 先頭 4 バイトはアドレスファミリ (両順序を許容)。 */
        int ver = caplen > 4 ? frame[4] >> 4 : 0;
        if (ver == 4) {
            decode_ipv4(pkt, frame, caplen, 4);
        } else if (ver == 6) {
            decode_ipv6(pkt, frame, caplen, 4);
        } else {
            set_malformed(pkt, "loopback payload unknown");
            copy_trunc(pkt->info, sizeof(pkt->info),
                       "loopback (?)");
        }
        return;
    }
    /* Ethernet。 */
    pkt->has_eth = 1;
    pkt->proto = PCAP_PROTO_ETH;
    if (caplen < 14) {
        set_malformed(pkt, "Ethernet header cut off");
        copy_trunc(pkt->info, sizeof(pkt->info),
                   "Ethernet (short)");
        if (caplen >= 12) {
            mem_copy(pkt->eth_dst, frame, 6);
            mem_copy(pkt->eth_src, frame + 6, 6);
        }
        return;
    }
    mem_copy(pkt->eth_dst, frame, 6);
    mem_copy(pkt->eth_src, frame + 6, 6);
    pcap_format_mac(pkt->eth_src, pkt->src_str,
                    sizeof(pkt->src_str));
    pcap_format_mac(pkt->eth_dst, pkt->dst_str,
                    sizeof(pkt->dst_str));
    uint16_t type = rd16be(frame + 12);
    uint32_t off = 14;
    /* VLAN タグを 2 段まで剥がす。 */
    for (int i = 0; i < 2; i++) {
        if (type != 0x8100 && type != 0x88A8) {
            break;
        }
        if (off + 4 > caplen) {
            set_malformed(pkt, "VLAN tag cut off");
            copy_trunc(pkt->info, sizeof(pkt->info),
                       "VLAN (short)");
            pkt->ethertype = type;
            return;
        }
        pkt->vlan = rd16be(frame + off) & 0x0FFF;
        type = rd16be(frame + off + 2);
        off += 4;
    }
    pkt->ethertype = type;
    if (type <= 1500) {
        /* 802.3 長さフィールド。LLC は要約だけ。 */
        pkt->info[0] = '\0';
        append_str(pkt->info, sizeof(pkt->info),
                   "802.3 length=");
        append_u32(pkt->info, sizeof(pkt->info), type);
        pkt->payload_off = off;
        pkt->payload_len = caplen > off ? caplen - off : 0;
        return;
    }
    switch (type) {
    case 0x0800:
        decode_ipv4(pkt, frame, caplen, off);
        break;
    case 0x86DD:
        decode_ipv6(pkt, frame, caplen, off);
        break;
    case 0x0806:
        decode_arp(pkt, frame, caplen, off);
        break;
    case 0x8864: { /* PPPoE session */
        if (off + 8 > caplen) {
            set_malformed(pkt, "PPPoE cut off");
            copy_trunc(pkt->info, sizeof(pkt->info),
                       "PPPoE (short)");
            return;
        }
        uint16_t ppp = rd16be(frame + off + 6);
        if (ppp == 0x0021) {
            decode_ipv4(pkt, frame, caplen, off + 8);
        } else if (ppp == 0x0057) {
            decode_ipv6(pkt, frame, caplen, off + 8);
        } else {
            pkt->info[0] = '\0';
            append_str(pkt->info, sizeof(pkt->info),
                       "PPPoE PPP protocol ");
            append_hex(pkt->info, sizeof(pkt->info), ppp, 4);
        }
        break;
    }
    default:
        pkt->info[0] = '\0';
        append_str(pkt->info, sizeof(pkt->info), "EtherType ");
        append_hex(pkt->info, sizeof(pkt->info), type, 4);
        append_str(pkt->info, sizeof(pkt->info), " len=");
        append_u32(pkt->info, sizeof(pkt->info),
                   caplen > off ? caplen - off : 0);
        pkt->payload_off = off;
        pkt->payload_len = caplen > off ? caplen - off : 0;
        break;
    }
}

/* ---- フィルタ ---- */

static int parse_uint(const char *s, int len, int *out) {
    if (len <= 0 || len > 6) {
        return 0;
    }
    int v = 0;
    for (int i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 1;
}

static int token_eq(const char *tok, int len, const char *word) {
    if (str_len(word) != len) {
        return 0;
    }
    for (int i = 0; i < len; i++) {
        if (ch_lower((uint8_t)tok[i]) != word[i]) {
            return 0;
        }
    }
    return 1;
}

void pcap_filter_parse(const char *expr, pcap_filter *f) {
    mem_zero(f, sizeof(*f));
    f->proto = -1;
    f->port = -1;
    f->srcport = -1;
    f->dstport = -1;
    f->valid = 1;
    if (expr == NULL) {
        return;
    }
    static const struct {
        const char *word;
        int proto;
    } protos[] = {
        {"tcp", PCAP_PROTO_TCP},   {"udp", PCAP_PROTO_UDP},
        {"dns", PCAP_PROTO_DNS},   {"http", PCAP_PROTO_HTTP},
        {"tls", PCAP_PROTO_TLS},   {"dhcp", PCAP_PROTO_DHCP},
        {"arp", PCAP_PROTO_ARP},   {"icmp", PCAP_PROTO_ICMP},
        {"icmp6", PCAP_PROTO_ICMP6},
        {"ipv4", PCAP_PROTO_IPV4}, {"ipv6", PCAP_PROTO_IPV6},
        {"eth", PCAP_PROTO_ETH},
    };
    const char *p = expr;
    char pending[16];
    pending[0] = '\0';
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        const char *start = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
        }
        int len = (int)(p - start);
        if (pending[0] != '\0') {
            /* 直前のキーワードの値。 */
            if (token_eq(pending, str_len(pending), "port") ||
                token_eq(pending, str_len(pending),
                         "srcport") ||
                token_eq(pending, str_len(pending),
                         "dstport")) {
                int v;
                if (!parse_uint(start, len, &v) || v > 65535) {
                    f->valid = 0;
                    copy_trunc(f->err, sizeof(f->err),
                               "bad port number");
                    return;
                }
                if (pending[0] == 'p') {
                    f->port = v;
                } else if (pending[0] == 's') {
                    f->srcport = v;
                } else {
                    f->dstport = v;
                }
            } else {
                /* host / src / dst */
                char val[48];
                int n = len < 47 ? len : 47;
                for (int i = 0; i < n; i++) {
                    val[i] = start[i];
                }
                val[n] = '\0';
                copy_trunc(f->host, sizeof(f->host), val);
                f->host_dir =
                    pending[0] == 'h'
                        ? 0
                        : (pending[0] == 's' ? 1 : 2);
            }
            pending[0] = '\0';
            continue;
        }
        int matched = 0;
        for (size_t i = 0;
             i < sizeof(protos) / sizeof(protos[0]); i++) {
            if (token_eq(start, len, protos[i].word)) {
                f->proto = protos[i].proto;
                matched = 1;
                break;
            }
        }
        if (matched) {
            continue;
        }
        static const char *const keys[] = {
            "port", "srcport", "dstport", "host", "src",
            "dst",
        };
        for (size_t i = 0;
             i < sizeof(keys) / sizeof(keys[0]); i++) {
            if (token_eq(start, len, keys[i])) {
                copy_trunc(pending, sizeof(pending), keys[i]);
                matched = 1;
                break;
            }
        }
        if (matched) {
            continue;
        }
        /* 自由文字列 (複数語は空白で連結)。 */
        if (f->text[0] != '\0') {
            append_str(f->text, sizeof(f->text), " ");
        }
        char val[64];
        int n = len < 63 ? len : 63;
        for (int i = 0; i < n; i++) {
            val[i] = start[i];
        }
        val[n] = '\0';
        append_str(f->text, sizeof(f->text), val);
    }
    if (pending[0] != '\0') {
        f->valid = 0;
        copy_trunc(f->err, sizeof(f->err),
                   "keyword needs a value");
    }
}

int pcap_filter_match(const pcap_filter *f, const pcap_pkt *pkt,
                      const uint8_t *frame) {
    if (f == NULL || pkt == NULL) {
        return 1;
    }
    if (!f->valid) {
        return 0;
    }
    if (f->proto >= 0) {
        int ok = pkt->proto == f->proto;
        /* ipv4 / ipv6 は配下のプロトコルも含める。 */
        if (!ok && f->proto == PCAP_PROTO_IPV4 &&
            pkt->ip_ver == 4) {
            ok = 1;
        }
        if (!ok && f->proto == PCAP_PROTO_IPV6 &&
            pkt->ip_ver == 6) {
            ok = 1;
        }
        if (!ok && f->proto == PCAP_PROTO_TCP &&
            pkt->ip_proto == 6 &&
            (pkt->proto == PCAP_PROTO_HTTP ||
             pkt->proto == PCAP_PROTO_TLS)) {
            ok = 1;
        }
        if (!ok && f->proto == PCAP_PROTO_UDP &&
            pkt->ip_proto == 17 &&
            (pkt->proto == PCAP_PROTO_DNS ||
             pkt->proto == PCAP_PROTO_DHCP)) {
            ok = 1;
        }
        if (!ok) {
            return 0;
        }
    }
    if (f->port >= 0 && pkt->src_port != f->port &&
        pkt->dst_port != f->port) {
        return 0;
    }
    if (f->srcport >= 0 && pkt->src_port != f->srcport) {
        return 0;
    }
    if (f->dstport >= 0 && pkt->dst_port != f->dstport) {
        return 0;
    }
    if (f->host[0] != '\0') {
        int in_src = contains_ci(pkt->src_str, f->host);
        int in_dst = contains_ci(pkt->dst_str, f->host);
        if (f->host_dir == 1 && !in_src) {
            return 0;
        }
        if (f->host_dir == 2 && !in_dst) {
            return 0;
        }
        if (f->host_dir == 0 && !in_src && !in_dst) {
            return 0;
        }
    }
    if (f->text[0] != '\0') {
        if (contains_ci(pkt->info, f->text) ||
            contains_ci(pkt->src_str, f->text) ||
            contains_ci(pkt->dst_str, f->text) ||
            contains_ci(pcap_proto_name(pkt->proto), f->text)) {
            return 1;
        }
        /* ペイロードの印字可能部分も探す。 */
        if (frame != NULL && pkt->payload_len > 0 &&
            pkt->payload_off + pkt->payload_len <=
                pkt->caplen) {
            char buf[256];
            uint32_t n = pkt->payload_len;
            if (n > 255) {
                n = 255;
            }
            for (uint32_t i = 0; i < n; i++) {
                uint8_t c = frame[pkt->payload_off + i];
                buf[i] =
                    (c >= 32 && c < 127) ? (char)c : ' ';
            }
            buf[n] = '\0';
            if (contains_ci(buf, f->text)) {
                return 1;
            }
        }
        return 0;
    }
    return 1;
}

/* ---- 統計 ---- */

void pcap_stats_add(pcap_stats *st, const pcap_pkt *pkt) {
    if (st->total == 0 || pkt->ts_sec < st->first_sec) {
        if (st->total == 0) {
            st->first_sec = pkt->ts_sec;
        }
    }
    if (pkt->ts_sec > st->last_sec) {
        st->last_sec = pkt->ts_sec;
    }
    st->total++;
    st->bytes += pkt->wirelen;
    if (pkt->proto >= 0 && pkt->proto < PCAP_PROTO_COUNT) {
        st->per_proto[pkt->proto]++;
        st->bytes_proto[pkt->proto] += pkt->wirelen;
    }
    if (pkt->truncated) {
        st->truncated++;
    }
    if (pkt->malformed[0] != '\0') {
        st->malformed++;
    }
}
