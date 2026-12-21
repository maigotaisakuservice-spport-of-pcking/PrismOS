/* PrismOS - リモートデスクトップ (VNC / RFB) の純粋ロジック。
 * 仕様は vnccore.h を参照。 */
#include "vnccore.h"

int vnc_parse_target(const char *text, char *host_out,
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
    /* 末尾の空白以外が残っていたら不正。 */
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
    *port_out = 5900;
    if (colon != (size_t)-1) {
        if (colon + 1 >= end) return -1;
        uint32_t v = 0;
        for (size_t k = colon + 1; k < end; k++) {
            if (text[k] < '0' || text[k] > '9') return -1;
            v = v * 10u + (uint32_t)(text[k] - '0');
            if (v > 65535u) return -1;
        }
        if (v == 0) return -1;
        /* 0..99 はディスプレイ番号として扱う。 */
        *port_out = (uint16_t)(v <= 99u ? 5900u + v : v);
    }
    return 0;
}

int vnc_parse_version(const uint8_t *buf, size_t len,
                      int *major, int *minor) {
    if (buf == NULL || len < 12 || major == NULL ||
        minor == NULL) {
        return -1;
    }
    if (buf[0] != 'R' || buf[1] != 'F' || buf[2] != 'B' ||
        buf[3] != ' ' || buf[7] != '.' || buf[11] != '\n') {
        return -1;
    }
    int vals[2] = {0, 0};
    for (int part = 0; part < 2; part++) {
        int v = 0;
        for (int k = 0; k < 3; k++) {
            uint8_t c = buf[4 + part * 4 + k];
            if (c < '0' || c > '9') return -1;
            v = v * 10 + (c - '0');
        }
        vals[part] = v;
    }
    *major = vals[0];
    *minor = vals[1];
    return 0;
}

int vnc_choose_security(const uint8_t *types, size_t count) {
    int have_none = 0;
    for (size_t i = 0; i < count; i++) {
        if (types[i] == 2) return 2;
        if (types[i] == 1) have_none = 1;
    }
    return have_none ? 1 : -1;
}

/* ---- DES (FIPS 46-3)。VNC 認証のためだけに使う。 ---- */
static const uint8_t DES_IP[64] = {
    58,50,42,34,26,18,10,2, 60,52,44,36,28,20,12,4,
    62,54,46,38,30,22,14,6, 64,56,48,40,32,24,16,8,
    57,49,41,33,25,17,9,1, 59,51,43,35,27,19,11,3,
    61,53,45,37,29,21,13,5, 63,55,47,39,31,23,15,7,
};
static const uint8_t DES_FP[64] = {
    40,8,48,16,56,24,64,32, 39,7,47,15,55,23,63,31,
    38,6,46,14,54,22,62,30, 37,5,45,13,53,21,61,29,
    36,4,44,12,52,20,60,28, 35,3,43,11,51,19,59,27,
    34,2,42,10,50,18,58,26, 33,1,41,9,49,17,57,25,
};
static const uint8_t DES_E[48] = {
    32,1,2,3,4,5, 4,5,6,7,8,9, 8,9,10,11,12,13,
    12,13,14,15,16,17, 16,17,18,19,20,21,
    20,21,22,23,24,25, 24,25,26,27,28,29,
    28,29,30,31,32,1,
};
static const uint8_t DES_P[32] = {
    16,7,20,21,29,12,28,17, 1,15,23,26,5,18,31,10,
    2,8,24,14,32,27,3,9, 19,13,30,6,22,11,4,25,
};
static const uint8_t DES_PC1[56] = {
    57,49,41,33,25,17,9, 1,58,50,42,34,26,18,
    10,2,59,51,43,35,27, 19,11,3,60,52,44,36,
    63,55,47,39,31,23,15, 7,62,54,46,38,30,22,
    14,6,61,53,45,37,29, 21,13,5,28,20,12,4,
};
static const uint8_t DES_PC2[48] = {
    14,17,11,24,1,5, 3,28,15,6,21,10,
    23,19,12,4,26,8, 16,7,27,20,13,2,
    41,52,31,37,47,55, 30,40,51,45,33,48,
    44,49,39,56,34,53, 46,42,50,36,29,32,
};
static const uint8_t DES_SHIFTS[16] = {
    1,1,2,2,2,2,2,2,1,2,2,2,2,2,2,1,
};
static const uint8_t DES_S[8][64] = {
    {14,4,13,1,2,15,11,8,3,10,6,12,5,9,0,7,
     0,15,7,4,14,2,13,1,10,6,12,11,9,5,3,8,
     4,1,14,8,13,6,2,11,15,12,9,7,3,10,5,0,
     15,12,8,2,4,9,1,7,5,11,3,14,10,0,6,13},
    {15,1,8,14,6,11,3,4,9,7,2,13,12,0,5,10,
     3,13,4,7,15,2,8,14,12,0,1,10,6,9,11,5,
     0,14,7,11,10,4,13,1,5,8,12,6,9,3,2,15,
     13,8,10,1,3,15,4,2,11,6,7,12,0,5,14,9},
    {10,0,9,14,6,3,15,5,1,13,12,7,11,4,2,8,
     13,7,0,9,3,4,6,10,2,8,5,14,12,11,15,1,
     13,6,4,9,8,15,3,0,11,1,2,12,5,10,14,7,
     1,10,13,0,6,9,8,7,4,15,14,3,11,5,2,12},
    {7,13,14,3,0,6,9,10,1,2,8,5,11,12,4,15,
     13,8,11,5,6,15,0,3,4,7,2,12,1,10,14,9,
     10,6,9,0,12,11,7,13,15,1,3,14,5,2,8,4,
     3,15,0,6,10,1,13,8,9,4,5,11,12,7,2,14},
    {2,12,4,1,7,10,11,6,8,5,3,15,13,0,14,9,
     14,11,2,12,4,7,13,1,5,0,15,10,3,9,8,6,
     4,2,1,11,10,13,7,8,15,9,12,5,6,3,0,14,
     11,8,12,7,1,14,2,13,6,15,0,9,10,4,5,3},
    {12,1,10,15,9,2,6,8,0,13,3,4,14,7,5,11,
     10,15,4,2,7,12,9,5,6,1,13,14,0,11,3,8,
     9,14,15,5,2,8,12,3,7,0,4,10,1,13,11,6,
     4,3,2,12,9,5,15,10,11,14,1,7,6,0,8,13},
    {4,11,2,14,15,0,8,13,3,12,9,7,5,10,6,1,
     13,0,11,7,4,9,1,10,14,3,5,12,2,15,8,6,
     1,4,11,13,12,3,7,14,10,15,6,8,0,5,9,2,
     6,11,13,8,1,4,10,7,9,5,0,15,14,2,3,12},
    {13,2,8,4,6,15,11,1,10,9,3,14,5,0,12,7,
     1,15,13,8,10,3,7,4,12,5,6,11,0,14,9,2,
     7,11,4,1,9,12,14,2,0,6,10,13,15,3,5,8,
     2,1,14,7,4,10,8,13,15,12,9,0,3,5,6,11},
};

