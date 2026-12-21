/* dictcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "dictcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static int out[512];

int main(void) {
    check(dict_count() == 306, "306 entries");
    check(strcmp(dict_en(0), "apple") == 0, "first entry");
    check(dict_en(-1) == NULL && dict_en(306) == NULL,
          "out of range refused");

    int n = dict_search("cat", DICT_SEARCH_EN, out, 512);
    check(n >= 1 && strcmp(dict_en(out[0]), "cat") == 0,
          "cat found first");
    check(strcmp(dict_ja(out[0]), "ねこ") == 0, "cat meaning");
    n = dict_search("CAT", DICT_SEARCH_EN, out, 512);
    check(n >= 1 && strcmp(dict_en(out[0]), "cat") == 0,
          "case insensitive");
    n = dict_search("app", DICT_SEARCH_EN, out, 512);
    check(n >= 2 && strcmp(dict_en(out[0]), "apple") == 0,
          "prefix apple before substring");
    int has_happy = 0;
    for (int i = 0; i < n && i < 512; i++) {
        if (strcmp(dict_en(out[i]), "happy") == 0) {
            has_happy = 1;
            check(i > 0, "substring match after prefix");
        }
    }
    check(has_happy, "substring happy found");
    n = dict_search("ねこ", DICT_SEARCH_JA, out, 512);
    check(n == 1 && strcmp(dict_en(out[0]), "cat") == 0,
          "japanese search");
    n = dict_search("ねこ", DICT_SEARCH_EN, out, 512);
    check(n == 0, "japanese not in english mode");
    n = dict_search("", DICT_SEARCH_BOTH, out, 512);
    check(n == 306, "empty query matches all");
    n = dict_search("zzzzzz", DICT_SEARCH_BOTH, out, 512);
    check(n == 0, "no match");
    n = dict_search("a", DICT_SEARCH_EN, out, 4);
    check(n > 4, "total exceeds cap reported");

    /* お気に入り/履歴の往復。 */
    char fav[8][DICT_WORD_MAX] = {"cat", "apple"};
    char hist[8][DICT_WORD_MAX] = {"dog", "cat"};
    char buf[512];
    int len = dict_user_write(fav, 2, hist, 2, buf, sizeof(buf));
    check(len > 0, "user file written");
    char fav2[8][DICT_WORD_MAX];
    char hist2[8][DICT_WORD_MAX];
    int fav_n, hist_n;
    int read = dict_user_parse(buf, (size_t)len, fav2, 8, &fav_n,
                               hist2, 8, &hist_n);
    check(read == 4 && fav_n == 2 && hist_n == 2,
          "user file parsed");
    check(strcmp(fav2[0], "cat") == 0 &&
              strcmp(hist2[1], "cat") == 0,
          "user words round trip");
    const char *broken = "X foo\nF\nF cat\nH dog extra\n";
    read = dict_user_parse(broken, strlen(broken), fav2, 8,
                           &fav_n, hist2, 8, &hist_n);
    check(fav_n == 1 && strcmp(fav2[0], "cat") == 0,
          "broken lines skipped");
    check(dict_user_write(fav, 2, hist, 2, buf, 4) == -1,
          "small buffer refused");

    printf("test_dictcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
