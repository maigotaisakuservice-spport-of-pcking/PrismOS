/* PrismOS - 通信量モニターの純粋ロジック。
 *
 * フレームのプロトコル分類と、実測カウンタ差分からの
 * 速度計算・表示整形だけを持つ。カウンタ自体は
 * netstack が NIC 送受信の実経路で数える。浮動小数点は
 * 使わない。 */
#ifndef PRISM_TRAFFICCORE_H
#define PRISM_TRAFFICCORE_H

#include <stddef.h>
#include <stdint.h>

/* プロトコル内訳の区分。IPv4 の protocol 番号と
 * IPv6 の next header 番号で判定する (TCP=6, UDP=17,
 * ICMP=1 / ICMPv6=58)。それ以外 (ARP を含む) は
 * TRAFFIC_OTHER。 */
#define TRAFFIC_TCP 0
#define TRAFFIC_UDP 1
#define TRAFFIC_ICMP 2
#define TRAFFIC_OTHER 3
#define TRAFFIC_CLASS_COUNT 4

/* 累計カウンタ。バイト数は Ethernet フレーム長
 * (FCS とパディングは含まない) の合計。 */
typedef struct {
    uint64_t rx_bytes;
    uint64_t tx_bytes;
    uint64_t rx_pkts;
    uint64_t tx_pkts;
    uint64_t class_rx_bytes[TRAFFIC_CLASS_COUNT];
    uint64_t class_tx_bytes[TRAFFIC_CLASS_COUNT];
    uint64_t class_rx_pkts[TRAFFIC_CLASS_COUNT];
    uint64_t class_tx_pkts[TRAFFIC_CLASS_COUNT];
} traffic_stats;

/* Ethernet フレームを区分へ分類する。短すぎる・形式が
 * 読めないフレームは TRAFFIC_OTHER。 */
int traffic_classify(const uint8_t *frame, size_t len);

/* delta_bytes を ms ミリ秒で転送した速度 (bit/秒)。
 * ms が 0 のときは 0 (測れていない扱い)。 */
uint64_t traffic_rate_bps(uint64_t delta_bytes, uint64_t ms);

/* バイト数を "123 B" / "1.5 KB" / "45.6 MB" /
 * "1.2 GB" 形式に整形する (1024 進、小数 1 桁切り捨て)。
 * 戻り値は書いた長さ (終端含まず)。 */
size_t traffic_format_bytes(uint64_t bytes, char *out,
                            size_t cap);

/* 速度を "123 bps" / "12.3 Kbps" / "45.6 Mbps" /
 * "1.2 Gbps" 形式に整形する (1000 進、小数 1 桁切り捨て)。
 * 戻り値は書いた長さ (終端含まず)。 */
size_t traffic_format_bps(uint64_t bps, char *out, size_t cap);

#endif
