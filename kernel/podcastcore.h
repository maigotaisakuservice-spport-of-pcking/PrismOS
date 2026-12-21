/* PrismOS — ポッドキャストの純粋ロジック (第46弾)。
 * RSS 2.0 フィードからエピソード (題名・enclosure URL・
 * 種別) を取り出す。XML の完全な解析ではなく、item と
 * title/enclosure の走査に限る (CDATA・実体参照の基本
 * 形に対応)。浮動小数点なし。 */
#ifndef PRISM_PODCASTCORE_H
#define PRISM_PODCASTCORE_H

#include <stddef.h>
#include <stdint.h>

#define POD_MAX_EPISODES 32
#define POD_TITLE_MAX 96
#define POD_URL_MAX 256

typedef struct {
    char title[POD_TITLE_MAX];
    char url[POD_URL_MAX];
    char type[32];
} pod_episode;

/* フィード題名とエピソード一覧。戻り値は件数。 */
int pod_parse_feed(const char *xml, size_t len,
                   char *feed_title, size_t title_cap,
                   pod_episode *eps, int max_eps);
/* URL が再生対応 (.wav) か。 */
int pod_url_playable(const char *url);

#endif
