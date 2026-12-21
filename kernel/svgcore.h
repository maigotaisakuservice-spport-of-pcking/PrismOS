/* PrismOS — SVG 編集の純粋ロジック
 * (110 本プログラム第 47 弾、71/110)。
 *
 * 対応要素は rect / circle / ellipse / line / polyline /
 * text の 6 種だけ (画面にも明記する)。それ以外の要素は
 * 読み込み時に数えて報告し、黙って捨てない。座標は整数
 * ピクセル、色は 0xRRGGBB。浮動小数点は使わない。
 * text の字形描画は呼び出し側 (imgcore の 5x7 フォント)
 * が行い、ここでは図形だけをラスタライズする。
 */
#ifndef PRISM_SVGCORE_H
#define PRISM_SVGCORE_H

#include <stddef.h>
#include <stdint.h>

#define SVG_MAX_SHAPES 24
#define SVG_MAX_POINTS 8
#define SVG_TEXT_CAP 24

enum {
    SVG_SHAPE_RECT = 0,
    SVG_SHAPE_CIRCLE,
    SVG_SHAPE_ELLIPSE,
    SVG_SHAPE_LINE,
    SVG_SHAPE_POLYLINE,
    SVG_SHAPE_TEXT
};

typedef struct {
    int type;
    int x, y;   /* rect/text: 左上、circle/ellipse: 中心、
                   line: 始点、polyline: 最初の点 */
    int w, h;   /* rect: 幅高さ、circle: w=半径、
                   ellipse: w=rx h=ry、line: 終点との差 */
    uint32_t color;
    int npts;
    int pts[SVG_MAX_POINTS][2]; /* polyline の点列 */
    char text[SVG_TEXT_CAP];
} svg_shape;

/* 図形列を SVG テキストへ。戻り値は書いたバイト数
 * (終端 NUL を含まない)、足りなければ -1。 */
int svg_serialize(const svg_shape *shapes, int count,
                  int canvas_w, int canvas_h,
                  char *out, size_t cap);

/* SVG テキストを読む。戻り値は図形数、形式が違うとき
 * は -1。*unsupported_out に非対応要素の数を入れる
 * (NULL 可)。canvas_w/h は width/height 属性があれば
 * 書き換える (NULL 可)。 */
int svg_parse(const char *text, size_t len,
              svg_shape *shapes, int max_shapes,
              int *canvas_w, int *canvas_h,
              int *unsupported_out);

/* 図形を RGB888 へ描く (text は除く)。背景色で塗って
 * から順に描く。 */
void svg_rasterize(const svg_shape *shapes, int count,
                   uint8_t *rgb, int w, int h, uint32_t bg);

/* 図形の表示名 (英語・日本語)。 */
const char *svg_shape_name(int type, int ja);

#endif /* PRISM_SVGCORE_H */
