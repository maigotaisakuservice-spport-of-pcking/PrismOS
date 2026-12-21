/* PrismOS - ファイアウォールの純粋ロジック
 * (第39弾 46/110)。
 *
 * ルール評価・既定ポリシー・確立済み接続の追跡・
 * fw.txt の読み書きを扱う。ハードウェアに触らない
 * のでカーネルとホストテストで同じソースを使う。
 * 浮動小数点なし、整数演算のみ。
 *
 * 評価順 (明示仕様):
 *   1. システム例外 (DHCP / 近隣探索) は常に許可。
 *      アドレス取得そのものを止めると復旧手段まで
 *      失うためで、画面にも明記する。ARP は IP では
 *      ないのでこの層では扱わない (常に通る)。
 *   2. 有効なルールを上から順に照合し、最初に一致
 *      したルールの動作 (許可/拒否) で決める (先勝ち)。
 *   3. 受信で、送信を許可した接続への戻り
 *      (確立済み) は許可する。明示ルールが先に
 *      一致すればそちらが勝つので、確立済みでも
 *      拒否ルールで切断できる。
 *   4. どれにも一致しなければ方向ごとの既定
 *      ポリシーで決める。
 *
 * ポートは「サービスポート」: 送信では宛先ポート、
 * 受信では自機の宛先ポートを指す (どちらも IP
 * パケットの宛先ポート)。送信元ポートの指定は
 * できない。
 *
 * 相手アドレスは IPv4 のプレフィックスで指定する。
 * IPv6 パケットには、相手が any (プレフィックス長
 * 0) のルールと既定ポリシーだけが適用される
 * (IPv4 アドレス指定ルールは一致しない)。ICMP の
 * ルールは ICMPv4 と ICMPv6 の両方に一致する。
 *
 * ルールや既定ポリシーを変えると確立済み表は
 * 消える (変更を即時に効かせるため)。ヒット数は
 * 永続化しない (再起動で 0 に戻る)。 */
#ifndef PRISM_FWCORE_H
#define PRISM_FWCORE_H

#include <stddef.h>
#include <stdint.h>

#define FW_MAX_RULES 32
#define FW_MAX_CONN 32
/* 確立済み接続の寿命 (秒)。送信で更新される。 */
#define FW_CONN_TTL_TCP 3600u
#define FW_CONN_TTL_UDP 120u
#define FW_CONN_TTL_ICMP 120u

enum {
    FW_DIR_BOTH = 0,
    FW_DIR_IN = 1,
    FW_DIR_OUT = 2
};
enum {
    FW_ALLOW = 0,
    FW_DENY = 1
};
/* ルールのプロトコル。値は IP プロトコル番号
 * (0 = any)。ICMP は 1 と 58 の両方に一致する。 */
enum {
    FW_PROTO_ANY = 0,
    FW_PROTO_ICMP = 1,
    FW_PROTO_TCP = 6,
    FW_PROTO_UDP = 17,
    FW_PROTO_ICMP6 = 58
};

typedef struct {
    uint8_t enabled; /* 0 = 無効 (照合しない) */
    uint8_t dir;     /* FW_DIR_* */
    uint8_t action;  /* FW_ALLOW / FW_DENY */
    uint8_t proto;   /* FW_PROTO_* */
    uint8_t peer[4]; /* プレフィックスで正規化済み */
    uint8_t prefix;  /* 0..32 (0 = any) */
    uint16_t port;   /* サービスポート (0 = any) */
    uint32_t hits;
} fw_rule;

/* 確立済み接続 1 件。送信を許可したときに記録し、
 * 受信の戻り照合に使う。 */
typedef struct {
    uint8_t used;
    uint8_t proto;    /* 実際の IP プロトコル番号 */
    uint8_t peer_v6;  /* 相手が IPv6 か */
    uint8_t peer[16]; /* IPv4 は先頭 4 バイト */
    uint16_t peer_port;
    uint16_t local_port; /* ICMP は識別子 */
    uint32_t last_seen;  /* 秒 (呼び出し側の時計) */
} fw_conn;

