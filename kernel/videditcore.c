/* PrismOS — 動画編集の純粋ロジック (videditcore.h)。 */
#include "videditcore.h"

#include "../shell/deflate.h"

static int ve_is_prefix_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

int videdit_parse_name(const char *name, char *prefix_out,
                       size_t cap, int *num_out) {
    if (name == NULL || prefix_out == NULL || cap < 2) {
        return -1;
    }
    size_t len = 0;
    while (name[len] != '\0') {
        len++;
    }
    /* "<prefix>-<N>.pv1" の最小形は 1+1+1+4 = 7。 */
    if (len < 7 || len > 31) {
        return -1;
    }
    const char *suf = name + len - 4;
    if (suf[0] != '.' || suf[1] != 'p' || suf[2] != 'v' ||
        suf[3] != '1') {
        return -1;
    }
    /* 末尾の数字列 (1〜2 桁) とその前の '-' を探す。 */
    size_t i = len - 4;
    int digits = 0;
    int num = 0;
    int place = 1;
    while (i > 0 && name[i - 1] >= '0' && name[i - 1] <= '9' &&
           digits < 2) {
        num += (name[i - 1] - '0') * place;
        place *= 10;
        digits++;
        i--;
    }
    if (digits == 0 || i == 0 || name[i - 1] != '-') {
        return -1;
    }
    size_t plen = i - 1;
    if (plen == 0 || plen + 1 > cap) {
        return -1;
    }
    for (size_t k = 0; k < plen; k++) {
        if (!ve_is_prefix_char(name[k])) {
            return -1;
        }
        prefix_out[k] = name[k];
    }
    prefix_out[plen] = '\0';
    if (num_out != NULL) {
        *num_out = num;
    }
    return 0;
}

int videdit_make_name(const char *prefix, int num, char *out,
                      size_t cap) {
    if (prefix == NULL || out == NULL || num < 1 || num > 99) {
        return -1;
    }
    size_t p = 0;
    while (prefix[p] != '\0') {
        if (!ve_is_prefix_char(prefix[p])) {
            return -1;
        }
        p++;
    }
    if (p == 0 || p + 8 > cap) {
        return -1;
    }
    size_t o = 0;
    for (size_t k = 0; k < p; k++) {
        out[o++] = prefix[k];
    }
    out[o++] = '-';
    out[o++] = (char)('0' + num / 10);
    out[o++] = (char)('0' + num % 10);
    out[o++] = '.';
    out[o++] = 'p';
    out[o++] = 'v';
    out[o++] = '1';
    out[o] = '\0';
    return 0;
}

static void ve_wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void ve_wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* raw (raw_len バイト) を圧縮して PV1 フレームにする。 */
static int ve_pack(uint16_t width, uint16_t height, uint8_t type,
                   const uint8_t *raw, size_t raw_len,
                   const uint8_t *audio, size_t audio_len,
                   uint8_t *out, size_t out_cap) {
    if (width == 0 || height == 0 ||
        width > PV1_MAX_WIDTH || height > PV1_MAX_HEIGHT) {
        return -1;
    }
    if (audio_len > PV1_AUDIO_MAX_SAMPLES) {
        return -1;
    }
    if (out == NULL || out_cap < PV1_HEADER_LEN + audio_len) {
        return -1;
    }
    int comp = deflate_compress_fixed(
        raw, raw_len, out + PV1_HEADER_LEN,
        out_cap - PV1_HEADER_LEN - audio_len);
    if (comp < 0) {
        return -1;
    }
    out[0] = 'P';
    out[1] = 'R';
    out[2] = 'V';
    out[3] = '1';
    ve_wr16(out + 4, width);
    ve_wr16(out + 6, height);
    out[8] = type;
    out[9] = 0;
    ve_wr32(out + 10, (uint32_t)raw_len);
    ve_wr32(out + 14, (uint32_t)comp);
    size_t total = PV1_HEADER_LEN + (size_t)comp;
    for (size_t i = 0; i < audio_len; i++) {
        out[total + i] = audio[i];
    }
    return (int)(total + audio_len);
}

