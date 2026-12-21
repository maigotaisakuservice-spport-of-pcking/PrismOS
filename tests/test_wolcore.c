/* wolcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "wolcore.h"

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
    uint8_t mac[6];
    check(wol_parse_mac("aa:bb:cc:dd:ee:ff", mac) == 0 &&
              mac[0] == 0xAA && mac[5] == 0xFF,
          "colon mac");
    check(wol_parse_mac("AA-BB-CC-DD-EE-FF", mac) == 0,
          "dash mac");
    check(wol_parse_mac("aabbccddeeff", mac) == 0,
          "plain mac");
    check(wol_parse_mac("aa:bb:cc:dd:ee", mac) != 0,
          "short mac refused");
    check(wol_parse_mac("zz:bb:cc:dd:ee:ff", mac) != 0,
          "bad hex refused");
    check(wol_parse_mac("aa:bb-cc:dd-ee:ff", mac) != 0,
          "mixed sep refused");
    char buf[32];
    wol_parse_mac("01:23:45:67:89:ab", mac);
    wol_format_mac(mac, buf, sizeof(buf));
    check(strcmp(buf, "01:23:45:67:89:ab") == 0,
          "format mac");
    uint8_t pkt[WOL_PACKET_LEN];
    wol_build_packet(mac, pkt);
    int ok = 1;
    for (int i = 0; i < 6; i++) ok &= pkt[i] == 0xFF;
    for (int r = 0; r < 16; r++) {
        ok &= memcmp(pkt + 6 + r * 6, mac, 6) == 0;
    }
    check(ok, "magic packet layout");
    check(wol_name_ok("desktop1") == 1, "name ok");
    check(wol_name_ok("a b") == 0, "space name refused");
    check(wol_name_ok("") == 0, "empty name refused");
    printf("test_wolcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
