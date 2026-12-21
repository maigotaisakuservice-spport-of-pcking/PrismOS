/* cvdcore の単体テスト。期待値は近似行列の係数から
 * 独立に計算した値 (係数*255/1000 の四捨五入)。 */
#include <stdio.h>
#include <string.h>
#include "cvdcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, \
                       __LINE__, #cond); } } while (0)

static int px_eq(int type, int r, int g, int b, int er,
                 int eg, int eb) {
    uint8_t orr, og, ob;
    cvd_convert_pixel(type, (uint8_t)r, (uint8_t)g,
                      (uint8_t)b, &orr, &og, &ob);
    return orr == er && og == eg && ob == eb;
}

int main(void) {
    /* 純赤・純緑・純青の変換値 (全タイプ)。 */
    CHECK(px_eq(CVD_PROTANOPIA, 255, 0, 0, 145, 142, 0));
    CHECK(px_eq(CVD_PROTANOPIA, 0, 255, 0, 110, 113, 62));
    CHECK(px_eq(CVD_PROTANOPIA, 0, 0, 255, 0, 0, 193));
    CHECK(px_eq(CVD_PROTANOMALY, 255, 0, 0, 208, 85, 0));
    CHECK(px_eq(CVD_PROTANOMALY, 0, 255, 0, 47, 170, 32));
    CHECK(px_eq(CVD_PROTANOMALY, 0, 0, 255, 0, 0, 223));
    CHECK(px_eq(CVD_DEUTERANOPIA, 255, 0, 0, 159, 179, 0));
    CHECK(px_eq(CVD_DEUTERANOPIA, 0, 255, 0, 96, 77, 77));
    CHECK(px_eq(CVD_DEUTERANOPIA, 0, 0, 255, 0, 0, 179));
    CHECK(px_eq(CVD_DEUTERANOMALY, 255, 0, 0, 204, 66, 0));
    CHECK(px_eq(CVD_DEUTERANOMALY, 0, 255, 0, 51, 189, 36));
    CHECK(px_eq(CVD_DEUTERANOMALY, 0, 0, 255, 0, 0, 219));
    CHECK(px_eq(CVD_TRITANOPIA, 255, 0, 0, 242, 0, 0));
    CHECK(px_eq(CVD_TRITANOPIA, 0, 255, 0, 13, 110, 121));
    CHECK(px_eq(CVD_TRITANOPIA, 0, 0, 255, 0, 145, 134));
    CHECK(px_eq(CVD_TRITANOMALY, 255, 0, 0, 247, 0, 0));
    CHECK(px_eq(CVD_TRITANOMALY, 0, 255, 0, 8, 187, 47));
    CHECK(px_eq(CVD_TRITANOMALY, 0, 0, 255, 0, 68, 208));
    CHECK(px_eq(CVD_ACHROMATOPSIA, 255, 0, 0, 76, 76, 76));
    CHECK(px_eq(CVD_ACHROMATOPSIA, 0, 255, 0, 150, 150, 150));
    CHECK(px_eq(CVD_ACHROMATOPSIA, 0, 0, 255, 29, 29, 29));
    CHECK(px_eq(CVD_ACHROMATOPSIA, 255, 255, 0, 226, 226,
                226));
    /* 白・黒・灰色は全タイプで不変 (行和=1000)。 */
    for (int t = 0; t < CVD_TYPE_COUNT; t++) {
        CHECK(px_eq(t, 255, 255, 255, 255, 255, 255));
        CHECK(px_eq(t, 0, 0, 0, 0, 0, 0));
        CHECK(px_eq(t, 128, 128, 128, 128, 128, 128));
        CHECK(px_eq(t, 37, 37, 37, 37, 37, 37));
    }
    /* 1 型では赤と緑が近づく (元の差より小さい)。 */
    {
        uint8_t rr, rg, rb, gr, gg, gb;
        cvd_convert_pixel(CVD_PROTANOPIA, 255, 0, 0, &rr,
                          &rg, &rb);
        cvd_convert_pixel(CVD_PROTANOPIA, 0, 255, 0, &gr,
                          &gg, &gb);
        int dr = rr > gr ? rr - gr : gr - rr;
        int dg = rg > gg ? rg - gg : gg - rg;
        CHECK(dr + dg < 100); /* 元は 510 */
    }
    /* 画像全体変換と変更数。白黒は変わらない。 */
    {
        uint8_t src[4 * 3] = {255, 0, 0, 255, 255, 255,
                              0, 0, 0, 0, 255, 0};
        uint8_t dst[4 * 3];
        int changed = cvd_convert_image(CVD_DEUTERANOPIA,
                                        dst, src, 4);
        CHECK(changed == 2);
        CHECK(dst[0] == 159 && dst[1] == 179 && dst[2] == 0);
        CHECK(dst[3] == 255 && dst[4] == 255 &&
              dst[5] == 255);
        CHECK(dst[6] == 0 && dst[7] == 0 && dst[8] == 0);
        CHECK(dst[9] == 96 && dst[10] == 77 && dst[11] == 77);
        /* その場変換 (src==dst) も可。 */
        changed = cvd_convert_image(CVD_ACHROMATOPSIA, src,
                                    src, 4);
        CHECK(changed == 2);
        CHECK(src[0] == 76 && src[1] == 76 && src[2] == 76);
    }
    /* 範囲外タイプ。 */
    CHECK(px_eq(-1, 10, 20, 30, 10, 20, 30));
    CHECK(px_eq(CVD_TYPE_COUNT, 10, 20, 30, 10, 20, 30));
    {
        uint8_t buf[3] = {1, 2, 3};
        CHECK(cvd_convert_image(99, buf, buf, 1) == -1);
        CHECK(cvd_convert_image(0, NULL, buf, 1) == -1);
    }
    CHECK(strcmp(cvd_type_name(CVD_PROTANOPIA),
                 "protanopia") == 0);
    CHECK(strcmp(cvd_type_name(CVD_ACHROMATOPSIA),
                 "achromatopsia") == 0);
    CHECK(strcmp(cvd_type_name(99), "") == 0);
    printf("test_cvdcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
