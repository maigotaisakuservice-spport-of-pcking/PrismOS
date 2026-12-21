/* portscancore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "portscancore.h"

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
    uint16_t lo = 0, hi = 0;
    check(portscan_parse_range("80", &lo, &hi) == 0 &&
              lo == 80 && hi == 80,
          "single port");
    check(portscan_parse_range("18100-18102", &lo, &hi) == 0 &&
              lo == 18100 && hi == 18102,
          "range");
    check(portscan_parse_range("1-64", &lo, &hi) == 0,
          "64 ports allowed");
    check(portscan_parse_range("1-65", &lo, &hi) != 0,
          "65 ports refused");
    check(portscan_parse_range("0", &lo, &hi) != 0, "port 0");
    check(portscan_parse_range("90-80", &lo, &hi) != 0,
          "reversed refused");
    check(portscan_parse_range("80x", &lo, &hi) != 0,
          "trailing junk refused");
    check(portscan_parse_range("", &lo, &hi) != 0, "empty");
    check(portscan_parse_range("65536", &lo, &hi) != 0,
          "too large");
    check(portscan_parse_range("-80", &lo, &hi) != 0,
          "leading dash");
    check(portscan_host_ok("10.0.2.2") == 1, "ipv4 host");
    check(portscan_host_ok("example.com") == 1, "name host");
    check(portscan_host_ok("a b") == 0, "space refused");
    check(portscan_host_ok("a:80") == 0, "colon refused");
    check(portscan_host_ok("") == 0, "empty host");
    check(strcmp(portscan_service_name(80), "http") == 0,
          "http name");
    check(strcmp(portscan_service_name(22), "ssh") == 0,
          "ssh name");
    check(portscan_service_name(18101)[0] == '\0',
          "unknown name empty");
    printf("test_portscancore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
