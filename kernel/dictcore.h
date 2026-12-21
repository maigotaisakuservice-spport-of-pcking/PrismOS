/* PrismOS — 辞書の純粋ロジック
 * (110 本プログラム第 49 弾、81/110)。
 *
 * 内蔵の英和・和英単語データ (自前で用意した基本
 * 語彙のみ。外部辞書データは使っていない) を前方
 * 一致・部分一致で検索する。お気に入りと履歴の
 * 保存形式の読み書きもここで行う。
 */
#ifndef PRISM_DICTCORE_H
#define PRISM_DICTCORE_H

#include <stddef.h>

enum {
    DICT_SEARCH_BOTH = 0,
    DICT_SEARCH_EN = 1,
    DICT_SEARCH_JA = 2
};

/* 収録語数。 */
int dict_count(void);

/* i 番目の見出し語と意味。範囲外は NULL。 */
const char *dict_en(int i);
const char *dict_ja(int i);

/* query を検索し、一致した添字を out へ最大 cap 件
 * 入れる (前方一致を先に)。戻り値は一致総数。
 * 空の query は全件一致として扱う。英語は大文字
 * 小文字を区別しない。 */
int dict_search(const char *query, int mode, int *out,
                int cap);

/* お気に入り/履歴ファイルの形式:
 *   F <英単語>\n  (お気に入り)
 *   H <英単語>\n  (履歴、新しい順)
 * parse は fav/hist の各行を指すポインタではなく、
 * 呼び出し側のバッファへ単語を写す。戻り値は
 * 読めた行数、壊れた行は数えて読み飛ばす。 */
#define DICT_WORD_MAX 32
int dict_user_parse(const char *text, size_t len,
                    char (*fav)[DICT_WORD_MAX], int fav_cap,
                    int *fav_n, char (*hist)[DICT_WORD_MAX],
                    int hist_cap, int *hist_n);
int dict_user_write(const char (*fav)[DICT_WORD_MAX], int fav_n,
                    const char (*hist)[DICT_WORD_MAX],
                    int hist_n, char *buf, size_t cap);

#endif /* PRISM_DICTCORE_H */
