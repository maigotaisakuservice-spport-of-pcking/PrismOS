/* audeditcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "audeditcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

/* fmt + data だけの WAV を組み立てる。戻り値は全体の長さ。 */
static size_t make_wav(uint8_t *buf, uint16_t format,
                       uint16_t channels, uint32_t rate,
                       uint16_t bits, const uint8_t *data,
                       uint32_t data_bytes) {
    memcpy(buf, "RIFF", 4);
    put32(buf + 4, 36 + data_bytes);
    memcpy(buf + 8, "WAVE", 4);
    memcpy(buf + 12, "fmt ", 4);
    put32(buf + 16, 16);
    put16(buf + 20, format);
    put16(buf + 22, channels);
    put32(buf + 24, rate);
    put32(buf + 28, rate * channels * (bits / 8));
    put16(buf + 32, (uint16_t)(channels * (bits / 8)));
    put16(buf + 34, bits);
    memcpy(buf + 36, "data", 4);
    put32(buf + 40, data_bytes);
    memcpy(buf + 44, data, data_bytes);
    return 44 + data_bytes;
}

int main(void) {
    static uint8_t buf[4096];
    audedit_info info;

    /* 8 ビットモノラル。 */
    const uint8_t s8[] = {128, 255, 0, 64};
    size_t n = make_wav(buf, 1, 1, 8000, 8, s8, sizeof(s8));
    check(audedit_parse(buf, n, &info) == 0, "parse 8bit mono");
    check(info.channels == 1 && info.bits == 8 &&
              info.sample_rate == 8000 && info.frames == 4,
          "8bit info");
    check(audedit_frame_mono(buf, &info, 0) == 0, "8bit center");
    check(audedit_frame_mono(buf, &info, 1) ==
              (int16_t)((255 - 128) << 8),
          "8bit max");
    check(audedit_frame_mono(buf, &info, 2) ==
              (int16_t)-32768,
          "8bit min");
    check(audedit_frame_mono(buf, &info, 9) == 0,
          "out of range frame");

    /* 16 ビットステレオ (左右平均)。 */
    uint8_t s16[16];
    put16(s16 + 0, (uint16_t)1000);
    put16(s16 + 2, (uint16_t)(uint16_t)-1000);
    put16(s16 + 4, (uint16_t)2000);
    put16(s16 + 6, (uint16_t)4000);
    put16(s16 + 8, (uint16_t)-32768);
    put16(s16 + 10, (uint16_t)-32768);
    put16(s16 + 12, (uint16_t)32767);
    put16(s16 + 14, (uint16_t)32767);
    n = make_wav(buf, 1, 2, 44100, 16, s16, sizeof(s16));
    check(audedit_parse(buf, n, &info) == 0,
          "parse 16bit stereo");
    check(info.frames == 4 && info.sample_rate == 44100,
          "16bit info");
    check(audedit_frame_mono(buf, &info, 0) == 0,
          "stereo cancel");
    check(audedit_frame_mono(buf, &info, 1) == 3000,
          "stereo average");
    check(audedit_frame_mono(buf, &info, 2) == -32768,
          "stereo min");
    check(audedit_frame_mono(buf, &info, 3) == 32767,
          "stereo max");

    /* 非対応形式の拒否理由。 */
    n = make_wav(buf, 3, 1, 8000, 8, s8, sizeof(s8));
    check(audedit_parse(buf, n, &info) == -2, "reject non-PCM");
    n = make_wav(buf, 1, 4, 8000, 8, s8, sizeof(s8));
    check(audedit_parse(buf, n, &info) == -3,
          "reject 4 channels");
    n = make_wav(buf, 1, 1, 8000, 24, s8, sizeof(s8));
    check(audedit_parse(buf, n, &info) == -3, "reject 24bit");
    n = make_wav(buf, 1, 1, 96000, 8, s8, sizeof(s8));
    check(audedit_parse(buf, n, &info) == -4, "reject 96kHz");
    n = make_wav(buf, 1, 1, 8000, 8, s8, sizeof(s8));
    buf[0] = 'X';
    check(audedit_parse(buf, n, &info) == -1, "reject non-RIFF");
    n = make_wav(buf, 1, 1, 8000, 8, s8, sizeof(s8));
    check(audedit_parse(buf, n - 2, &info) == -5,
          "reject truncated");
    check(audedit_parse(buf, 10, &info) == -5, "reject tiny");

    /* 余分なチャンク (LIST) があっても読める。 */
    {
        static uint8_t buf2[4096];
        size_t base = make_wav(buf2, 1, 1, 8000, 8, s8,
                               sizeof(s8));
        /* data の前に 8 バイトの LIST を差し込む。 */
        memmove(buf2 + 44, buf2 + 36, base - 36);
        memcpy(buf2 + 36, "LIST", 4);
        put32(buf2 + 40, 0);
        check(audedit_parse(buf2, base + 8, &info) == 0 &&
                  info.frames == 4 &&
                  audedit_frame_mono(buf2, &info, 1) ==
                      (int16_t)((255 - 128) << 8),
              "extra chunk skipped");
    }

    /* 音量とフェード。 */
    check(audedit_process(10000, 100, 0, 0, 0, 0) == 10000,
          "volume 100");
    check(audedit_process(10000, 50, 0, 0, 0, 0) == 5000,
          "volume 50");
    check(audedit_process(-10001, 50, 0, 0, 0, 0) == -5000,
          "volume truncates toward zero");
    check(audedit_process(30000, 200, 0, 0, 0, 0) == 32767,
          "volume clamp high");
    check(audedit_process(-30000, 200, 0, 0, 0, 0) == -32767,
          "volume clamp low");
    check(audedit_process(10000, 100, 0, 100, 0, 0) == 0,
          "fade in start silent");
    check(audedit_process(10000, 100, 50, 100, 0, 0) == 5000,
          "fade in middle");
    check(audedit_process(10000, 100, 100, 100, 0, 0) == 10000,
          "fade in done");
    check(audedit_process(10000, 100, 0, 0, 0, 100) == 0,
          "fade out end silent");
    check(audedit_process(10000, 100, 0, 0, 25, 100) == 2500,
          "fade out near end");
    check(audedit_process(10000, 50, 50, 100, 50, 100) == 1250,
          "volume and both fades");
    check(audedit_fade_len(800, 8000) == 800,
          "fade len short segment");
    check(audedit_fade_len(8000, 8000) == 2000,
          "fade len quarter second");

    /* 8 ビット変換とヘッダ往復。 */
    check(audedit_to_u8(0) == 128, "to u8 center");
    check(audedit_to_u8(32767) == 255, "to u8 max");
    check(audedit_to_u8(-32768) == 0, "to u8 min");
    check(audedit_to_u8((int16_t)((200 - 128) << 8)) == 200,
          "to u8 roundtrip");
    {
        uint8_t out[44 + 4];
        check(audedit_header8(out, sizeof(out), 8000, 4) == 0,
              "header8");
        out[44] = 128; out[45] = 200; out[46] = 10;
        out[47] = 255;
        check(audedit_parse(out, sizeof(out), &info) == 0 &&
                  info.channels == 1 && info.bits == 8 &&
                  info.frames == 4,
              "exported wav parses");
        check(audedit_header8(out, 10, 8000, 4) == -1,
              "header8 small cap");
    }

    /* 波形ピークとタイムライン。 */
    {
        const int16_t s[] = {0, 100, -500, 300, -100, 50};
        int16_t mn = 1, mx = -1;
        audedit_wave_peak(s, 0, 6, &mn, &mx);
        check(mn == -500 && mx == 300, "wave peak");
        audedit_wave_peak(s, 2, 2, &mn, &mx);
        check(mn == 0 && mx == 0, "wave peak empty");
        audedit_seg segs[2] = {{0, 0, 799, 50, 1, 0},
                               {0, 0, 799, 100, 0, 0}};
        check(audedit_timeline_frames(segs, 2) == 1600,
              "timeline frames");
        check(audedit_timeline_frames(segs, 0) == 0,
              "timeline empty");
    }

    printf("test_audeditcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
