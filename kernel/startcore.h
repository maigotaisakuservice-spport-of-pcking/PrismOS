/* PrismOS — スタートアップ設定の純粋ロジック
 *
 * 110 本プログラム第 31 弾。startup.txt の書式は
 * 1 行 1 件で、有効なものはアプリキーそのまま、
 * 無効なものは先頭に '#' を付けた行とする。行の
 * 順序がログイン時の起動順になる。未知のキーも
 * 保持する (将来のアプリや、消えたアプリの記録を
 * 黙って落とさない)。壊れた行は数えて報告し、
 * 保存時には落とす (解釈できない行を起動対象に
 * しないため)。重複キーは最初の行を正とする。
 */
#ifndef PRISM_STARTCORE_H
#define PRISM_STARTCORE_H

#include <stddef.h>
#include <stdint.h>

#define STARTCORE_MAX 128
#define STARTCORE_KEY_CAP 32

typedef struct {
    char key[STARTCORE_KEY_CAP];
    uint8_t enabled;
} startcore_entry;

typedef struct {
    startcore_entry entries[STARTCORE_MAX];
    int count;
    int corrupt;  /* 解釈できなかった行の数 */
    int overflow; /* 上限を超えて保持できなかった件数 */
} startcore_state;

/* キーとして使える文字列か (英小文字・数字・_-)。 */
int startcore_key_ok(const char *key);

/* テキストを解釈する。state は毎回初期化される。 */
void startcore_parse(const char *text, size_t len,
                     startcore_state *state);

/* キーの位置。無ければ -1。 */
int startcore_find(const startcore_state *state,
                   const char *key);

/* 有効かどうか (記録が無ければ 0)。 */
int startcore_enabled(const startcore_state *state,
                      const char *key);

/* 有効/無効を設定する。新規キーは末尾へ足す
 * (起動順の最後)。成功したら 0、上限超過や
 * 不正なキーは -1。 */
int startcore_set(startcore_state *state, const char *key,
                  int enabled);

/* 有効な件数。 */
int startcore_enabled_count(const startcore_state *state);

/* テキストへ書き出す。戻り値は必要な長さ
 * (cap に収まらない場合は cap 以上を返す)。 */
size_t startcore_serialize(const startcore_state *state,
                           char *buf, size_t cap);

#endif /* PRISM_STARTCORE_H */
