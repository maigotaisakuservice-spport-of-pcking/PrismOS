/* PrismOS - タスクスケジューラの純粋ロジック (第37弾)。 */
#ifndef PRISM_SCHEDCORE_H
#define PRISM_SCHEDCORE_H
#include <stdint.h>
#define SCHED_KIND_DAILY 0
#define SCHED_KIND_INTERVAL 1
/* 次回実行 epoch 秒。無効な入力は 0。
 * daily: 今日の hour:minute、過ぎていれば明日。
 * interval: last + interval 分 (last=0 は now + interval 分)。 */
uint32_t sched_next_run(uint32_t kind, uint32_t hour,
                        uint32_t minute, uint32_t interval_min,
                        uint32_t now, uint32_t last);
/* now が実行時刻に達したか (分単位で一致/超過)。 */
int sched_due(uint32_t next, uint32_t now);
#endif
