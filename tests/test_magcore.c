/* magcore の単体テスト。 */
#include <stdio.h>
#include "magcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, \
                       __LINE__, #cond); } } while (0)

int main(void) {
    CHECK(mag_clamp_zoom(1) == 2);
    CHECK(mag_clamp_zoom(4) == 4);
    CHECK(mag_clamp_zoom(99) == 8);
    int ox, oy, sx, sy;
    mag_source_origin(320, 200, 160, 100, 4, 640, 400,
                      &ox, &oy);
    CHECK(ox == 80 && oy == 50);
    mag_source_origin(320, 200, 0, 0, 4, 640, 400, &ox, &oy);
    CHECK(ox == 0 && oy == 0);
    mag_source_origin(320, 200, 319, 199, 4, 640, 400,
                      &ox, &oy);
    CHECK(ox == 160 && oy == 100);
    mag_map(80, 50, 4, 0, 0, &sx, &sy);
    CHECK(sx == 80 && sy == 50);
    mag_map(80, 50, 4, 639, 399, &sx, &sy);
    CHECK(sx == 239 && sy == 149);
    CHECK(mag_invert(0x000000u) == 0xFFFFFFu);
    CHECK(mag_invert(0xFF8000u) == 0x007FFFu);
    printf("test_magcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
