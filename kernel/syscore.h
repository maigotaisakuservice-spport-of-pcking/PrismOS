/* PrismOS - システム情報の純粋ロジック (第37弾)。
 * バイト数と稼働時間の整形だけ。浮動小数点なし。 */
#ifndef PRISM_SYSCORE_H
#define PRISM_SYSCORE_H
#include <stddef.h>
#include <stdint.h>
/* "1.5 GB" 形式 (小数1桁、切り捨て)。戻り値は長さ。 */
size_t sys_fmt_bytes(char *dst, size_t cap, uint64_t bytes);
/* "2d 03:04:05" 形式。 */
size_t sys_fmt_uptime(char *dst, size_t cap, uint64_t sec);
#endif