typedef struct {
    fw_rule rules[FW_MAX_RULES];
    int count;
    uint8_t default_in;  /* FW_ALLOW / FW_DENY */
    uint8_t default_out;
    uint32_t default_hits_in;
    uint32_t default_hits_out;
    uint32_t established_hits;
    uint32_t exception_hits;
    fw_conn conns[FW_MAX_CONN];
} fw_state;

/* 評価対象のパケット。netstack が IP ヘッダから
 * 切り出して渡す。 */
typedef struct {
    uint8_t dir;   /* FW_DIR_IN / FW_DIR_OUT */
    uint8_t proto; /* 実際の IP プロトコル番号 */
    uint8_t peer_v6;
    uint8_t peer[16]; /* 相手アドレス (v4 は先頭 4) */
    uint16_t sport;   /* 送信元ポート (ICMP は 0) */
    uint16_t dport;   /* 宛先ポート = サービスポート */
    uint8_t icmp_type;
    uint16_t icmp_id;
    uint8_t exception; /* DHCP / 近隣探索なら 1 */
} fw_packet;

/* 状態を初期化する (ルールなし、既定は両方向許可)。 */
void fw_init(fw_state *st);

/* ルールの妥当性確認と正規化 (peer をプレフィックス
 * でマスクする)。不正なら -1。 */
int fw_rule_validate(fw_rule *r);

/* ルールを末尾へ追加する。成功で番号、満杯で -1、
 * 不正で -2、同一ルールが既にあれば -3。追加で
 * 確立済み表は消える。 */
int fw_add_rule(fw_state *st, const fw_rule *r);

/* ルールを削除する。成功 0、範囲外 -1。 */
int fw_delete_rule(fw_state *st, int idx);

/* 有効/無効を切り替える。成功 0、範囲外 -1。 */
int fw_set_enabled(fw_state *st, int idx, int enabled);

/* 全ルールを消す (既定ポリシーは変えない)。 */
void fw_clear_rules(fw_state *st);

/* 既定ポリシーを設定する。dir は FW_DIR_IN/OUT。 */
int fw_set_default(fw_state *st, int dir, int action);

/* 確立済み表を消す。 */
void fw_flush_conns(fw_state *st);

/* パケットを評価し FW_ALLOW / FW_DENY を返す。
 * ヒット数を数え、送信を許可したら確立済み表へ
 * 記録する。now は秒単位の時計。 */
int fw_evaluate(fw_state *st, const fw_packet *pkt,
                uint32_t now);

/* 数えずに評価だけする (遮断の事前確認用)。 */
int fw_peek(const fw_state *st, const fw_packet *pkt,
            uint32_t now);

/* "10.0.2.0/24" / "10.0.2.2" / "any" を解析する。
 * 成功 0。peer は正規化して返す。 */
int fw_parse_peer(const char *s, uint8_t peer[4],
                  uint8_t *prefix);

/* ルールを 1 行の表示文字列にする (画面・シェル共用)。
 * 例: "[on] deny out tcp peer=10.0.2.2/32 port=8080
 * hits=3"。書けた長さを返す。 */
size_t fw_format_rule(const fw_rule *r, char *buf,
                      size_t cap);

/* fw.txt 形式へ書き出す。成功で長さ、入らなければ
 * (size_t)-1。形式:
 *   # prism fw v2
 *   default in allow
 *   default out deny
 *   rule on out deny tcp 10.0.2.2/32 8080
 *   rule off in allow any any any
 * ヒット数は書かない。 */
size_t fw_serialize(const fw_state *st, char *buf,
                    size_t cap);

/* fw.txt を読み込む。旧形式 (1 行 1 IPv4 = 両方向
 * 遮断) も読める。不正な行は数えて読み飛ばす
 * (*bad_lines、NULL 可)。状態は初期化してから
 * 読む。取り込めたルール数を返す。 */
int fw_parse(const char *text, size_t len, fw_state *st,
             int *bad_lines);

#endif
