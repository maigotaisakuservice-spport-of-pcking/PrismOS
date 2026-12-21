/* PrismOS - Wake-on-LAN の純粋ロジック。 */
#include "wolcore.h"

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int wol_parse_mac(const char *text, uint8_t mac[6]) {
    if (text == NULL || mac == NULL) return -1;
    size_t len = 0;
    while (text[len] != '\0') len++;
    if (len == 12) {
        for (int i = 0; i < 6; i++) {
            int hi = hex_val(text[2 * i]);
            int lo = hex_val(text[2 * i + 1]);
            if (hi < 0 || lo < 0) return -1;
            mac[i] = (uint8_t)((hi << 4) | lo);
        }
        return 0;
    }
    if (len != 17) return -1;
    char sep = text[2];
    if (sep != ':' && sep != '-') return -1;
    for (int i = 0; i < 6; i++) {
        int hi = hex_val(text[3 * i]);
        int lo = hex_val(text[3 * i + 1]);
        if (hi < 0 || lo < 0) return -1;
        if (i < 5 && text[3 * i + 2] != sep) return -1;
        mac[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

void wol_format_mac(const uint8_t mac[6], char *out,
                    size_t cap) {
    static const char hexd[] = "0123456789abcdef";
    if (out == NULL || cap < 18) {
        if (out != NULL && cap > 0) out[0] = '\0';
        return;
    }
    size_t w = 0;
    for (int i = 0; i < 6; i++) {
        if (i > 0) out[w++] = ':';
        out[w++] = hexd[mac[i] >> 4];
        out[w++] = hexd[mac[i] & 0xF];
    }
    out[w] = '\0';
}

void wol_build_packet(const uint8_t mac[6],
                      uint8_t out[WOL_PACKET_LEN]) {
    for (int i = 0; i < 6; i++) out[i] = 0xFF;
    for (int r = 0; r < 16; r++) {
        for (int i = 0; i < 6; i++) {
            out[6 + r * 6 + i] = mac[i];
        }
    }
}

int wol_name_ok(const char *name) {
    if (name == NULL) return 0;
    size_t n = 0;
    for (size_t i = 0; name[i] != '\0'; i++) {
        char c = name[i];
        if (c <= ' ' || c >= 0x7F) return 0;
        n++;
    }
    return n >= 1 && n <= 31;
}
