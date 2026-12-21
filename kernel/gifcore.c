/* PrismOS — GIF アニメーションの純粋ロジック
 * (110 本プログラム第 48 弾)。LZW 符号化/復号は
 * GIF89a 仕様どおりの自前実装。 */
#include "gifcore.h"

void gif_palette332(uint8_t *palette) {
    for (int i = 0; i < 256; i++) {
        int r = (i >> 5) & 7;
        int g = (i >> 2) & 7;
        int b = i & 3;
        palette[i * 3] = (uint8_t)(r * 255 / 7);
        palette[i * 3 + 1] = (uint8_t)(g * 255 / 7);
        palette[i * 3 + 2] = (uint8_t)(b * 255 / 3);
    }
}

void gif_quantize332(const uint8_t *rgb, size_t pixels,
                     uint8_t *indexed) {
    for (size_t i = 0; i < pixels; i++) {
        indexed[i] = (uint8_t)(((rgb[i * 3] >> 5) << 5) |
                               ((rgb[i * 3 + 1] >> 5) << 2) |
                               (rgb[i * 3 + 2] >> 6));
    }
}

void gif_indexed_to_rgb(const uint8_t *indexed,
                        const uint8_t *palette, size_t pixels,
                        uint8_t *rgb) {
    for (size_t i = 0; i < pixels; i++) {
        const uint8_t *p = palette + (size_t)indexed[i] * 3u;
        rgb[i * 3] = p[0];
        rgb[i * 3 + 1] = p[1];
        rgb[i * 3 + 2] = p[2];
    }
}

/* ---- LZW 符号化 ---- */
/* 辞書: (接頭辞コード, 次の画素) -> コード。開放番地法。 */
#define GIF_DICT_SIZE 8192
static int16_t gif_dict_key_prefix[GIF_DICT_SIZE];
static uint8_t gif_dict_key_pixel[GIF_DICT_SIZE];
static int16_t gif_dict_code[GIF_DICT_SIZE];

static void gif_dict_reset(void) {
    for (int i = 0; i < GIF_DICT_SIZE; i++) {
        gif_dict_code[i] = -1;
    }
}

static int gif_dict_find(int prefix, int pixel) {
    uint32_t h = ((uint32_t)prefix * 257u + (uint32_t)pixel) &
                 (GIF_DICT_SIZE - 1);
    while (gif_dict_code[h] >= 0) {
        if (gif_dict_key_prefix[h] == prefix &&
            gif_dict_key_pixel[h] == (uint8_t)pixel) {
            return gif_dict_code[h];
        }
        h = (h + 1) & (GIF_DICT_SIZE - 1);
    }
    return -1;
}

static void gif_dict_add(int prefix, int pixel, int code) {
    uint32_t h = ((uint32_t)prefix * 257u + (uint32_t)pixel) &
                 (GIF_DICT_SIZE - 1);
    while (gif_dict_code[h] >= 0) {
        h = (h + 1) & (GIF_DICT_SIZE - 1);
    }
    gif_dict_key_prefix[h] = (int16_t)prefix;
    gif_dict_key_pixel[h] = (uint8_t)pixel;
    gif_dict_code[h] = (int16_t)code;
}

typedef struct {
    uint8_t *out;
    size_t cap;
    size_t pos;
    uint32_t bitbuf;
    int bitcnt;
    /* サブブロック組み立て用 */
    uint8_t block[255];
    int block_len;
    int err;
} gif_writer;

static void gif_put_byte(gif_writer *wr, uint8_t b) {
    if (wr->pos >= wr->cap) {
        wr->err = 1;
        return;
    }
    wr->out[wr->pos++] = b;
}

static void gif_flush_block(gif_writer *wr) {
    if (wr->block_len == 0) {
        return;
    }
    gif_put_byte(wr, (uint8_t)wr->block_len);
    for (int i = 0; i < wr->block_len; i++) {
        gif_put_byte(wr, wr->block[i]);
    }
    wr->block_len = 0;
}

static void gif_put_code(gif_writer *wr, int code, int size) {
    wr->bitbuf |= (uint32_t)code << wr->bitcnt;
    wr->bitcnt += size;
    while (wr->bitcnt >= 8) {
        wr->block[wr->block_len++] = (uint8_t)(wr->bitbuf & 0xFF);
        wr->bitbuf >>= 8;
        wr->bitcnt -= 8;
        if (wr->block_len == 255) {
            gif_flush_block(wr);
        }
    }
}

