/* dnslookcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "dnslookcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

int main(void) {
    check(dns_type_from_name("A") == 1, "A type");
    check(dns_type_from_name("aaaa") == 28, "AAAA ci");
    check(dns_type_from_name("MX") == 15, "MX type");
    check(dns_type_from_name("ZZ") == 0, "unknown type");
    check(dns_name_ok("example.com") == 1, "name ok");
    check(dns_name_ok("-bad..com") == 0, "empty label");
    check(dns_name_ok("a b.com") == 0, "space refused");
    char rev[64];
    check(dns_reverse_name("10.0.2.2", rev, sizeof(rev)) == 0 &&
              strcmp(rev, "2.2.0.10.in-addr.arpa") == 0,
          "reverse name");
    check(dns_reverse_name("999.1.1.1", rev, sizeof(rev)) != 0,
          "reverse bad octet");

    uint8_t q[512];
    size_t qlen = dns_build_query(q, sizeof(q), "example.com",
                                  1, 0x1234);
    check(qlen == 29, "query length");
    check(q[0] == 0x12 && q[1] == 0x34 && q[5] == 1,
          "query header");

    /* 応答: example.com A 93.184.216.34 ttl=300 と
     * MX 10 mail.example.com ttl=60 (圧縮ポインタ使用)。 */
    uint8_t r[512];
    size_t w = 0;
    r[w++] = 0x12; r[w++] = 0x34;
    r[w++] = 0x81; r[w++] = 0x80;
    r[w++] = 0; r[w++] = 1; /* qd */
    r[w++] = 0; r[w++] = 2; /* an */
    r[w++] = 0; r[w++] = 0;
    r[w++] = 0; r[w++] = 0;
    const char *labels = "\x07" "example" "\x03" "com";
    memcpy(r + w, labels, 12); w += 12;
    r[w++] = 0;
    r[w++] = 0; r[w++] = 1; /* A */
    r[w++] = 0; r[w++] = 1; /* IN */
    /* answer 1 */
    r[w++] = 0xC0; r[w++] = 0x0C;
    r[w++] = 0; r[w++] = 1;
    r[w++] = 0; r[w++] = 1;
    r[w++] = 0; r[w++] = 0; r[w++] = 0x01; r[w++] = 0x2C;
    r[w++] = 0; r[w++] = 4;
    r[w++] = 93; r[w++] = 184; r[w++] = 216; r[w++] = 34;
    /* answer 2: MX */
    r[w++] = 0xC0; r[w++] = 0x0C;
    r[w++] = 0; r[w++] = 15;
    r[w++] = 0; r[w++] = 1;
    r[w++] = 0; r[w++] = 0; r[w++] = 0; r[w++] = 60;
    size_t rdlen_at = w;
    r[w++] = 0; r[w++] = 0;
    size_t rd_start = w;
    r[w++] = 0; r[w++] = 10;
    r[w++] = 4;
    memcpy(r + w, "mail", 4); w += 4;
    r[w++] = 0xC0; r[w++] = 0x0C;
    r[rdlen_at + 1] = (uint8_t)(w - rd_start);

    char out[2048];
    int rcode = -1;
    int n = dns_parse_response(r, w, 0x1234, out, sizeof(out),
                               &rcode);
    check(n == 2, "two answers");
    check(rcode == 0, "rcode 0");
    check(strstr(out, "example.com A ttl=300 "
                      "93.184.216.34") != NULL,
          "A record formatted");
    check(strstr(out, "example.com MX ttl=60 10 "
                      "mail.example.com") != NULL,
          "MX record formatted");
    check(dns_parse_response(r, w, 0x9999, out, sizeof(out),
                             &rcode) == -1,
          "wrong id refused");
    check(dns_parse_response(r, 20, 0x1234, out, sizeof(out),
                             &rcode) == -1,
          "truncated refused");
    /* 圧縮ポインタ循環 */
    uint8_t loop[64];
    memcpy(loop, r, 12);
    loop[5] = 1; loop[7] = 0;
    loop[12] = 0xC0; loop[13] = 0x0C;
    loop[14] = 0; loop[15] = 1; loop[16] = 0; loop[17] = 1;
    check(dns_parse_response(loop, 18, 0x1234, out,
                             sizeof(out), &rcode) == -1,
          "compression loop refused");
    printf("test_dnslookcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