static uint64_t des_permute(uint64_t in, const uint8_t *table,
                            int out_bits, int in_bits) {
    uint64_t out = 0;
    for (int i = 0; i < out_bits; i++) {
        out = (out << 1) |
              ((in >> (in_bits - table[i])) & 1u);
    }
    return out;
}

void vnc_des_encrypt(const uint8_t key[8],
                     const uint8_t in[8], uint8_t out[8]) {
    uint64_t k = 0;
    for (int i = 0; i < 8; i++) k = (k << 8) | key[i];
    uint64_t cd = des_permute(k, DES_PC1, 56, 64);
    uint32_t c = (uint32_t)(cd >> 28);
    uint32_t d = (uint32_t)(cd & 0x0FFFFFFFu);
    uint64_t sub[16];
    for (int round = 0; round < 16; round++) {
        int s = DES_SHIFTS[round];
        c = ((c << s) | (c >> (28 - s))) & 0x0FFFFFFFu;
        d = ((d << s) | (d >> (28 - s))) & 0x0FFFFFFFu;
        uint64_t cd2 = ((uint64_t)c << 28) | d;
        sub[round] = des_permute(cd2, DES_PC2, 48, 56);
    }
    uint64_t block = 0;
    for (int i = 0; i < 8; i++) block = (block << 8) | in[i];
    block = des_permute(block, DES_IP, 64, 64);
    uint32_t l = (uint32_t)(block >> 32);
    uint32_t r = (uint32_t)block;
    for (int round = 0; round < 16; round++) {
        uint64_t e = des_permute(r, DES_E, 48, 32) ^ sub[round];
        uint32_t f = 0;
        for (int box = 0; box < 8; box++) {
            int chunk = (int)((e >> (42 - box * 6)) & 0x3Fu);
            int row = ((chunk & 0x20) >> 4) | (chunk & 1);
            int col = (chunk >> 1) & 0xF;
            f = (f << 4) | DES_S[box][row * 16 + col];
        }
        f = (uint32_t)des_permute(f, DES_P, 32, 32);
        uint32_t next = l ^ f;
        l = r;
        r = next;
    }
    uint64_t pre = ((uint64_t)r << 32) | l;
    uint64_t result = des_permute(pre, DES_FP, 64, 64);
    for (int i = 0; i < 8; i++) {
        out[i] = (uint8_t)(result >> (56 - i * 8));
    }
}

static uint8_t reverse_bits(uint8_t v) {
    v = (uint8_t)(((v & 0x55u) << 1) | ((v >> 1) & 0x55u));
    v = (uint8_t)(((v & 0x33u) << 2) | ((v >> 2) & 0x33u));
    v = (uint8_t)((v << 4) | (v >> 4));
    return v;
}

