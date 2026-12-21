/* trafficcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "trafficcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

/* Ethernet + IPv4 フレームを作る (proto 指定)。 */
static size_t make_v4(uint8_t *f, uint8_t proto) {
    memset(f, 0, 14 + 20);
    f[12] = 0x08;
    f[13] = 0x00;
    f[14] = 0x45;
    f[14 + 9] = proto;
    return 14 + 20;
}

/* Ethernet + IPv6 フレームを作る (next header 指定)。 */
static size_t make_v6(uint8_t *f, uint8_t next) {
    memset(f, 0, 14 + 40);
    f[12] = 0x86;
    f[13] = 0xDD;
    f[14] = 0x60;
    f[14 + 6] = next;
    return 14 + 40;
}

int main(void) {
    uint8_t f[64];
    check(traffic_classify(f, make_v4(f, 6)) == TRAFFIC_TCP,
          "v4 tcp");
    check(traffic_classify(f, make_v4(f, 17)) == TRAFFIC_UDP,
          "v4 udp");
    check(traffic_classify(f, make_v4(f, 1)) == TRAFFIC_ICMP,
          "v4 icmp");
    check(traffic_classify(f, make_v4(f, 47)) ==
              TRAFFIC_OTHER,
          "v4 other proto");
    check(traffic_classify(f, make_v6(f, 6)) == TRAFFIC_TCP,
          "v6 tcp");
    check(traffic_classify(f, make_v6(f, 17)) == TRAFFIC_UDP,
          "v6 udp");
    check(traffic_classify(f, make_v6(f, 58)) == TRAFFIC_ICMP,
          "v6 icmp");
    /* ARP は other。 */
    memset(f, 0, sizeof(f));
    f[12] = 0x08;
    f[13] = 0x06;
    check(traffic_classify(f, 42) == TRAFFIC_OTHER, "arp");
    /* 短すぎる・NULL は other。 */
    check(traffic_classify(f, 10) == TRAFFIC_OTHER, "short");
    check(traffic_classify(NULL, 60) == TRAFFIC_OTHER, "null");
    /* IPv4 を名乗るが短いフレームは other。 */
    make_v4(f, 6);
    check(traffic_classify(f, 20) == TRAFFIC_OTHER,
          "truncated v4");

    check(traffic_rate_bps(125000, 1000) == 1000000,
          "rate 1Mbps");
    check(traffic_rate_bps(1000, 500) == 16000, "rate half sec");
    check(traffic_rate_bps(1000, 0) == 0, "rate no time");
    check(traffic_rate_bps(0, 1000) == 0, "rate zero bytes");

    char buf[32];
    traffic_format_bytes(0, buf, sizeof(buf));
    check(strcmp(buf, "0 B") == 0, "fmt 0 B");
    traffic_format_bytes(512, buf, sizeof(buf));
    check(strcmp(buf, "512 B") == 0, "fmt 512 B");
    traffic_format_bytes(1536, buf, sizeof(buf));
    check(strcmp(buf, "1.5 KB") == 0, "fmt 1.5 KB");
    traffic_format_bytes(45u * 1024u * 1024u, buf, sizeof(buf));
    check(strcmp(buf, "45.0 MB") == 0, "fmt 45 MB");
    traffic_format_bps(123, buf, sizeof(buf));
    check(strcmp(buf, "123 bps") == 0, "fmt bps");
    traffic_format_bps(12300, buf, sizeof(buf));
    check(strcmp(buf, "12.3 Kbps") == 0, "fmt Kbps");
    traffic_format_bps(45600000, buf, sizeof(buf));
    check(strcmp(buf, "45.6 Mbps") == 0, "fmt Mbps");
    traffic_format_bps(1200000000u, buf, sizeof(buf));
    check(strcmp(buf, "1.2 Gbps") == 0, "fmt Gbps");

    printf("test_trafficcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
