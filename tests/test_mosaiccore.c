/* mosaiccore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "mosaiccore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static uint8_t rgb[16 * 12 * 3];
static uint8_t orig[16 * 12 * 3];
static uint8_t scratch[16 * 12 * 3];

static void fill_gradient(void) {
    for (int y = 0; y < 12; y++) {
        for (int x = 0; x < 16; x++) {
            uint8_t *p = rgb + ((size_t)y * 16 + x) * 3u;
            p[0] = (uint8_t)(x * 16);
            p[1] = (uint8_t)(y * 20);
            p[2] = (uint8_t)((x + y) * 8);
        }
    }
    memcpy(orig, rgb, sizeof(rgb));
}

static const uint8_t *px(int x, int y) {
    return rgb + ((size_t)y * 16 + x) * 3u;
}

int main(void) {
    /* モザイク: 範囲内がブロック平均になり、範囲外不変。 */
    fill_gradient();
    int changed = mosaic_apply(rgb, 16, 12, 4, 3, 11, 8, 4);
    check(changed > 0, "mosaic changes pixels");
    check(mosaic_outside_changed(rgb, orig, 16, 12, 4, 3, 11,
                                 8) == 0,
          "mosaic leaves outside untouched");
    /* ブロック (4,3)-(7,6) は全て同じ色。 */
    int same = 1;
    for (int y = 3; y <= 6; y++) {
        for (int x = 4; x <= 7; x++) {
            if (memcmp(px(x, y), px(4, 3), 3) != 0) {
                same = 0;
            }
        }
    }
    check(same, "mosaic block is uniform");
    /* 平均値: R は x=4..7 の 64,80,96,112 の平均 88。 */
    check(px(4, 3)[0] == 88, "mosaic average R");
    /* G は y=3..6 の 60,80,100,120 の平均 90。 */
    check(px(4, 3)[1] == 90, "mosaic average G");
    /* 逆順の範囲指定でも同じ。 */
    fill_gradient();
    int changed2 = mosaic_apply(rgb, 16, 12, 11, 8, 4, 3, 4);
    check(changed2 == changed, "mosaic reversed rect same");
    /* 画像外へはみ出す範囲は切り詰め。 */
    fill_gradient();
    check(mosaic_apply(rgb, 16, 12, -5, -5, 100, 100, 8) > 0,
          "mosaic clamps rect");
    check(mosaic_apply(rgb, 16, 12, 0, 0, 3, 3, 1) == 0,
          "mosaic block<2 refused");
    /* 一様な画像は変わらない。 */
    memset(rgb, 77, sizeof(rgb));
    check(mosaic_apply(rgb, 16, 12, 0, 0, 15, 11, 4) == 0,
          "mosaic uniform unchanged");

    /* ぼかし: 範囲内がなめらかになり、範囲外不変。 */
    fill_gradient();
    changed = blur_apply(rgb, 16, 12, 4, 3, 11, 8, 2, scratch);
    check(changed > 0, "blur changes pixels");
    check(mosaic_outside_changed(rgb, orig, 16, 12, 4, 3, 11,
                                 8) == 0,
          "blur leaves outside untouched");
    /* 中心 (8,5) の R: x=6..10 の平均 = 8*16 = 128。
     * 線形勾配なのでぼかしても中心は同じ。 */
    check(px(8, 5)[0] == 128, "blur linear center R");
    /* 境界 (4,5) の R: x=4..6 の平均 = 5*16 = 80
     * (範囲外の色は混ざらない)。 */
    check(px(4, 5)[0] == 80, "blur boundary uses inside only");
    /* 強いぼかしほど変化が大きい (端の値が中心へ寄る)。 */
    fill_gradient();
    (void)blur_apply(rgb, 16, 12, 0, 0, 15, 11, 1, scratch);
    int weak_edge = px(0, 0)[0];
    fill_gradient();
    (void)blur_apply(rgb, 16, 12, 0, 0, 15, 11, 4, scratch);
    check(px(0, 0)[0] > weak_edge, "stronger blur moves edge");
    check(blur_apply(rgb, 16, 12, 0, 0, 3, 3, 0, scratch) == 0,
          "blur radius<1 refused");
    memset(rgb, 200, sizeof(rgb));
    check(blur_apply(rgb, 16, 12, 0, 0, 15, 11, 3, scratch) ==
              0,
          "blur uniform unchanged");
    /* outside_changed 自体の検出。 */
    fill_gradient();
    rgb[0] ^= 0xFF;
    check(mosaic_outside_changed(rgb, orig, 16, 12, 4, 3, 11,
                                 8) == 1,
          "outside_changed detects one pixel");

    printf("test_mosaiccore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
