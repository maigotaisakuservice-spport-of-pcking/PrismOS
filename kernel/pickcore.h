/* PrismOS — カラーピッカーの純粋ロジック
 * (110 本プログラム第 49 弾、80/110)。
 * RGB から HSV への変換、16 進表記、取得履歴の
 * 管理を整数演算のみで行う。 */
#ifndef PRISM_PICKCORE_H
#define PRISM_PICKCORE_H

#include <stddef.h>
#include <stdint.h>

#define PICK_HIST_MAX 12

/* rgb (0xRRGGBB) を HSV へ。h は 0..359、s/v は 0..255。 */
void pick_rgb_to_hsv(uint32_t rgb, int *h, int *s, int *v);

/* "#RRGGBB" を out[8] へ書く。 */
void pick_format_hex(uint32_t rgb, char out[8]);

/* "#RRGGBB" / "RRGGBB" を読む。成功したら 1。 */
int pick_parse_hex(const char *s, uint32_t *out);

/* 履歴へ追加する (先頭が最新、重複は先頭へ移動、
 * 上限 PICK_HIST_MAX)。新しい件数を返す。 */
int pick_hist_push(uint32_t *hist, int count, uint32_t rgb);

#endif /* PRISM_PICKCORE_H */
