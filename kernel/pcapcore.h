/* PrismOS — パケットキャプチャ解析の純粋ロジック
 * (110 本プログラム第 30 弾)
 *
 * pcap ファイル形式と Ethernet / ARP / IPv4 / IPv6 /
 * ICMP / TCP / UDP / DNS / HTTP / TLS(ClientHello) /
 * DHCP の公開仕様を自前で読む読み取り専用パーサ。
 * ハードウェアに触らないので、ホスト単体テスト
 * (tests/test_pcapcore.c) と分離ゲスト
 * (apps/app-pcapview.c) で同じソースを使う。
 * 浮動小数点は使わない。
 *
 * 読めるもの:
 *   - pcap 全体ヘッダ (両エンディアン、マイクロ秒 /
 *     ナノ秒の両形式)。リンク種別は Ethernet (1)、
 *     生 IP (101)、BSD ループバック (0) に対応し、
 *     それ以外は理由つきで拒否する。
 *   - VLAN タグ (802.1Q、2 段まで)、PPPoE は
 *     セッション段階の内側 IP まで辿る。
 *   - IPv4 (オプション・断片化情報・ヘッダ
 *     チェックサム検証)、IPv6 (拡張ヘッダの連鎖を
 *     上限つきで辿る)。
 *   - TCP (フラグ・順序番号・確認応答・ウィンドウ・
 *     チェックサム検証)、UDP (長さ・チェックサム
 *     検証)、ICMP / ICMPv6 (種別・コード・
 *     チェックサム検証)。
 *   - ARP (要求 / 応答とアドレス)、DNS (問い合わせ
 *     名・種別・応答コード・件数。名前圧縮は循環
 *     検出つきで辿る)、HTTP (要求行 / 状態行)、
 *     TLS ClientHello の SNI、DHCP の種別。
 *
 * やらないもの (画面にも出す):
 *   - ライブキャプチャ。ゲストへ生フレームを渡す
 *     委譲経路が無く、ネットワークスタックの受信は
 *     シェル側で完結しているため、本アプリは
 *     pcap ファイルの読み込み専用とする。
 *   - TCP ストリームの再構成、断片の再組み立て、
 *     暗号化ペイロードの復号。個々のパケットを
 *     そのまま解析する。
 *   - pcapng 形式。pcap のみ。
 *
 * 悪意ある入力への備え: 全ての長さ・位置は範囲
 * 検査し、切り捨てられたパケットは「切り捨て」と
 * 明示して読める範囲だけ解析する。壊れたレコード
 * で全体を捨てず、そこで打ち切って件数を数える。
 */
#ifndef PRISM_PCAPCORE_H
#define PRISM_PCAPCORE_H

#include <stddef.h>
#include <stdint.h>

#define PCAP_OK 0
#define PCAP_ERR_FORMAT (-1) /* 形式として不正・破損 */
#define PCAP_ERR_LINK (-2)   /* 未対応リンク種別 */
#define PCAP_ERR_ARG (-3)    /* 引数が不正 */

#define PCAP_LINK_NULL 0
#define PCAP_LINK_ETHERNET 1
#define PCAP_LINK_RAW 101

/* パケットの最上位プロトコル分類。 */
enum {
    PCAP_PROTO_OTHER = 0,
    PCAP_PROTO_ETH,
    PCAP_PROTO_ARP,
    PCAP_PROTO_IPV4,
    PCAP_PROTO_IPV6,
    PCAP_PROTO_ICMP,
    PCAP_PROTO_ICMP6,
    PCAP_PROTO_TCP,
    PCAP_PROTO_UDP,
    PCAP_PROTO_DNS,
    PCAP_PROTO_HTTP,
    PCAP_PROTO_TLS,
    PCAP_PROTO_DHCP,
    PCAP_PROTO_COUNT
};

typedef struct {
    int swapped;     /* ファイルが逆エンディアン */
    int nano;        /* 時刻がナノ秒単位 */
    uint16_t ver_major;
    uint16_t ver_minor;
    int32_t thiszone;
    uint32_t snaplen;
    uint32_t linktype;
    uint32_t count;          /* 読めたパケット数 */
    uint32_t truncated_recs; /* 途中で切れたレコード */
    uint32_t bad_recs;       /* 長さが不正なレコード */
    uint64_t total_bytes;    /* wire 長の合計 */
} pcap_info;

