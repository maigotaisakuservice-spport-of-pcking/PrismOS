/* PrismOS — 画面キーボードの純粋ロジック
 *
 * 英数/かなレイアウトと、入力バッファ (UTF-8) の
 * 編集。英数キーはシェルへキー注入され、フォーカス
 * 中のアプリへ物理キーと同じ経路で届く。かなキーは
 * UTF-8 文字としてバッファへ入る。
 */
#ifndef PRISM_OSKCORE_H
#define PRISM_OSKCORE_H

#include <stddef.h>
#include <stdint.h>

#define OSK_ROWS 4
#define OSK_COLS 10
#define OSK_BUF_MAX 256

/* 行ごとのキー文字列 (英数)。 */
const char *osk_row_en(int row);
/* かなキー (行, 列) の UTF-8 文字列。無ければ NULL。 */
const char *osk_key_kana(int row, int col);
/* バッファへ文字列追加。成功したら 1。 */
int osk_buf_append(char *buf, size_t cap, const char *s);
/* 末尾の 1 文字 (UTF-8 コードポイント) を消す。 */
void osk_buf_backspace(char *buf);

#endif /* PRISM_OSKCORE_H */
