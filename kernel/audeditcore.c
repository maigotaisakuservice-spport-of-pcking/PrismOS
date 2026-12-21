/* PrismOS — 音声編集の純粋ロジック (audeditcore.h 参照)。 */
#include "audeditcore.h"

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static int tag_eq(const uint8_t *p, const char *tag) {
    return p[0] == (uint8_t)tag[0] && p[1] == (uint8_t)tag[1] &&
           p[2] == (uint8_t)tag[2] && p[3] == (uint8_t)tag[3];
}

int audedit_parse(const uint8_t *data, size_t len,
                  audedit_info *out) {
    if (data == NULL || out == NULL || len < 44) {
        return -5;
    }
    if (!tag_eq(data, "RIFF") || !tag_eq(data + 8, "WAVE")) {
        return -1;
    }
    int have_fmt = 0;
    int have_data = 0;
    audedit_info info;
    info.channels = 0;
    info.bits = 0;
    info.sample_rate = 0;
    info.frames = 0;
    info.data_off = 0;
    size_t data_bytes = 0;
    size_t pos = 12;
    while (pos + 8 <= len) {
        uint32_t chunk = rd32(data + pos + 4);
        size_t body = pos + 8;
        if (body + chunk > len) {
            return -5;
        }
        if (tag_eq(data + pos, "fmt ")) {
            if (chunk < 16) {
                return -5;
            }
            uint16_t format = rd16(data + body);
            if (format != 1) {
                return -2;
            }
            info.channels = rd16(data + body + 2);
            info.sample_rate = rd32(data + body + 4);
            info.bits = rd16(data + body + 14);
            have_fmt = 1;
        } else if (tag_eq(data + pos, "data")) {
            info.data_off = body;
            data_bytes = chunk;
            have_data = 1;
        }
        /* チャンクは偶数境界に揃う。 */
        pos = body + chunk + (chunk & 1);
    }
    if (!have_fmt || !have_data) {
        return -5;
    }
    if ((info.channels != 1 && info.channels != 2) ||
        (info.bits != 8 && info.bits != 16)) {
        return -3;
    }
    if (info.sample_rate < AUDEDIT_RATE_MIN ||
        info.sample_rate > AUDEDIT_RATE_MAX) {
        return -4;
    }
    uint32_t frame_bytes =
        (uint32_t)info.channels * (info.bits / 8);
    info.frames = (uint32_t)(data_bytes / frame_bytes);
    if (info.frames == 0) {
        return -5;
    }
    *out = info;
    return 0;
}

int16_t audedit_frame_mono(const uint8_t *data,
                           const audedit_info *info,
                           uint32_t frame) {
    if (data == NULL || info == NULL || frame >= info->frames) {
        return 0;
    }
    const uint8_t *p = data + info->data_off +
                       (size_t)frame * info->channels *
                           (info->bits / 8);
    int32_t sum = 0;
    for (int ch = 0; ch < info->channels; ch++) {
        if (info->bits == 8) {
            sum += ((int32_t)p[ch] - 128) << 8;
        } else {
            sum += (int16_t)rd16(p + ch * 2);
        }
    }
    return (int16_t)(sum / info->channels);
}

int16_t audedit_process(int16_t v, int volume_pct,
                        int fade_in_pos, int fade_in_len,
                        int fade_out_pos, int fade_out_len) {
    if (volume_pct < 0) {
        volume_pct = 0;
    }
    if (volume_pct > 200) {
        volume_pct = 200;
    }
    int32_t x = (int32_t)v * volume_pct / 100;
    if (fade_in_len > 0) {
        int pos = fade_in_pos;
        if (pos < 0) {
            pos = 0;
        }
        if (pos < fade_in_len) {
            x = x * pos / fade_in_len;
        }
    }
    if (fade_out_len > 0) {
        int pos = fade_out_pos;
        if (pos < 0) {
            pos = 0;
        }
        if (pos < fade_out_len) {
            x = x * pos / fade_out_len;
        }
    }
    if (x > 32767) {
        x = 32767;
    }
    if (x < -32767) {
        x = -32767;
    }
    return (int16_t)x;
}

int audedit_fade_len(int seg_frames, uint32_t sample_rate) {
    int quarter = (int)(sample_rate / 4);
    if (quarter < 1) {
        quarter = 1;
    }
    return seg_frames < quarter ? seg_frames : quarter;
}

uint8_t audedit_to_u8(int16_t v) {
    int x = ((int)v >> 8) + 128;
    if (x < 0) {
        x = 0;
    }
    if (x > 255) {
        x = 255;
    }
    return (uint8_t)x;
}

int audedit_header8(uint8_t *out, size_t cap,
                    uint32_t sample_rate, uint32_t frames) {
    if (out == NULL || cap < 44) {
        return -1;
    }
    out[0] = 'R'; out[1] = 'I'; out[2] = 'F'; out[3] = 'F';
    wr32(out + 4, 36 + frames);
    out[8] = 'W'; out[9] = 'A'; out[10] = 'V'; out[11] = 'E';
    out[12] = 'f'; out[13] = 'm'; out[14] = 't'; out[15] = ' ';
    wr32(out + 16, 16);
    wr16(out + 20, 1); /* PCM */
    wr16(out + 22, 1); /* mono */
    wr32(out + 24, sample_rate);
    wr32(out + 28, sample_rate); /* byte rate */
    wr16(out + 32, 1);           /* block align */
    wr16(out + 34, 8);           /* bits */
    out[36] = 'd'; out[37] = 'a'; out[38] = 't'; out[39] = 'a';
    wr32(out + 40, frames);
    return 0;
}

void audedit_wave_peak(const int16_t *samples, int start,
                       int end, int16_t *out_min,
                       int16_t *out_max) {
    int16_t mn = 0;
    int16_t mx = 0;
    if (samples != NULL && end > start) {
        mn = samples[start];
        mx = samples[start];
        for (int i = start + 1; i < end; i++) {
            if (samples[i] < mn) {
                mn = samples[i];
            }
            if (samples[i] > mx) {
                mx = samples[i];
            }
        }
    }
    if (out_min != NULL) {
        *out_min = mn;
    }
    if (out_max != NULL) {
        *out_max = mx;
    }
}

int audedit_timeline_frames(const audedit_seg *segs, int count) {
    int total = 0;
    for (int i = 0; i < count; i++) {
        if (segs[i].end >= segs[i].start) {
            total += segs[i].end - segs[i].start + 1;
        }
    }
    return total;
}
