/* typingcore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "typingcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    const char *t0 = typing_text(0, 0);
    CHECK(strcmp(t0, "the quick brown fox jumps over the lazy dog") == 0);
    CHECK(typing_text(9, 9) == typing_text(0, 0));
    typing_state st;
    typing_init(&st);
    CHECK(typing_accuracy_permille(&st) == 1000);
    CHECK(typing_feed(&st, t0, 't') == 1);
    CHECK(typing_feed(&st, t0, 'x') == 0); /* 'h' のはず */
    CHECK(st.pos == 1 && st.correct == 1 && st.incorrect == 1);
    CHECK(typing_accuracy_permille(&st) == 500);
    CHECK(typing_feed(&st, t0, 0x01) == -1);
    /* 最後まで正しく打つ。 */
    typing_init(&st);
    for (int i = 0; t0[i] != '\0'; i++) {
        CHECK(typing_feed(&st, t0, (uint8_t)t0[i]) == 1);
    }
    CHECK(st.done == 1 && st.correct == 43 && st.incorrect == 0);
    CHECK(typing_feed(&st, t0, 'a') == -1);
    /* 43 文字を 30 秒 = 43*60/(5*30) = 17 WPM。 */
    CHECK(typing_wpm(&st, 30) == 17);
    CHECK(typing_wpm(&st, 0) == 0);
    CHECK(typing_wpm(&st, -5) == 0);
    char buf[64];
    typing_format_result(buf, sizeof(buf), 2, &st, 17);
    CHECK(strcmp(buf, "2 43 0 17\n") == 0);
    int lv, co, ic, wpm;
    CHECK(typing_parse_result(buf, &lv, &co, &ic, &wpm) == 0);
    CHECK(lv == 2 && co == 43 && ic == 0 && wpm == 17);
    CHECK(typing_parse_result("junk", &lv, &co, &ic, &wpm) != 0);
    /* レベル 3 の課題には数字と記号が入る。 */
    const char *t2 = typing_text(2, 0);
    CHECK(strchr(t2, '2') != NULL && strchr(t2, '(') != NULL);
    printf("test_typingcore: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
