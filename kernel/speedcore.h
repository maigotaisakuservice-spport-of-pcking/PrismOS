/* PrismOS - ネットワーク速度測定の純粋ロジック。
 *
 * 実測値 (バイト数と経過ミリ秒) から速度を求める計算と
 * 表示整形だけを持つ。測定そのものはシェル側が既存の
 * TCP スタックで行う。浮動小数点は使わない。 */
#ifndef PRISM_SPEEDCORE_H
#define PRISM_SPEEDCORE_H

#include <stddef.h>
#include <stdint.h>

/* bytes を ms ミリ秒で転送した速度 (bit/秒)。
 * ms が 0 のときは 0 (測れていない扱い)。 */
uint64_t speed_bps(uint64_t bytes, uint64_t ms);

/* 速度を "123 bps" / "12.3 Kbps" / "45.6 Mbps" /
 * "1.2 Gbps" 形式に整形する。小数 1 桁 (切り捨て)。
 * 戻り値は書いた長さ (終端含まず)。 */
size_t speed_format_bps(uint64_t bps, char *out, size_t cap);

/* 接続先 "host[:port]" を解析する (既定ポートは
 * default_port)。成功 0、失敗 -1。 */
int speed_parse_target(const char *text, char *host_out,
                       size_t host_cap, uint16_t *port_out,
                       uint16_t default_port);

/* HTTP パスとして使えるか (先頭 '/'、空白と制御文字と
 * CR/LF を含まない)。使えれば 1。 */
int speed_path_ok(const char *path);

#endif