static void gif_lzw_encode(gif_writer *wr,
                           const uint8_t *pixels, size_t count) {
    const int clear = 256;
    const int eoi = 257;
    int next_code = 258;
    int code_size = 9;
    gif_dict_reset();
    gif_put_code(wr, clear, code_size);
    if (count == 0) {
        gif_put_code(wr, eoi, code_size);
    } else {
        int prefix = pixels[0];
        for (size_t i = 1; i < count; i++) {
            int pixel = pixels[i];
            int found = gif_dict_find(prefix, pixel);
            if (found >= 0) {
                prefix = found;
                continue;
            }
            gif_put_code(wr, prefix, code_size);
            if (next_code < 4096) {
                gif_dict_add(prefix, pixel, next_code);
                next_code++;
                if (next_code > (1 << code_size) &&
                    code_size < 12) {
                    code_size++;
                }
            } else {
                gif_put_code(wr, clear, code_size);
                gif_dict_reset();
                next_code = 258;
                code_size = 9;
            }
            prefix = pixel;
        }
        gif_put_code(wr, prefix, code_size);
        gif_put_code(wr, eoi, code_size);
    }
    if (wr->bitcnt > 0) {
        wr->block[wr->block_len++] = (uint8_t)(wr->bitbuf & 0xFF);
        wr->bitbuf = 0;
        wr->bitcnt = 0;
        if (wr->block_len == 255) {
            gif_flush_block(wr);
        }
    }
    gif_flush_block(wr);
    gif_put_byte(wr, 0); /* ブロック終端 */
}

static void gif_put_u16(gif_writer *wr, int v) {
    gif_put_byte(wr, (uint8_t)(v & 0xFF));
    gif_put_byte(wr, (uint8_t)((v >> 8) & 0xFF));
}

int gif_encode(uint8_t *out, size_t cap, int w, int h,
               const uint8_t *frames, int frame_count,
               int delay_cs) {
    if (out == NULL || frames == NULL || w <= 0 || h <= 0 ||
        w > 65535 || h > 65535 || frame_count <= 0) {
        return -1;
    }
    if (delay_cs < 0) delay_cs = 0;
    if (delay_cs > 65535) delay_cs = 65535;
    gif_writer wr;
    wr.out = out;
    wr.cap = cap;
    wr.pos = 0;
    wr.bitbuf = 0;
    wr.bitcnt = 0;
    wr.block_len = 0;
    wr.err = 0;
    static const char header[6] = {'G', 'I', 'F', '8', '9', 'a'};
    for (int i = 0; i < 6; i++) {
        gif_put_byte(&wr, (uint8_t)header[i]);
    }
    gif_put_u16(&wr, w);
    gif_put_u16(&wr, h);
    gif_put_byte(&wr, 0xF7); /* 全体パレット 256 色 */
    gif_put_byte(&wr, 0);    /* 背景色 */
    gif_put_byte(&wr, 0);    /* アスペクト比 */
    uint8_t palette[768];
    gif_palette332(palette);
    for (int i = 0; i < 768; i++) {
        gif_put_byte(&wr, palette[i]);
    }
    /* 無限ループ拡張。 */
    static const uint8_t loop_ext[] = {
        0x21, 0xFF, 0x0B, 'N', 'E', 'T', 'S', 'C', 'A', 'P',
        'E', '2', '.', '0', 0x03, 0x01, 0x00, 0x00, 0x00};
    for (size_t i = 0; i < sizeof(loop_ext); i++) {
        gif_put_byte(&wr, loop_ext[i]);
    }
    size_t frame_pixels = (size_t)w * (size_t)h;
    for (int f = 0; f < frame_count; f++) {
        /* グラフィック制御拡張 (遅延)。 */
        gif_put_byte(&wr, 0x21);
        gif_put_byte(&wr, 0xF9);
        gif_put_byte(&wr, 0x04);
        gif_put_byte(&wr, 0x00);
        gif_put_u16(&wr, delay_cs);
        gif_put_byte(&wr, 0x00);
        gif_put_byte(&wr, 0x00);
        /* 画像記述子。 */
        gif_put_byte(&wr, 0x2C);
        gif_put_u16(&wr, 0);
        gif_put_u16(&wr, 0);
        gif_put_u16(&wr, w);
        gif_put_u16(&wr, h);
        gif_put_byte(&wr, 0x00);
        gif_put_byte(&wr, 8); /* LZW 最小コード長 */
        gif_lzw_encode(&wr, frames + (size_t)f * frame_pixels,
                       frame_pixels);
        if (wr.err) {
            return -1;
        }
    }
    gif_put_byte(&wr, 0x3B); /* 終端 */
    if (wr.err) {
        return -1;
    }
    return (int)wr.pos;
}

