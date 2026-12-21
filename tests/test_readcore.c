/* readcore の単体テスト。 */
#include <stdio.h>
#include <string.h>
#include "readcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, \
                       __LINE__, #cond); } } while (0)

int main(void) {
    read_state st;
    read_init(&st);
    CHECK(st.count == 0 && st.focus == -1 && st.rate == 5);
    CHECK(read_move(&st, 1) == -1);
    CHECK(read_add(&st, "Start", "button") == 0);
    CHECK(read_add(&st, "notes.txt", "text file") == 1);
    CHECK(read_add(&st, "Settings", "button") == 2);
    CHECK(read_add(&st, "", "button") == -1);
    CHECK(st.focus == 0);
    CHECK(read_move(&st, 1) == 1);
    CHECK(read_move(&st, 1) == 2);
    CHECK(read_move(&st, 1) == 0); /* 折り返し */
    CHECK(read_move(&st, -1) == 2);
    char buf[128];
    read_announce(&st, buf, sizeof(buf));
    CHECK(strcmp(buf, "Settings (button) 3/3") == 0);
    CHECK(read_set_rate(&st, 0) == 1);
    CHECK(read_auto_interval(&st) == 29);
    CHECK(read_set_rate(&st, 99) == 10);
    CHECK(read_auto_interval(&st) == 2);
    read_init(&st);
    read_announce(&st, buf, sizeof(buf));
    CHECK(strcmp(buf, "(no element)") == 0);
    printf("test_readcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
