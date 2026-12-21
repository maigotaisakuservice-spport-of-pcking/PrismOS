/* imgcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "imgcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static uint8_t rgb[320 * 200 * 3];
static uint8_t rgb2[320 * 200 * 3];
static uint8_t enc[262144];
static uint8_t scratch[262144];

static void fill_gradient(int w, int h) {
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
            p[0] = (uint8_t)(x * 255 / (w - 1));
            p[1] = (uint8_t)(y * 255 / (h - 1));
            p[2] = 128;
        }
    }
}

int main(void) {
    int w = 0, h = 0;

    check(img_fmt_from_name("a.bmp") == IMG_FMT_BMP, "fmt bmp");
    check(img_fmt_from_name("a.PNG") == IMG_FMT_PNG, "fmt png");
    check(img_fmt_from_name("a.ppm") == IMG_FMT_PPM, "fmt ppm");
    check(img_fmt_from_name("a.jpg") == -1, "fmt jpg refused");
    check(img_fmt_from_name("noext") == -1, "fmt noext");

    /* BMP 往復。 */
    fill_gradient(64, 48);
    int n = img_encode(IMG_FMT_BMP, rgb, 64, 48, enc, sizeof(enc),
                       scratch, sizeof(scratch));
    check(n == 54 + 192 * 48, "bmp encode size");
    check(img_decode(enc, (size_t)n, rgb2, sizeof(rgb2), &w, &h,
                     scratch, sizeof(scratch)) == IMG_OK &&
              w == 64 && h == 48,
          "bmp decode dims");
    check(memcmp(rgb, rgb2, 64 * 48 * 3) == 0, "bmp roundtrip");

    /* PNG 往復と、単色では BMP よりずっと小さいこと。 */
    n = img_encode(IMG_FMT_PNG, rgb, 64, 48, enc, sizeof(enc),
                   scratch, sizeof(scratch));
    check(n > 0 && enc[0] == 0x89 && enc[1] == 'P', "png encode");
    check(img_decode(enc, (size_t)n, rgb2, sizeof(rgb2), &w, &h,
                     scratch, sizeof(scratch)) == IMG_OK &&
              w == 64 && h == 48,
          "png decode dims");
    check(memcmp(rgb, rgb2, 64 * 48 * 3) == 0, "png roundtrip");
    memset(rgb, 200, 64 * 48 * 3);
    int png_flat = img_encode(IMG_FMT_PNG, rgb, 64, 48, enc,
                              sizeof(enc), scratch,
                              sizeof(scratch));
    check(png_flat > 0 && png_flat < (54 + 192 * 48) / 4,
          "png flat much smaller than bmp");

    /* PPM 往復。 */
    fill_gradient(17, 9);
    n = img_encode(IMG_FMT_PPM, rgb, 17, 9, enc, sizeof(enc),
                   scratch, sizeof(scratch));
    check(n > 0 && enc[0] == 'P' && enc[1] == '6', "ppm encode");
    check(img_decode(enc, (size_t)n, rgb2, sizeof(rgb2), &w, &h,
                     scratch, sizeof(scratch)) == IMG_OK &&
              w == 17 && h == 9 &&
              memcmp(rgb, rgb2, 17 * 9 * 3) == 0,
          "ppm roundtrip");
    /* P3 (テキスト) も読める。 */
    const char *p3 = "P3\n2 1\n255\n255 0 0 0 255 0\n";
    check(img_decode((const uint8_t *)p3, strlen(p3), rgb2,
                     sizeof(rgb2), &w, &h, scratch,
                     sizeof(scratch)) == IMG_OK &&
              w == 2 && rgb2[0] == 255 && rgb2[4] == 255,
          "ppm p3 decode");

    /* 壊れた入力・未対応形式の拒否。 */
    const uint8_t junk[] = {0xFF, 0xD8, 0xFF, 0xE0, 0, 0, 0, 0};
    check(img_decode(junk, sizeof(junk), rgb2, sizeof(rgb2), &w,
                     &h, scratch, sizeof(scratch)) ==
              IMG_ERR_FORMAT,
          "jpeg magic refused");
    fill_gradient(64, 48);
    n = img_encode(IMG_FMT_BMP, rgb, 64, 48, enc, sizeof(enc),
                   scratch, sizeof(scratch));
    check(img_decode(enc, 100, rgb2, sizeof(rgb2), &w, &h, scratch,
                     sizeof(scratch)) == IMG_ERR_BROKEN,
          "truncated bmp refused");
    check(img_decode(enc, (size_t)n, rgb2, 100, &w, &h, scratch,
                     sizeof(scratch)) == IMG_ERR_TOO_BIG,
          "oversize for buffer refused");

    /* 拡縮: 4x4 の単色を 2x2 にしても色は同じ、拡大も。 */
    memset(rgb, 90, 4 * 4 * 3);
    img_resize(rgb, 4, 4, rgb2, 2, 2);
    check(rgb2[0] == 90 && rgb2[11] == 90, "resize down solid");
    img_resize(rgb, 4, 4, rgb2, 8, 8);
    check(rgb2[0] == 90 && rgb2[8 * 8 * 3 - 1] == 90,
          "resize up solid");
    /* 左半分黒・右半分白を 2x1 へ: 平均が分かれる。 */
    memset(rgb, 0, 4 * 4 * 3);
    for (int y = 0; y < 4; y++) {
        for (int x = 2; x < 4; x++) {
            memset(rgb + ((size_t)y * 4 + (size_t)x) * 3u, 255, 3);
        }
    }
    img_resize(rgb, 4, 4, rgb2, 2, 1);
    check(rgb2[0] == 0 && rgb2[3] == 255, "resize averages halves");

    /* 量子化で値が段に寄る。 */
    rgb[0] = 100; rgb[1] = 200; rgb[2] = 30;
    img_quantize(rgb, 1, 2);
    check(rgb[0] == 85 && rgb[1] == 170 && rgb[2] == 0,
          "quantize 2bit");

    /* 調整: 明るさで平均が上がり、白黒で成分が揃う。 */
    memset(rgb, 100, 16 * 16 * 3);
    img_adjust(rgb2, rgb, 256, 50, 0, 0, 0, 0);
    check(img_mean(rgb2, 256, 0) > 100, "brightness raises mean");
    img_adjust(rgb2, rgb, 256, -50, 0, 0, 0, 0);
    check(img_mean(rgb2, 256, 0) < 100, "brightness lowers mean");
    rgb[0] = 200; rgb[1] = 50; rgb[2] = 50;
    img_adjust(rgb2, rgb, 1, 0, 0, 0, 0, 1);
    check(rgb2[0] == rgb2[1] && rgb2[1] == rgb2[2], "gray filter");
    img_adjust(rgb2, rgb, 1, 0, 0, 0, 0, 3);
    check(rgb2[0] == 55 && rgb2[1] == 205, "invert filter");
    img_adjust(rgb2, rgb, 1, 0, 0, -100, 0, 0);
    check(rgb2[0] == rgb2[1], "saturation -100 is gray");
    img_adjust(rgb2, rgb, 1, 0, 0, 0, 100, 0);
    check(rgb2[0] > 200 && rgb2[2] < 50, "warm temperature");

    /* 幾何: 回転で寸法が入れ替わり、反転・切り抜き。 */
    memset(rgb, 0, 4 * 2 * 3);
    rgb[0] = 255; /* 左上だけ赤 */
    w = 4; h = 2;
    img_rotate90(rgb, &w, &h, scratch);
    check(w == 2 && h == 4, "rotate dims");
    /* 時計回り: 左上 -> 右上 (x=1,y=0) */
    check(rgb[3] == 255, "rotate moves pixel");
    img_flip_h(rgb, w, h);
    check(rgb[0] == 255, "flip h moves pixel");
    img_flip_v(rgb, w, h);
    check(rgb[(size_t)(h - 1) * (size_t)w * 3u] == 255,
          "flip v moves pixel");
    w = 100; h = 80;
    img_crop_center(rgb, &w, &h, 50);
    check(w == 50 && h == 40, "crop center dims");

    /* 注釈: 矢印・矩形・楕円・文字・モザイクで色が付く。 */
    memset(rgb, 255, 100 * 60 * 3);
    img_draw_arrow(rgb, 100, 60, 5, 5, 60, 40, 0xFF0000, 3);
    check(img_count_near(rgb, 100 * 60, 0xFF0000, 0) > 50,
          "arrow drawn");
    img_draw_rect(rgb, 100, 60, 10, 10, 90, 50, 0x0000FF, 3);
    check(img_count_near(rgb, 100 * 60, 0x0000FF, 0) > 100,
          "rect drawn");
    img_draw_ellipse(rgb, 100, 60, 20, 10, 80, 50, 0x00AA00, 3);
    check(img_count_near(rgb, 100 * 60, 0x00AA00, 0) > 50,
          "ellipse drawn");
    img_draw_text(rgb, 100, 60, 5, 45, "OK 1", 0xFF00FF, 2);
    check(img_count_near(rgb, 100 * 60, 0xFF00FF, 0) > 30,
          "text drawn");
    /* モザイク: 市松模様が平均色に均される。 */
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            uint8_t v = ((x + y) & 1) ? 255 : 0;
            memset(rgb + ((size_t)y * 100 + (size_t)x) * 3u, v, 3);
        }
    }
    img_mosaic(rgb, 100, 60, 0, 0, 15, 15, 8);
    check(rgb[0] > 100 && rgb[0] < 160 && rgb[0] == rgb[3],
          "mosaic averages block");

    printf("test_imgcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
