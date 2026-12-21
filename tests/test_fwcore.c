/* ファイアウォール純粋ロジック (fwcore) の単体
 * テスト (第39弾 46/110)。評価順・既定ポリシー・
 * 無効ルール・ポート/プロトコル一致・プレフィックス
 * 境界・確立済み接続・旧形式互換を確かめる。 */
#include <stdio.h>
#include <string.h>
#include "fwcore.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) {
        failures++;
        printf("FAIL %s: %ld != %ld\n", what, got, want);
    }
}
static void cks(const char *got, const char *want,
                const char *what) {
    checks++;
    if (strcmp(got, want) != 0) {
        failures++;
        printf("FAIL %s: '%s' != '%s'\n", what, got, want);
    }
}
static fw_rule rule(int en, int dir, int act, int proto,
                    const char *peer, int port) {
    fw_rule r;
    memset(&r, 0, sizeof(r));
    r.enabled = (uint8_t)en;
    r.dir = (uint8_t)dir;
    r.action = (uint8_t)act;
    r.proto = (uint8_t)proto;
    if (fw_parse_peer(peer, r.peer, &r.prefix) != 0) {
        printf("bad peer in test: %s\n", peer);
        failures++;
    }
    r.port = (uint16_t)port;
    return r;
}
static fw_packet pkt(int dir, int proto, const char *peer,
                     int sport, int dport) {
    fw_packet p;
    memset(&p, 0, sizeof(p));
    p.dir = (uint8_t)dir;
    p.proto = (uint8_t)proto;
    uint8_t pre;
    if (fw_parse_peer(peer, p.peer, &pre) != 0) {
        printf("bad pkt peer in test: %s\n", peer);
        failures++;
    }
    p.sport = (uint16_t)sport;
    p.dport = (uint16_t)dport;
    return p;
}
int main(void) {
    fw_state st;
    /* 既定: ルールなしは両方向許可。 */
    fw_init(&st);
    fw_packet out_tcp = pkt(FW_DIR_OUT, FW_PROTO_TCP,
                            "10.0.2.2", 40000, 8080);
    fw_packet in_tcp = pkt(FW_DIR_IN, FW_PROTO_TCP,
                           "10.0.2.2", 8080, 40000);
    ck(fw_evaluate(&st, &out_tcp, 100), FW_ALLOW,
       "default allow out");
    ck(st.default_hits_out, 1, "default hit counted");
    /* 送信を許可すると戻りは確立済みで通る。 */
    fw_set_default(&st, FW_DIR_IN, FW_DENY);
    ck(fw_evaluate(&st, &in_tcp, 101), FW_DENY,
       "rule change flushes conns");
    ck(fw_evaluate(&st, &out_tcp, 102), FW_ALLOW,
       "out still allowed");
    ck(fw_evaluate(&st, &in_tcp, 103), FW_ALLOW,
       "established reply allowed under default deny in");
    ck(st.established_hits, 1, "established hit counted");
    /* 別の送信元ポートからの受信は戻りではない。 */
    fw_packet in_other = pkt(FW_DIR_IN, FW_PROTO_TCP,
                             "10.0.2.2", 9999, 40000);
    ck(fw_evaluate(&st, &in_other, 104), FW_DENY,
       "non-established inbound denied");
    /* 先勝ち: 上の許可が下の拒否に勝つ。 */
    fw_init(&st);
    fw_rule r1 = rule(1, FW_DIR_OUT, FW_ALLOW, FW_PROTO_TCP,
                      "10.0.2.2", 8080);
    fw_rule r2 = rule(1, FW_DIR_BOTH, FW_DENY, FW_PROTO_ANY,
                      "any", 0);
    ck(fw_add_rule(&st, &r1), 0, "add r1");
    ck(fw_add_rule(&st, &r2), 1, "add r2");
    ck(fw_evaluate(&st, &out_tcp, 200), FW_ALLOW,
       "first match wins (allow)");
    ck(st.rules[0].hits, 1, "hit on first rule");
    ck(st.rules[1].hits, 0, "second rule not hit");
    fw_packet out_udp = pkt(FW_DIR_OUT, FW_PROTO_UDP,
                            "10.0.2.2", 40000, 53);
    ck(fw_evaluate(&st, &out_udp, 200), FW_DENY,
       "proto mismatch falls to deny any");
    /* ポート違いは一致しない。 */
    fw_packet out_tcp81 = pkt(FW_DIR_OUT, FW_PROTO_TCP,
                              "10.0.2.2", 40000, 81);
    ck(fw_evaluate(&st, &out_tcp81, 200), FW_DENY,
       "port mismatch falls through");
    /* 無効ルールは照合しない。 */
    fw_set_enabled(&st, 0, 0);
    ck(fw_evaluate(&st, &out_tcp, 201), FW_DENY,
       "disabled rule skipped");
    fw_set_enabled(&st, 0, 1);
    ck(fw_evaluate(&st, &out_tcp, 202), FW_ALLOW,
       "re-enabled rule matches");
    /* 方向: in ルールは送信に一致しない。受信の
     * ポートは自機のサービスポート (dport)。 */
    fw_init(&st);
    fw_rule rin = rule(1, FW_DIR_IN, FW_DENY, FW_PROTO_TCP,
                       "any", 8080);
    fw_add_rule(&st, &rin);
    fw_packet syn = pkt(FW_DIR_IN, FW_PROTO_TCP, "10.0.2.2",
                        51000, 8080);
    ck(fw_evaluate(&st, &syn, 300), FW_DENY,
       "inbound service port denied");
    fw_packet syn2 = pkt(FW_DIR_IN, FW_PROTO_TCP, "10.0.2.2",
                         51000, 8081);
    ck(fw_evaluate(&st, &syn2, 300), FW_ALLOW,
       "other inbound port allowed");
    fw_packet out8080 = pkt(FW_DIR_OUT, FW_PROTO_TCP,
                            "10.0.2.2", 40000, 8080);
    ck(fw_evaluate(&st, &out8080, 300), FW_ALLOW,
       "in rule does not match outbound");
    /* プレフィックス境界。 */
    fw_init(&st);
    fw_rule rnet = rule(1, FW_DIR_BOTH, FW_DENY,
                        FW_PROTO_ANY, "10.0.2.0/24", 0);
    fw_add_rule(&st, &rnet);
    const char *inside[] = {"10.0.2.0", "10.0.2.255",
                            "10.0.2.2"};
    for (int i = 0; i < 3; i++) {
        fw_packet p = pkt(FW_DIR_OUT, FW_PROTO_UDP, inside[i],
                          1, 53);
        ck(fw_evaluate(&st, &p, 400), FW_DENY, "inside /24");
    }
    const char *outside[] = {"10.0.3.0", "10.0.1.255",
                             "11.0.2.2"};
    for (int i = 0; i < 3; i++) {
        fw_packet p = pkt(FW_DIR_OUT, FW_PROTO_UDP,
                          outside[i], 1, 53);
        ck(fw_evaluate(&st, &p, 400), FW_ALLOW,
           "outside /24");
    }
    /* /32 と /0、正規化。 */
    uint8_t peer[4];
    uint8_t pre;
    ck(fw_parse_peer("10.0.2.99/24", peer, &pre), 0,
       "parse /24");
    ck(peer[3], 0, "peer normalized to network");
    ck(pre, 24, "prefix kept");
    ck(fw_parse_peer("10.0.2.2/33", peer, &pre), -1,
       "prefix 33 refused");
    ck(fw_parse_peer("10.0.2.256", peer, &pre), -1,
       "octet 256 refused");
    ck(fw_parse_peer("10.0.2", peer, &pre), -1,
       "short address refused");
    ck(fw_parse_peer("any", peer, &pre), 0, "any parses");
    ck(pre, 0, "any is /0");
    /* ICMP: ルールは v4/v6 両方、ポート指定は不可。 */
    fw_init(&st);
    fw_rule ricmp = rule(1, FW_DIR_OUT, FW_DENY,
                         FW_PROTO_ICMP, "10.0.2.2", 0);
    fw_add_rule(&st, &ricmp);
    fw_packet ping = pkt(FW_DIR_OUT, FW_PROTO_ICMP,
                         "10.0.2.2", 0, 0);
    ping.icmp_type = 8;
    ck(fw_evaluate(&st, &ping, 500), FW_DENY,
       "icmp denied");
    fw_packet ping6;
    memset(&ping6, 0, sizeof(ping6));
    ping6.dir = FW_DIR_OUT;
    ping6.proto = FW_PROTO_ICMP6;
    ping6.peer_v6 = 1;
    ping6.peer[0] = 0xFE;
    ping6.icmp_type = 128;
    ck(fw_evaluate(&st, &ping6, 500), FW_ALLOW,
       "v4 peer rule does not match v6 packet");
    fw_rule ricmp_any = rule(1, FW_DIR_OUT, FW_DENY,
                             FW_PROTO_ICMP, "any", 0);
    fw_init(&st);
    fw_add_rule(&st, &ricmp_any);
    ck(fw_evaluate(&st, &ping6, 500), FW_DENY,
       "icmp any rule matches icmp6");
    fw_rule bad = rule(1, FW_DIR_OUT, FW_DENY, FW_PROTO_ICMP,
                       "any", 8);
    ck(fw_add_rule(&st, &bad), -2, "icmp port refused");
    fw_rule bad2 = rule(1, FW_DIR_OUT, FW_DENY, FW_PROTO_ANY,
                        "any", 80);
    ck(fw_add_rule(&st, &bad2), -2, "any-proto port refused");
    /* 重複と満杯。 */
    fw_init(&st);
    fw_rule rd = rule(1, FW_DIR_BOTH, FW_DENY, FW_PROTO_ANY,
                      "10.9.9.9", 0);
    ck(fw_add_rule(&st, &rd), 0, "add dup base");
    ck(fw_add_rule(&st, &rd), -3, "duplicate refused");
    for (int i = 1; i < FW_MAX_RULES; i++) {
        char addr[24];
        snprintf(addr, sizeof(addr), "10.1.0.%d", i);
        fw_rule rr = rule(1, FW_DIR_BOTH, FW_DENY,
                          FW_PROTO_ANY, addr, 0);
        ck(fw_add_rule(&st, &rr), i, "fill rules");
    }
    fw_rule over = rule(1, FW_DIR_BOTH, FW_DENY,
                        FW_PROTO_ANY, "10.2.0.1", 0);
    ck(fw_add_rule(&st, &over), -1, "full refused");
    /* 削除で順序が詰まる。 */
    ck(fw_delete_rule(&st, 0), 0, "delete first");
    ck(st.count, FW_MAX_RULES - 1, "count after delete");
    ck(st.rules[0].peer[3], 1, "order shifts up");
    ck(fw_delete_rule(&st, 99), -1, "delete out of range");
    /* 既定ポリシー両方向と例外。 */
    fw_init(&st);
    fw_set_default(&st, FW_DIR_OUT, FW_DENY);
    ck(fw_evaluate(&st, &out_tcp, 600), FW_DENY,
       "default deny out");
    fw_packet dhcp = pkt(FW_DIR_OUT, FW_PROTO_UDP,
                         "255.255.255.255", 68, 67);
    dhcp.exception = 1;
    ck(fw_evaluate(&st, &dhcp, 600), FW_ALLOW,
       "exception always allowed");
    ck(st.exception_hits, 1, "exception counted");
    /* 明示ルールは確立済みに勝つ (切断できる)。 */
    fw_init(&st);
    fw_set_default(&st, FW_DIR_IN, FW_DENY);
    ck(fw_evaluate(&st, &out_tcp, 700), FW_ALLOW,
       "out for established");
    fw_rule cut = rule(1, FW_DIR_IN, FW_DENY, FW_PROTO_TCP,
                       "10.0.2.2", 0);
    /* ルール追加は確立済み表を消すので、追加後に
     * 再度送信して確立させてから受信を試す。 */
    fw_add_rule(&st, &cut);
    ck(fw_evaluate(&st, &out_tcp, 701), FW_ALLOW,
       "out again after add");
    ck(fw_evaluate(&st, &in_tcp, 702), FW_DENY,
       "explicit deny beats established");
    /* 確立済みの期限切れ (UDP 120 秒)。 */
    fw_init(&st);
    fw_set_default(&st, FW_DIR_IN, FW_DENY);
    fw_packet dns_out = pkt(FW_DIR_OUT, FW_PROTO_UDP,
                            "10.0.2.3", 53000, 53);
    fw_packet dns_in = pkt(FW_DIR_IN, FW_PROTO_UDP,
                           "10.0.2.3", 53, 53000);
    ck(fw_evaluate(&st, &dns_out, 1000), FW_ALLOW,
       "dns out");
    ck(fw_evaluate(&st, &dns_in, 1000 + FW_CONN_TTL_UDP),
       FW_ALLOW, "reply at ttl edge");
    ck(fw_evaluate(&st, &dns_in,
                   1000 + FW_CONN_TTL_UDP + 1000),
       FW_DENY, "reply after expiry denied");
    /* ICMP エコー応答だけが戻りになる。 */
    fw_init(&st);
    fw_set_default(&st, FW_DIR_IN, FW_DENY);
    fw_packet echo_out = pkt(FW_DIR_OUT, FW_PROTO_ICMP,
                             "10.0.2.2", 0, 0);
    echo_out.icmp_type = 8;
    echo_out.icmp_id = 0x1234;
    fw_packet echo_in = pkt(FW_DIR_IN, FW_PROTO_ICMP,
                           "10.0.2.2", 0, 0);
    echo_in.icmp_type = 0;
    echo_in.icmp_id = 0x1234;
    ck(fw_evaluate(&st, &echo_out, 2000), FW_ALLOW,
       "echo out");
    ck(fw_evaluate(&st, &echo_in, 2001), FW_ALLOW,
       "echo reply established");
    echo_in.icmp_type = 8;
    ck(fw_evaluate(&st, &echo_in, 2002), FW_DENY,
       "echo request is not a reply");
    echo_in.icmp_type = 0;
    echo_in.icmp_id = 0x9999;
    ck(fw_evaluate(&st, &echo_in, 2003), FW_DENY,
       "echo reply wrong id denied");
    /* peek は数えない。 */
    fw_init(&st);
    fw_rule rp = rule(1, FW_DIR_BOTH, FW_DENY, FW_PROTO_ANY,
                      "10.0.2.2", 0);
    fw_add_rule(&st, &rp);
    ck(fw_peek(&st, &out_tcp, 3000), FW_DENY, "peek denies");
    ck(st.rules[0].hits, 0, "peek does not count");
    /* 表示形式。 */
    char line[128];
    st.rules[0].hits = 3;
    fw_format_rule(&st.rules[0], line, sizeof(line));
    cks(line,
        "[on] deny both any peer=10.0.2.2/32 port=any "
        "hits=3",
        "format legacy-shaped rule");
    /* 旧形式の読み込み互換。 */
    fw_state st2;
    int bad_lines = -1;
    const char *legacy = "10.9.9.9\n10.8.8.8\r\n10.9.9.9\n";
    ck(fw_parse(legacy, strlen(legacy), &st2, &bad_lines),
       2, "legacy two rules deduped");
    ck(bad_lines, 0, "legacy no bad lines");
    ck(st2.rules[0].dir, FW_DIR_BOTH, "legacy both dir");
    ck(st2.rules[0].action, FW_DENY, "legacy deny");
    ck(st2.default_in, FW_ALLOW, "legacy default in allow");
    fw_packet lp = pkt(FW_DIR_IN, FW_PROTO_TCP, "10.9.9.9",
                       1, 2);
    ck(fw_evaluate(&st2, &lp, 4000), FW_DENY,
       "legacy rule blocks inbound");
    /* 新形式の往復。 */
    fw_init(&st);
    fw_set_default(&st, FW_DIR_IN, FW_DENY);
    fw_rule a = rule(1, FW_DIR_OUT, FW_DENY, FW_PROTO_TCP,
                     "10.0.2.2", 8080);
    fw_rule b = rule(0, FW_DIR_IN, FW_ALLOW, FW_PROTO_ANY,
                     "192.168.0.0/16", 0);
    fw_add_rule(&st, &a);
    fw_add_rule(&st, &b);
    char buf[4096];
    size_t len = fw_serialize(&st, buf, sizeof(buf));
    ck(len != (size_t)-1, 1, "serialize ok");
    cks(buf,
        "# prism fw v2\n"
        "default in deny\n"
        "default out allow\n"
        "rule on out deny tcp 10.0.2.2/32 8080\n"
        "rule off in allow any 192.168.0.0/16 any\n",
        "serialized form");
    ck(fw_parse(buf, len, &st2, &bad_lines), 2,
       "roundtrip count");
    ck(bad_lines, 0, "roundtrip no bad");
    ck(st2.default_in, FW_DENY, "roundtrip default in");
    ck(st2.rules[0].port, 8080, "roundtrip port");
    ck(st2.rules[1].enabled, 0, "roundtrip disabled");
    ck(st2.rules[1].prefix, 16, "roundtrip prefix");
    /* 不正行は数えて読み飛ばす。 */
    const char *mixed =
        "rule on out deny tcp 10.0.2.2 8080\n"
        "rule on sideways deny tcp 10.0.2.2 8080\n"
        "garbage line here\n"
        "default in maybe\n"
        "10.7.7.7\n";
    ck(fw_parse(mixed, strlen(mixed), &st2, &bad_lines), 2,
       "mixed keeps good lines");
    ck(bad_lines, 3, "mixed counts bad lines");
    printf("test_fwcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
