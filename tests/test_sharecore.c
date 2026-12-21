/* sharecore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "sharecore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

int main(void) {
    char path[96], token[64];
    check(share_parse_request("GET /note.txt?k=abc123 "
                              "HTTP/1.1",
                              path, sizeof(path), token,
                              sizeof(token)) == 0 &&
              strcmp(path, "note.txt") == 0 &&
              strcmp(token, "abc123") == 0,
          "path and token");
    check(share_parse_request("GET / HTTP/1.0", path,
                              sizeof(path), token,
                              sizeof(token)) == 0 &&
              path[0] == '\0' && token[0] == '\0',
          "root path");
    check(share_parse_request("POST /x HTTP/1.1", path,
                              sizeof(path), token,
                              sizeof(token)) != 0,
          "POST refused");
    check(share_parse_request("GET x HTTP/1.1", path,
                              sizeof(path), token,
                              sizeof(token)) != 0,
          "no slash refused");
    check(share_name_ok("note.txt") == 1, "name ok");
    check(share_name_ok("../settings.txt") == 0,
          "traversal refused");
    check(share_name_ok(".account") == 0, "dotfile refused");
    check(share_name_ok("a/b") == 0, "slash refused");
    check(strcmp(share_content_type("a.txt"),
                 "text/plain; charset=utf-8") == 0,
          "txt type");
    check(strcmp(share_content_type("a.PNG"), "image/png") ==
              0,
          "png type ci");
    check(share_token_eq("abc", "abc") == 1, "token eq");
    check(share_token_eq("abc", "abd") == 0, "token ne");
    check(share_token_eq("abc", "abcd") == 0,
          "token length ne");
    printf("test_sharecore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
