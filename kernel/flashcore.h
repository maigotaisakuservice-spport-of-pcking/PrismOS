/* PrismOS — フラッシュカードの純粋ロジック
 * (110 本プログラム第 49 弾、82/110)。
 *
 * デッキの保存形式 (1 行 1 枚、タブ区切り):
 *   表<TAB>裏<TAB>正解数<TAB>不正解数
 * 解析・書き出しと、決定的なシャッフル (線形合同法)
 * を整数演算のみで行う。
 */
#ifndef PRISM_FLASHCORE_H
#define PRISM_FLASHCORE_H

#include <stddef.h>
#include <stdint.h>

#define FLASH_MAX_CARDS 128
#define FLASH_TEXT_MAX 96

typedef struct {
    char front[FLASH_TEXT_MAX];
    char back[FLASH_TEXT_MAX];
    int correct;
    int wrong;
} flash_card;

/* テキストをデッキへ解析する。戻り値は読めた枚数、
 * 壊れた行は読み飛ばす。 */
int flash_parse(const char *text, size_t len, flash_card *cards,
                int cap);

/* デッキをテキストへ書き出す。書いたバイト数、
 * 容量不足は -1。 */
int flash_write(const flash_card *cards, int n, char *buf,
                size_t cap);

/* order[0..n) を seed で決定的にシャッフルする。 */
void flash_shuffle(int *order, int n, uint32_t seed);

#endif /* PRISM_FLASHCORE_H */