int videdit_encode_key(const uint16_t *pixels, uint16_t width,
                       uint16_t height, const uint8_t *audio,
                       size_t audio_len, uint8_t *raw,
                       size_t raw_cap, uint8_t *out,
                       size_t out_cap) {
    size_t need = (size_t)width * (size_t)height;
    if (pixels == NULL || raw == NULL || raw_cap < need * 2) {
        return -1;
    }
    for (size_t i = 0; i < need; i++) {
        ve_wr16(raw + i * 2, pixels[i]);
    }
    return ve_pack(width, height, PV1_TYPE_KEY, raw, need * 2,
                   audio, audio_len, out, out_cap);
}

int videdit_encode_diff(const uint16_t *prev,
                        const uint16_t *pixels, uint16_t width,
                        uint16_t height, const uint8_t *audio,
                        size_t audio_len, uint8_t *raw,
                        size_t raw_cap, uint8_t *out,
                        size_t out_cap) {
    size_t need = (size_t)width * (size_t)height;
    if (prev == NULL || pixels == NULL || raw == NULL) {
        return -1;
    }
    /* 差分操作列: {u16 skip, u16 count, 画素列} の繰り返し。
     * skip が 0xFFFF にならないよう、長い無変化区間は
     * count 0 の操作で分割する。 */
    size_t o = 0;
    size_t pos = 0; /* 受け手の現在位置 */
    size_t i = 0;
    while (i < need) {
        if (prev[i] == pixels[i]) {
            i++;
            continue;
        }
        size_t start = i;
        while (i < need && prev[i] != pixels[i]) {
            i++;
        }
        size_t skip = start - pos;
        size_t j = start;
        while (j < i) {
            size_t take = i - j;
            if (take > 65535) {
                take = 65535;
            }
            /* skip が大きすぎる場合は分割して進める。 */
            while (skip >= 0xFFFF) {
                if (o + 4 > raw_cap) {
                    return -1;
                }
                ve_wr16(raw + o, 0xFFFE);
                ve_wr16(raw + o + 2, 0);
                o += 4;
                pos += 0xFFFE;
                skip -= 0xFFFE;
            }
            if (o + 4 + take * 2 > raw_cap) {
                return -1;
            }
            ve_wr16(raw + o, (uint16_t)skip);
            ve_wr16(raw + o + 2, (uint16_t)take);
            o += 4;
            skip = 0;
            for (size_t k = 0; k < take; k++) {
                ve_wr16(raw + o, pixels[j + k]);
                o += 2;
            }
            j += take;
            pos = j;
        }
    }
    if (o + 2 > raw_cap) {
        return -1;
    }
    ve_wr16(raw + o, 0xFFFF);
    o += 2;
    return ve_pack(width, height, PV1_TYPE_DIFF, raw, o, audio,
                   audio_len, out, out_cap);
}

int videdit_seg_frames(const videdit_seg *seg) {
    if (seg == NULL || seg->start < 0 || seg->end < seg->start) {
        return 0;
    }
    return seg->end - seg->start + 1;
}

int videdit_timeline_frames(const videdit_seg *segs, int count) {
    int total = 0;
    for (int i = 0; i < count; i++) {
        total += videdit_seg_frames(&segs[i]);
    }
    return total;
}

int videdit_timeline_locate(const videdit_seg *segs, int count,
                            int out_frame, int *offset_out) {
    if (out_frame < 0) {
        return -1;
    }
    int base = 0;
    for (int i = 0; i < count; i++) {
        int frames = videdit_seg_frames(&segs[i]);
        if (out_frame < base + frames) {
            if (offset_out != NULL) {
                *offset_out = out_frame - base;
            }
            return i;
        }
        base += frames;
    }
    return -1;
}

int videdit_seg_clamp(videdit_seg *seg, int clip_frames) {
    if (seg == NULL || clip_frames <= 0) {
        return -1;
    }
    if (seg->start < 0) {
        seg->start = 0;
    }
    if (seg->end >= clip_frames) {
        seg->end = clip_frames - 1;
    }
    if (seg->start > seg->end) {
        return -1;
    }
    return 0;
}

uint32_t videdit_rgb565_to_rgb(uint16_t px) {
    uint32_t r = (px >> 11) & 0x1F;
    uint32_t g = (px >> 5) & 0x3F;
    uint32_t b = px & 0x1F;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

uint16_t videdit_rgb_to_rgb565(uint32_t rgb) {
    uint32_t r = (rgb >> 16) & 0xFF;
    uint32_t g = (rgb >> 8) & 0xFF;
    uint32_t b = rgb & 0xFF;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) |
                      (b >> 3));
}
