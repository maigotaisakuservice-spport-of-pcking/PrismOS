/* PrismOS — 抽選/ルーレットの純粋ロジック。
 * 候補リスト、棄却サンプリングによる偏りのない
 * 抽選、結果履歴。乱数源は呼び出し側が渡す
 * (ゲストは時刻と tick から種を作る)。整数演算のみ。 */
#ifndef PRISM_ROULETTECORE_H
#define PRISM_ROULETTECORE_H

#include <stddef.h>
#include <stdint.h>

#define ROULETTE_MAX 24
#define ROULETTE_NAME 48
#define ROULETTE_HISTORY 16

typedef struct {
    char names[ROULETTE_MAX][ROULETTE_NAME];
    int count;
    int history[ROULETTE_HISTORY]; /* 候補番号、新しい順 */
    int history_count;
    int draws;
    uint32_t rng;
} roulette_state;

void roulette_init(roulette_state *r, uint32_t seed);
/* 候補追加。成功したら番号、失敗したら -1。 */
int roulette_add(roulette_state *r, const char *name);
int roulette_remove(roulette_state *r, int index);
/* 次の 32bit 乱数 (xorshift32)。 */
uint32_t roulette_next(roulette_state *r);
/* 0..n-1 の偏りのない値 (棄却サンプリング)。 */
int roulette_below(roulette_state *r, int n);
/* 抽選して履歴へ記録。候補が無ければ -1。 */
int roulette_draw(roulette_state *r);
/* 候補と履歴をテキストへ。戻り値は長さ。 */
int roulette_serialize(const roulette_state *r, char *buf,
                       size_t cap);
int roulette_parse(roulette_state *r, const char *buf,
                   size_t len);

#endif
