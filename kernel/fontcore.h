/* PrismOS - フォント管理の純粋ロジック (第37弾)。 */
#ifndef PRISM_FONTCORE_H
#define PRISM_FONTCORE_H
#include <stdint.h>
/* コードポイントの分類: 0=ASCII 1=かな 2=漢字 3=その他 */
int font_classify(uint32_t cp);
/* カバー率 (パーミル、切り捨て)。total=0 は 0。 */
uint32_t font_coverage_permille(uint32_t have, uint32_t total);
/* プレビュー寸法の次の候補 (12..48)。dir>0 で大きく。 */
uint32_t font_next_px(uint32_t px, int dir);
#endif
