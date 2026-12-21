/* PrismOS — アイコン/ピクセル編集の純粋ロジック
 * (110 本プログラム第 47 弾、72/110)。
 *
 * ピクセルは RGBA8888 (上から下)。ICO は単一画像・
 * 32 ビット BGRA + AND マスクの実在仕様で読み書きする
 * (読みは 32/24 ビット対応、複数画像入りは最大のもの)。
 * PNG/BMP は imgcore 側。整数のみ。
 */
#ifndef PRISM_PIXCORE_H
#define PRISM_PIXCORE_H

#include <stddef.h>
#include <stdint.h>

#define PIX_OK 0
#define PIX_ERR_FORMAT (-1)
#define PIX_ERR_BROKEN (-2)
#define PIX_ERR_TOO_BIG (-3)

/* RGBA を ICO へ。w/h は 1..256 (256 は 0 で表す)。
 * 戻り値は書いたバイト数、失敗は負数。 */
int pix_ico_encode(const uint8_t *rgba, int w, int h,
                   uint8_t *out, size_t cap);

/* ICO を RGBA へ。rgba は cap バイト必要。 */
int pix_ico_decode(const uint8_t *data, size_t len,
                   uint8_t *rgba, size_t cap,
                   int *w_out, int *h_out);

/* 塗りつぶし (4 方向)。塗ったピクセル数を返す。 */
int pix_flood_fill(uint8_t *rgba, int w, int h, int x, int y,
                   uint32_t color_rgba);

/* 色 0xRRGGBBAA の読み書き補助と検査和。 */
uint32_t pix_get(const uint8_t *rgba, int w, int x, int y);
void pix_set(uint8_t *rgba, int w, int x, int y,
             uint32_t color_rgba);
uint32_t pix_checksum(const uint8_t *rgba, int w, int h);
int pix_painted_count(const uint8_t *rgba, int w, int h);

#endif /* PRISM_PIXCORE_H */
