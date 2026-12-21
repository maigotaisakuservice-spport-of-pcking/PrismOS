/* unitcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "unitcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static int64_t conv(int cat, int from, int to, int64_t v) {
    int64_t out = -777;
    if (unit_convert(cat, from, to, v, &out) != 0) {
        return -777;
    }
    return out;
}
#define M UNIT_MICRO

int main(void) {
    check(unit_category_count() == 8, "8 categories");
    check(unit_count(UNIT_CAT_LENGTH) == 8, "length units");
    check(strcmp(unit_get(UNIT_CAT_LENGTH, 3)->symbol,
                 "km") == 0,
          "km symbol");
    check(unit_get(UNIT_CAT_LENGTH, 99) == NULL,
          "bad index");

    check(conv(UNIT_CAT_LENGTH, 3, 7, 1 * M) == 621371,
          "1km = 0.621371mi");
    check(conv(UNIT_CAT_LENGTH, 7, 3, 1 * M) == 1609344,
          "1mi = 1.609344km");
    check(conv(UNIT_CAT_LENGTH, 4, 1, 1 * M) == 2540000,
          "1in = 2.54cm exact");
    check(conv(UNIT_CAT_LENGTH, 2, 2, 5 * M) == 5 * M,
          "identity");

    check(conv(UNIT_CAT_MASS, 5, 2, 1 * M) == 453592,
          "1lb = 0.453592kg");
    check(conv(UNIT_CAT_MASS, 4, 1, 16 * M) == 453592370,
          "16oz = 453.59237g");

    check(conv(UNIT_CAT_TEMPERATURE, 0, 1, 100 * M) ==
              212 * M,
          "100C = 212F");
    check(conv(UNIT_CAT_TEMPERATURE, 1, 0, 32 * M) == 0,
          "32F = 0C");
    check(conv(UNIT_CAT_TEMPERATURE, 0, 1, -40 * M) ==
              -40 * M,
          "-40C = -40F");
    check(conv(UNIT_CAT_TEMPERATURE, 0, 2, 0) == 273150000,
          "0C = 273.15K");
    check(conv(UNIT_CAT_TEMPERATURE, 2, 1, 0) == -459670000,
          "0K = -459.67F");

    check(conv(UNIT_CAT_AREA, 2, 1, 1 * M) == 10000 * M,
          "1ha = 10000m2");
    check(conv(UNIT_CAT_AREA, 5, 1, 121 * M) == 400 * M,
          "121 tsubo = 400m2");

    check(conv(UNIT_CAT_VOLUME, 3, 1, 1 * M) == 3785412,
          "1gal = 3.785412L");
    check(conv(UNIT_CAT_VOLUME, 2, 1, 1 * M) == 1000 * M,
          "1m3 = 1000L");

    check(conv(UNIT_CAT_SPEED, 1, 0, 36 * M) == 10 * M,
          "36km/h = 10m/s");
    check(conv(UNIT_CAT_SPEED, 3, 1, 1 * M) == 1851998,
          "1kn = 1.851998km/h (intermediate rounding)");

    check(conv(UNIT_CAT_TIME, 4, 3, 1 * M) == 24 * M,
          "1day = 24h");
    check(conv(UNIT_CAT_TIME, 5, 2, 1 * M) == 10080 * M,
          "1week = 10080min");

    check(conv(UNIT_CAT_DATA, 7, 0, 1 * M) ==
              1073741824LL * M,
          "1GiB bytes");
    check(conv(UNIT_CAT_DATA, 3, 6, 1 * M) == 953674316,
          "1GB = 953.674316MiB");

    int64_t v = conv(UNIT_CAT_LENGTH, 3, 7, 42 * M);
    check(conv(UNIT_CAT_LENGTH, 7, 3, v) >= 42 * M - 2 &&
              conv(UNIT_CAT_LENGTH, 7, 3, v) <= 42 * M + 2,
          "round trip km-mi");

    int64_t p;
    check(unit_parse("1.609344", &p) == 0 && p == 1609344,
          "parse decimal");
    check(unit_parse("-40", &p) == 0 && p == -40 * M,
          "parse negative");
    check(unit_parse("abc", &p) != 0, "parse reject");
    check(unit_parse("1.2.3", &p) != 0, "parse reject dots");
    char buf[40];
    unit_format(621371, buf, sizeof(buf));
    check(strcmp(buf, "0.621371") == 0, "format micro");
    unit_format(-459670000, buf, sizeof(buf));
    check(strcmp(buf, "-459.67") == 0, "format negative");
    unit_format(10000 * M, buf, sizeof(buf));
    check(strcmp(buf, "10000") == 0, "format integer");

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