typedef struct {
    uint32_t index;     /* 1 から */
    uint32_t file_off;  /* レコード先頭の位置 */
    uint32_t data_off;  /* フレーム先頭の位置 */
    uint32_t ts_sec;
    uint32_t ts_frac;   /* マイクロ秒またはナノ秒 */
    uint32_t caplen;    /* ファイルに残っている長さ */
    uint32_t wirelen;   /* 実際の長さ */
    int truncated;      /* caplen < wirelen 等 */
    int proto;          /* PCAP_PROTO_* */
    char info[128];     /* 一覧に出す要約 */
    char malformed[48]; /* 壊れている理由 (無ければ空) */

    /* Ethernet 層。 */
    uint8_t eth_dst[6];
    uint8_t eth_src[6];
    int has_eth;
    int vlan;           /* -1 = なし */
    uint16_t ethertype;

    /* IP 層。 */
    int ip_ver;         /* 0 / 4 / 6 */
    uint8_t src_ip[16]; /* IPv4 は先頭 4 バイト */
    uint8_t dst_ip[16];
    char src_str[48];
    char dst_str[48];
    uint8_t ip_proto;   /* 次ヘッダ番号 */
    uint8_t ttl;
    uint16_t ip_id;
    uint32_t ip_len;    /* IP 全長 (v6 はペイロード+40) */
    int frag_off;       /* 8 バイト単位、-1 = 断片でない */
    int more_frag;
    int cksum_ip;       /* -1 対象外 / 0 不正 / 1 正常 */
    uint32_t l3_off;    /* フレーム内位置 */

    /* トランスポート層。 */
    uint16_t src_port;
    uint16_t dst_port;
    uint8_t tcp_flags;
    uint32_t tcp_seq;
    uint32_t tcp_ack;
    uint16_t tcp_win;
    uint16_t udp_len;
    uint8_t icmp_type;
    uint8_t icmp_code;
    int cksum_l4;       /* -1 対象外 / 0 不正 / 1 正常 */
    uint32_t l4_off;
    uint32_t payload_off; /* アプリ層ペイロード位置 */
    uint32_t payload_len;

    /* ARP。 */
    uint16_t arp_op;
    uint8_t arp_sha[6];
    uint8_t arp_spa[4];
    uint8_t arp_tha[6];
    uint8_t arp_tpa[4];

    /* DNS。 */
    uint16_t dns_id;
    int dns_qr;
    int dns_rcode;
    uint16_t dns_qd;
    uint16_t dns_an;
    uint16_t dns_ns;
    uint16_t dns_ar;
    char dns_qname[96];
    uint16_t dns_qtype;

    /* HTTP / TLS / DHCP。 */
    int http_kind;      /* 0 なし / 1 要求 / 2 応答 */
    char http_line[96]; /* 要求行または状態行 */
    char tls_sni[64];
    int dhcp_type;      /* 0 なし / DHCP 種別 */
} pcap_pkt;

/* 全体ヘッダを読む。成功で PCAP_OK。 */
int pcap_parse_header(const uint8_t *buf, size_t len,
                      pcap_info *info);

/* 次のパケットを読む。pos はフレーム位置の走査
 * カーソル (初回は 24)。1 = 読めた、0 = 終わり
 * (壊れたレコードで打ち切った場合も 0 で、件数は
 * info 側に数える)。 */
int pcap_next(const uint8_t *buf, size_t len, pcap_info *info,
              size_t *pos, pcap_pkt *pkt);

/* フレーム 1 件の解析 (pcap_next からも使う)。 */
void pcap_decode(uint32_t linktype, const uint8_t *frame,
                 uint32_t caplen, uint32_t wirelen,
                 pcap_pkt *pkt);

const char *pcap_proto_name(int proto);
void pcap_format_mac(const uint8_t mac[6], char *out,
                     size_t cap);
void pcap_format_ipv4(const uint8_t ip[4], char *out,
                      size_t cap);
void pcap_format_ipv6(const uint8_t ip[16], char *out,
                      size_t cap);
const char *pcap_dns_type_name(uint16_t type);
const char *pcap_icmp_name(int v6, uint8_t type);

/* ---- 表示フィルタ ----
 * 空白区切りの条件を AND で重ねる:
 *   tcp / udp / dns / http / tls / dhcp / arp / icmp /
 *   icmp6 / ipv4 / ipv6 / eth   プロトコル
 *   port 80        送信元・宛先どちらかのポート
 *   srcport 53 / dstport 53
 *   host 192.168.1.1   どちらかのアドレス (部分一致可)
 *   src 10.0.0.1 / dst 10.0.0.1
 *   その他の語     要約・アドレス・ペイロード文字列の
 *                  部分一致 (大文字小文字を区別しない)
 */
typedef struct {
    int proto;      /* -1 = 指定なし */
    int port;       /* -1 = 指定なし */
    int srcport;
    int dstport;
    int host_dir;   /* 0 両方 / 1 src / 2 dst */
    char host[48];
    char text[64];
    int valid;
    char err[64];
} pcap_filter;

void pcap_filter_parse(const char *expr, pcap_filter *f);
int pcap_filter_match(const pcap_filter *f, const pcap_pkt *pkt,
                      const uint8_t *frame);

/* ---- 統計 ---- */
typedef struct {
    uint32_t total;
    uint64_t bytes;
    uint32_t per_proto[PCAP_PROTO_COUNT];
    uint64_t bytes_proto[PCAP_PROTO_COUNT];
    uint32_t truncated;
    uint32_t malformed;
    uint32_t first_sec;
    uint32_t last_sec;
} pcap_stats;

void pcap_stats_add(pcap_stats *st, const pcap_pkt *pkt);

#endif /* PRISM_PCAPCORE_H */
