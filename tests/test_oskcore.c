/* oskcore の単体テスト。 */
#include <stdio.h>
#include <string.h>
#include "oskcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, \
                       __LINE__, #cond); } } while (0)

int main(void) {
    CHECK(strcmp(osk_row_en(1), "qwertyuiop") == 0);
    CHECK(strcmp(osk_row_en(9), "") == 0);
    CHECK(strcmp(osk_key_kana(0, 0), "あ") == 0);
    CHECK(strcmp(osk_key_kana(3, 9), "り") == 0);
    CHECK(osk_key_kana(4, 0) == NULL);
    char buf[OSK_BUF_MAX] = "";
    CHECK(osk_buf_append(buf, sizeof(buf), "a"));
    CHECK(osk_buf_append(buf, sizeof(buf), "あ"));
    CHECK(strcmp(buf, "aあ") == 0);
    osk_buf_backspace(buf);
    CHECK(strcmp(buf, "a") == 0);
    osk_buf_backspace(buf);
    CHECK(strcmp(buf, "") == 0);
    osk_buf_backspace(buf);
    CHECK(strcmp(buf, "") == 0);
    char small[4] = "abc";
    CHECK(!osk_buf_append(small, sizeof(small), "d"));
    printf("test_oskcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
