/* PrismOS - ポートスキャナーの純粋ロジック。 */
#include "portscancore.h"

static int parse_num(const char **pp, uint32_t *out) {
    const char *p = *pp;
    if (*p < '0' || *p > '9') return -1;
    uint32_t v = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10u + (uint32_t)(*p - '0');
        if (v > 65535u || ++digits > 5) return -1;
        p++;
    }
    *pp = p;
    *out = v;
    return 0;
}

int portscan_parse_range(const char *text, uint16_t *lo_out,
                         uint16_t *hi_out) {
    if (text == NULL || lo_out == NULL || hi_out == NULL) {
        return -1;
    }
    const char *p = text;
    uint32_t lo = 0, hi = 0;
    if (parse_num(&p, &lo) != 0) return -1;
    if (*p == '-') {
        p++;
        if (parse_num(&p, &hi) != 0) return -1;
    } else {
        hi = lo;
    }
    if (*p != '\0' || lo == 0 || hi < lo) return -1;
    if (hi - lo + 1u > PORTSCAN_MAX_PORTS) return -1;
    *lo_out = (uint16_t)lo;
    *hi_out = (uint16_t)hi;
    return 0;
}

int portscan_host_ok(const char *host) {
    if (host == NULL) return 0;
    size_t n = 0;
    for (size_t i = 0; host[i] != '\0'; i++) {
        char c = host[i];
        if (c <= ' ' || c >= 0x7F || c == ':' || c == '/' ||
            c == '\\' || c == '@') {
            return 0;
        }
        n++;
    }
    return n >= 1 && n <= 63;
}

const char *portscan_service_name(uint16_t port) {
    switch (port) {
    case 21: return "ftp";
    case 22: return "ssh";
    case 23: return "telnet";
    case 25: return "smtp";
    case 53: return "dns";
    case 80: return "http";
    case 110: return "pop3";
    case 143: return "imap";
    case 443: return "https";
    case 445: return "smb";
    case 993: return "imaps";
    case 995: return "pop3s";
    case 1723: return "pptp";
    case 3306: return "mysql";
    case 3389: return "rdp";
    case 5432: return "postgresql";
    case 5900: return "vnc";
    case 8000: return "http-alt";
    case 8080: return "http-proxy";
    case 8443: return "https-alt";
    default: return "";
    }
}
