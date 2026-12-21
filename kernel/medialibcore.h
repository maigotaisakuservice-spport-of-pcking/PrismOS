/* PrismOS — メディア分類の純粋ロジック (第46弾)。
 * 拡張子から画像・音声・動画へ分類し、名前検索の
 * 部分一致 (ASCII 大文字小文字無視) を行う。 */
#ifndef PRISM_MEDIALIBCORE_H
#define PRISM_MEDIALIBCORE_H

#include <stddef.h>
#include <stdint.h>

#define MEDIA_NONE 0
#define MEDIA_IMAGE 1
#define MEDIA_AUDIO 2
#define MEDIA_VIDEO 3

/* 対応形式だけを返す (画像 BMP/PNG/PPM、音声 WAV/MP3、
 * 動画 PV1)。それ以外は MEDIA_NONE。 */
int media_classify(const char *name);
int media_name_matches(const char *name, const char *query);

#endif
