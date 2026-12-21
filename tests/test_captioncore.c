/* captioncore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "captioncore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    caption_list list;
    caption_init(&list);
    CHECK(list.count == 0);
    CHECK(caption_at(&list, 0) == -1);
    CHECK(caption_add(&list, 2000, 4000, "second") == 0);
    CHECK(caption_add(&list, 0, 2000, "first") == 0);
    CHECK(caption_add(&list, 4000, 0, "third") == 2);
    CHECK(list.cues[2].end_ms == 6000);
    CHECK(caption_add(&list, 1000, 1500, "") == -1);
    CHECK(caption_at(&list, 0) == 0);
    CHECK(caption_at(&list, 1999) == 0);
    CHECK(caption_at(&list, 2000) == 1);
    CHECK(caption_at(&list, 5999) == 2);
    CHECK(caption_at(&list, 6000) == -1);
    CHECK(caption_next(&list, 0) == 1);
    CHECK(caption_next(&list, 4000) == -1);
    /* 時刻の解析と整形。 */
    CHECK(caption_parse_time("00:00:00,000") == 0);
    CHECK(caption_parse_time("01:02:03,456") == 3723456);
    CHECK(caption_parse_time("00:00:01.500") == 1500);
    CHECK(caption_parse_time("00:60:00,000") == -1);
    CHECK(caption_parse_time("bad") == -1);
    CHECK(caption_parse_time(NULL) == -1);
    char tbuf[16];
    caption_format_time(3723456, tbuf);
    CHECK(strcmp(tbuf, "01:02:03,456") == 0);
    caption_format_time(0, tbuf);
    CHECK(strcmp(tbuf, "00:00:00,000") == 0);
    caption_format_time(-5, tbuf);
    CHECK(strcmp(tbuf, "00:00:00,000") == 0);
    /* SRT 書き出しと読み戻し。 */
    char buf[4096];
    int n = caption_serialize_srt(&list, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(strstr(buf, "1\n00:00:00,000 --> 00:00:02,000\nfirst\n") != NULL);
    CHECK(strstr(buf, "2\n00:00:02,000 --> 00:00:04,000\nsecond\n") != NULL);
    caption_list back;
    CHECK(caption_parse_srt(&back, buf, (size_t)n) == 3);
    CHECK(back.cues[0].start_ms == 0);
    CHECK(back.cues[1].end_ms == 4000);
    CHECK(strcmp(back.cues[2].text, "third") == 0);
    /* 複数行テキストと壊れたブロック。 */
    const char *srt =
        "1\r\n00:00:01,000 --> 00:00:02,500\r\n"
        "line one\r\nline two\r\n\r\n"
        "junk block\r\n\r\n"
        "3\n00:00:03.000 --> 00:00:04.000\nlast\n";
    CHECK(caption_parse_srt(&back, srt, strlen(srt)) == 2);
    CHECK(strcmp(back.cues[0].text, "line one line two") == 0);
    CHECK(back.cues[0].end_ms == 2500);
    CHECK(back.cues[1].start_ms == 3000);
    /* ずらしと削除。 */
    caption_shift(&back, 500);
    CHECK(back.cues[0].start_ms == 1500);
    caption_shift(&back, -2000);
    CHECK(back.cues[0].start_ms == 0);
    CHECK(back.cues[0].end_ms == 1500);
    CHECK(caption_remove(&back, 0) == 0);
    CHECK(back.count == 1);
    CHECK(caption_remove(&back, 5) == -1);
    /* 上限。 */
    caption_init(&list);
    for (int i = 0; i < CAPTION_MAX; i++) {
        CHECK(caption_add(&list, i * 1000, i * 1000 + 500,
                          "x") == i);
    }
    CHECK(caption_add(&list, 999000, 999500, "x") == -1);
    printf("test_captioncore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
