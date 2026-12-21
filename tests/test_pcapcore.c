/* PrismOS — pcapcore tests (110-app program batch 30).
 *
 * Parses the built-in sample.pcap generated on the host
 * by scripts/make-sample-pcap.py (shell/sample_pcap.h):
 * ARP, DNS with name compression, TCP handshake, HTTP,
 * TLS ClientHello SNI, ICMP, DHCP, IPv6 DNS and a VLAN
 * frame, all with real checksums. Also covers display
 * filters, statistics, address formatting, both file
 * endiannesses, nanosecond timestamps, raw-IP and
 * loopback link types, and refusal of corrupted input
 * (bad magic, unsupported link type, truncated records,
 * huge lengths, broken DNS compression loops, short
 * headers) without ever reading out of bounds.
 */
#include "../kernel/pcapcore.h"
#include "../shell/sample_pcap.h"

#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                        \
    do {                                                   \
        checks++;                                          \
        if (!(cond)) {                                     \
            failures++;                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, \
                   #cond);                                 \
        }                                                  \
    } while (0)

static pcap_pkt pkts[64];
static int npkts;
static pcap_info info;

static int load_sample(void) {
    npkts = 0;
    if (pcap_parse_header(prism_sample_pcap,
                          prism_sample_pcap_len,
                          &info) != PCAP_OK) {
        return -1;
    }
    size_t pos = 24;
    pcap_pkt p;
    while (pcap_next(prism_sample_pcap, prism_sample_pcap_len,
                     &info, &pos, &p)) {
        if (npkts < 64) {
            pkts[npkts++] = p;
        }
    }
    return 0;
}

static int count_proto(int proto) {
    int n = 0;
    for (int i = 0; i < npkts; i++) {
        if (pkts[i].proto == proto) {
            n++;
        }
    }
    return n;
}

static void test_sample(void) {
    CHECK(load_sample() == 0);
    CHECK(info.linktype == 1);
    CHECK(info.ver_major == 2 && info.ver_minor == 4);
    CHECK(info.swapped == 1); /* little-endian file */
    CHECK(info.nano == 0);
    CHECK(npkts == 16);
    CHECK(info.count == 16);
    CHECK(info.truncated_recs == 0);
    CHECK(info.bad_recs == 0);
    CHECK(count_proto(PCAP_PROTO_ARP) == 2);
    CHECK(count_proto(PCAP_PROTO_DNS) == 3);
    CHECK(count_proto(PCAP_PROTO_TCP) == 4);
    CHECK(count_proto(PCAP_PROTO_HTTP) == 2);
    CHECK(count_proto(PCAP_PROTO_TLS) == 1);
    CHECK(count_proto(PCAP_PROTO_ICMP) == 2);
    CHECK(count_proto(PCAP_PROTO_DHCP) == 1);
    CHECK(count_proto(PCAP_PROTO_UDP) == 1);

    /* ARP request / reply. */
    CHECK(pkts[0].arp_op == 1);
    CHECK(strcmp(pkts[0].src_str, "192.168.1.10") == 0);
    CHECK(strcmp(pkts[0].dst_str, "192.168.1.1") == 0);
    CHECK(strstr(pkts[0].info, "Who has") != NULL);
    CHECK(pkts[1].arp_op == 2);
    CHECK(strstr(pkts[1].info, "is at") != NULL);

    /* DNS query and compressed response. */
    CHECK(pkts[2].dns_qr == 0);
    CHECK(strcmp(pkts[2].dns_qname, "example.com") == 0);
    CHECK(pkts[2].dns_qtype == 1);
    CHECK(pkts[2].src_port == 53123);
    CHECK(pkts[2].dst_port == 53);
    CHECK(pkts[2].cksum_ip == 1);
    CHECK(pkts[2].cksum_l4 == 1);
    CHECK(pkts[3].dns_qr == 1);
    CHECK(pkts[3].dns_an == 1);
    CHECK(pkts[3].dns_rcode == 0);
    CHECK(strcmp(pkts[3].dns_qname, "example.com") == 0);

    /* TCP handshake flags and checksums. */
    CHECK(pkts[4].tcp_flags == 0x02);
    CHECK(pkts[5].tcp_flags == 0x12);
    CHECK(pkts[6].tcp_flags == 0x10);
    CHECK(pkts[4].tcp_seq == 1000);
    CHECK(pkts[5].tcp_ack == 1001);
    CHECK(pkts[4].cksum_l4 == 1);
    CHECK(strstr(pkts[4].info, "[SYN]") != NULL);
    CHECK(strstr(pkts[5].info, "[SYN,ACK]") != NULL);

    /* HTTP request and response lines. */
    CHECK(pkts[7].http_kind == 1);
    CHECK(strcmp(pkts[7].http_line,
                 "GET /index.html HTTP/1.1") == 0);
    CHECK(pkts[8].http_kind == 2);
    CHECK(strstr(pkts[8].http_line, "200 OK") != NULL);
    CHECK(pkts[7].payload_len > 0);

    /* TLS SNI. */
    CHECK(strcmp(pkts[9].tls_sni, "example.com") == 0);
    CHECK(pkts[9].dst_port == 443);

    /* ICMP echo. */
    CHECK(pkts[10].icmp_type == 8);
    CHECK(pkts[11].icmp_type == 0);
    CHECK(pkts[10].cksum_l4 == 1);

    /* DHCP Discover. */
    CHECK(pkts[12].dhcp_type == 1);
    CHECK(strstr(pkts[12].info, "Discover") != NULL);

    /* IPv6 DNS. */
    CHECK(pkts[13].ip_ver == 6);
    CHECK(pkts[13].proto == PCAP_PROTO_DNS);
    CHECK(strstr(pkts[13].src_str, "fe80::") != NULL);
    CHECK(pkts[13].cksum_l4 == 1);

    /* VLAN tag. */
    CHECK(pkts[14].vlan == 100);
    CHECK(pkts[14].proto == PCAP_PROTO_UDP);
    CHECK(pkts[14].dst_port == 9999);

    /* FIN. */
    CHECK(pkts[15].tcp_flags == 0x11);
    CHECK(strstr(pkts[15].info, "FIN") != NULL);

    /* No packet is malformed or truncated. */
    for (int i = 0; i < npkts; i++) {
        CHECK(pkts[i].malformed[0] == '\0');
        CHECK(pkts[i].truncated == 0);
        CHECK(pkts[i].index == (uint32_t)(i + 1));
    }
}

