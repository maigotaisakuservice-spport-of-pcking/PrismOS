#include <stdio.h>
#include <string.h>
#include "speedcore.h"
static int checks, failures;
static void ck(long long got, long long want, const char *what) {
    checks++;
    if (got != want) { failures++;
        printf("FAIL %s: %lld != %lld\n", what, got, want); }
}
static void cks(const char *got, const char *want, const char *what) {
    checks++;
    if (strcmp(got, want) != 0) { failures++;
        printf("FAIL %s: '%s' != '%s'\n", what, got, want); }
}
int main(void) {
    ck((long long)speed_bps(125000, 1000), 1000000, "1Mbps");
    ck((long long)speed_bps(1000, 0), 0, "ms zero");
    ck((long long)speed_bps(512 * 1024, 2000), 2097152, "512KB/2s");
    char buf[64];
    speed_format_bps(0, buf, sizeof(buf)); cks(buf, "0 bps", "fmt 0");
    speed_format_bps(999, buf, sizeof(buf)); cks(buf, "999 bps", "fmt 999");
    speed_format_bps(1500, buf, sizeof(buf)); cks(buf, "1.5 Kbps", "fmt 1.5K");
    speed_format_bps(12345, buf, sizeof(buf)); cks(buf, "12.3 Kbps", "fmt 12.3K");
    speed_format_bps(999999, buf, sizeof(buf)); cks(buf, "999.9 Kbps", "fmt 999.9K");
    speed_format_bps(1000000, buf, sizeof(buf)); cks(buf, "1.0 Mbps", "fmt 1M");
    speed_format_bps(45600000, buf, sizeof(buf)); cks(buf, "45.6 Mbps", "fmt 45.6M");
    speed_format_bps(1200000000ULL, buf, sizeof(buf)); cks(buf, "1.2 Gbps", "fmt 1.2G");
    char host[128]; uint16_t port = 0;
    ck(speed_parse_target("example.com", host, sizeof(host), &port, 80), 0, "target");
    ck(port, 80, "default port");
    ck(speed_parse_target("10.0.2.2:18080", host, sizeof(host), &port, 80), 0, "target port");
    cks(host, "10.0.2.2", "host");
    ck(port, 18080, "port");
    ck(speed_parse_target("", host, sizeof(host), &port, 80), -1, "empty");
    ck(speed_path_ok("/"), 1, "path root");
    ck(speed_path_ok("/file.bin?x=1"), 1, "path query");
    ck(speed_path_ok("file.bin"), 0, "path no slash");
    ck(speed_path_ok("/a b"), 0, "path space");
    ck(speed_path_ok("/a\r\nX: y"), 0, "path crlf");
    printf("test_speedcore: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