/* ---- LZW 復号 ---- */
static int16_t gif_dec_prefix[4096];
static uint8_t gif_dec_suffix[4096];
static uint8_t gif_dec_stack[4096];

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t pos;
    uint32_t bitbuf;
    int bitcnt;
    int block_left;
    int err;
} gif_reader;

static int gif_get_byte(gif_reader *rd) {
    if (rd->pos >= rd->len) {
        rd->err = 1;
        return 0;
    }
    return rd->data[rd->pos++];
}

static int gif_get_u16(gif_reader *rd) {
    int lo = gif_get_byte(rd);
    int hi = gif_get_byte(rd);
    return lo | (hi << 8);
}

/* サブブロック列を読み飛ばす。 */
static void gif_skip_blocks(gif_reader *rd) {
    for (;;) {
        int n = gif_get_byte(rd);
        if (rd->err || n == 0) {
            return;
        }
        for (int i = 0; i < n; i++) {
            (void)gif_get_byte(rd);
        }
    }
}

static int gif_get_code(gif_reader *rd, int size) {
    while (rd->bitcnt < size) {
        if (rd->block_left == 0) {
            rd->block_left = gif_get_byte(rd);
            if (rd->err || rd->block_left == 0) {
                return -1;
            }
        }
        int b = gif_get_byte(rd);
        if (rd->err) {
            return -1;
        }
        rd->block_left--;
        rd->bitbuf |= (uint32_t)b << rd->bitcnt;
        rd->bitcnt += 8;
    }
    int code = (int)(rd->bitbuf & ((1u << size) - 1u));
    rd->bitbuf >>= size;
    rd->bitcnt -= size;
    return code;
}

/* 1 フレーム分の画素列を復号する。書いた画素数を返す。 */
static int gif_lzw_decode(gif_reader *rd, int min_code,
                          uint8_t *pixels, size_t want) {
    if (min_code < 2 || min_code > 8) {
        return -1;
    }
    int clear = 1 << min_code;
    int eoi = clear + 1;
    int next_code = eoi + 1;
    int code_size = min_code + 1;
    for (int i = 0; i < clear; i++) {
        gif_dec_prefix[i] = -1;
        gif_dec_suffix[i] = (uint8_t)i;
    }
    rd->bitbuf = 0;
    rd->bitcnt = 0;
    rd->block_left = 0;
    size_t written = 0;
    int prev = -1;
    int first_char = 0;
    for (;;) {
        int code = gif_get_code(rd, code_size);
        if (code < 0 || code == eoi) {
            break;
        }
        if (code == clear) {
            next_code = eoi + 1;
            code_size = min_code + 1;
            prev = -1;
            continue;
        }
        int in_code = code;
        int sp = 0;
        if (code > next_code) {
            return -1;
        }
        if (code == next_code) {
            if (prev < 0) {
                return -1;
            }
            gif_dec_stack[sp++] = (uint8_t)first_char;
            code = prev;
        }
        while (code >= clear) {
            if (sp >= 4096) {
                return -1;
            }
            gif_dec_stack[sp++] = gif_dec_suffix[code];
            code = gif_dec_prefix[code];
            if (code < 0) {
                return -1;
            }
        }
        first_char = gif_dec_suffix[code];
        gif_dec_stack[sp++] = (uint8_t)first_char;
        while (sp > 0) {
            if (written < want) {
                pixels[written] = gif_dec_stack[--sp];
            } else {
                sp--;
            }
            written++;
        }
        if (prev >= 0 && next_code < 4096) {
            gif_dec_prefix[next_code] = (int16_t)prev;
            gif_dec_suffix[next_code] = (uint8_t)first_char;
            next_code++;
            if (next_code >= (1 << code_size) &&
                code_size < 12) {
                code_size++;
            }
        }
        prev = in_code;
        if (written >= want) {
            /* 残りのサブブロックを読み飛ばす。 */
            if (rd->block_left > 0) {
                rd->pos += (size_t)rd->block_left;
                rd->block_left = 0;
            }
            gif_skip_blocks(rd);
            break;
        }
    }
    return (int)written;
}