void vnc_auth_response(const char *password,
                       const uint8_t challenge[16],
                       uint8_t response[16]) {
    uint8_t key[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    if (password != NULL) {
        for (int i = 0; i < 8 && password[i] != '\0'; i++) {
            key[i] = reverse_bits((uint8_t)password[i]);
        }
    }
    vnc_des_encrypt(key, challenge, response);
    vnc_des_encrypt(key, challenge + 8, response + 8);
    for (int i = 0; i < 8; i++) key[i] = 0;
}

static void put16(uint8_t *out, uint16_t v) {
    out[0] = (uint8_t)(v >> 8);
    out[1] = (uint8_t)v;
}
static void put32(uint8_t *out, uint32_t v) {
    out[0] = (uint8_t)(v >> 24);
    out[1] = (uint8_t)(v >> 16);
    out[2] = (uint8_t)(v >> 8);
    out[3] = (uint8_t)v;
}

size_t vnc_build_set_pixel_format(uint8_t *out) {
    for (int i = 0; i < 20; i++) out[i] = 0;
    out[0] = 0; /* SetPixelFormat */
    out[4] = 32; /* bits per pixel */
    out[5] = 24; /* depth */
    out[6] = 0;  /* little endian */
    out[7] = 1;  /* true colour */
    put16(out + 8, 255);  /* red max */
    put16(out + 10, 255); /* green max */
    put16(out + 12, 255); /* blue max */
    out[14] = 16; /* red shift */
    out[15] = 8;  /* green shift */
    out[16] = 0;  /* blue shift */
    return 20;
}

size_t vnc_build_set_encodings(uint8_t *out) {
    out[0] = 2; /* SetEncodings */
    out[1] = 0;
    put16(out + 2, 2);
    put32(out + 4, 0); /* Raw */
    put32(out + 8, 1); /* CopyRect */
    return 12;
}

size_t vnc_build_update_request(uint8_t *out, int incremental,
                                uint16_t x, uint16_t y,
                                uint16_t w, uint16_t h) {
    out[0] = 3; /* FramebufferUpdateRequest */
    out[1] = incremental ? 1 : 0;
    put16(out + 2, x);
    put16(out + 4, y);
    put16(out + 6, w);
    put16(out + 8, h);
    return 10;
}

size_t vnc_build_key_event(uint8_t *out, int down,
                           uint32_t keysym) {
    out[0] = 4; /* KeyEvent */
    out[1] = down ? 1 : 0;
    out[2] = 0;
    out[3] = 0;
    put32(out + 4, keysym);
    return 8;
}

size_t vnc_build_pointer_event(uint8_t *out, uint8_t mask,
                               uint16_t x, uint16_t y) {
    out[0] = 5; /* PointerEvent */
    out[1] = mask;
    put16(out + 2, x);
    put16(out + 4, y);
    return 6;
}

uint32_t vnc_keysym_for(int prism_key) {
    if (prism_key >= 0x20 && prism_key < 0x7F) {
        return (uint32_t)prism_key;
    }
    switch (prism_key) {
    case '\n':
    case '\r':
        return 0xFF0D; /* Return */
    case '\t':
        return 0xFF09; /* Tab */
    case 0x08:
    case 0x7F:
        return 0xFF08; /* BackSpace */
    case 0x1B:
        return 0xFF1B; /* Escape */
    case 0x90:
        return 0xFF52; /* Up */
    case 0x91:
        return 0xFF54; /* Down */
    case 0x92:
        return 0xFF53; /* Right */
    case 0x93:
        return 0xFF51; /* Left */
    case 0x94:
        return 0xFF55; /* Prior (PgUp) */
    case 0x95:
        return 0xFF56; /* Next (PgDn) */
    case 0x97:
        return 0xFF50; /* Home */
    case 0x98:
        return 0xFF57; /* End */
    default:
        break;
    }
    if (prism_key >= 0x81 && prism_key <= 0x8C) {
        return 0xFFBEu + (uint32_t)(prism_key - 0x81); /* F1.. */
    }
    return 0;
}

void vnc_map_point(int dx, int dy, int dw, int dh,
                   int rw, int rh, int *rx, int *ry) {
    if (dw <= 0) dw = 1;
    if (dh <= 0) dh = 1;
    if (rw <= 0) rw = 1;
    if (rh <= 0) rh = 1;
    int x = dx * rw / dw;
    int y = dy * rh / dh;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= rw) x = rw - 1;
    if (y >= rh) y = rh - 1;
    *rx = x;
    *ry = y;
}

uint32_t vnc_pixel_rgb(const uint8_t px[4]) {
    /* little endian 32bpp、赤16/緑8/青0 シフトなので
     * メモリ順は B,G,R,x。 */
    return ((uint32_t)px[2] << 16) |
           ((uint32_t)px[1] << 8) | (uint32_t)px[0];
}
