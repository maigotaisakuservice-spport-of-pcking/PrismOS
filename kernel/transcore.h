/* PrismOS — 音声文字起こしの純粋ロジック
 *
 * 自動音声認識は無いため、録音の波形を見ながら
 * タイムスタンプ付き字幕を手で付ける方式。WAV
 * (8bit モノラル) の解析と字幕の保存/読込を持つ。
 */
#ifndef PRISM_TRANSCORE_H
#define PRISM_TRANSCORE_H

#include <stddef.h>
#include <stdint.h>

#define TRANS_MAX 64
#define TRANS_TEXT_MAX 128

typedef struct {
    int start_ms;
    char text[TRANS_TEXT_MAX];
} trans_caption;

typedef struct {
    trans_caption items[TRANS_MAX];
    int count;
} trans_list;

void trans_init(trans_list *list);
/* 字幕追加 (開始時刻順に挿入)。戻り値は index。 */
int trans_add(trans_list *list, int start_ms,
              const char *text);
int trans_remove(trans_list *list, int index);
/* TSV 保存/読込。 */
int trans_serialize(const trans_list *list, char *buf,
                    size_t cap);
int trans_parse(trans_list *list, const char *buf,
                size_t len);
/* WAV データ部の位置と長さ、サンプルレートを求める。
 * 成功したら 0。8bit モノラル前提。 */
int trans_wav_info(const uint8_t *data, size_t len,
                   size_t *data_off, size_t *data_len,
                   int *sample_rate);
/* 波形のピーク列 (0..127) を bins 個求める。 */
int trans_peaks(const uint8_t *samples, size_t len,
                int *out, int bins);

#endif /* PRISM_TRANSCORE_H */
