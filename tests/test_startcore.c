/* PrismOS — スタートアップ設定ロジックのホストテスト。 */
#include <stdio.h>
#include <string.h>

#include "startcore.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

int main(void) {
    startcore_state st;
    const char *text = "calculator\n#notes\n"
                       "unknown-app\n"
                       "calculator\n"
                       "Bad Key!\n"
                       "\n"
                       "  todo  \n";
    startcore_parse(text, strlen(text), &st);
    check(st.count == 4, "parse keeps valid and unknown");
    check(st.corrupt == 2, "duplicate and bad line counted");
    check(startcore_enabled(&st, "calculator") == 1,
          "enabled entry");
    check(startcore_enabled(&st, "notes") == 0,
          "disabled entry");
    check(startcore_enabled(&st, "unknown-app") == 1,
          "unknown key preserved");
    check(startcore_enabled(&st, "missing") == 0,
          "missing is disabled");
    check(startcore_enabled_count(&st) == 3,
          "enabled count");
    check(st.entries[0].key[0] == 'c' &&
              st.entries[3].key[0] == 't',
          "order preserved");

    check(startcore_set(&st, "notes", 1) == 0,
          "enable existing");
    check(startcore_enabled(&st, "notes") == 1,
          "existing now enabled");
    check(startcore_set(&st, "calculator", 0) == 0,
          "disable existing");
    check(startcore_set(&st, "newapp", 1) == 0,
          "append new");
    check(st.count == 5 &&
              strcmp(st.entries[4].key, "newapp") == 0,
          "new key appended last");
    check(startcore_set(&st, "Bad", 1) != 0,
          "uppercase key refused");
    check(startcore_set(&st, "", 1) != 0,
          "empty key refused");
    check(startcore_key_ok("a-1_b") == 1, "key charset");
    check(startcore_key_ok("a/b") == 0, "slash refused");
    check(startcore_key_ok("a.b") == 0, "dot refused");

    char buf[256];
    size_t n = startcore_serialize(&st, buf, sizeof(buf));
    check(n == strlen(buf), "serialize length");
    check(strcmp(buf, "#calculator\nnotes\nunknown-app\n"
                      "todo\nnewapp\n") == 0,
          "serialize exact");

    startcore_state st2;
    startcore_parse(buf, n, &st2);
    check(st2.count == 5 && st2.corrupt == 0,
          "round trip parse");
    check(startcore_enabled_count(&st2) == 4,
          "round trip enabled count");

    char tiny[8];
    size_t need = startcore_serialize(&st, tiny, sizeof(tiny));
    check(need == n && need >= sizeof(tiny),
          "serialize reports needed length");

    startcore_parse(NULL, 0, &st2);
    check(st2.count == 0 && st2.corrupt == 0,
          "empty input");
    const char *crlf = "#notes\r\ntodo\r\n";
    startcore_parse(crlf, strlen(crlf), &st2);
    check(st2.count == 2 &&
              !startcore_enabled(&st2, "notes") &&
              startcore_enabled(&st2, "todo"),
          "CRLF tolerated");

    /* 上限: 128 件まで保持し、超過を数える。 */
    static char big[STARTCORE_MAX * 8 + 64];
    size_t p = 0;
    for (int i = 0; i < STARTCORE_MAX + 3; i++) {
        p += (size_t)snprintf(big + p, sizeof(big) - p,
                              "app%d\n", i);
    }
    startcore_parse(big, p, &st2);
    check(st2.count == STARTCORE_MAX, "cap kept");
    check(st2.overflow == 3, "overflow counted");
    check(startcore_set(&st2, "onemore", 1) != 0,
          "set beyond cap refused");

    printf("test_startcore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
