/* palcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "palcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static int near_rgb(uint32_t a, uint32_t b, int tol) {
    for (int i = 0; i < 3; i++) {
        int d = (int)((a >> (16 - 8 * i)) & 0xFF) -
                (int)((b >> (16 - 8 * i)) & 0xFF);
        if (d < -tol || d > tol) {
            return 0;
        }
    }
    return 1;
}

int main(void) {
    int h, s, v;
    pal_rgb_to_hsv(0xFF0000, &h, &s, &v);
    check(h == 0 && s == 255 && v == 255, "red hsv");
    pal_rgb_to_hsv(0x00FF00, &h, &s, &v);
    check(h == 120 && s == 255 && v == 255, "green hsv");
    pal_rgb_to_hsv(0x0000FF, &h, &s, &v);
    check(h == 240, "blue hue");
    pal_rgb_to_hsv(0x808080, &h, &s, &v);
    check(s == 0 && v == 128, "gray hsv");
    pal_rgb_to_hsv(0xFF8000, &h, &s, &v);
    check(h >= 29 && h <= 31, "orange hue ~30");

    check(pal_hsv_to_rgb(0, 255, 255) == 0xFF0000,
          "hsv red");
    check(pal_hsv_to_rgb(120, 255, 255) == 0x00FF00,
          "hsv green");
    check(pal_hsv_to_rgb(240, 255, 255) == 0x0000FF,
          "hsv blue");
    check(pal_hsv_to_rgb(360, 255, 255) == 0xFF0000,
          "hue wraps");
    check(pal_hsv_to_rgb(-120, 255, 255) == 0x0000FF,
          "negative hue wraps");
    check(near_rgb(pal_hsv_to_rgb(30, 255, 255), 0xFF8000,
                   2),
          "hsv orange");

    /* 往復。 */
    static const uint32_t samples[] = {
        0xE5484D, 0x0090FF, 0x30A46C, 0xFFD60A, 0x6E56CF,
        0x123456, 0xABCDEF, 0x000000, 0xFFFFFF};
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]);
         i++) {
        pal_rgb_to_hsv(samples[i], &h, &s, &v);
        check(near_rgb(pal_hsv_to_rgb(h, s, v), samples[i],
                       3),
              "hsv roundtrip");
    }

    check(near_rgb(pal_rotate_hue(0xFF0000, 180), 0x00FFFF,
                   2),
          "complement of red is cyan");
    check(near_rgb(pal_rotate_hue(0xFF8000, 180), 0x007FFF,
                   3),
          "complement of orange");
    check(near_rgb(pal_rotate_hue(0xFF0000, 120), 0x00FF00,
                   2),
          "triadic");
    check(near_rgb(pal_shade(0xFF0000, 50), 0x7F0000, 2),
          "shade half");
    check(pal_shade(0xFF0000, 200) == 0xFF0000,
          "shade clamps");

    uint32_t c;
    check(pal_parse_hex("#FF8000", &c) == 0 && c == 0xFF8000,
          "parse hex");
    check(pal_parse_hex("00ff00", &c) == 0 && c == 0x00FF00,
          "parse hex lower");
    check(pal_parse_hex("#GGGGGG", &c) != 0, "parse bad");
    check(pal_parse_hex("#FF80", &c) != 0, "parse short");
    char buf[64];
    pal_format_hex(0xFF8000, buf);
    check(strcmp(buf, "#FF8000") == 0, "format hex");

    uint32_t colors[3] = {0xFF0000, 0x00FF00, 0x0000FF};
    int n = pal_serialize(colors, 3, buf, sizeof(buf));
    check(n == 24, "serialize size");
    uint32_t back[PAL_MAX_COLORS];
    int bad = -1;
    int got = pal_parse(buf, (size_t)n, back, PAL_MAX_COLORS,
                        &bad);
    check(got == 3 && bad == 0, "palette roundtrip count");
    check(memcmp(colors, back, sizeof(colors)) == 0,
          "palette roundtrip colors");
    const char *messy = "#FF0000\nnot a color\n\n  #00FF00 \n";
    got = pal_parse(messy, strlen(messy), back,
                    PAL_MAX_COLORS, &bad);
    check(got == 2 && bad == 1, "palette bad lines counted");
    printf("test_palcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
