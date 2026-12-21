/* PrismOS - DNS ルックアップの純粋ロジック。
 *
 * 照会パケットの組み立てと応答の解析・整形だけを
 * 持つ。送受信はシェル側が既存の UDP 経路で行う。
 * 対応レコード: A / AAAA / CNAME / MX / TXT / NS /
 * PTR / SOA / SRV。その他は長さだけ表示する。
 * 名前圧縮ポインタの循環は検出して打ち切る。 */
#ifndef PRISM_DNSCORE_H
#define PRISM_DNSCORE_H

#include <stddef.h>
#include <stdint.h>

/* レコード種別名 ("A" 等) を番号へ。未知は 0。 */
uint16_t dns_type_from_name(const char *name);
const char *dns_type_name(uint16_t type);

/* 照会名として使えるか (ラベル 1〜63、全体 253 以下、
 * 英数字・ハイフン・ドット・アンダースコア)。 */
int dns_name_ok(const char *name);

/* IPv4 アドレス "a.b.c.d" を逆引き名
 * "d.c.b.a.in-addr.arpa" へ。成功 0、失敗 -1。 */
int dns_reverse_name(const char *ipv4, char *out, size_t cap);

/* 照会パケットを組み立てる。長さを返す (失敗 0)。 */
size_t dns_build_query(uint8_t *out, size_t cap,
                       const char *name, uint16_t type,
                       uint16_t id);

/* 応答を解析し、回答レコードを 1 行ずつ out へ書く。
 * 戻り値は回答数、形式不正は -1。rcode_out には
 * 応答コード (0=正常) を入れる。 */
int dns_parse_response(const uint8_t *data, size_t len,
                       uint16_t id, char *out, size_t cap,
                       int *rcode_out);

#endif
