/* PrismOS — カラーパレットの純粋ロジック
 * (110 本プログラム第 47 弾、73/110)。
 *
 * 色は 0xRRGGBB。HSV は H=0..359、S/V=0..255 の整数。
 * 配色提案は色相回転 (補色・類似・トライアド・分割補色)
 * と明度違い。パレットファイルは 1 行 1 色の #RRGGBB。
 * 浮動小数点は使わない。
 */
#ifndef PRISM_PALCORE_H
#define PRISM_PALCORE_H

#include <stddef.h>
#include <stdint.h>

#define PAL_MAX_COLORS 16

void pal_rgb_to_hsv(uint32_t rgb, int *h, int *s, int *v);
uint32_t pal_hsv_to_rgb(int h, int s, int v);
uint32_t pal_rotate_hue(uint32_t rgb, int degrees);
/* 明度を pct% にする (0..200)。 */
uint32_t pal_shade(uint32_t rgb, int pct);

/* "#RRGGBB" / "RRGGBB" を読む。成功したら 0。 */
int pal_parse_hex(const char *s, uint32_t *rgb_out);
/* "#RRGGBB" を書く (out は 8 バイト以上)。 */
void pal_format_hex(uint32_t rgb, char *out);

/* パレットをテキストへ / テキストから。戻り値は
 * バイト数 / 色数、失敗は -1。壊れた行は数えて
 * *bad_out に入れる (NULL 可)。 */
int pal_serialize(const uint32_t *colors, int count,
                  char *out, size_t cap);
int pal_parse(const char *text, size_t len, uint32_t *colors,
              int max_colors, int *bad_out);

#endif /* PRISM_PALCORE_H */
