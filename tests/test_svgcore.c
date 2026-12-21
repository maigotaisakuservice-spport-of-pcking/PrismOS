/* svgcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "svgcore.h"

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
    svg_shape shapes[6];
    memset(shapes, 0, sizeof(shapes));
    shapes[0].type = SVG_SHAPE_RECT;
    shapes[0].x = 10; shapes[0].y = 20;
    shapes[0].w = 30; shapes[0].h = 40;
    shapes[0].color = 0xFF0000;
    shapes[1].type = SVG_SHAPE_CIRCLE;
    shapes[1].x = 100; shapes[1].y = 50; shapes[1].w = 25;
    shapes[1].color = 0x00FF00;
    shapes[2].type = SVG_SHAPE_ELLIPSE;
    shapes[2].x = 200; shapes[2].y = 60;
    shapes[2].w = 40; shapes[2].h = 15;
    shapes[2].color = 0x0000FF;
    shapes[3].type = SVG_SHAPE_LINE;
    shapes[3].x = 5; shapes[3].y = 5;
    shapes[3].w = 50; shapes[3].h = 30;
    shapes[3].color = 0x123456;
    shapes[4].type = SVG_SHAPE_POLYLINE;
    shapes[4].color = 0xABCDEF;
    shapes[4].npts = 3;
    shapes[4].pts[0][0] = 1; shapes[4].pts[0][1] = 2;
    shapes[4].pts[1][0] = 30; shapes[4].pts[1][1] = 40;
    shapes[4].pts[2][0] = 60; shapes[4].pts[2][1] = 10;
    shapes[4].x = 1; shapes[4].y = 2;
    shapes[5].type = SVG_SHAPE_TEXT;
    shapes[5].x = 15; shapes[5].y = 90; shapes[5].h = 14;
    shapes[5].color = 0x000000;
    strcpy(shapes[5].text, "A & B <C>");

    char buf[4096];
    int n = svg_serialize(shapes, 6, 320, 200, buf,
                          sizeof(buf));
    check(n > 0, "serialize ok");
    check(strstr(buf, "<rect x=\"10\"") != NULL, "rect tag");
    check(strstr(buf, "fill=\"#FF0000\"") != NULL, "rect fill");
    check(strstr(buf, "A &amp; B &lt;C&gt;") != NULL,
          "text escaped");
    check(svg_serialize(shapes, 6, 320, 200, buf, 16) == -1,
          "serialize too small");

    svg_shape back[SVG_MAX_SHAPES];
    int cw = 0, ch = 0, unsup = -1;
    int got = svg_parse(buf, (size_t)strlen(buf), back,
                        SVG_MAX_SHAPES, &cw, &ch, &unsup);
    /* buf は小さい容量で失敗した書き出しで壊れている
     * ため、もう一度書き出す。 */
    n = svg_serialize(shapes, 6, 320, 200, buf, sizeof(buf));
    got = svg_parse(buf, (size_t)n, back, SVG_MAX_SHAPES,
                    &cw, &ch, &unsup);
    check(got == 6, "roundtrip count");
    check(cw == 320 && ch == 200, "roundtrip canvas");
    check(unsup == 0, "roundtrip unsupported 0");
    check(back[0].type == SVG_SHAPE_RECT && back[0].x == 10 &&
              back[0].w == 30 && back[0].color == 0xFF0000,
          "roundtrip rect");
    check(back[1].type == SVG_SHAPE_CIRCLE &&
              back[1].w == 25 && back[1].color == 0x00FF00,
          "roundtrip circle");
    check(back[2].w == 40 && back[2].h == 15,
          "roundtrip ellipse");
    check(back[3].w == 50 && back[3].h == 30 &&
              back[3].color == 0x123456,
          "roundtrip line");
    check(back[4].npts == 3 && back[4].pts[1][0] == 30 &&
              back[4].pts[2][1] == 10,
          "roundtrip polyline");
    check(strcmp(back[5].text, "A & B <C>") == 0,
          "roundtrip text unescaped");

    const char *ext =
        "<svg width=\"100\" height=\"80\">"
        "<rect x=\"1\" y=\"2\" width=\"3\" height=\"4\" "
        "fill=\"#0F0\"/>"
        "<path d=\"M0 0 L9 9\"/>"
        "<image href=\"x.png\"/>"
        "</svg>";
    got = svg_parse(ext, strlen(ext), back, SVG_MAX_SHAPES,
                    &cw, &ch, &unsup);
    check(got == 1, "external count");
    check(unsup == 2, "external unsupported counted");
    check(back[0].color == 0x00FF00, "short hex color");
    check(cw == 100 && ch == 80, "external canvas");
    check(svg_parse("not svg", 7, back, 4, NULL, NULL,
                    NULL) == -1,
          "non-svg rejected");

    static uint8_t rgb[320 * 200 * 3];
    svg_rasterize(shapes, 6, rgb, 320, 200, 0xFFFFFF);
    check(px(rgb, 320, 15, 25) == 0xFF0000, "raster rect");
    check(px(rgb, 320, 100, 50) == 0x00FF00, "raster circle");
    check(px(rgb, 320, 200, 60) == 0x0000FF, "raster ellipse");
    check(px(rgb, 320, 319, 199) == 0xFFFFFF, "raster bg");
    check(px(rgb, 320, 100, 20) == 0xFFFFFF,
          "raster outside circle");
    printf("test_svgcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
