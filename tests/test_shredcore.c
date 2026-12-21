/* shredcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "shredcore.h"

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
    uint8_t buf[64];
    memset(buf, 0x77, sizeof(buf));
    shredcore_fill(buf, sizeof(buf), 0);
    int allzero = 1;
    for (size_t i = 0; i < sizeof(buf); i++) {
        if (buf[i] != 0) {
            allzero = 0;
        }
    }
    check(allzero, "pass0 zeros");
    shredcore_fill(buf, sizeof(buf), 1);
    int allff = 1;
    for (size_t i = 0; i < sizeof(buf); i++) {
        if (buf[i] != 0xFF) {
            allff = 0;
        }
    }
    check(allff, "pass1 ones");
    shredcore_fill(buf, sizeof(buf), 2);
    check(buf[0] == 0xAA && buf[1] == 0x55 &&
              buf[2] == 0xAA,
          "pass2 alternating");
    uint8_t a[64], b[64], c[64];
    shredcore_fill(a, sizeof(a), 3);
    shredcore_fill(b, sizeof(b), 3);
    shredcore_fill(c, sizeof(c), 4);
    check(memcmp(a, b, sizeof(a)) == 0,
          "pass3 deterministic");
    check(memcmp(a, c, sizeof(a)) != 0,
          "pass differs by pass");
    int varied = 0;
    for (size_t i = 1; i < sizeof(a); i++) {
        if (a[i] != a[0]) {
            varied = 1;
        }
    }
    check(varied, "pass3 varied bytes");
    shredcore_fill(NULL, 10, 0);
    check(1, "null buf safe");
    check(shredcore_overwrite_len(0) == 0, "len empty");
    check(shredcore_overwrite_len(1) == 16384,
          "len small padded to slot");
    check(shredcore_overwrite_len(16384) == 16384,
          "len slot edge");
    check(shredcore_overwrite_len(16385) == 16896,
          "len big rounded to sector");
    check(shredcore_overwrite_len(1048576) == 1048576,
          "len big exact");
    printf("test_shredcore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
