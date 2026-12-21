/* PrismOS — 高速ファイル検索の純粋ロジック
 *
 * 110 本プログラム第 34 弾。ファイル名の部分一致
 * (ASCII は大文字小文字を区別しない。日本語などの
 * 多バイト文字はバイト列としてそのまま比べる)、
 * 拡張子条件、サイズ条件、並び順の点数を決める。
 * ファイルの中身は読まない。
 */
#ifndef PRISM_SEARCHCORE_H
#define PRISM_SEARCHCORE_H

#include <stddef.h>
#include <stdint.h>

/* サイズ条件。 */
enum {
    SEARCH_SIZE_ANY = 0,   /* 条件なし */
    SEARCH_SIZE_SMALL = 1, /* 16KB 以下 */
    SEARCH_SIZE_MEDIUM = 2,/* 16KB 超 256KB 以下 */
    SEARCH_SIZE_LARGE = 3, /* 256KB 超 */
    SEARCH_SIZE_EMPTY = 4  /* 0 バイト */
};

/* name に query が部分一致すれば 1。空の query は
 * すべてに一致する。 */
int searchcore_match(const char *name, const char *query);

/* 拡張子条件。ext は先頭のドット有無どちらでもよい。
 * 空の ext はすべてに一致する。ASCII の大文字小文字は
 * 区別しない。 */
int searchcore_ext_ok(const char *name, const char *ext);

/* サイズ条件に合えば 1。未知の条件は 0。 */
int searchcore_size_ok(uint64_t size, uint32_t filter);

/* 並び順の点数 (小さいほど上)。前方一致が最上位、
 * 次に部分一致の位置が早いもの、同点は名前が短いもの。 */
int searchcore_score(const char *name, const char *query);

#endif
