/* PrismOS — アンインストーラーロジックのホストテスト。 */
#include <stdio.h>
#include <string.h>

#include "uninstcore.h"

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
    uninstcore_state st;
    const char *text =
        "helloapp 1.0 helloapp.elf\n"
        "evilapp 9.9 settings.txt\n"
        "helloapp 2.0 other.elf\n"
        "broken line\n"
        "too many words here now\n"
        "bad/name 1.0 x.elf\n"
        "\n"
        "tool-2 0.3 tool_2.elf\n";
    uninstcore_parse(text, strlen(text), &st);
    check(st.count == 3, "valid entries kept");
    check(st.corrupt == 4, "corrupt lines counted");
    check(uninstcore_find(&st, "helloapp") == 0,
          "find first");
    check(strcmp(st.entries[0].version, "1.0") == 0,
          "first duplicate wins");
    check(uninstcore_find(&st, "missing") == -1,
          "missing not found");
    check(strcmp(st.entries[2].file, "tool_2.elf") == 0,
          "file parsed");

    /* 削除対象の安全判定。 */
    check(uninstcore_file_safe("helloapp.elf") == 1,
          "normal app file safe");
    check(uninstcore_file_safe("settings.txt") == 0,
          "settings protected");
    check(uninstcore_file_safe("startup.txt") == 0,
          "startup protected");
    check(uninstcore_file_safe("store-installed.txt") == 0,
          "installed record protected");
    check(uninstcore_file_safe("secret.key") == 0,
          "key suffix refused");
    check(uninstcore_file_safe(".account") == 0,
          "dotfile refused");
    check(uninstcore_file_safe("../x.elf") == 0,
          "parent reference refused");
    check(uninstcore_file_safe("dir/x.elf") == 0,
          "slash refused");
    check(uninstcore_file_safe("") == 0, "empty refused");
    check(uninstcore_file_safe(NULL) == 0, "null refused");
    check(uninstcore_file_safe("a b.elf") == 0,
          "space refused");

    uninstcore_parse(NULL, 0, &st);
    check(st.count == 0 && st.corrupt == 0, "empty input");
    const char *crlf = "app1 1.0 app1.elf\r\n";
    uninstcore_parse(crlf, strlen(crlf), &st);
    check(st.count == 1 &&
              strcmp(st.entries[0].file, "app1.elf") == 0,
          "CRLF tolerated");

    static char big[UNINSTCORE_MAX * 24 + 128];
    size_t p = 0;
    for (int i = 0; i < UNINSTCORE_MAX + 2; i++) {
        p += (size_t)snprintf(big + p, sizeof(big) - p,
                              "app%d 1.0 app%d.elf\n", i, i);
    }
    uninstcore_parse(big, p, &st);
    check(st.count == UNINSTCORE_MAX, "cap kept");
    check(st.overflow == 2, "overflow counted");

    printf("test_uninstcore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
