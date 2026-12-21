/* PrismOS — 音楽タグの純粋ロジック (110 本第 46 弾)。
 * WAV の LIST/INFO と MP3 の ID3v2.3/2.4 を読み書きする。
 * 文字列は UTF-8 のまま保持する (WAV INFO は本来 ANSI
 * だが、本 OS では UTF-8 で書く旨を UI に明記する。
 * ID3 は encoding 3 = UTF-8 で書く)。浮動小数点なし。 */
#ifndef PRISM_TAGEDITCORE_H
#define PRISM_TAGEDITCORE_H

#include <stddef.h>
#include <stdint.h>

#define TAG_FIELD_MAX 96
#define TAG_OK 0
#define TAG_ERR_FORMAT (-1)
#define TAG_ERR_BROKEN (-2)
#define TAG_ERR_NOMEM (-3)

typedef struct {
    char title[TAG_FIELD_MAX];
    char artist[TAG_FIELD_MAX];
    char album[TAG_FIELD_MAX];
    char year[TAG_FIELD_MAX];
    char genre[TAG_FIELD_MAX];
    char comment[TAG_FIELD_MAX];
    int has_tags;
} music_tags;

/* 拡張子から形式: 0=WAV, 1=MP3, -1=対象外。 */
int tag_fmt_from_name(const char *name);
/* タグを読む。タグが無ければ空で TAG_OK。 */
int tag_read(const uint8_t *data, size_t len, int fmt,
             music_tags *out);
/* タグを書き換えた全体を out へ。戻り値は長さ、失敗は負。
 * 音声データ部分はそのまま写す。空欄の項目は書かない。 */
int tag_write(const uint8_t *data, size_t len, int fmt,
              const music_tags *tags, uint8_t *out,
              size_t cap);

#endif
