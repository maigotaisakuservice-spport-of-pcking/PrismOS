/* PrismOS — 周期表の純粋ロジック
 * (110 本プログラム第 50 弾、86/110)。
 *
 * 全 118 元素の記号・名前 (英/日)・原子量 (1000 倍)・
 * 分類・族・周期と、表示格子上の位置を持つ。
 * ランタノイド/アクチノイドは表示行 8/9 に置く。
 * 原子量は標準原子量の概数で、安定同位体の無い元素は
 * 代表的な質量数を入れる。
 */
#ifndef PRISM_PTABLECORE_H
#define PRISM_PTABLECORE_H

#include <stddef.h>
#include <stdint.h>

#define PTABLE_COUNT 118

enum {
    PTABLE_CAT_ALKALI = 0,
    PTABLE_CAT_ALKALINE,
    PTABLE_CAT_TRANSITION,
    PTABLE_CAT_POST,
    PTABLE_CAT_METALLOID,
    PTABLE_CAT_NONMETAL,
    PTABLE_CAT_HALOGEN,
    PTABLE_CAT_NOBLE,
    PTABLE_CAT_LANTHANIDE,
    PTABLE_CAT_ACTINIDE,
    PTABLE_CAT_UNKNOWN,
    PTABLE_CAT_COUNT
};

typedef struct {
    const char *symbol;
    const char *name_en;
    const char *name_ja;
    int mass_milli; /* 原子量 x1000 */
    int category;
    int group;  /* 族 1..18、f ブロックは 0 */
    int period; /* 周期 1..7 */
    int col;    /* 表示列 1..18 */
    int row;    /* 表示行 1..9 */
} ptable_element;

/* 原子番号 z (1..118) の元素。範囲外は NULL。 */
const ptable_element *ptable_get(int z);

/* 記号で探す (大文字小文字を区別しない)。
 * 見つかれば原子番号、無ければ 0。 */
int ptable_find_symbol(const char *symbol);

/* 分類名。 */
const char *ptable_category_name(int cat, int ja);

/* 表示格子 (col,row) の元素の原子番号。無ければ 0。 */
int ptable_at(int col, int row);

/* 原子量を文字列化する (小数第 3 位まで、末尾 0 削除)。 */
int ptable_format_mass(int mass_milli, char *buf, size_t cap);

#endif /* PRISM_PTABLECORE_H */