int gif_decode(const uint8_t *data, size_t len,
               uint8_t *frames_out, int max_frames,
               size_t frame_cap, uint8_t *palette_out,
               int *delays_out, int *w_out, int *h_out) {
    if (data == NULL || frames_out == NULL || len < 13 ||
        max_frames <= 0) {
        return -1;
    }
    if (data[0] != 'G' || data[1] != 'I' || data[2] != 'F' ||
        data[3] != '8' || (data[4] != '7' && data[4] != '9') ||
        data[5] != 'a') {
        return -1;
    }
    gif_reader rd;
    rd.data = data;
    rd.len = len;
    rd.pos = 6;
    rd.bitbuf = 0;
    rd.bitcnt = 0;
    rd.block_left = 0;
    rd.err = 0;
    int w = gif_get_u16(&rd);
    int h = gif_get_u16(&rd);
    int packed = gif_get_byte(&rd);
    (void)gif_get_byte(&rd); /* 背景色 */
    (void)gif_get_byte(&rd); /* アスペクト比 */
    if (w <= 0 || h <= 0 || (size_t)w * (size_t)h > frame_cap) {
        return -1;
    }
    uint8_t palette[768];
    for (int i = 0; i < 768; i++) {
        palette[i] = 0;
    }
    if (packed & 0x80) {
        int colors = 1 << ((packed & 7) + 1);
        for (int i = 0; i < colors * 3; i++) {
            palette[i] = (uint8_t)gif_get_byte(&rd);
        }
        if (rd.err) {
            return -1;
        }
    }
    int frames = 0;
    int delay = 0;
    static uint8_t raw[256 * 256];
    if ((size_t)w * (size_t)h > sizeof(raw)) {
        return -1;
    }
    while (!rd.err && rd.pos < rd.len) {
        int marker = gif_get_byte(&rd);
        if (marker == 0x3B) {
            break;
        }
        if (marker == 0x21) {
            int label = gif_get_byte(&rd);
            if (label == 0xF9) {
                int n = gif_get_byte(&rd);
                if (n != 4) {
                    return -1;
                }
                (void)gif_get_byte(&rd); /* 処理方法等 */
                delay = gif_get_u16(&rd);
                (void)gif_get_byte(&rd); /* 透過色 */
                (void)gif_get_byte(&rd); /* 終端 */
            } else {
                gif_skip_blocks(&rd);
            }
            continue;
        }
        if (marker != 0x2C) {
            return -1;
        }
        (void)gif_get_u16(&rd); /* 左 */
        (void)gif_get_u16(&rd); /* 上 */
        int iw = gif_get_u16(&rd);
        int ih = gif_get_u16(&rd);
        int ipacked = gif_get_byte(&rd);
        if (iw != w || ih != h) {
            /* 部分画像は未対応 (全体フレームのみ)。 */
            return -1;
        }
        uint8_t local_palette[768];
        const uint8_t *use_palette = palette;
        if (ipacked & 0x80) {
            int colors = 1 << ((ipacked & 7) + 1);
            for (int i = 0; i < 768; i++) {
                local_palette[i] = 0;
            }
            for (int i = 0; i < colors * 3; i++) {
                local_palette[i] = (uint8_t)gif_get_byte(&rd);
            }
            use_palette = local_palette;
        }
        int min_code = gif_get_byte(&rd);
        if (rd.err) {
            return -1;
        }
        int got = gif_lzw_decode(&rd, min_code, raw,
                                 (size_t)w * (size_t)h);
        if (got != w * h) {
            return -1;
        }
        if (frames < max_frames) {
            uint8_t *dst = frames_out +
                           (size_t)frames * frame_cap;
            if (ipacked & 0x40) {
                /* インターレースの行順を戻す。 */
                static const int starts[4] = {0, 4, 2, 1};
                static const int steps[4] = {8, 8, 4, 2};
                int src_row = 0;
                for (int pass = 0; pass < 4; pass++) {
                    for (int y = starts[pass]; y < h;
                         y += steps[pass]) {
                        for (int x = 0; x < w; x++) {
                            dst[(size_t)y * (size_t)w + x] =
                                raw[(size_t)src_row *
                                        (size_t)w +
                                    x];
                        }
                        src_row++;
                    }
                }
            } else {
                for (int i = 0; i < w * h; i++) {
                    dst[i] = raw[i];
                }
            }
            if (palette_out != NULL && frames == 0) {
                for (int i = 0; i < 768; i++) {
                    palette_out[i] = use_palette[i];
                }
            }
            if (delays_out != NULL) {
                delays_out[frames] = delay;
            }
            frames++;
        }
        delay = 0;
    }
    if (frames == 0) {
        return -1;
    }
    if (w_out != NULL) *w_out = w;
    if (h_out != NULL) *h_out = h;
    return frames;
}
