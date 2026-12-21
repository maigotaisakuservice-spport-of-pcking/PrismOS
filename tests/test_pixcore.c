/* pixcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "pixcore.h"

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
    static uint8_t rgba[48 * 48 * 4];
    static uint8_t back[48 * 48 * 4];
    static uint8_t ico[65536];
    memset(rgba, 0, sizeof(rgba));
    /* 赤い枠と透明な内側、青い点。 */
    for (int x = 0; x < 32; x++) {
        pix_set(rgba, 32, x, 0, 0xFF0000FFu);
        pix_set(rgba, 32, x, 31, 0xFF0000FFu);
    }
    pix_set(rgba, 32, 5, 5, 0x0000FFFFu);
    pix_set(rgba, 32, 6, 5, 0x00FF0080u);
    int n = pix_ico_encode(rgba, 32, 32, ico, sizeof(ico));
    check(n == 22 + 40 + 32 * 32 * 4 + 4 * 32, "ico size");
    check(ico[0] == 0 && ico[2] == 1 && ico[4] == 1,
          "ico header");
    check(ico[6] == 32 && ico[7] == 32, "ico entry size");
    int w = 0, h = 0;
    check(pix_ico_decode(ico, (size_t)n, back, sizeof(back),
                         &w, &h) == PIX_OK,
          "ico decode ok");
    check(w == 32 && h == 32, "ico decode size");
    check(memcmp(rgba, back, 32 * 32 * 4) == 0,
          "ico roundtrip pixels");
    check(pix_get(back, 32, 5, 5) == 0x0000FFFFu, "blue dot");
    check(pix_get(back, 32, 10, 10) == 0, "transparent kept");
    check(pix_ico_decode(ico, 10, back, sizeof(back), &w,
                         &h) == PIX_ERR_BROKEN,
          "truncated rejected");
    ico[2] = 2; /* cursor type */
    check(pix_ico_decode(ico, (size_t)n, back, sizeof(back),
                         &w, &h) == PIX_ERR_FORMAT,
          "cursor rejected");
    ico[2] = 1;
    check(pix_ico_encode(rgba, 0, 32, ico, sizeof(ico)) < 0,
          "zero width rejected");
    check(pix_ico_encode(rgba, 32, 32, ico, 100) < 0,
          "small buffer rejected");

    /* 塗りつぶし: 枠の内側だけ塗れる。 */
    int painted = pix_flood_fill(rgba, 32, 32, 10, 10,
                                 0xFFFF00FFu);
    check(painted > 800, "flood fill area");
    check(pix_get(rgba, 32, 10, 10) == 0xFFFF00FFu,
          "flood fill color");
    check(pix_get(rgba, 32, 0, 0) == 0xFF0000FFu,
          "flood fill keeps border");
    check(pix_flood_fill(rgba, 32, 32, 10, 10,
                         0xFFFF00FFu) == 0,
          "flood fill same color no-op");
    check(pix_painted_count(rgba, 32, 32) > 900,
          "painted count");
    check(pix_checksum(rgba, 32, 32) !=
              pix_checksum(back, 32, 32),
          "checksum differs");
    printf("test_pixcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
