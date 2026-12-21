/* PrismOS — 色覚シミュレーションの純粋ロジック
 * (110 本プログラム第 53 弾、96/110)。
 *
 * 色覚タイプ別の近似変換行列 (Vienot/Brettel 系の
 * 簡略行列として広く使われる値) を 1000 倍の固定
 * 小数点整数で持ち、RGB888 ピクセルへ適用する。
 * 各行の係数和は 1000 なので白・黒・灰色は不変。
 * これは近似であり、個人の見え方や医療的な判定を
 * 保証するものではない。浮動小数点は使わない。
 */
#ifndef PRISM_CVDCORE_H
#define PRISM_CVDCORE_H

#include <stddef.h>
#include <stdint.h>

#define CVD_TYPE_COUNT 7
#define CVD_PROTANOPIA 0    /* 1 型 (赤錐体なし) */
#define CVD_PROTANOMALY 1   /* 1 型弱 */
#define CVD_DEUTERANOPIA 2  /* 2 型 (緑錐体なし) */
#define CVD_DEUTERANOMALY 3 /* 2 型弱 */
#define CVD_TRITANOPIA 4    /* 3 型 (青錐体なし) */
#define CVD_TRITANOMALY 5   /* 3 型弱 */
#define CVD_ACHROMATOPSIA 6 /* 1 色覚 (全色盲) */

/* 1 ピクセルを変換する。type が範囲外なら入力を
 * そのまま返す。 */
void cvd_convert_pixel(int type, uint8_t r, uint8_t g,
                       uint8_t b, uint8_t *out_r,
                       uint8_t *out_g, uint8_t *out_b);

/* RGB888 画像全体を変換する (src と dst は同じでも
 * よい)。pixels はピクセル数。実際に色が変わった
 * ピクセル数を返す。type が範囲外なら -1。 */
int cvd_convert_image(int type, uint8_t *dst,
                      const uint8_t *src, size_t pixels);

/* タイプ名 (英語)。範囲外は空文字列。 */
const char *cvd_type_name(int type);

#endif /* PRISM_CVDCORE_H */