static int filter_count(const char *expr) {
    pcap_filter f;
    pcap_filter_parse(expr, &f);
    if (!f.valid) {
        return -1;
    }
    int n = 0;
    for (int i = 0; i < npkts; i++) {
        const uint8_t *frame =
            prism_sample_pcap + pkts[i].data_off;
        if (pcap_filter_match(&f, &pkts[i], frame)) {
            n++;
        }
    }
    return n;
}

static void test_filters(void) {
    CHECK(load_sample() == 0);
    CHECK(filter_count("") == 16);
    CHECK(filter_count("arp") == 2);
    CHECK(filter_count("dns") == 3);
    CHECK(filter_count("http") == 2);
    CHECK(filter_count("tcp") == 7); /* incl. HTTP/TLS */
    CHECK(filter_count("udp") == 5); /* incl. DNS/DHCP */
    CHECK(filter_count("port 53") == 3);
    CHECK(filter_count("port 80") == 6);
    CHECK(filter_count("dstport 443") == 1);
    CHECK(filter_count("srcport 53") == 1);
    CHECK(filter_count("host 192.168.1.53") == 2);
    CHECK(filter_count("src fe80") == 1);
    CHECK(filter_count("ipv6") == 1);
    CHECK(filter_count("example.com") == 5);
    CHECK(filter_count("tcp port 443") == 1);
    CHECK(filter_count("dns example") == 3);
    CHECK(filter_count("nosuchthing") == 0);
    CHECK(filter_count("port") == -1);
    CHECK(filter_count("port abc") == -1);
    CHECK(filter_count("port 70000") == -1);
}

static void test_stats(void) {
    CHECK(load_sample() == 0);
    pcap_stats st;
    memset(&st, 0, sizeof(st));
    for (int i = 0; i < npkts; i++) {
        pcap_stats_add(&st, &pkts[i]);
    }
    CHECK(st.total == 16);
    CHECK(st.bytes == info.total_bytes);
    CHECK(st.per_proto[PCAP_PROTO_ARP] == 2);
    CHECK(st.per_proto[PCAP_PROTO_DNS] == 3);
    CHECK(st.truncated == 0);
    CHECK(st.malformed == 0);
    CHECK(st.last_sec - st.first_sec == 15);
}

