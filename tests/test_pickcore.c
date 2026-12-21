/* pickcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "pickcore.h"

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
    int h, s, v;
    pick_rgb_to_hsv(0xFF0000, &h, &s, &v);
    check(h == 0 && s == 255 && v == 255, "red hsv");
    pick_rgb_to_hsv(0x00FF00, &h, &s, &v);
    check(h == 120 && s == 255 && v == 255, "green hsv");
    pick_rgb_to_hsv(0x0000FF, &h, &s, &v);
    check(h == 240 && s == 255 && v == 255, "blue hsv");
    pick_rgb_to_hsv(0xFFFF00, &h, &s, &v);
    check(h == 60, "yellow hue");
    pick_rgb_to_hsv(0xFF00FF, &h, &s, &v);
    check(h == 300, "magenta hue");
    pick_rgb_to_hsv(0x808080, &h, &s, &v);
    check(h == 0 && s == 0 && v == 128, "gray hsv");
    pick_rgb_to_hsv(0x000000, &h, &s, &v);
    check(h == 0 && s == 0 && v == 0, "black hsv");
    pick_rgb_to_hsv(0x7F8080, &h, &s, &v);
    check(v == 128 && s == 1, "near gray saturation");
    pick_rgb_to_hsv(0xFF8000, &h, &s, &v);
    check(h == 30 && s == 255 && v == 255, "orange hsv");

    char hex[8];
    pick_format_hex(0x7F8080, hex);
    check(strcmp(hex, "#7F8080") == 0, "format hex");
    pick_format_hex(0x000000, hex);
    check(strcmp(hex, "#000000") == 0, "format black");
    uint32_t out = 0;
    check(pick_parse_hex("#7F8080", &out) && out == 0x7F8080,
          "parse hex with hash");
    check(pick_parse_hex("ff8000", &out) && out == 0xFF8000,
          "parse lowercase");
    check(!pick_parse_hex("#12345", &out), "short refused");
    check(!pick_parse_hex("#1234567", &out), "long refused");
    check(!pick_parse_hex("#GGGGGG", &out), "bad digits refused");
    check(!pick_parse_hex("", &out), "empty refused");

    uint32_t hist[PICK_HIST_MAX];
    int n = 0;
    n = pick_hist_push(hist, n, 0x111111);
    n = pick_hist_push(hist, n, 0x222222);
    check(n == 2 && hist[0] == 0x222222 && hist[1] == 0x111111,
          "history newest first");
    n = pick_hist_push(hist, n, 0x111111);
    check(n == 2 && hist[0] == 0x111111 && hist[1] == 0x222222,
          "duplicate moves to front");
    for (int i = 0; i < 20; i++) {
        n = pick_hist_push(hist, n, 0x100000 + (uint32_t)i);
    }
    check(n == PICK_HIST_MAX, "history capped");
    check(hist[0] == 0x100013, "history keeps newest");

    printf("test_pickcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
