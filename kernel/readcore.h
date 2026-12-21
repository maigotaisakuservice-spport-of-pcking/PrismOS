/* PrismOS — スクリーンリーダーの純粋ロジック
 *
 * 画面要素の一覧とフォーカス移動、読み上げ速度、
 * アナウンス文の組み立て。音声合成は無いため、
 * アナウンスは大きな文字のキャプション表示と
 * ナレーター委譲 (シェル側キャプション) で行う。
 */
#ifndef PRISM_READCORE_H
#define PRISM_READCORE_H

#include <stddef.h>
#include <stdint.h>

#define READ_MAX 64
#define READ_NAME_MAX 64
#define READ_KIND_MAX 24

typedef struct {
    char name[READ_NAME_MAX];
    char kind[READ_KIND_MAX];
} read_element;

typedef struct {
    read_element items[READ_MAX];
    int count;
    int focus; /* -1 = なし */
    int rate;  /* 1..10 */
    int auto_advance;
} read_state;

void read_init(read_state *st);
/* 要素追加。戻り値は index、満杯/名前空は -1。 */
int read_add(read_state *st, const char *name,
             const char *kind);
/* フォーカス移動 (端で折り返す)。新しい focus を返す。 */
int read_move(read_state *st, int delta);
/* 速度設定 (1..10 に丸める)。 */
int read_set_rate(read_state *st, int rate);
/* 自動送りの間隔 (ティック数)。速いほど短い。 */
int read_auto_interval(const read_state *st);
/* "名前 (種別) 3/12" 形式のアナウンス文。長さを返す。 */
int read_announce(const read_state *st, char *buf,
                  size_t cap);

#endif /* PRISM_READCORE_H */
