/* conncore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "conncore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

/* Ethernet + IPv4 + UDP フレームを作る。 */
static size_t make_udp4(uint8_t *f, const uint8_t src[4],
                        const uint8_t dst[4], uint16_t sport,
                        uint16_t dport, uint16_t payload) {
    memset(f, 0, 128);
    f[12] = 0x08;
    f[13] = 0x00;
    uint8_t *ip = f + 14;
    ip[0] = 0x45;
    ip[9] = 17;
    memcpy(ip + 12, src, 4);
    memcpy(ip + 16, dst, 4);
    uint8_t *udp = ip + 20;
    udp[0] = (uint8_t)(sport >> 8);
    udp[1] = (uint8_t)sport;
    udp[2] = (uint8_t)(dport >> 8);
    udp[3] = (uint8_t)dport;
    uint16_t ulen = (uint16_t)(8 + payload);
    udp[4] = (uint8_t)(ulen >> 8);
    udp[5] = (uint8_t)ulen;
    return 14 + 20 + ulen;
}

/* Ethernet + IPv6 + UDP フレームを作る。 */
static size_t make_udp6(uint8_t *f, const uint8_t src[16],
                        const uint8_t dst[16], uint16_t sport,
                        uint16_t dport, uint16_t payload) {
    memset(f, 0, 160);
    f[12] = 0x86;
    f[13] = 0xDD;
    uint8_t *ip = f + 14;
    ip[0] = 0x60;
    ip[6] = 17;
    memcpy(ip + 8, src, 16);
    memcpy(ip + 24, dst, 16);
    uint8_t *udp = ip + 40;
    udp[0] = (uint8_t)(sport >> 8);
    udp[1] = (uint8_t)sport;
    udp[2] = (uint8_t)(dport >> 8);
    udp[3] = (uint8_t)dport;
    uint16_t ulen = (uint16_t)(8 + payload);
    udp[4] = (uint8_t)(ulen >> 8);
    udp[5] = (uint8_t)ulen;
    return 14 + 40 + ulen;
}

