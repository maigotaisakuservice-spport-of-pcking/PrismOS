/* PrismOS — プログラミング学習の純粋ロジック
 *
 * 学習用の簡易言語 (自前実装) のインタプリタと段階式
 * レッスン。言語仕様 (UI にも明記):
 *   let 名前 = 式        変数への代入
 *   print 式 / print "文字列"
 *   if 式 比較 式 ... else ... end
 *   repeat 回数 ... end
 * 式は整数の四則演算・剰余・括弧・単項マイナスと変数。
 * 比較は == != < <= > >=。文字列は print のみ。
 */
#ifndef PRISM_PROGCORE_H
#define PRISM_PROGCORE_H

#include <stddef.h>
#include <stdint.h>

#define PROG_LESSONS 6
#define PROG_OUT_MAX 1024

typedef struct {
    const char *title_en;
    const char *title_ja;
    const char *goal_en;
    const char *goal_ja;
    const char *starter;
    const char *expected; /* 期待する出力 (改行区切り) */
} prog_lesson;

const prog_lesson *prog_lesson_get(int index);
int prog_lesson_count(void);

/* プログラムを実行し、出力を out へ書く。
 * 0=成功、負=エラー (err に行番号つきメッセージ)。 */
int prog_run(const char *src, char *out, size_t out_cap,
             char *err, size_t err_cap);
/* 出力が期待と一致するか (末尾改行は無視)。 */
int prog_output_matches(const char *out, const char *expected);

#endif /* PRISM_PROGCORE_H */
