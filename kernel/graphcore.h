/* PrismOS — 関数グラフの純粋ロジック
 * (110 本プログラム第 50 弾、84/110)。
 *
 * 数式を Q16.16 固定小数点 (int32) で評価する。
 * 対応: 四則、累乗 ^、括弧、単項マイナス、変数 x、
 * 定数 pi / e、関数 sin cos tan asin acos atan
 * log (常用) ln sqrt exp abs。三角関数はラジアン。
 * 精度はおおむね小数第 3 位まで。
 */
#ifndef PRISM_GRAPHCORE_H
#define PRISM_GRAPHCORE_H

#include <stddef.h>
#include <stdint.h>

#define GRAPH_ONE 65536
#define GRAPH_PI 205887 /* pi * 65536 */
#define GRAPH_E 178145  /* e * 65536 */

/* 評価結果コード。 */
enum {
    GRAPH_OK = 0,
    GRAPH_ERR_SYNTAX = 1,
    GRAPH_ERR_DOMAIN = 2, /* 定義域外・ゼロ除算 */
    GRAPH_ERR_OVERFLOW = 3
};

/* 式 expr を x で評価する。成功で GRAPH_OK を返し
 * *out へ Q16.16 値を入れる。 */
int graph_eval(const char *expr, int32_t x, int32_t *out);

/* 式の構文だけを確かめる (x=1 で評価する)。 */
int graph_check(const char *expr);

/* Q16.16 値を文字列化する (小数第 4 位まで、末尾の
 * 0 は落とす)。書いた長さを返す。 */
int graph_format(int32_t v, char *buf, size_t cap);

/* 10 進文字列を Q16.16 へ。成功で 1。 */
int graph_parse_number(const char *s, int32_t *out);

#endif /* PRISM_GRAPHCORE_H */