static void test_format(void) {
    char buf[64];
    uint8_t mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
    pcap_format_mac(mac, buf, sizeof(buf));
    CHECK(strcmp(buf, "52:54:00:12:34:56") == 0);
    uint8_t ip4[4] = {10, 0, 0, 1};
    pcap_format_ipv4(ip4, buf, sizeof(buf));
    CHECK(strcmp(buf, "10.0.0.1") == 0);
    uint8_t loop[16] = {0};
    loop[15] = 1;
    pcap_format_ipv6(loop, buf, sizeof(buf));
    CHECK(strcmp(buf, "::1") == 0);
    uint8_t any[16] = {0};
    pcap_format_ipv6(any, buf, sizeof(buf));
    CHECK(strcmp(buf, "::") == 0);
    uint8_t full[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                        0, 0, 0, 0, 0, 0, 0, 1};
    pcap_format_ipv6(full, buf, sizeof(buf));
    CHECK(strcmp(buf, "2001:db8::1") == 0);
    uint8_t nozero[16];
    for (int i = 0; i < 16; i++) {
        nozero[i] = (uint8_t)(i + 1);
    }
    pcap_format_ipv6(nozero, buf, sizeof(buf));
    CHECK(strcmp(buf, "102:304:506:708:90a:b0c:d0e:f10") == 0);
}

static void put32be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void test_headers(void) {
    uint8_t buf[128];
    pcap_info inf;
    memset(buf, 0, sizeof(buf));
    /* Bad magic and short file. */
    CHECK(pcap_parse_header(buf, sizeof(buf), &inf) ==
          PCAP_ERR_FORMAT);
    CHECK(pcap_parse_header(prism_sample_pcap, 10, &inf) ==
          PCAP_ERR_FORMAT);
    /* Big-endian nanosecond file, raw IP link. */
    put32be(buf, 0xA1B23C4Du);
    buf[4] = 0; buf[5] = 2; buf[6] = 0; buf[7] = 4;
    put32be(buf + 16, 65535);
    put32be(buf + 20, PCAP_LINK_RAW);
    CHECK(pcap_parse_header(buf, 24, &inf) == PCAP_OK);
    CHECK(inf.swapped == 0 && inf.nano == 1);
    CHECK(inf.linktype == PCAP_LINK_RAW);
    /* Unsupported link type is refused with its code. */
    put32be(buf + 20, 147);
    CHECK(pcap_parse_header(buf, 24, &inf) == PCAP_ERR_LINK);
    /* Raw IPv4 packet through pcap_next. */
    put32be(buf + 20, PCAP_LINK_RAW);
    CHECK(pcap_parse_header(buf, 24, &inf) == PCAP_OK);
    uint8_t ip[28] = {0x45, 0, 0, 28, 0, 1, 0x40, 0,
                      64, 17, 0, 0, 10, 0, 0, 1,
                      10, 0, 0, 2, 0x04, 0x00, 0x04, 0x01,
                      0, 8, 0, 0};
    put32be(buf + 24, 100);
    put32be(buf + 28, 500);
    put32be(buf + 32, sizeof(ip));
    put32be(buf + 36, sizeof(ip));
    memcpy(buf + 40, ip, sizeof(ip));
    size_t pos = 24;
    pcap_pkt p;
    CHECK(pcap_next(buf, 40 + sizeof(ip), &inf, &pos, &p) ==
          1);
    CHECK(p.ip_ver == 4);
    CHECK(p.proto == PCAP_PROTO_UDP);
    CHECK(p.src_port == 1024 && p.dst_port == 1025);
    CHECK(pcap_next(buf, 40 + sizeof(ip), &inf, &pos, &p) ==
          0);
}

