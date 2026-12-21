/* PrismOS — モザイク/ぼかしの純粋ロジック
 * (110 本プログラム第 48 弾)。
 *
 * RGB888 画像の指定範囲だけにモザイク (ブロック平均)
 * またはぼかし (ボックス平均) を適用する。範囲外の
 * ピクセルは一切変更しない。戻り値は実際に色が変わった
 * ピクセル数。浮動小数点は使わない。
 */
#ifndef PRISM_MOSAICCORE_H
#define PRISM_MOSAICCORE_H

#include <stddef.h>
#include <stdint.h>

/* 範囲 (x0,y0)-(x1,y1) (両端含む、順序不問、画像内へ
 * 切り詰め) を block x block の平均色で塗る。
 * block は 2 以上。変わったピクセル数を返す。 */
int mosaic_apply(uint8_t *rgb, int w, int h, int x0, int y0,
                 int x1, int y1, int block);

/* 範囲内を半径 radius のボックス平均でぼかす。元画像は
 * scratch (w*h*3 バイト) へ退避してから計算するので、
 * 範囲の境界でも範囲外の色は混ざらない (境界では
 * 範囲内のピクセルだけで平均する)。radius は 1 以上。
 * 変わったピクセル数を返す。 */
int blur_apply(uint8_t *rgb, int w, int h, int x0, int y0,
               int x1, int y1, int radius, uint8_t *scratch);

/* 範囲の外で orig と違うピクセル数 (検証用)。 */
int mosaic_outside_changed(const uint8_t *rgb,
                           const uint8_t *orig, int w, int h,
                           int x0, int y0, int x1, int y1);

#endif /* PRISM_MOSAICCORE_H */
