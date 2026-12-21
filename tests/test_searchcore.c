/* searchcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "searchcore.h"

static int checks;
static int failures;

static void check(int cond, const char *what) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

int main(void) {
    check(searchcore_match("Report.TXT", "report"),
          "case-insensitive substring");
    check(searchcore_match("Report.TXT", "PORT"),
          "upper query");
    check(searchcore_match("a.txt", ""), "empty query");
    check(!searchcore_match("a.txt", "b"), "no match");
    check(!searchcore_match("ab", "abc"), "query longer");
    check(searchcore_match("会議メモ.txt", "メモ"),
          "utf8 substring");
    check(!searchcore_match("会議メモ.txt", "議事"),
          "utf8 no match");
    check(!searchcore_match(NULL, "x"), "null name");
    check(searchcore_ext_ok("a.TXT", "txt"), "ext case");
    check(searchcore_ext_ok("a.txt", ".txt"), "ext dot");
    check(searchcore_ext_ok("a.tar.gz", "gz"), "ext last");
    check(!searchcore_ext_ok("a.tar.gz", "tar"),
          "ext not middle");
    check(!searchcore_ext_ok("noext", "txt"), "ext none");
    check(!searchcore_ext_ok("a.", "txt"), "ext empty");
    check(searchcore_ext_ok("a.txt", ""), "ext any");
    check(searchcore_size_ok(0, SEARCH_SIZE_EMPTY),
          "size empty");
    check(!searchcore_size_ok(1, SEARCH_SIZE_EMPTY),
          "size not empty");
    check(searchcore_size_ok(16384, SEARCH_SIZE_SMALL),
          "size small edge");
    check(!searchcore_size_ok(16385, SEARCH_SIZE_SMALL),
          "size small over");
    check(searchcore_size_ok(16385, SEARCH_SIZE_MEDIUM),
          "size medium");
    check(searchcore_size_ok(262144, SEARCH_SIZE_MEDIUM),
          "size medium edge");
    check(searchcore_size_ok(262145, SEARCH_SIZE_LARGE),
          "size large");
    check(searchcore_size_ok(999999, SEARCH_SIZE_ANY),
          "size any");
    check(!searchcore_size_ok(1, 99), "size unknown");
    check(searchcore_score("abc.txt", "abc") <
              searchcore_score("xabc.txt", "abc"),
          "prefix ranks first");
    check(searchcore_score("ab.txt", "ab") <
              searchcore_score("abcd.txt", "ab"),
          "shorter ranks first");
    check(searchcore_score("zzz", "abc") == 1000000,
          "no match score");
    printf("test_searchcore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
