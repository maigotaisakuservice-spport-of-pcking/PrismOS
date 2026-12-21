/* transcore の単体テスト。 */
#include <stdio.h>
#include <string.h>
#include "transcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, \
                       __LINE__, #cond); } } while (0)

int main(void) {
    trans_list list;
    trans_init(&list);
    CHECK(trans_add(&list, 2000, "second") == 0);
    CHECK(trans_add(&list, 0, "first") == 0);
    CHECK(trans_add(&list, 1000, "middle") == 1);
    CHECK(list.count == 3);
    CHECK(strcmp(list.items[0].text, "first") == 0);
    char buf[512];
    trans_serialize(&list, buf, sizeof(buf));
    trans_list back;
    CHECK(trans_parse(&back, buf, strlen(buf)) == 3);
    CHECK(back.items[2].start_ms == 2000);
    CHECK(trans_remove(&back, 1) == 0 && back.count == 2);
    /* WAV: 44 バイトヘッダ + サンプル 8 個。 */
    uint8_t wav[52];
    memset(wav, 0, sizeof(wav));
    memcpy(wav, "RIFF", 4);
    memcpy(wav + 8, "WAVEfmt ", 8);
    wav[16] = 16;
    wav[24] = 0x40; wav[25] = 0x1F; /* 8000 */
    memcpy(wav + 36, "data", 4);
    wav[40] = 8;
    uint8_t samples[8] = {128, 255, 128, 0, 128, 192, 128, 128};
    memcpy(wav + 44, samples, 8);
    size_t off, dlen;
    int rate;
    CHECK(trans_wav_info(wav, sizeof(wav), &off, &dlen,
                         &rate) == 0);
    CHECK(off == 44 && dlen == 8 && rate == 8000);
    int peaks[4];
    CHECK(trans_peaks(wav + off, dlen, peaks, 4) == 4);
    CHECK(peaks[0] == 127 && peaks[1] == 128 - 0 - 1);
    CHECK(peaks[2] == 64 && peaks[3] == 0);
    printf("test_transcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
