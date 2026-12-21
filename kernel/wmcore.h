/* PrismOS — 透かし入れの純粋ロジック
 * (110 本プログラム第 47 弾、74/110)。
 *
 * RGB888 画像へ、テキストマスク (0..255) または別画像を
 * 濃さ (不透明度 %) 指定で合成する。位置は 5 か所
 * (四隅+中央)。変更されたピクセル数を返すので、
 * 合成が実際に効いたか検証できる。整数のみ。
 */
#ifndef PRISM_WMCORE_H
#define PRISM_WMCORE_H

#include <stddef.h>
#include <stdint.h>

enum {
    WM_POS_BOTTOM_RIGHT = 0,
    WM_POS_BOTTOM_LEFT,
    WM_POS_TOP_RIGHT,
    WM_POS_TOP_LEFT,
    WM_POS_CENTER
};

/* 透かしの左上位置を計算する (余白 6px、はみ出す場合は
 * 0 に寄せる)。 */
void wm_position(int img_w, int img_h, int mark_w, int mark_h,
                 int pos, int *x_out, int *y_out);

/* マスク (mark_w*mark_h バイト、255 で最大) の形に
 * color を opacity% で合成する。変更ピクセル数を返す。 */
int wm_apply_mask(uint8_t *rgb, int w, int h,
                  const uint8_t *mask, int mark_w, int mark_h,
                  int x, int y, uint32_t color, int opacity);

/* 別画像 (RGB888) を opacity% で合成する。 */
int wm_apply_image(uint8_t *rgb, int w, int h,
                   const uint8_t *stamp, int stamp_w,
                   int stamp_h, int x, int y, int opacity);

#endif /* PRISM_WMCORE_H */
