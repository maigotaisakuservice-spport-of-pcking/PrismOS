/* PrismOS — 画像の純粋ロジック (110 本プログラム第 45 弾)。
 *
 * スクリーンショット編集・画像一括変換・画像圧縮・
 * 写真調整の 4 アプリで共有する。ピクセルは RGB888
 * (上から下、行は詰めて並ぶ) で扱う。
 *
 * 対応形式 (実在する範囲だけ):
 *   - BMP: 24/32 ビット無圧縮の読み書き
 *   - PNG: 非インターレースの読み (色タイプ 0/2/3/4/6、
 *     ビット深度 1/2/4/8/16。α は白地に合成) と
 *     24 ビット RGB の書き (行フィルタ + DEFLATE)
 *   - PPM: P6/P3 (maxval 255 以下) の読み、P6 の書き
 * それ以外 (JPEG 等) はデコーダが無いため拒否する。
 * 圧縮・展開は既存の shell/inflate.c・shell/deflate.c。
 * 浮動小数点は使わない。
 */
#ifndef PRISM_IMGCORE_H
#define PRISM_IMGCORE_H

#include <stddef.h>
#include <stdint.h>

#define IMG_FMT_BMP 0
#define IMG_FMT_PNG 1
#define IMG_FMT_PPM 2

/* 失敗理由 (負数)。UI でそのまま理由表示に使う。 */
#define IMG_OK 0
#define IMG_ERR_FORMAT (-1)  /* 形式が違う/未対応 */
#define IMG_ERR_BROKEN (-2)  /* 壊れている */
#define IMG_ERR_TOO_BIG (-3) /* 上限を超える */
#define IMG_ERR_NOMEM (-4)   /* 出力先が足りない */

/* 拡張子から形式。分からなければ -1。 */
int img_fmt_from_name(const char *name);
const char *img_fmt_ext(int fmt); /* ".bmp" 等 */

/* 画像を RGB888 へ復号する。rgb は w*h*3 バイト必要で、
 * cap を超える画像は IMG_ERR_TOO_BIG。scratch は PNG の
 * IDAT 連結と展開に使う作業領域 (呼び出し側が用意)。
 * 成功したら IMG_OK で *w_out / *h_out が入る。 */
int img_decode(const uint8_t *data, size_t len, uint8_t *rgb,
               size_t cap, int *w_out, int *h_out,
               uint8_t *scratch, size_t scratch_cap);

/* RGB888 を符号化する。戻り値は書いたバイト数、失敗は
 * 負数。PNG は scratch にフィルタ済み生データを置く。 */
int img_encode(int fmt, const uint8_t *rgb, int w, int h,
               uint8_t *out, size_t cap, uint8_t *scratch,
               size_t scratch_cap);

/* 拡縮 (縮小は面積平均、拡大は最近傍)。dst は dw*dh*3。 */
void img_resize(const uint8_t *src, int sw, int sh, uint8_t *dst,
                int dw, int dh);

/* 色深度を落とす (bits は 1..8)。圧縮の品質指定用。 */
void img_quantize(uint8_t *rgb, size_t pixels, int bits);

/* 写真調整。bright/contrast/sat/temp は -100..100、
 * filter は 0=なし 1=白黒 2=セピア 3=反転。 */
void img_adjust(uint8_t *dst, const uint8_t *src, size_t pixels,
                int bright, int contrast, int sat, int temp,
                int filter);

/* 幾何変換 (scratch は rgb と同じ大きさ必要)。回転は
 * 90 度時計回りで w/h が入れ替わる。切り抜きは中央。 */
void img_rotate90(uint8_t *rgb, int *w, int *h, uint8_t *scratch);
void img_flip_h(uint8_t *rgb, int w, int h);
void img_flip_v(uint8_t *rgb, int w, int h);
void img_crop_center(uint8_t *rgb, int *w, int *h, int keep_pct);

/* 注釈描画 (色は 0xRRGGBB)。 */
void img_draw_line(uint8_t *rgb, int w, int h, int x0, int y0,
                   int x1, int y1, uint32_t color, int thick);
void img_draw_rect(uint8_t *rgb, int w, int h, int x0, int y0,
                   int x1, int y1, uint32_t color, int thick);
void img_draw_ellipse(uint8_t *rgb, int w, int h, int x0, int y0,
                      int x1, int y1, uint32_t color, int thick);
void img_draw_arrow(uint8_t *rgb, int w, int h, int x0, int y0,
                    int x1, int y1, uint32_t color, int thick);
void img_mosaic(uint8_t *rgb, int w, int h, int x0, int y0,
                int x1, int y1, int block);
/* 5x7 の英数字フォントで文字を焼き込む (小文字は大文字化、
 * 未対応の文字は空白)。scale は 1 以上。 */
void img_draw_text(uint8_t *rgb, int w, int h, int x, int y,
                   const char *text, uint32_t color, int scale);

/* 計測: チャンネル平均 (0=R 1=G 2=B) と、色に近い
 * ピクセル数 (各成分の差が tol 以内)。 */
int img_mean(const uint8_t *rgb, size_t pixels, int channel);
size_t img_count_near(const uint8_t *rgb, size_t pixels,
                      uint32_t color, int tol);

#endif /* PRISM_IMGCORE_H */
