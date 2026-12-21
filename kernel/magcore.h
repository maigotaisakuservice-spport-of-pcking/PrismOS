/* PrismOS — 拡大鏡の純粋ロジック
 *
 * 取り込んだ画面画像 (320x200) の一部を倍率指定で
 * 拡大する座標変換と、反転表示の色変換。
 */
#ifndef PRISM_MAGCORE_H
#define PRISM_MAGCORE_H

#include <stddef.h>
#include <stdint.h>

#define MAG_MIN_ZOOM 2
#define MAG_MAX_ZOOM 8

/* 倍率を 2..8 に丸める。 */
int mag_clamp_zoom(int zoom);
/* 中心 (cx,cy) と倍率から、表示領域 (dst_w x dst_h) に
 * 映る元画像の左上座標を求める (端で丸める)。 */
void mag_source_origin(int img_w, int img_h, int cx, int cy,
                       int zoom, int dst_w, int dst_h,
                       int *ox, int *oy);
/* 表示座標 (dx,dy) に対応する元画像座標。 */
void mag_map(int ox, int oy, int zoom, int dx, int dy,
             int *sx, int *sy);
/* 反転表示の色 (RGB 各成分を反転)。 */
uint32_t mag_invert(uint32_t rgb);

#endif /* PRISM_MAGCORE_H */
