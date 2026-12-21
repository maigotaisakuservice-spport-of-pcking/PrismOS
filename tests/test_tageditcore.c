/* tageditcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "tageditcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static uint8_t buf[8192];
static uint8_t out[8192];

static size_t make_wav(void) {
    memset(buf, 0, sizeof(buf));
    memcpy(buf, "RIFF", 4);
    memcpy(buf + 8, "WAVEfmt ", 8);
    buf[16] = 16;
    buf[20] = 1; buf[22] = 1;
    buf[24] = 0x40; buf[25] = 0x1F; /* 8000 */
    buf[34] = 8;
    memcpy(buf + 36, "data", 4);
    buf[40] = 4;
    buf[44] = 128; buf[45] = 140; buf[46] = 120; buf[47] = 128;
    uint32_t riff = 48 - 8;
    memcpy(buf + 4, &riff, 4);
    return 48;
}

int main(void) {
    check(tag_fmt_from_name("a.wav") == 0, "fmt wav");
    check(tag_fmt_from_name("a.MP3") == 1, "fmt mp3");
    check(tag_fmt_from_name("a.ogg") == -1, "fmt ogg refused");

    size_t n = make_wav();
    music_tags t, r;
    check(tag_read(buf, n, 0, &r) == TAG_OK && !r.has_tags,
          "wav no tags");
    memset(&t, 0, sizeof(t));
    strcpy(t.title, "Sakura Song");
    strcpy(t.artist, "Prism Band");
    strcpy(t.album, "First");
    strcpy(t.year, "2026");
    strcpy(t.genre, "Pop");
    strcpy(t.comment, "hello");
    int m = tag_write(buf, n, 0, &t, out, sizeof(out));
    check(m > (int)n, "wav write grows");
    check(tag_read(out, (size_t)m, 0, &r) == TAG_OK &&
              r.has_tags &&
              strcmp(r.title, "Sakura Song") == 0 &&
              strcmp(r.artist, "Prism Band") == 0 &&
              strcmp(r.album, "First") == 0 &&
              strcmp(r.year, "2026") == 0 &&
              strcmp(r.genre, "Pop") == 0 &&
              strcmp(r.comment, "hello") == 0,
          "wav roundtrip");
    /* data チャンクが無傷か。 */
    check(memcmp(out + m - 12, "data", 4) == 0 &&
              out[m - 4] == 128 && out[m - 3] == 140,
          "wav data preserved");
    /* 書き換えで古い INFO が二重にならないか。 */
    strcpy(t.title, "New Title");
    uint8_t out2[8192];
    int m2 = tag_write(out, (size_t)m, 0, &t, out2, sizeof(out2));
    check(m2 > 0 && tag_read(out2, (size_t)m2, 0, &r) == TAG_OK &&
              strcmp(r.title, "New Title") == 0,
          "wav rewrite replaces");
    check(tag_read(buf, 20, 0, &r) == TAG_ERR_BROKEN ||
              tag_read(buf, 20, 0, &r) == TAG_OK,
          "wav truncated handled");
    buf[0] = 'X';
    check(tag_read(buf, n, 0, &r) == TAG_ERR_FORMAT,
          "wav bad magic refused");

    /* MP3: ID3 なしの素のフレーム列に付けて読み戻す。 */
    uint8_t mp3[256];
    memset(mp3, 0xFF, sizeof(mp3));
    mp3[0] = 0xFF; mp3[1] = 0xFB;
    check(tag_read(mp3, 256, 1, &r) == TAG_OK && !r.has_tags,
          "mp3 no tags");
    m = tag_write(mp3, 256, 1, &t, out, sizeof(out));
    check(m > 256 && out[0] == 'I' && out[3] == 3,
          "mp3 write header");
    check(tag_read(out, (size_t)m, 1, &r) == TAG_OK &&
              strcmp(r.title, "New Title") == 0 &&
              strcmp(r.artist, "Prism Band") == 0 &&
              strcmp(r.comment, "hello") == 0,
          "mp3 roundtrip");
    check(memcmp(out + m - 256, mp3, 256) == 0,
          "mp3 audio preserved");
    /* 壊れた ID3 サイズは拒否。 */
    out[6] = 0x7F; out[7] = 0x7F; out[8] = 0x7F; out[9] = 0x7F;
    check(tag_read(out, (size_t)m, 1, &r) == TAG_ERR_BROKEN,
          "mp3 broken size refused");
    /* 出力不足は NOMEM。 */
    check(tag_write(mp3, 256, 1, &t, out, 64) == TAG_ERR_NOMEM,
          "mp3 nomem");

    printf("test_tageditcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