int main(void) {
    char buf[160];
    conn_entry e;
    memset(&e, 0, sizeof(e));

    /* 状態名。 */
    check(strcmp(conn_state_name(CONN_ST_ESTABLISHED, 0),
                 "ESTABLISHED") == 0,
          "state established");
    check(strcmp(conn_state_name(CONN_ST_CLOSE_WAIT, 1),
                 "CLOSE_WAIT") == 0,
          "state close_wait");
    check(strcmp(conn_state_name(CONN_ST_UDP_RECENT, 1),
                 "直近の通信") == 0,
          "state udp ja");

    /* アドレス整形。 */
    e.peer[0] = 10; e.peer[1] = 0; e.peer[2] = 2;
    e.peer[3] = 2;
    conn_format_addr(&e, buf, sizeof(buf));
    check(strcmp(buf, "10.0.2.2") == 0, "addr v4");
    memset(&e, 0, sizeof(e));
    e.v6 = 1;
    e.peer[0] = 0xfe; e.peer[1] = 0x80;
    e.peer[15] = 1;
    conn_format_addr(&e, buf, sizeof(buf));
    check(strcmp(buf, "fe80::1") == 0, "addr v6 compress");
    memset(e.peer, 0, 16);
    e.peer[15] = 1;
    conn_format_addr(&e, buf, sizeof(buf));
    check(strcmp(buf, "::1") == 0, "addr v6 loopback");
    memset(e.peer, 0, 16);
    conn_format_addr(&e, buf, sizeof(buf));
    check(strcmp(buf, "::") == 0, "addr v6 zero");
    e.peer[0] = 0x20; e.peer[1] = 0x01;
    e.peer[2] = 0x0d; e.peer[3] = 0xb8;
    e.peer[14] = 0x12; e.peer[15] = 0x34;
    conn_format_addr(&e, buf, sizeof(buf));
    check(strcmp(buf, "2001:db8::1234") == 0,
          "addr v6 mixed");

    /* バイト・経過時間の整形。 */
    conn_format_bytes(300, buf, sizeof(buf));
    check(strcmp(buf, "300 B") == 0, "bytes B");
    conn_format_bytes(1536, buf, sizeof(buf));
    check(strcmp(buf, "1.5 KB") == 0, "bytes KB");
    conn_format_bytes(45u * 1024u * 1024u, buf,
                      sizeof(buf));
    check(strcmp(buf, "45.0 MB") == 0, "bytes MB");
    conn_format_age(3, 1, buf, sizeof(buf));
    check(strcmp(buf, "3秒前") == 0, "age sec ja");
    conn_format_age(125, 0, buf, sizeof(buf));
    check(strcmp(buf, "2m ago") == 0, "age min en");
    conn_format_age(7200, 1, buf, sizeof(buf));
    check(strcmp(buf, "2時間前") == 0, "age hour ja");

    /* 行の整形 (TCP / UDP / 履歴)。 */
    memset(&e, 0, sizeof(e));
    e.proto = CONN_PROTO_TCP;
    e.state = CONN_ST_ESTABLISHED;
    e.flags = CONN_FLAG_DISCONNECTABLE;
    e.peer[0] = 10; e.peer[3] = 2;
    e.peer_port = 18084;
    e.local_port = 54322;
    e.rx_bytes = 1536;
    e.tx_bytes = 300;
    conn_format_line(&e, 0, buf, sizeof(buf));
    check(strcmp(buf,
                 "TCP 10.0.0.2:18084  local 54322  "
                 "ESTABLISHED  rx 1.5 KB tx 300 B") == 0,
          "line tcp");
    e.proto = CONN_PROTO_UDP;
    e.state = CONN_ST_UDP_RECENT;
    e.flags = 0;
    e.age_sec = 5;
    conn_format_line(&e, 1, buf, sizeof(buf));
    check(strstr(buf, "UDP 10.0.0.2:18084") != NULL &&
              strstr(buf, "直近の通信") != NULL &&
              strstr(buf, "5秒前") != NULL,
          "line udp ja");
    e.proto = CONN_PROTO_TCP;
    e.state = CONN_ST_CLOSED;
    e.flags = CONN_FLAG_HISTORY | CONN_FLAG_FORCED;
    conn_format_line(&e, 0, buf, sizeof(buf));
    check(strstr(buf, "CLOSED (by user)") != NULL,
          "line history forced");

    /* UDP 観測 (v4 受信 / 送信)。 */
    uint8_t f[160];
    static const uint8_t host[4] = {10, 0, 2, 2};
    static const uint8_t me[4] = {10, 0, 2, 15};
    size_t n = make_udp4(f, host, me, 67, 68, 300);
    conn_entry obs;
    check(conn_udp_observe(f, n, 1, &obs) == 1,
          "observe v4 rx");
    check(obs.peer[0] == 10 && obs.peer[3] == 2 &&
              obs.peer_port == 67 &&
              obs.local_port == 68 &&
              obs.rx_bytes == 300 && obs.rx_pkts == 1,
          "observe v4 rx fields");
    n = make_udp4(f, me, host, 68, 67, 292);
    check(conn_udp_observe(f, n, 0, &obs) == 1,
          "observe v4 tx");
    check(obs.peer_port == 67 && obs.local_port == 68 &&
              obs.tx_bytes == 292 && obs.tx_pkts == 1,
          "observe v4 tx fields");
    /* TCP フレーム・短いフレームは除く。 */
    f[14 + 9] = 6;
    check(conn_udp_observe(f, n, 0, &obs) == 0,
          "observe tcp rejected");
    check(conn_udp_observe(f, 20, 1, &obs) == 0,
          "observe short rejected");
    /* 壊れた UDP 長は除く。 */
    n = make_udp4(f, host, me, 53, 12345, 40);
    f[14 + 20 + 4] = 0xFF;
    f[14 + 20 + 5] = 0xFF;
    check(conn_udp_observe(f, n, 1, &obs) == 0,
          "observe bad ulen rejected");

    /* UDP 観測 (v6)。 */
    uint8_t src6[16] = {0};
    uint8_t dst6[16] = {0};
    src6[0] = 0xfe; src6[1] = 0x80; src6[15] = 1;
    dst6[0] = 0xfe; dst6[1] = 0x80; dst6[15] = 2;
    n = make_udp6(f, src6, dst6, 123, 4567, 48);
    check(conn_udp_observe(f, n, 1, &obs) == 1 &&
              obs.v6 == 1 && obs.peer_port == 123 &&
              obs.local_port == 4567 &&
              obs.rx_bytes == 48,
          "observe v6 rx");

    /* 直近 UDP 表: 更新・追加・追い出し。 */
    conn_entry table[3];
    int count = 0;
    memset(table, 0, sizeof(table));
    conn_entry a;
    memset(&a, 0, sizeof(a));
    a.proto = CONN_PROTO_UDP;
    a.state = CONN_ST_UDP_RECENT;
    a.peer[0] = 10; a.peer[3] = 2;
    a.peer_port = 67; a.local_port = 68;
    a.tx_bytes = 292; a.tx_pkts = 1;
    conn_udp_table_update(table, 3, &count, &a, 0, 100);
    check(count == 1 && table[0].tx_bytes == 292,
          "table insert");
    conn_entry b = a;
    b.tx_bytes = 0; b.tx_pkts = 0;
    b.rx_bytes = 300; b.rx_pkts = 1;
    conn_udp_table_update(table, 3, &count, &b, 1, 101);
    check(count == 1 && table[0].rx_bytes == 300 &&
              table[0].tx_bytes == 292 &&
              table[0].last_sec == 101,
          "table merge same key");
    conn_entry c = a;
    c.peer_port = 53; c.local_port = 5000;
    conn_udp_table_update(table, 3, &count, &c, 0, 102);
    conn_entry d = a;
    d.peer_port = 123; d.local_port = 5001;
    conn_udp_table_update(table, 3, &count, &d, 0, 103);
    check(count == 3, "table fills");
    conn_entry g = a;
    g.peer_port = 9999; g.local_port = 5002;
    conn_udp_table_update(table, 3, &count, &g, 0, 104);
    check(count == 3, "table evict keeps cap");
    int found_old = 0, found_new = 0;
    for (int i = 0; i < count; i++) {
        if (table[i].peer_port == 67) found_old = 1;
        if (table[i].peer_port == 9999) found_new = 1;
    }
    check(!found_old && found_new,
          "table evicts oldest");

    /* キー一致。 */
    check(conn_key_equal(&a, &b) == 1, "key equal");
    check(conn_key_equal(&a, &c) == 0, "key port differs");

    /* 並び替え: TCP 現在 → UDP 新しい順 → 履歴。 */
    conn_entry list[5];
    memset(list, 0, sizeof(list));
    list[0].proto = CONN_PROTO_TCP;
    list[0].state = CONN_ST_CLOSED;
    list[0].flags = CONN_FLAG_HISTORY;
    list[0].last_sec = 50;
    list[1].proto = CONN_PROTO_UDP;
    list[1].state = CONN_ST_UDP_RECENT;
    list[1].last_sec = 90;
    list[2].proto = CONN_PROTO_TCP;
    list[2].state = CONN_ST_ESTABLISHED;
    list[2].flags = CONN_FLAG_DISCONNECTABLE;
    list[2].local_port = 54323;
    list[3].proto = CONN_PROTO_UDP;
    list[3].state = CONN_ST_UDP_RECENT;
    list[3].last_sec = 95;
    list[4].proto = CONN_PROTO_TCP;
    list[4].state = CONN_ST_CLOSE_WAIT;
    list[4].flags = CONN_FLAG_DISCONNECTABLE;
    list[4].local_port = 54322;
    conn_sort(list, 5);
    check(list[0].state == CONN_ST_ESTABLISHED &&
              list[1].state == CONN_ST_CLOSE_WAIT &&
              list[2].last_sec == 95 &&
              list[3].last_sec == 90 &&
              list[4].state == CONN_ST_CLOSED,
          "sort order");

    printf("test_conncore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
