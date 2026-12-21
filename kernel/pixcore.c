/* PrismOS — アイコン/ピクセル編集の純粋ロジック
 * (72/110)。ICO 仕様は pixcore.h のとおり。 */
#include "pixcore.h"

static void put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static uint32_t get16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t pix_get(const uint8_t *rgba, int w, int x, int y) {
    const uint8_t *p = rgba + ((size_t)y * (size_t)w + x) * 4u;
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}
void pix_set(uint8_t *rgba, int w, int x, int y,
             uint32_t c) {
    uint8_t *p = rgba + ((size_t)y * (size_t)w + x) * 4u;
    p[0] = (uint8_t)(c >> 24);
    p[1] = (uint8_t)(c >> 16);
    p[2] = (uint8_t)(c >> 8);
    p[3] = (uint8_t)c;
}
uint32_t pix_checksum(const uint8_t *rgba, int w, int h) {
    uint32_t sum = 0;
    size_t n = (size_t)w * (size_t)h * 4u;
    for (size_t i = 0; i < n; i++) {
        sum = sum * 33u + rgba[i];
    }
    return sum;
}
int pix_painted_count(const uint8_t *rgba, int w, int h) {
    int n = 0;
    for (int i = 0; i < w * h; i++) {
        if (rgba[i * 4 + 3] != 0) {
            n++;
        }
    }
    return n;
}

int pix_flood_fill(uint8_t *rgba, int w, int h, int x, int y,
                   uint32_t color) {
    if (x < 0 || y < 0 || x >= w || y >= h) {
        return 0;
    }
    uint32_t target = pix_get(rgba, w, x, y);
    if (target == color) {
        return 0;
    }
    /* 明示スタック。ゲストの RW 上限に収めるため
     * 64x64 までとし、それより大きい場合は走査を
     * 繰り返す (遅いが正しい)。 */
    if (w > 64 || h > 64) {
        pix_set(rgba, w, x, y, color);
        int painted = 1;
        int again = 1;
        while (again) {
            again = 0;
            for (int cy = 0; cy < h; cy++) {
                for (int cx = 0; cx < w; cx++) {
                    if (pix_get(rgba, w, cx, cy) != target) {
                        continue;
                    }
                    int near =
                        (cx > 0 &&
                         pix_get(rgba, w, cx - 1, cy) ==
                             color) ||
                        (cx + 1 < w &&
                         pix_get(rgba, w, cx + 1, cy) ==
                             color) ||
                        (cy > 0 &&
                         pix_get(rgba, w, cx, cy - 1) ==
                             color) ||
                        (cy + 1 < h &&
                         pix_get(rgba, w, cx, cy + 1) ==
                             color);
                    if (near) {
                        pix_set(rgba, w, cx, cy, color);
                        painted++;
                        again = 1;
                    }
                }
            }
        }
        return painted;
    }
    static int stack[64 * 64];
    int sp = 0;
    int painted = 0;
    stack[sp++] = y * w + x;
    while (sp > 0) {
        int cur = stack[--sp];
        int cx = cur % w;
        int cy = cur / w;
        if (pix_get(rgba, w, cx, cy) != target) {
            continue;
        }
        pix_set(rgba, w, cx, cy, color);
        painted++;
        if (cx > 0 && sp < 64 * 64) stack[sp++] = cur - 1;
        if (cx + 1 < w && sp < 64 * 64) stack[sp++] = cur + 1;
        if (cy > 0 && sp < 64 * 64) stack[sp++] = cur - w;
        if (cy + 1 < h && sp < 64 * 64) stack[sp++] = cur + w;
    }
    return painted;
}

