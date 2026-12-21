/* wmcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "wmcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static uint32_t px(const uint8_t *rgb, int w, int x, int y) {
    const uint8_t *p = rgb + ((size_t)y * (size_t)w + x) * 3u;
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) |
           p[2];
}

int main(void) {
    int x, y;
    wm_position(320, 200, 60, 20, WM_POS_BOTTOM_RIGHT, &x, &y);
    check(x == 254 && y == 174, "pos bottom right");
    wm_position(320, 200, 60, 20, WM_POS_TOP_LEFT, &x, &y);
    check(x == 6 && y == 6, "pos top left");
    wm_position(320, 200, 60, 20, WM_POS_CENTER, &x, &y);
    check(x == 130 && y == 90, "pos center");
    wm_position(50, 40, 60, 20, WM_POS_BOTTOM_RIGHT, &x, &y);
    check(x == 0 && y == 14, "pos clamps");

    static uint8_t rgb[64 * 48 * 3];
    for (size_t i = 0; i < sizeof(rgb); i++) {
        rgb[i] = 255; /* 白地 */
    }
    uint8_t mask[10 * 5];
    memset(mask, 255, sizeof(mask));
    mask[0] = 0;
    int changed = wm_apply_mask(rgb, 64, 48, mask, 10, 5,
                                10, 10, 0x000000, 100);
    check(changed == 49, "mask changed count");
    check(px(rgb, 64, 11, 10) == 0x000000, "mask black");
    check(px(rgb, 64, 10, 10) == 0xFFFFFF, "mask hole kept");
    check(px(rgb, 64, 0, 0) == 0xFFFFFF, "outside kept");

    /* 50% では中間色になる。 */
    for (size_t i = 0; i < sizeof(rgb); i++) {
        rgb[i] = 255;
    }
    changed = wm_apply_mask(rgb, 64, 48, mask, 10, 5, 10, 10,
                            0x000000, 50);
    check(changed == 49, "half opacity changed");
    uint32_t c = px(rgb, 64, 11, 10);
    check(c >= 0x7E7E7E && c <= 0x828282, "half opacity gray");
    /* 0% では変わらない。 */
    changed = wm_apply_mask(rgb, 64, 48, mask, 10, 5, 10, 10,
                            0x000000, 0);
    check(changed == 0, "zero opacity no change");

    /* 画像スタンプ。 */
    for (size_t i = 0; i < sizeof(rgb); i++) {
        rgb[i] = 0; /* 黒地 */
    }
    uint8_t stamp[4 * 4 * 3];
    for (int i = 0; i < 16; i++) {
        stamp[i * 3] = 255;
        stamp[i * 3 + 1] = 0;
        stamp[i * 3 + 2] = 0;
    }
    changed = wm_apply_image(rgb, 64, 48, stamp, 4, 4, 60, 44,
                             100);
    check(changed == 16, "stamp changed");
    check(px(rgb, 64, 63, 47) == 0xFF0000, "stamp red");
    /* はみ出しは切り捨て (黒地へ戻してから)。 */
    for (size_t i = 0; i < sizeof(rgb); i++) {
        rgb[i] = 0;
    }
    changed = wm_apply_image(rgb, 64, 48, stamp, 4, 4, 62, 46,
                             100);
    check(changed == 4, "stamp clipped");
    printf("test_wmcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
