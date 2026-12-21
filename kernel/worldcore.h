/* PrismOS — 世界地図の純粋ロジック
 *
 * 主要国の首都位置 (緯度経度 x10) と、大陸の簡略化した
 * 輪郭ポリゴン (自前作成、経度緯度 x10) を持つ。輪郭は
 * 学習用の概形であり、国境の正確な描画ではない。
 */
#ifndef PRISM_WORLDCORE_H
#define PRISM_WORLDCORE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *name_en;
    const char *name_ja;
    const char *capital_en;
    const char *capital_ja;
    int lat10; /* 首都の緯度 x10 (北が正) */
    int lon10; /* 首都の経度 x10 (東が正) */
} world_country;

#define WORLD_COUNTRY_COUNT 51

const world_country *world_get(int index);
int world_count(void);
/* 英語名の前方一致 (大文字小文字を区別しない)。無ければ -1。 */
int world_find(const char *query);
/* 経度差を -1800..1800 に畳む。 */
int world_lon_wrap(int dlon10);
/* 投影: 中心 (clon10, clat10)、scale は 10 度あたりの
 * ピクセル数。地図矩形 (w,h) の中心を原点として返す。 */
void world_project(int lon10, int lat10, int clon10, int clat10,
                   int scale, int *x, int *y);
/* 簡略化した大陸輪郭の内側かどうか。 */
int world_is_land(int lon10, int lat10);
/* 緯度経度 x10 を "35.7" 形式へ。戻り値は長さ。 */
int world_format_deg(int deg10, char *buf, size_t cap);

#endif /* PRISM_WORLDCORE_H */