int pix_ico_encode(const uint8_t *rgba, int w, int h,
                   uint8_t *out, size_t cap) {
    if (w < 1 || w > 256 || h < 1 || h > 256) {
        return PIX_ERR_TOO_BIG;
    }
    int mask_row = ((w + 31) / 32) * 4; /* 1bpp, 4B 境界 */
    size_t img_size = 40 + (size_t)w * (size_t)h * 4u +
                      (size_t)mask_row * (size_t)h;
    size_t total = 6 + 16 + img_size;
    if (total > cap) {
        return PIX_ERR_TOO_BIG;
    }
    for (size_t i = 0; i < total; i++) {
        out[i] = 0;
    }
    put16(out + 0, 0); /* reserved */
    put16(out + 2, 1); /* type: icon */
    put16(out + 4, 1); /* count */
    uint8_t *e = out + 6;
    e[0] = (uint8_t)(w == 256 ? 0 : w);
    e[1] = (uint8_t)(h == 256 ? 0 : h);
    e[2] = 0; /* palette colors */
    e[3] = 0; /* reserved */
    put16(e + 4, 1);  /* planes */
    put16(e + 6, 32); /* bits */
    put32(e + 8, (uint32_t)img_size);
    put32(e + 12, 22); /* offset */
    uint8_t *bmp = out + 22;
    put32(bmp + 0, 40);
    put32(bmp + 4, (uint32_t)w);
    put32(bmp + 8, (uint32_t)(h * 2)); /* XOR+AND */
    put16(bmp + 12, 1);
    put16(bmp + 14, 32);
    put32(bmp + 16, 0); /* BI_RGB */
    put32(bmp + 20, (uint32_t)(w * h * 4 + mask_row * h));
    uint8_t *xor_px = bmp + 40;
    for (int y = 0; y < h; y++) {
        int sy = h - 1 - y; /* 下から上 */
        for (int x = 0; x < w; x++) {
            const uint8_t *s =
                rgba + ((size_t)sy * (size_t)w + x) * 4u;
            uint8_t *d =
                xor_px + ((size_t)y * (size_t)w + x) * 4u;
            d[0] = s[2]; /* B */
            d[1] = s[1]; /* G */
            d[2] = s[0]; /* R */
            d[3] = s[3]; /* A */
        }
    }
    uint8_t *mask = xor_px + (size_t)w * (size_t)h * 4u;
    for (int y = 0; y < h; y++) {
        int sy = h - 1 - y;
        for (int x = 0; x < w; x++) {
            const uint8_t *s =
                rgba + ((size_t)sy * (size_t)w + x) * 4u;
            if (s[3] == 0) {
                mask[y * mask_row + x / 8] |=
                    (uint8_t)(0x80 >> (x % 8));
            }
        }
    }
    return (int)total;
}

int pix_ico_decode(const uint8_t *data, size_t len,
                   uint8_t *rgba, size_t cap,
                   int *w_out, int *h_out) {
    if (len < 6 + 16) {
        return PIX_ERR_BROKEN;
    }
    if (get16(data + 0) != 0 || get16(data + 2) != 1) {
        return PIX_ERR_FORMAT;
    }
    int count = (int)get16(data + 4);
    if (count < 1 || len < 6 + (size_t)count * 16u) {
        return PIX_ERR_BROKEN;
    }
    /* 最大の画像を選ぶ。 */
    int best = -1;
    int best_area = -1;
    for (int i = 0; i < count; i++) {
        const uint8_t *e = data + 6 + i * 16;
        int w = e[0] == 0 ? 256 : e[0];
        int h = e[1] == 0 ? 256 : e[1];
        if (w * h > best_area) {
            best_area = w * h;
            best = i;
        }
    }
    const uint8_t *e = data + 6 + best * 16;
    int w = e[0] == 0 ? 256 : e[0];
    int h = e[1] == 0 ? 256 : e[1];
    uint32_t img_size = get32(e + 8);
    uint32_t off = get32(e + 12);
    if ((size_t)w * (size_t)h * 4u > cap) {
        return PIX_ERR_TOO_BIG;
    }
    if (off + img_size > len || img_size < 40) {
        return PIX_ERR_BROKEN;
    }
    const uint8_t *bmp = data + off;
    if (get32(bmp + 0) < 40) {
        return PIX_ERR_FORMAT; /* PNG 埋め込み等は非対応 */
    }
    int bw = (int)get32(bmp + 4);
    int bh = (int)get32(bmp + 8) / 2;
    int bpp = (int)get16(bmp + 14);
    if (bw != w || bh != h || (bpp != 32 && bpp != 24)) {
        return PIX_ERR_FORMAT;
    }
    int bytes = bpp / 8;
    int row = ((w * bytes + 3) / 4) * 4;
    const uint8_t *xor_px = bmp + get32(bmp + 0);
    if ((size_t)(xor_px - data) + (size_t)row * (size_t)h >
        len) {
        return PIX_ERR_BROKEN;
    }
    const uint8_t *mask = xor_px + (size_t)row * (size_t)h;
    int mask_row = ((w + 31) / 32) * 4;
    int has_mask =
        (size_t)(mask - data) + (size_t)mask_row * (size_t)h <=
        len;
    for (int y = 0; y < h; y++) {
        int sy = h - 1 - y;
        for (int x = 0; x < w; x++) {
            const uint8_t *s =
                xor_px + (size_t)sy * (size_t)row +
                (size_t)x * (size_t)bytes;
            uint8_t *d =
                rgba + ((size_t)y * (size_t)w + x) * 4u;
            d[0] = s[2];
            d[1] = s[1];
            d[2] = s[0];
            d[3] = bpp == 32 ? s[3] : 255;
            if (has_mask &&
                (mask[sy * mask_row + x / 8] &
                 (0x80 >> (x % 8))) != 0) {
                d[3] = 0;
            }
        }
    }
    *w_out = w;
    *h_out = h;
    return PIX_OK;
}
