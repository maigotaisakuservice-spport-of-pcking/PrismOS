/* PrismOS - ネットワーク接続一覧の純粋ロジック。
 *
 * 接続エントリの形、状態名、アドレス・行の整形、
 * UDP フレームの観測 (Ethernet フレームから相手と
 * ポートを取り出す)、直近 UDP 表の更新、並び替えを
 * 持つ。実データの収集 (TCP 台帳の読み取り、NIC
 * 送受信での観測) は netstack が行い、ここは
 * フレームとエントリだけを見る。浮動小数点は
 * 使わない。 */
#ifndef PRISM_CONNCORE_H
#define PRISM_CONNCORE_H

#include <stddef.h>
#include <stdint.h>

#define CONN_PROTO_TCP 0
#define CONN_PROTO_UDP 1

/* 接続の状態。このスタックの実情に忠実なものだけ:
 * ESTABLISHED は確立済み、CLOSE_WAIT は相手が FIN を
 * 送ってきたがこちらはまだ閉じていない、RESET は
 * RST を受けた、SYN_SENT は接続確立中、CLOSED は
 * 終了済み履歴、UDP_RECENT は「接続」ではない
 * 直近の UDP 送受信先。待ち受け (LISTEN) は常駐
 * ソケットが無いため存在しない。 */
#define CONN_ST_ESTABLISHED 0
#define CONN_ST_CLOSE_WAIT 1
#define CONN_ST_RESET 2
#define CONN_ST_SYN_SENT 3
#define CONN_ST_CLOSED 4
#define CONN_ST_UDP_RECENT 5

#define CONN_FLAG_DISCONNECTABLE 1u /* 現在の TCP 接続 */
#define CONN_FLAG_HISTORY 2u        /* 終了済み履歴 */
#define CONN_FLAG_FORCED 4u         /* 一覧から切断した */

typedef struct {
    uint32_t proto; /* CONN_PROTO_* */
    uint32_t v6;    /* IPv6 のとき 1 */
    uint32_t state; /* CONN_ST_* */
    uint32_t flags; /* CONN_FLAG_* */
    uint8_t peer[16]; /* v4 は先頭 4 バイト */
    uint16_t peer_port;
    uint16_t local_port;
    uint64_t rx_bytes; /* TCP はペイロード、UDP は
                          データグラム本体 */
    uint64_t tx_bytes;
    uint32_t rx_pkts; /* UDP のみ (TCP は 0) */
    uint32_t tx_pkts;
    uint32_t last_sec; /* 最終活動・終了時刻 (秒) */
    uint32_t age_sec;  /* 表示時に計算した経過秒 */
} conn_entry;

/* 状態名 ("ESTABLISHED" 等)。ja は日本語表示用で、
 * TCP の状態名は慣習どおり英語のまま、UDP のみ
 * 日本語になる。 */
const char *conn_state_name(uint32_t state, int ja);

/* 相手アドレスを整形する (v4 はドット十進、v6 は
 * 最長のゼロ列を :: に圧縮)。戻り値は書いた長さ。 */
size_t conn_format_addr(const conn_entry *e, char *out,
                        size_t cap);

/* バイト数を "123 B" / "1.5 KB" 形式に整形する
 * (1024 進、小数 1 桁切り捨て)。 */
size_t conn_format_bytes(uint64_t bytes, char *out,
                         size_t cap);

/* 経過秒を "3秒前" / "3s ago" / "2分前" / "1時間前"
 * 形式に整形する。 */
size_t conn_format_age(uint32_t age_sec, int ja, char *out,
                       size_t cap);

/* 一覧の 1 行を整形する。例:
 * "TCP 10.0.2.2:18084  local 54322  ESTABLISHED
 *  rx 1.5 KB tx 300 B"
 * UDP と履歴には経過時間も付く。 */
size_t conn_format_line(const conn_entry *e, int ja,
                        char *out, size_t cap);

/* Ethernet フレームが UDP (IPv4 / IPv6) なら、相手・
 * 自ポート・本体長を out に入れて 1 を返す。
 * is_rx のとき相手は送信元、そうでなければ宛先。
 * UDP でない・短い・壊れたフレームは 0。 */
int conn_udp_observe(const uint8_t *frame, size_t len,
                     int is_rx, conn_entry *out);

/* 直近 UDP 表へ観測を反映する。同じ相手・ポートの
 * 行があればカウンタと最終活動時刻を更新し、無ければ
 * 追加する (満杯なら最も古い行を追い出す)。
 * *count は現在の行数。 */
void conn_udp_table_update(conn_entry *table, int cap,
                           int *count,
                           const conn_entry *obs, int is_rx,
                           uint32_t now_sec);

/* 2 つのエントリが同じ接続 (プロトコル・アドレス
 * 体系・相手・両ポート一致) か。 */
int conn_key_equal(const conn_entry *a, const conn_entry *b);

/* 表示順に並べ替える: 現在の TCP、直近の UDP
 * (新しい順)、終了済み履歴 (新しい順)。 */
void conn_sort(conn_entry *entries, int count);

#endif