static void test_corrupt(void) {
    uint8_t buf[256];
    pcap_info inf;
    pcap_pkt p;
    size_t pos;

    /* Truncated record body: counted, packet still read
     * with the bytes that remain. */
    memcpy(buf, prism_sample_pcap, 24);
    CHECK(pcap_parse_header(buf, 24, &inf) == PCAP_OK);
    /* record header says 100 bytes, only 10 follow */
    memset(buf + 24, 0, 16);
    buf[24 + 8] = 100; /* incl_len, little-endian file */
    buf[24 + 12] = 100;
    memset(buf + 40, 0xFF, 10);
    pos = 24;
    CHECK(pcap_next(buf, 50, &inf, &pos, &p) == 1);
    CHECK(p.truncated == 1);
    CHECK(p.caplen == 10);
    CHECK(inf.truncated_recs == 1);

    /* Huge length: bad record, walk stops. */
    memcpy(buf, prism_sample_pcap, 24);
    CHECK(pcap_parse_header(buf, 24, &inf) == PCAP_OK);
    memset(buf + 24, 0xFF, 16);
    pos = 24;
    CHECK(pcap_next(buf, 40, &inf, &pos, &p) == 0);
    CHECK(inf.bad_recs == 1);

    /* Trailing partial record header. */
    memcpy(buf, prism_sample_pcap, 24);
    CHECK(pcap_parse_header(buf, 24, &inf) == PCAP_OK);
    pos = 24;
    CHECK(pcap_next(buf, 30, &inf, &pos, &p) == 0);
    CHECK(inf.truncated_recs == 1);

    /* Short Ethernet frame. */
    memset(&p, 0, sizeof(p));
    p.vlan = -1;
    p.frag_off = -1;
    uint8_t tiny[5] = {1, 2, 3, 4, 5};
    pcap_decode(PCAP_LINK_ETHERNET, tiny, sizeof(tiny),
                sizeof(tiny), &p);
    CHECK(p.malformed[0] != '\0');

    /* DNS compression loop must not hang or crash. */
    uint8_t frame[14 + 20 + 8 + 20];
    memset(frame, 0, sizeof(frame));
    frame[12] = 0x08; /* EtherType IPv4 */
    uint8_t *ip = frame + 14;
    ip[0] = 0x45;
    ip[3] = 20 + 8 + 20;
    ip[8] = 64;
    ip[9] = 17;
    ip[12] = 10; ip[15] = 1;
    ip[16] = 10; ip[19] = 2;
    uint8_t *udp = ip + 20;
    udp[1] = 0x35; /* src port 53 */
    udp[3] = 0x35;
    udp[5] = 8 + 20;
    uint8_t *dns = udp + 8;
    dns[2] = 0x81; dns[3] = 0x80;
    dns[5] = 1; /* qdcount */
    dns[12] = 0xC0; dns[13] = 12; /* points at itself */
    memset(&p, 0, sizeof(p));
    p.vlan = -1;
    p.frag_off = -1;
    pcap_decode(PCAP_LINK_ETHERNET, frame, sizeof(frame),
                sizeof(frame), &p);
    CHECK(p.proto == PCAP_PROTO_DNS);
    CHECK(p.malformed[0] != '\0');

    /* Corrupted checksum is reported, not hidden. */
    CHECK(load_sample() == 0);
    uint8_t copy[512];
    memcpy(copy, prism_sample_pcap, sizeof(copy));
    /* Flip a byte inside packet 5 (first TCP SYN) data. */
    uint32_t off = pkts[4].data_off + 14 + 20 + 4;
    copy[off] ^= 0xFF;
    pcap_info inf2;
    CHECK(pcap_parse_header(copy, sizeof(copy), &inf2) ==
          PCAP_OK);
    pos = 24;
    pcap_pkt q;
    int seen = 0;
    while (pcap_next(copy, sizeof(copy), &inf2, &pos, &q)) {
        seen++;
        if (seen == 5) {
            CHECK(q.cksum_l4 == 0);
        }
    }
    CHECK(seen >= 5);

    /* Mutation fuzz: random damage never crashes. */
    uint32_t rng = 0x12345678u;
    for (int iter = 0; iter < 2000; iter++) {
        uint8_t mut[512];
        size_t n = prism_sample_pcap_len < sizeof(mut)
                       ? prism_sample_pcap_len
                       : sizeof(mut);
        memcpy(mut, prism_sample_pcap, n);
        for (int k = 0; k < 8; k++) {
            rng = rng * 1664525u + 1013904223u;
            mut[(rng >> 8) % n] = (uint8_t)rng;
        }
        pcap_info mi;
        if (pcap_parse_header(mut, n, &mi) != PCAP_OK) {
            continue;
        }
        size_t mp = 24;
        pcap_pkt mpkt;
        int guard = 0;
        while (pcap_next(mut, n, &mi, &mp, &mpkt) &&
               guard++ < 100) {
            /* decode already done inside */
        }
    }
    CHECK(1); /* reached here without crashing */
}

int main(void) {
    test_sample();
    test_filters();
    test_stats();
    test_format();
    test_headers();
    test_corrupt();
    printf("test_pcapcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
