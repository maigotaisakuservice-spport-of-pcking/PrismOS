/* videditcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "videditcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

#define W 64
#define H 48
static uint16_t px_a[W * H];
static uint16_t px_b[W * H];
static uint16_t px_out[W * H];
static uint8_t raw[W * H * 2 + 8192];
static uint8_t frame[65536];

int main(void) {
    char prefix[24];
    int num = -1;
    check(videdit_parse_name("vid-01.pv1", prefix,
                             sizeof(prefix), &num) == 0 &&
              strcmp(prefix, "vid") == 0 && num == 1,
          "parse vid-01");
    check(videdit_parse_name("edit-24.pv1", prefix,
                             sizeof(prefix), &num) == 0 &&
              strcmp(prefix, "edit") == 0 && num == 24,
          "parse edit-24");
    check(videdit_parse_name("rec-3.pv1", prefix,
                             sizeof(prefix), &num) == 0 &&
              num == 3,
          "parse 1 digit");
    check(videdit_parse_name("vid-01.bmp", prefix,
                             sizeof(prefix), &num) != 0,
          "reject bmp");
    check(videdit_parse_name("vid01.pv1", prefix,
                             sizeof(prefix), &num) != 0,
          "reject no dash");
    check(videdit_parse_name("vid-123.pv1", prefix,
                             sizeof(prefix), &num) != 0,
          "reject 3 digits");
    check(videdit_parse_name("-01.pv1", prefix,
                             sizeof(prefix), &num) != 0,
          "reject empty prefix");
    check(videdit_parse_name("a b-01.pv1", prefix,
                             sizeof(prefix), &num) != 0,
          "reject space in prefix");
    char name[32];
    check(videdit_make_name("edit", 7, name, sizeof(name)) == 0 &&
              strcmp(name, "edit-07.pv1") == 0,
          "make name");
    check(videdit_make_name("edit", 0, name, sizeof(name)) != 0,
          "make name rejects 0");
    check(videdit_make_name("edit", 100, name, sizeof(name)) != 0,
          "make name rejects 100");

    /* キーフレームの往復 (音声つき)。 */
    for (int i = 0; i < W * H; i++) {
        px_a[i] = (uint16_t)((i / W) * 32 + (i % W));
    }
    uint8_t audio[2000];
    for (int i = 0; i < 2000; i++) {
        audio[i] = (uint8_t)(128 + (i % 64) - 32);
    }
    int n = videdit_encode_key(px_a, W, H, audio, sizeof(audio),
                               raw, sizeof(raw), frame,
                               sizeof(frame));
    check(n > PV1_HEADER_LEN, "encode key");
    pv1_header hdr;
    check(pv1_parse_header(frame, (size_t)n, &hdr) == 0 &&
              hdr.width == W && hdr.height == H &&
              hdr.type == PV1_TYPE_KEY,
          "key header");
    check(pv1_audio_len(frame, (size_t)n) == 2000,
          "key audio len");
    check(memcmp(pv1_audio_data(frame, (size_t)n), audio,
                 sizeof(audio)) == 0,
          "key audio bytes");
    memset(px_out, 0, sizeof(px_out));
    uint16_t ow = 0, oh = 0;
    check(pv1_decode_key(frame, (size_t)n, px_out, W * H, &ow,
                         &oh) == 0 &&
              ow == W && oh == H &&
              memcmp(px_out, px_a, sizeof(px_a)) == 0,
          "decode key roundtrip");

    /* 差分フレームの往復: 一部だけ変える。 */
    memcpy(px_b, px_a, sizeof(px_a));
    for (int y = 10; y < 20; y++) {
        for (int x = 5; x < 30; x++) {
            px_b[y * W + x] = 0xF800;
        }
    }
    n = videdit_encode_diff(px_a, px_b, W, H, NULL, 0, raw,
                            sizeof(raw), frame, sizeof(frame));
    check(n > PV1_HEADER_LEN, "encode diff");
    check(pv1_parse_header(frame, (size_t)n, &hdr) == 0 &&
              hdr.type == PV1_TYPE_DIFF,
          "diff header");
    memcpy(px_out, px_a, sizeof(px_a));
    check(pv1_decode_diff(frame, (size_t)n, px_out, W * H, raw,
                          sizeof(raw), &ow, &oh) == 0 &&
              memcmp(px_out, px_b, sizeof(px_b)) == 0,
          "decode diff roundtrip");

    /* 無変化の差分も往復する。 */
    n = videdit_encode_diff(px_a, px_a, W, H, NULL, 0, raw,
                            sizeof(raw), frame, sizeof(frame));
    check(n > 0, "encode empty diff");
    memcpy(px_out, px_a, sizeof(px_a));
    check(pv1_decode_diff(frame, (size_t)n, px_out, W * H, raw,
                          sizeof(raw), NULL, NULL) == 0 &&
              memcmp(px_out, px_a, sizeof(px_a)) == 0,
          "empty diff roundtrip");

    /* 全画素変化の差分。 */
    for (int i = 0; i < W * H; i++) {
        px_b[i] = (uint16_t)(0xFFFF - px_a[i]);
    }
    n = videdit_encode_diff(px_a, px_b, W, H, NULL, 0, raw,
                            sizeof(raw), frame, sizeof(frame));
    check(n > 0, "encode full diff");
    memcpy(px_out, px_a, sizeof(px_a));
    check(pv1_decode_diff(frame, (size_t)n, px_out, W * H, raw,
                          sizeof(raw), NULL, NULL) == 0 &&
              memcmp(px_out, px_b, sizeof(px_b)) == 0,
          "full diff roundtrip");

    /* 上限と拒否。 */
    check(videdit_encode_key(px_a, 0, H, NULL, 0, raw,
                             sizeof(raw), frame,
                             sizeof(frame)) < 0,
          "reject zero width");
    check(videdit_encode_key(px_a, W, H, audio, 4097, raw,
                             sizeof(raw), frame,
                             sizeof(frame)) < 0,
          "reject long audio");
    check(videdit_encode_key(px_a, W, H, NULL, 0, raw, 16,
                             frame, sizeof(frame)) < 0,
          "reject small raw");
    check(videdit_encode_key(px_a, W, H, NULL, 0, raw,
                             sizeof(raw), frame, 32) < 0,
          "reject small out");

    /* 320x240 の単色キーフレームは 16KB に収まる。 */
    static uint16_t big[320 * 240];
    static uint8_t bigraw[320 * 240 * 2 + 8192];
    for (int i = 0; i < 320 * 240; i++) {
        big[i] = 0x1234;
    }
    n = videdit_encode_key(big, 320, 240, audio, sizeof(audio),
                           bigraw, sizeof(bigraw), frame,
                           sizeof(frame));
    check(n > 0 && n < 16384, "solid 320x240 key fits 16KB");

    /* タイムライン計算。 */
    videdit_seg segs[3] = {{0, 2, 5}, {1, 0, 3}, {0, 10, 10}};
    check(videdit_seg_frames(&segs[0]) == 4, "seg frames");
    check(videdit_timeline_frames(segs, 3) == 9,
          "timeline frames");
    int off = -1;
    check(videdit_timeline_locate(segs, 3, 0, &off) == 0 &&
              off == 0,
          "locate first");
    check(videdit_timeline_locate(segs, 3, 4, &off) == 1 &&
              off == 0,
          "locate second seg");
    check(videdit_timeline_locate(segs, 3, 8, &off) == 2 &&
              off == 0,
          "locate last");
    check(videdit_timeline_locate(segs, 3, 9, &off) == -1,
          "locate out of range");
    videdit_seg seg = {0, -3, 99};
    check(videdit_seg_clamp(&seg, 24) == 0 && seg.start == 0 &&
              seg.end == 23,
          "seg clamp");
    seg.start = 30;
    seg.end = 40;
    check(videdit_seg_clamp(&seg, 24) != 0,
          "seg clamp rejects outside");

    /* 色変換。 */
    check(videdit_rgb565_to_rgb(0xF800) == 0xFF0000, "red565");
    check(videdit_rgb565_to_rgb(0x07E0) == 0x00FF00, "green565");
    check(videdit_rgb565_to_rgb(0x001F) == 0x0000FF, "blue565");
    check(videdit_rgb_to_rgb565(0xFF0000) == 0xF800, "red to 565");
    check(videdit_rgb_to_rgb565(0xFFFFFF) == 0xFFFF,
          "white to 565");

    printf("test_videditcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
