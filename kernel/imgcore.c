/* PrismOS — 画像の純粋ロジック。範囲は imgcore.h 参照。 */
#include "imgcore.h"

#include "../shell/deflate.h"
#include "../shell/inflate.h"

static int clamp255(int v) {
    return v < 0 ? 0 : v > 255 ? 255 : v;
}
static int iabs(int v) { return v < 0 ? -v : v; }

int img_fmt_from_name(const char *name) {
    size_t n = 0;
    while (name[n] != '\0') {
        n++;
    }
    if (n < 4 || name[n - 4] != '.') {
        return -1;
    }
    char a = name[n - 3], b = name[n - 2], c = name[n - 1];
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (a == 'b' && b == 'm' && c == 'p') return IMG_FMT_BMP;
    if (a == 'p' && b == 'n' && c == 'g') return IMG_FMT_PNG;
    if (a == 'p' && b == 'p' && c == 'm') return IMG_FMT_PPM;
    return -1;
}

const char *img_fmt_ext(int fmt) {
    return fmt == IMG_FMT_PNG ? ".png"
           : fmt == IMG_FMT_PPM ? ".ppm"
                                : ".bmp";
}

/* ---- BMP ---- */

static uint16_t rd16le(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t rd32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static void wr16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void wr32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static void wr32be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static int decode_bmp(const uint8_t *d, size_t len, uint8_t *rgb,
                      size_t cap, int *w_out, int *h_out) {
    if (len < 54 || d[0] != 'B' || d[1] != 'M') {
        return IMG_ERR_FORMAT;
    }
    uint32_t off = rd32le(d + 10);
    if (rd32le(d + 14) < 40) {
        return IMG_ERR_FORMAT;
    }
    int32_t w = (int32_t)rd32le(d + 18);
    int32_t hh = (int32_t)rd32le(d + 22);
    int bpp = rd16le(d + 28);
    if (w <= 0 || hh == 0 || rd16le(d + 26) != 1 ||
        (bpp != 24 && bpp != 32) || rd32le(d + 30) != 0) {
        return IMG_ERR_FORMAT;
    }
    int top_down = hh < 0;
    int64_t h = top_down ? -(int64_t)hh : hh;
    if (w > 8192 || h > 8192) {
        return IMG_ERR_TOO_BIG;
    }
    if ((uint64_t)w * (uint64_t)h * 3u > (uint64_t)cap) {
        return IMG_ERR_TOO_BIG;
    }
    uint64_t stride =
        (((uint64_t)(uint32_t)w * (uint32_t)bpp + 31u) / 32u) * 4u;
    if ((uint64_t)off + stride * (uint64_t)h > (uint64_t)len) {
        return IMG_ERR_BROKEN;
    }
    int bytes = bpp / 8;
    for (int y = 0; y < (int)h; y++) {
        int sy = top_down ? y : (int)h - 1 - y;
        const uint8_t *row = d + off + (size_t)sy * (size_t)stride;
        uint8_t *dst = rgb + (size_t)y * (size_t)w * 3u;
        for (int x = 0; x < w; x++) {
            const uint8_t *p = row + (size_t)x * (size_t)bytes;
            dst[x * 3] = p[2];
            dst[x * 3 + 1] = p[1];
            dst[x * 3 + 2] = p[0];
        }
    }
    *w_out = w;
    *h_out = (int)h;
    return IMG_OK;
}

static int encode_bmp(const uint8_t *rgb, int w, int h,
                      uint8_t *out, size_t cap) {
    size_t stride = ((size_t)w * 3u + 3u) & ~(size_t)3u;
    size_t total = 54 + stride * (size_t)h;
    if (total > cap) {
        return IMG_ERR_NOMEM;
    }
    for (size_t i = 0; i < 54; i++) {
        out[i] = 0;
    }
    out[0] = 'B';
    out[1] = 'M';
    wr32le(out + 2, (uint32_t)total);
    wr32le(out + 10, 54);
    wr32le(out + 14, 40);
    wr32le(out + 18, (uint32_t)w);
    wr32le(out + 22, (uint32_t)h);
    wr16le(out + 26, 1);
    wr16le(out + 28, 24);
    wr32le(out + 34, (uint32_t)(stride * (size_t)h));
    for (int y = 0; y < h; y++) {
        int sy = h - 1 - y;
        const uint8_t *src = rgb + (size_t)sy * (size_t)w * 3u;
        uint8_t *row = out + 54 + (size_t)y * stride;
        for (int x = 0; x < w; x++) {
            row[x * 3] = src[x * 3 + 2];
            row[x * 3 + 1] = src[x * 3 + 1];
            row[x * 3 + 2] = src[x * 3];
        }
        for (size_t i = (size_t)w * 3u; i < stride; i++) {
            row[i] = 0;
        }
    }
    return (int)total;
}

/* ---- PNG ---- */

static uint32_t crc32_of(const uint8_t *d, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= d[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^
                  (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t adler32_of(const uint8_t *d, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) {
        a = (a + d[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static int png_channels(int type) {
    return type == 0 ? 1 : type == 2 ? 3 : type == 3 ? 1
           : type == 4 ? 2
           : type == 6 ? 4
                       : 0;
}

static int decode_png(const uint8_t *d, size_t len, uint8_t *rgb,
                      size_t cap, int *w_out, int *h_out,
                      uint8_t *scratch, size_t scratch_cap) {
    static const uint8_t sig[8] = {0x89, 0x50, 0x4E, 0x47,
                                   0x0D, 0x0A, 0x1A, 0x0A};
    if (len < 8) {
        return IMG_ERR_FORMAT;
    }
    for (int i = 0; i < 8; i++) {
        if (d[i] != sig[i]) {
            return IMG_ERR_FORMAT;
        }
    }
    int w = 0, h = 0, depth = 0, type = -1, interlace = 0;
    uint8_t plte[256 * 3];
    int plte_n = 0;
    size_t idat_len = 0;
    size_t pos = 8;
    int seen_iend = 0;
    while (pos + 12 <= len) {
        uint32_t clen = rd32be(d + pos);
        const uint8_t *kind = d + pos + 4;
        if ((uint64_t)pos + 12u + clen > (uint64_t)len) {
            return IMG_ERR_BROKEN;
        }
        const uint8_t *body = d + pos + 8;
        if (kind[0] == 'I' && kind[1] == 'H' && kind[2] == 'D' &&
            kind[3] == 'R' && clen >= 13) {
            w = (int)rd32be(body);
            h = (int)rd32be(body + 4);
            depth = body[8];
            type = body[9];
            interlace = body[12];
            if (body[10] != 0 || body[11] != 0) {
                return IMG_ERR_FORMAT;
            }
        } else if (kind[0] == 'P' && kind[1] == 'L' &&
                   kind[2] == 'T' && kind[3] == 'E') {
            plte_n = (int)(clen / 3u);
            if (plte_n > 256) {
                plte_n = 256;
            }
            for (int i = 0; i < plte_n * 3; i++) {
                plte[i] = body[i];
            }
        } else if (kind[0] == 'I' && kind[1] == 'D' &&
                   kind[2] == 'A' && kind[3] == 'T') {
            if (idat_len + clen > scratch_cap) {
                return IMG_ERR_TOO_BIG;
            }
            for (uint32_t i = 0; i < clen; i++) {
                scratch[idat_len + i] = body[i];
            }
            idat_len += clen;
        } else if (kind[0] == 'I' && kind[1] == 'E' &&
                   kind[2] == 'N' && kind[3] == 'D') {
            seen_iend = 1;
            break;
        }
        pos += 12u + clen;
    }
    int ch = png_channels(type);
    if (!seen_iend || w <= 0 || h <= 0 || ch == 0 ||
        interlace != 0) {
        return IMG_ERR_FORMAT;
    }
    if (!(depth == 1 || depth == 2 || depth == 4 || depth == 8 ||
          depth == 16) ||
        (type != 0 && type != 3 && depth < 8) ||
        (type == 3 && depth == 16)) {
        return IMG_ERR_FORMAT;
    }
    if ((uint64_t)(uint32_t)w * (uint64_t)(uint32_t)h * 3u >
        (uint64_t)cap) {
        return IMG_ERR_TOO_BIG;
    }
    /* 1 行のビット数から生データ長を求める。 */
    uint64_t row_bits = (uint64_t)(uint32_t)w * (uint32_t)ch *
                        (uint32_t)depth;
    uint64_t row_bytes = (row_bits + 7u) / 8u;
    uint64_t raw_len = (row_bytes + 1u) * (uint64_t)(uint32_t)h;
    if (idat_len < 6 || idat_len + raw_len > scratch_cap) {
        return IMG_ERR_TOO_BIG;
    }
    uint8_t *raw = scratch + idat_len;
    /* zlib ヘッダ 2 バイトと末尾 Adler を除いて展開する。 */
    int got = inflate_decompress(scratch + 2, idat_len - 2, raw,
                                 (size_t)raw_len);
    if (got < 0 || (uint64_t)(uint32_t)got < raw_len) {
        return IMG_ERR_BROKEN;
    }
    /* フィルタ復元 (bpp はフィルタ単位のバイト数)。 */
    int bpp = (ch * depth + 7) / 8;
    if (bpp < 1) {
        bpp = 1;
    }
    for (int y = 0; y < h; y++) {
        uint8_t *row = raw + (size_t)y * (size_t)(row_bytes + 1u);
        int filter = row[0];
        uint8_t *cur = row + 1;
        const uint8_t *prev =
            y > 0 ? raw + (size_t)(y - 1) * (size_t)(row_bytes + 1u) + 1
                  : NULL;
        if (filter > 4) {
            return IMG_ERR_BROKEN;
        }
        for (uint64_t i = 0; i < row_bytes; i++) {
            int a = i >= (uint64_t)bpp ? cur[i - (uint64_t)bpp] : 0;
            int b = prev != NULL ? prev[i] : 0;
            int c = (prev != NULL && i >= (uint64_t)bpp)
                        ? prev[i - (uint64_t)bpp]
                        : 0;
            int v = cur[i];
            if (filter == 1) {
                v += a;
            } else if (filter == 2) {
                v += b;
            } else if (filter == 3) {
                v += (a + b) / 2;
            } else if (filter == 4) {
                int p = a + b - c;
                int pa = iabs(p - a), pb = iabs(p - b),
                    pc = iabs(p - c);
                v += (pa <= pb && pa <= pc) ? a : pb <= pc ? b : c;
            }
            cur[i] = (uint8_t)v;
        }
    }
    /* サンプルを取り出して RGB 化する。 */
    for (int y = 0; y < h; y++) {
        const uint8_t *row =
            raw + (size_t)y * (size_t)(row_bytes + 1u) + 1;
        uint8_t *dst = rgb + (size_t)y * (size_t)w * 3u;
        for (int x = 0; x < w; x++) {
            int vals[4] = {0, 0, 0, 255};
            for (int k = 0; k < ch; k++) {
                uint64_t bit = ((uint64_t)(uint32_t)x *
                                    (uint32_t)ch +
                                (uint32_t)k) *
                               (uint32_t)depth;
                int v;
                if (depth == 16) {
                    v = row[bit / 8u];
                } else if (depth == 8) {
                    v = row[bit / 8u];
                } else {
                    int shift = 8 - depth - (int)(bit % 8u);
                    int mask = (1 << depth) - 1;
                    v = (row[bit / 8u] >> shift) & mask;
                    v = v * 255 / mask;
                }
                vals[k] = v;
            }
            int r, g, b, a = 255;
            if (type == 0) {
                r = g = b = vals[0];
            } else if (type == 2) {
                r = vals[0]; g = vals[1]; b = vals[2];
            } else if (type == 3) {
                int idx = depth == 8
                              ? row[x]
                              : (int)(vals[0] * ((1 << depth) - 1) /
                                      255);
                if (idx < 0 || idx >= plte_n) {
                    r = g = b = 0;
                } else {
                    r = plte[idx * 3];
                    g = plte[idx * 3 + 1];
                    b = plte[idx * 3 + 2];
                }
            } else if (type == 4) {
                r = g = b = vals[0];
                a = vals[1];
            } else {
                r = vals[0]; g = vals[1]; b = vals[2];
                a = vals[3];
            }
            if (a < 255) {
                r = (r * a + 255 * (255 - a)) / 255;
                g = (g * a + 255 * (255 - a)) / 255;
                b = (b * a + 255 * (255 - a)) / 255;
            }
            dst[x * 3] = (uint8_t)r;
            dst[x * 3 + 1] = (uint8_t)g;
            dst[x * 3 + 2] = (uint8_t)b;
        }
    }
    *w_out = w;
    *h_out = h;
    return IMG_OK;
}

static int write_chunk(uint8_t *out, size_t cap, size_t pos,
                       const char *kind, const uint8_t *body,
                       size_t body_len) {
    if (pos + 12u + body_len > cap) {
        return -1;
    }
    wr32be(out + pos, (uint32_t)body_len);
    for (int i = 0; i < 4; i++) {
        out[pos + 4u + (size_t)i] = (uint8_t)kind[i];
    }
    for (size_t i = 0; i < body_len; i++) {
        out[pos + 8u + i] = body[i];
    }
    wr32be(out + pos + 8u + body_len,
           crc32_of(out + pos + 4u, 4u + body_len));
    return (int)(pos + 12u + body_len);
}

static int encode_png(const uint8_t *rgb, int w, int h,
                      uint8_t *out, size_t cap, uint8_t *scratch,
                      size_t scratch_cap) {
    size_t row_bytes = (size_t)w * 3u;
    size_t raw_len = (row_bytes + 1u) * (size_t)h;
    if (raw_len > scratch_cap) {
        return IMG_ERR_NOMEM;
    }
    /* 行ごとに None/Sub/Up から残差の絶対値和が最小の
     * フィルタを選ぶ (圧縮率のため)。 */
    for (int y = 0; y < h; y++) {
        const uint8_t *src = rgb + (size_t)y * row_bytes;
        const uint8_t *prev =
            y > 0 ? rgb + (size_t)(y - 1) * row_bytes : NULL;
        int best_filter = 0;
        uint64_t best_score = ~(uint64_t)0;
        for (int f = 0; f <= 2; f++) {
            uint64_t score = 0;
            for (size_t i = 0; i < row_bytes; i++) {
                int a = i >= 3 ? src[i - 3] : 0;
                int b = prev != NULL ? prev[i] : 0;
                int v = src[i] - (f == 1 ? a : f == 2 ? b : 0);
                int s = (int)(int8_t)(uint8_t)v;
                score += (uint64_t)(s < 0 ? -s : s);
            }
            if (score < best_score) {
                best_score = score;
                best_filter = f;
            }
        }
        uint8_t *dst = scratch + (size_t)y * (row_bytes + 1u);
        dst[0] = (uint8_t)best_filter;
        for (size_t i = 0; i < row_bytes; i++) {
            int a = i >= 3 ? src[i - 3] : 0;
            int b = prev != NULL ? prev[i] : 0;
            dst[1u + i] = (uint8_t)(
                src[i] - (best_filter == 1 ? a
                          : best_filter == 2 ? b
                                             : 0));
        }
    }
    static const uint8_t sig[8] = {0x89, 0x50, 0x4E, 0x47,
                                   0x0D, 0x0A, 0x1A, 0x0A};
    if (cap < 8u + 25u + 12u + 12u) {
        return IMG_ERR_NOMEM;
    }
    for (int i = 0; i < 8; i++) {
        out[i] = sig[i];
    }
    uint8_t ihdr[13];
    wr32be(ihdr, (uint32_t)w);
    wr32be(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; /* ビット深度 */
    ihdr[9] = 2; /* RGB */
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    int pos = write_chunk(out, cap, 8, "IHDR", ihdr, 13);
    if (pos < 0) {
        return IMG_ERR_NOMEM;
    }
    /* IDAT: zlib ヘッダ + DEFLATE + Adler32。圧縮先は
     * チャンク本文の位置へ直接書く。 */
    size_t idat_pos = (size_t)pos;
    if (idat_pos + 12u + 6u > cap) {
        return IMG_ERR_NOMEM;
    }
    uint8_t *body = out + idat_pos + 8u;
    size_t body_cap = cap - idat_pos - 12u;
    body[0] = 0x78;
    body[1] = 0x01;
    int comp = deflate_compress_fixed(scratch, raw_len, body + 2,
                                      body_cap - 6u);
    if (comp < 0) {
        return IMG_ERR_NOMEM;
    }
    wr32be(body + 2u + (size_t)comp, adler32_of(scratch, raw_len));
    size_t body_len = 2u + (size_t)comp + 4u;
    wr32be(out + idat_pos, (uint32_t)body_len);
    out[idat_pos + 4] = 'I';
    out[idat_pos + 5] = 'D';
    out[idat_pos + 6] = 'A';
    out[idat_pos + 7] = 'T';
    wr32be(out + idat_pos + 8u + body_len,
           crc32_of(out + idat_pos + 4u, 4u + body_len));
    pos = (int)(idat_pos + 12u + body_len);
    pos = write_chunk(out, cap, (size_t)pos, "IEND", NULL, 0);
    if (pos < 0) {
        return IMG_ERR_NOMEM;
    }
    return pos;
}

/* ---- PPM ---- */

static int ppm_token(const uint8_t *d, size_t len, size_t *pos,
                     int *value) {
    size_t p = *pos;
    for (;;) {
        while (p < len && (d[p] == ' ' || d[p] == '\t' ||
                           d[p] == '\n' || d[p] == '\r')) {
            p++;
        }
        if (p < len && d[p] == '#') {
            while (p < len && d[p] != '\n') {
                p++;
            }
            continue;
        }
        break;
    }
    if (p >= len || d[p] < '0' || d[p] > '9') {
        return -1;
    }
    int v = 0;
    while (p < len && d[p] >= '0' && d[p] <= '9') {
        v = v * 10 + (d[p] - '0');
        if (v > 100000) {
            return -1;
        }
        p++;
    }
    *pos = p;
    *value = v;
    return 0;
}

static int decode_ppm(const uint8_t *d, size_t len, uint8_t *rgb,
                      size_t cap, int *w_out, int *h_out) {
    if (len < 2 || d[0] != 'P' || (d[1] != '6' && d[1] != '3')) {
        return IMG_ERR_FORMAT;
    }
    int binary = d[1] == '6';
    size_t pos = 2;
    int w, h, maxval;
    if (ppm_token(d, len, &pos, &w) != 0 ||
        ppm_token(d, len, &pos, &h) != 0 ||
        ppm_token(d, len, &pos, &maxval) != 0 || w <= 0 ||
        h <= 0 || maxval <= 0 || maxval > 255) {
        return IMG_ERR_FORMAT;
    }
    if ((uint64_t)(uint32_t)w * (uint64_t)(uint32_t)h * 3u >
        (uint64_t)cap) {
        return IMG_ERR_TOO_BIG;
    }
    size_t pixels = (size_t)w * (size_t)h;
    if (binary) {
        if (pos >= len) {
            return IMG_ERR_BROKEN;
        }
        pos++; /* 区切りの空白 1 つ */
        if (pos + pixels * 3u > len) {
            return IMG_ERR_BROKEN;
        }
        for (size_t i = 0; i < pixels * 3u; i++) {
            rgb[i] = (uint8_t)(d[pos + i] * 255 / maxval);
        }
    } else {
        for (size_t i = 0; i < pixels * 3u; i++) {
            int v;
            if (ppm_token(d, len, &pos, &v) != 0) {
                return IMG_ERR_BROKEN;
            }
            rgb[i] = (uint8_t)(clamp255(v) * 255 / maxval);
        }
    }
    *w_out = w;
    *h_out = h;
    return IMG_OK;
}

static int encode_ppm(const uint8_t *rgb, int w, int h,
                      uint8_t *out, size_t cap) {
    /* "P6\n<w> <h>\n255\n" */
    char head[32];
    int hp = 0;
    head[hp++] = 'P';
    head[hp++] = '6';
    head[hp++] = '\n';
    int vals[2] = {w, h};
    for (int k = 0; k < 2; k++) {
        char num[12];
        int np = 0;
        int v = vals[k];
        if (v == 0) {
            num[np++] = '0';
        }
        while (v > 0) {
            num[np++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (np > 0) {
            head[hp++] = num[--np];
        }
        head[hp++] = k == 0 ? ' ' : '\n';
    }
    head[hp++] = '2';
    head[hp++] = '5';
    head[hp++] = '5';
    head[hp++] = '\n';
    size_t total = (size_t)hp + (size_t)w * (size_t)h * 3u;
    if (total > cap) {
        return IMG_ERR_NOMEM;
    }
    for (int i = 0; i < hp; i++) {
        out[i] = (uint8_t)head[i];
    }
    for (size_t i = 0; i < (size_t)w * (size_t)h * 3u; i++) {
        out[(size_t)hp + i] = rgb[i];
    }
    return (int)total;
}

int img_decode(const uint8_t *data, size_t len, uint8_t *rgb,
               size_t cap, int *w_out, int *h_out,
               uint8_t *scratch, size_t scratch_cap) {
    if (data == NULL || rgb == NULL || len < 2) {
        return IMG_ERR_FORMAT;
    }
    if (data[0] == 'B' && data[1] == 'M') {
        return decode_bmp(data, len, rgb, cap, w_out, h_out);
    }
    if (data[0] == 0x89 && len >= 4 && data[1] == 'P') {
        return decode_png(data, len, rgb, cap, w_out, h_out,
                          scratch, scratch_cap);
    }
    if (data[0] == 'P' && (data[1] == '6' || data[1] == '3')) {
        return decode_ppm(data, len, rgb, cap, w_out, h_out);
    }
    return IMG_ERR_FORMAT;
}

int img_encode(int fmt, const uint8_t *rgb, int w, int h,
               uint8_t *out, size_t cap, uint8_t *scratch,
               size_t scratch_cap) {
    if (rgb == NULL || out == NULL || w <= 0 || h <= 0) {
        return IMG_ERR_FORMAT;
    }
    if (fmt == IMG_FMT_PNG) {
        return encode_png(rgb, w, h, out, cap, scratch,
                          scratch_cap);
    }
    if (fmt == IMG_FMT_PPM) {
        return encode_ppm(rgb, w, h, out, cap);
    }
    return encode_bmp(rgb, w, h, out, cap);
}

/* ---- 変換・調整 ---- */

void img_resize(const uint8_t *src, int sw, int sh, uint8_t *dst,
                int dw, int dh) {
    for (int y = 0; y < dh; y++) {
        int sy0 = (int)((int64_t)y * sh / dh);
        int sy1 = (int)((int64_t)(y + 1) * sh / dh);
        if (sy1 <= sy0) {
            sy1 = sy0 + 1;
        }
        for (int x = 0; x < dw; x++) {
            int sx0 = (int)((int64_t)x * sw / dw);
            int sx1 = (int)((int64_t)(x + 1) * sw / dw);
            if (sx1 <= sx0) {
                sx1 = sx0 + 1;
            }
            int sum[3] = {0, 0, 0};
            int n = 0;
            for (int sy = sy0; sy < sy1 && sy < sh; sy++) {
                for (int sx = sx0; sx < sx1 && sx < sw; sx++) {
                    const uint8_t *p =
                        src + ((size_t)sy * (size_t)sw +
                               (size_t)sx) *
                                  3u;
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    n++;
                }
            }
            uint8_t *q =
                dst + ((size_t)y * (size_t)dw + (size_t)x) * 3u;
            if (n > 0) {
                q[0] = (uint8_t)(sum[0] / n);
                q[1] = (uint8_t)(sum[1] / n);
                q[2] = (uint8_t)(sum[2] / n);
            }
        }
    }
}

void img_quantize(uint8_t *rgb, size_t pixels, int bits) {
    if (bits >= 8) {
        return;
    }
    if (bits < 1) {
        bits = 1;
    }
    int levels = (1 << bits) - 1;
    for (size_t i = 0; i < pixels * 3u; i++) {
        int v = rgb[i];
        int q = (v * levels + 127) / 255;
        rgb[i] = (uint8_t)(q * 255 / levels);
    }
}

void img_adjust(uint8_t *dst, const uint8_t *src, size_t pixels,
                int bright, int contrast, int sat, int temp,
                int filter) {
    for (size_t i = 0; i < pixels; i++) {
        int r = src[i * 3], g = src[i * 3 + 1], b = src[i * 3 + 2];
        /* 色温度: 正で暖かく (R 増・B 減)。 */
        r += temp * 40 / 100;
        b -= temp * 40 / 100;
        /* 明るさとコントラスト。 */
        r = (r - 128) * (100 + contrast) / 100 + 128 +
            bright * 128 / 100;
        g = (g - 128) * (100 + contrast) / 100 + 128 +
            bright * 128 / 100;
        b = (b - 128) * (100 + contrast) / 100 + 128 +
            bright * 128 / 100;
        /* 彩度: 輝度からの距離を伸縮する。 */
        int lum = (r * 299 + g * 587 + b * 114) / 1000;
        r = lum + (r - lum) * (100 + sat) / 100;
        g = lum + (g - lum) * (100 + sat) / 100;
        b = lum + (b - lum) * (100 + sat) / 100;
        r = clamp255(r);
        g = clamp255(g);
        b = clamp255(b);
        if (filter == 1) {
            int v = (r * 299 + g * 587 + b * 114) / 1000;
            r = g = b = v;
        } else if (filter == 2) {
            int nr = clamp255((r * 393 + g * 769 + b * 189) / 1000);
            int ng = clamp255((r * 349 + g * 686 + b * 168) / 1000);
            int nb = clamp255((r * 272 + g * 534 + b * 131) / 1000);
            r = nr; g = ng; b = nb;
        } else if (filter == 3) {
            r = 255 - r;
            g = 255 - g;
            b = 255 - b;
        }
        dst[i * 3] = (uint8_t)r;
        dst[i * 3 + 1] = (uint8_t)g;
        dst[i * 3 + 2] = (uint8_t)b;
    }
}

void img_rotate90(uint8_t *rgb, int *w, int *h, uint8_t *scratch) {
    int sw = *w, sh = *h;
    for (int y = 0; y < sh; y++) {
        for (int x = 0; x < sw; x++) {
            const uint8_t *p =
                rgb + ((size_t)y * (size_t)sw + (size_t)x) * 3u;
            /* 新しい位置: (sh-1-y, x)、新しい幅は sh。 */
            uint8_t *q = scratch +
                         ((size_t)x * (size_t)sh +
                          (size_t)(sh - 1 - y)) *
                             3u;
            q[0] = p[0];
            q[1] = p[1];
            q[2] = p[2];
        }
    }
    size_t n = (size_t)sw * (size_t)sh * 3u;
    for (size_t i = 0; i < n; i++) {
        rgb[i] = scratch[i];
    }
    *w = sh;
    *h = sw;
}

void img_flip_h(uint8_t *rgb, int w, int h) {
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w / 2; x++) {
            uint8_t *a = rgb + ((size_t)y * (size_t)w +
                                (size_t)x) *
                                   3u;
            uint8_t *b = rgb + ((size_t)y * (size_t)w +
                                (size_t)(w - 1 - x)) *
                                   3u;
            for (int k = 0; k < 3; k++) {
                uint8_t t = a[k];
                a[k] = b[k];
                b[k] = t;
            }
        }
    }
}

void img_flip_v(uint8_t *rgb, int w, int h) {
    for (int y = 0; y < h / 2; y++) {
        uint8_t *a = rgb + (size_t)y * (size_t)w * 3u;
        uint8_t *b = rgb + (size_t)(h - 1 - y) * (size_t)w * 3u;
        for (int i = 0; i < w * 3; i++) {
            uint8_t t = a[i];
            a[i] = b[i];
            b[i] = t;
        }
    }
}

void img_crop_center(uint8_t *rgb, int *w, int *h, int keep_pct) {
    int sw = *w, sh = *h;
    int nw = sw * keep_pct / 100;
    int nh = sh * keep_pct / 100;
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    int ox = (sw - nw) / 2;
    int oy = (sh - nh) / 2;
    for (int y = 0; y < nh; y++) {
        const uint8_t *src =
            rgb + ((size_t)(oy + y) * (size_t)sw + (size_t)ox) * 3u;
        uint8_t *dst = rgb + (size_t)y * (size_t)nw * 3u;
        /* dst は src より前なので前向きコピーでよい。 */
        for (int i = 0; i < nw * 3; i++) {
            dst[i] = src[i];
        }
    }
    *w = nw;
    *h = nh;
}

/* ---- 注釈描画 ---- */

static void put_px(uint8_t *rgb, int w, int h, int x, int y,
                   uint32_t color) {
    if (x < 0 || y < 0 || x >= w || y >= h) {
        return;
    }
    uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
    p[0] = (uint8_t)(color >> 16);
    p[1] = (uint8_t)(color >> 8);
    p[2] = (uint8_t)color;
}

static void brush(uint8_t *rgb, int w, int h, int x, int y,
                  uint32_t color, int thick) {
    int r = thick / 2;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            put_px(rgb, w, h, x + dx, y + dy, color);
        }
    }
}

void img_draw_line(uint8_t *rgb, int w, int h, int x0, int y0,
                   int x1, int y1, uint32_t color, int thick) {
    int dx = iabs(x1 - x0), dy = iabs(y1 - y0);
    int steps = dx > dy ? dx : dy;
    if (steps == 0) {
        brush(rgb, w, h, x0, y0, color, thick);
        return;
    }
    for (int i = 0; i <= steps; i++) {
        int x = x0 + (x1 - x0) * i / steps;
        int y = y0 + (y1 - y0) * i / steps;
        brush(rgb, w, h, x, y, color, thick);
    }
}

static void norm_rect(int *x0, int *y0, int *x1, int *y1) {
    if (*x1 < *x0) {
        int t = *x0; *x0 = *x1; *x1 = t;
    }
    if (*y1 < *y0) {
        int t = *y0; *y0 = *y1; *y1 = t;
    }
}

void img_draw_rect(uint8_t *rgb, int w, int h, int x0, int y0,
                   int x1, int y1, uint32_t color, int thick) {
    norm_rect(&x0, &y0, &x1, &y1);
    img_draw_line(rgb, w, h, x0, y0, x1, y0, color, thick);
    img_draw_line(rgb, w, h, x1, y0, x1, y1, color, thick);
    img_draw_line(rgb, w, h, x1, y1, x0, y1, color, thick);
    img_draw_line(rgb, w, h, x0, y1, x0, y0, color, thick);
}

void img_draw_ellipse(uint8_t *rgb, int w, int h, int x0, int y0,
                      int x1, int y1, uint32_t color, int thick) {
    norm_rect(&x0, &y0, &x1, &y1);
    int cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    int rx = (x1 - x0) / 2, ry = (y1 - y0) / 2;
    if (rx < 1 || ry < 1) {
        brush(rgb, w, h, cx, cy, color, thick);
        return;
    }
    /* 中点法の代わりに角度を刻まず、x ごとに y を解く
     * (整数の平方根)。 */
    for (int x = -rx; x <= rx; x++) {
        int64_t rem = (int64_t)ry * ry *
                      ((int64_t)rx * rx - (int64_t)x * x);
        int64_t target = rem / ((int64_t)rx * rx);
        int y = 0;
        while ((int64_t)(y + 1) * (y + 1) <= target) {
            y++;
        }
        brush(rgb, w, h, cx + x, cy + y, color, thick);
        brush(rgb, w, h, cx + x, cy - y, color, thick);
    }
    for (int y = -ry; y <= ry; y++) {
        int64_t rem = (int64_t)rx * rx *
                      ((int64_t)ry * ry - (int64_t)y * y);
        int64_t target = rem / ((int64_t)ry * ry);
        int x = 0;
        while ((int64_t)(x + 1) * (x + 1) <= target) {
            x++;
        }
        brush(rgb, w, h, cx + x, cy + y, color, thick);
        brush(rgb, w, h, cx - x, cy + y, color, thick);
    }
}

void img_draw_arrow(uint8_t *rgb, int w, int h, int x0, int y0,
                    int x1, int y1, uint32_t color, int thick) {
    img_draw_line(rgb, w, h, x0, y0, x1, y1, color, thick);
    int dx = x1 - x0, dy = y1 - y0;
    int len = dx * dx + dy * dy;
    int root = 0;
    while ((root + 1) * (root + 1) <= len) {
        root++;
    }
    if (root < 4) {
        return;
    }
    int head = root / 4;
    if (head < 6) head = 6;
    if (head > 24) head = 24;
    /* 矢じり: 進行方向を 150 度ほど回した 2 本。回転は
     * 整数近似 (cos/sin の代わりに成分の組み合わせ)。 */
    int ux = dx * 256 / root, uy = dy * 256 / root;
    /* 方向ベクトルを回す: (ux,uy) -> (-uy,ux) が直交。 */
    int bx = x1 - ux * head / 256;
    int by = y1 - uy * head / 256;
    int px = -uy * head / 512;
    int py = ux * head / 512;
    img_draw_line(rgb, w, h, x1, y1, bx + px, by + py, color,
                  thick);
    img_draw_line(rgb, w, h, x1, y1, bx - px, by - py, color,
                  thick);
}

void img_mosaic(uint8_t *rgb, int w, int h, int x0, int y0,
                int x1, int y1, int block) {
    norm_rect(&x0, &y0, &x1, &y1);
    if (block < 2) {
        block = 2;
    }
    for (int by = y0; by <= y1; by += block) {
        for (int bx = x0; bx <= x1; bx += block) {
            int sum[3] = {0, 0, 0};
            int n = 0;
            for (int y = by; y < by + block && y <= y1; y++) {
                for (int x = bx; x < bx + block && x <= x1; x++) {
                    if (x < 0 || y < 0 || x >= w || y >= h) {
                        continue;
                    }
                    const uint8_t *p =
                        rgb + ((size_t)y * (size_t)w +
                               (size_t)x) *
                                  3u;
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    n++;
                }
            }
            if (n == 0) {
                continue;
            }
            uint32_t color =
                ((uint32_t)(sum[0] / n) << 16) |
                ((uint32_t)(sum[1] / n) << 8) |
                (uint32_t)(sum[2] / n);
            for (int y = by; y < by + block && y <= y1; y++) {
                for (int x = bx; x < bx + block && x <= x1; x++) {
                    put_px(rgb, w, h, x, y, color);
                }
            }
        }
    }
}

/* 5x7 フォント。1 文字 7 行、各行は 5 ビット (左が上位)。 */
static const uint8_t FONT_AZ[26][7] = {
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* D */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* F */
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, /* G */
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* H */
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, /* J */
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* M */
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* N */
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* P */
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* V */
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* W */
    {0x11,0x0A,0x04,0x04,0x04,0x0A,0x11}, /* X */
    {0x11,0x0A,0x04,0x04,0x04,0x04,0x04}, /* Y */
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* Z */
};
static const uint8_t FONT_09[10][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* 2 */
    {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}, /* 3 */
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
};

static const uint8_t *glyph_for(char c) {
    static const uint8_t blank[7] = {0, 0, 0, 0, 0, 0, 0};
    static const uint8_t dash[7] = {0, 0, 0, 0x1F, 0, 0, 0};
    static const uint8_t dot[7] = {0, 0, 0, 0, 0, 0x0C, 0x0C};
    static const uint8_t bang[7] = {0x04,0x04,0x04,0x04,0x04,0,0x04};
    static const uint8_t quest[7] = {0x0E,0x11,0x01,0x02,0x04,0,0x04};
    static const uint8_t colon[7] = {0,0x0C,0x0C,0,0x0C,0x0C,0};
    static const uint8_t slash[7] = {0x01,0x01,0x02,0x04,0x08,0x10,0x10};
    static const uint8_t plus[7] = {0,0x04,0x04,0x1F,0x04,0x04,0};
    static const uint8_t under[7] = {0,0,0,0,0,0,0x1F};
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    if (c >= 'A' && c <= 'Z') {
        return FONT_AZ[c - 'A'];
    }
    if (c >= '0' && c <= '9') {
        return FONT_09[c - '0'];
    }
    switch (c) {
        case '-': return dash;
        case '.': return dot;
        case '!': return bang;
        case '?': return quest;
        case ':': return colon;
        case '/': return slash;
        case '+': return plus;
        case '_': return under;
        default: return blank;
    }
}

void img_draw_text(uint8_t *rgb, int w, int h, int x, int y,
                   const char *text, uint32_t color, int scale) {
    if (scale < 1) {
        scale = 1;
    }
    int cx = x;
    for (const char *p = text; *p != '\0'; p++) {
        const uint8_t *g = glyph_for(*p);
        for (int row = 0; row < 7; row++) {
            for (int col = 0; col < 5; col++) {
                if ((g[row] >> (4 - col)) & 1) {
                    for (int dy = 0; dy < scale; dy++) {
                        for (int dx = 0; dx < scale; dx++) {
                            put_px(rgb, w, h,
                                   cx + col * scale + dx,
                                   y + row * scale + dy, color);
                        }
                    }
                }
            }
        }
        cx += 6 * scale;
    }
}

int img_mean(const uint8_t *rgb, size_t pixels, int channel) {
    if (pixels == 0) {
        return 0;
    }
    uint64_t sum = 0;
    for (size_t i = 0; i < pixels; i++) {
        sum += rgb[i * 3u + (size_t)channel];
    }
    return (int)(sum / pixels);
}

size_t img_count_near(const uint8_t *rgb, size_t pixels,
                      uint32_t color, int tol) {
    int r = (int)(color >> 16) & 0xFF;
    int g = (int)(color >> 8) & 0xFF;
    int b = (int)color & 0xFF;
    size_t n = 0;
    for (size_t i = 0; i < pixels; i++) {
        if (iabs(rgb[i * 3] - r) <= tol &&
            iabs(rgb[i * 3 + 1] - g) <= tol &&
            iabs(rgb[i * 3 + 2] - b) <= tol) {
            n++;
        }
    }
    return n;
}
