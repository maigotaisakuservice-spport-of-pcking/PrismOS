/* PrismOS - クリップボード履歴の純粋ロジック (第37弾)。 */
#ifndef PRISM_CLIPCORE_H
#define PRISM_CLIPCORE_H
#include <stdint.h>
/* 期限切れか。expire_min=0 は無期限。固定は対象外。 */
int clip_expired(uint32_t epoch, uint32_t now,
                 uint32_t expire_min, int pinned);
/* 上限超過で捨てる件数 (固定は数えない前提の単純計算)。 */
uint32_t clip_trim_count(uint32_t count, uint32_t max);
/* 次の上限候補 (5/10/20/32)。 */
uint32_t clip_next_max(uint32_t max);
/* 次の自動消去候補 (0=なし/10/60 分)。 */
uint32_t clip_next_expire(uint32_t expire_min);
#endif
