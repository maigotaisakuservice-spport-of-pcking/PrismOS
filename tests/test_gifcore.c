/* gifcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "gifcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static uint8_t gif_buf[256 * 1024];
static uint8_t frames_in[8 * 160 * 100];
static uint8_t frames_out[8 * 160 * 100];

int main(void) {
    /* パレットと量子化。 */
    uint8_t palette[768];
    gif_palette332(palette);
    check(palette[0] == 0 && palette[1] == 0 &&
              palette[2] == 0,
          "palette black");
    check(palette[255 * 3] == 255 &&
              palette[255 * 3 + 1] == 255 &&
              palette[255 * 3 + 2] == 255,
          "palette white");
    uint8_t rgb[6] = {255, 0, 0, 0, 128, 255};
    uint8_t idx[2];
    gif_quantize332(rgb, 2, idx);
    check(idx[0] == (7 << 5), "quantize red");
    check(idx[1] == ((4 << 2) | 3), "quantize teal-ish");
    uint8_t back[6];
    gif_indexed_to_rgb(idx, palette, 2, back);
    check(back[0] == 255 && back[1] == 0 && back[2] == 0,
          "indexed to rgb red");

    /* 小さいアニメーションの往復。 */
    int w = 16, h = 12, nf = 3;
    for (int f = 0; f < nf; f++) {
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                frames_in[f * w * h + y * w + x] =
                    (uint8_t)((x + f * 3) * 8 + y * 4);
            }
        }
    }
    int n = gif_encode(gif_buf, sizeof(gif_buf), w, h,
                       frames_in, nf, 25);
    check(n > 0, "encode small");
    check(memcmp(gif_buf, "GIF89a", 6) == 0, "gif header");
    check(gif_buf[n - 1] == 0x3B, "gif trailer");
    check(memcmp(gif_buf + 13 + 768 + 3, "NETSCAPE2.0", 11) ==
              0,
          "loop extension");
    int delays[8];
    uint8_t pal_out[768];
    int ow = 0, oh = 0;
    int got = gif_decode(gif_buf, (size_t)n, frames_out, 8,
                         160 * 100, pal_out, delays, &ow, &oh);
    check(got == nf, "decode frame count");
    check(ow == w && oh == h, "decode size");
    check(delays[0] == 25 && delays[2] == 25, "decode delay");
    int same = 1;
    for (int f = 0; f < nf; f++) {
        if (memcmp(frames_out + f * 160 * 100,
                   frames_in + f * w * h, (size_t)w * h) != 0) {
            same = 0;
        }
    }
    check(same, "roundtrip pixels exact");
    check(memcmp(pal_out, palette, 768) == 0,
          "roundtrip palette");

    /* 疑似乱数で辞書成長とリセットを踏む往復。 */
    w = 128;
    h = 96;
    nf = 2;
    uint32_t rng = 12345;
    for (int i = 0; i < nf * w * h; i++) {
        rng = rng * 1103515245u + 12345u;
        frames_in[i] = (uint8_t)(rng >> 16);
    }
    n = gif_encode(gif_buf, sizeof(gif_buf), w, h, frames_in,
                   nf, 10);
    check(n > 0, "encode random");
    got = gif_decode(gif_buf, (size_t)n, frames_out, 8,
                     160 * 100, NULL, NULL, &ow, &oh);
    check(got == nf && ow == w && oh == h, "decode random");
    same = 1;
    for (int f = 0; f < nf; f++) {
        if (memcmp(frames_out + f * 160 * 100,
                   frames_in + f * w * h, (size_t)w * h) != 0) {
            same = 0;
        }
    }
    check(same, "random roundtrip exact");

    /* 一様フレームは小さく圧縮される。 */
    memset(frames_in, 42, 64 * 64);
    n = gif_encode(gif_buf, sizeof(gif_buf), 64, 64,
                   frames_in, 1, 50);
    check(n > 0 && n < 1000, "uniform compresses");
    got = gif_decode(gif_buf, (size_t)n, frames_out, 8,
                     160 * 100, NULL, NULL, &ow, &oh);
    check(got == 1 && frames_out[0] == 42 &&
              frames_out[64 * 64 - 1] == 42,
          "uniform roundtrip");

    /* 壊れた入力は拒否。 */
    check(gif_decode((const uint8_t *)"NOTGIF....", 10,
                     frames_out, 8, 160 * 100, NULL, NULL,
                     &ow, &oh) == -1,
          "reject bad header");
    n = gif_encode(gif_buf, sizeof(gif_buf), 16, 12,
                   frames_in, 1, 10);
    check(gif_decode(gif_buf, (size_t)n / 2, frames_out, 8,
                     160 * 100, NULL, NULL, &ow, &oh) == -1,
          "reject truncated");
    check(gif_encode(gif_buf, 100, 64, 64, frames_in, 1,
                     10) == -1,
          "encode small buffer refused");
    check(gif_encode(gif_buf, sizeof(gif_buf), 0, 64,
                     frames_in, 1, 10) == -1,
          "encode zero width refused");

    printf("test_gifcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
