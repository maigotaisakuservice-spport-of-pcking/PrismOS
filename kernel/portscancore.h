/* PrismOS - ポートスキャナーの純粋ロジック。
 *
 * 自ネットワーク診断用。範囲の解析と既知サービス名
 * だけを持ち、接続試行はシェル側が既存の TCP
 * スタックで行う。1 回の走査は最大 64 ポート、
 * 同時接続は 1 本 (順次) に制限する。 */
#ifndef PRISM_PORTSCANCORE_H
#define PRISM_PORTSCANCORE_H

#include <stddef.h>
#include <stdint.h>

#define PORTSCAN_MAX_PORTS 64

/* "80" または "1-1024" 形式の範囲を解析する。
 * 件数が PORTSCAN_MAX_PORTS を超える範囲、0 番、
 * 逆順は拒否する。成功 0、失敗 -1。 */
int portscan_parse_range(const char *text, uint16_t *lo_out,
                         uint16_t *hi_out);

/* 接続先ホスト名/IP として使えるか (空白・制御文字・
 * ':' '/' を含まない 1〜63 文字)。使えれば 1。 */
int portscan_host_ok(const char *host);

/* 既知サービスの名前。知らなければ "" を返す。 */
const char *portscan_service_name(uint16_t port);

#endif
