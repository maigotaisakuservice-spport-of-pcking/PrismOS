#include <stdio.h>
#include <string.h>
#include "vnccore.h"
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
int main(void) {
    char host[128];
    uint16_t port = 0;
    ck(vnc_parse_target("10.0.2.2", host, sizeof(host), &port),
       0, "plain host");
    cks(host, "10.0.2.2", "plain host name");
    ck(port, 5900, "default port");
    ck(vnc_parse_target("example.com:5901", host,
                        sizeof(host), &port),
       0, "host port");
    ck(port, 5901, "explicit port");
    ck(vnc_parse_target("example.com:2", host, sizeof(host),
                        &port),
       0, "display number");
    ck(port, 5902, "display to port");
    ck(vnc_parse_target("  host-1.local:99 ", host,
                        sizeof(host), &port),
       0, "spaces and display 99");
    ck(port, 5999, "display 99 port");
    ck(vnc_parse_target("", host, sizeof(host), &port), -1,
       "empty refused");
    ck(vnc_parse_target(":5900", host, sizeof(host), &port),
       -1, "no host refused");
    ck(vnc_parse_target("host:", host, sizeof(host), &port),
       -1, "no port refused");
    ck(vnc_parse_target("host:0", host, sizeof(host), &port),
       -1, "port 0 refused");
    ck(vnc_parse_target("host:70000", host, sizeof(host),
                        &port),
       -1, "port too big refused");
    ck(vnc_parse_target("ho st:5900", host, sizeof(host),
                        &port),
       -1, "space in host refused");
    ck(vnc_parse_target("host:abc", host, sizeof(host), &port),
       -1, "non numeric port refused");

    int major = 0, minor = 0;
    ck(vnc_parse_version((const uint8_t *)"RFB 003.008\n", 12,
                         &major, &minor),
       0, "version 3.8");
    ck(major, 3, "major");
    ck(minor, 8, "minor");
    ck(vnc_parse_version((const uint8_t *)"RFB 003.003\n", 12,
                         &major, &minor),
       0, "version 3.3");
    ck(minor, 3, "minor 3");
    ck(vnc_parse_version((const uint8_t *)"SSH-2.0-x\n", 10,
                         &major, &minor),
       -1, "not RFB refused");
    ck(vnc_parse_version((const uint8_t *)"RFB 003.008", 11,
                         &major, &minor),
       -1, "short refused");

    const uint8_t both[] = {1, 2, 16};
    ck(vnc_choose_security(both, 3), 2, "prefer VNC auth");
    const uint8_t none_only[] = {1};
    ck(vnc_choose_security(none_only, 1), 1, "none ok");
    const uint8_t other[] = {16, 19};
    ck(vnc_choose_security(other, 2), -1, "unsupported refused");
    ck(vnc_choose_security(other, 0), -1, "empty refused");

    /* DES 既知ベクトル: 鍵 0123456789ABCDEF、
     * 平文 "Now is t" -> 3FA40E8A984D4815。 */
    const uint8_t des_key[8] = {0x01, 0x23, 0x45, 0x67,
                                0x89, 0xAB, 0xCD, 0xEF};
    const uint8_t des_in[8] = {'N', 'o', 'w', ' ',
                               'i', 's', ' ', 't'};
    const uint8_t des_want[8] = {0x3F, 0xA4, 0x0E, 0x8A,
                                 0x98, 0x4D, 0x48, 0x15};
    uint8_t des_out[8];
    vnc_des_encrypt(des_key, des_in, des_out);
    ck(memcmp(des_out, des_want, 8), 0, "DES known vector");

    /* VNC 認証: パスワードのビット反転鍵で暗号化
     * されること (同じ応答が再現し、違うパスワード
     * では変わる)。 */
    uint8_t challenge[16];
    for (int i = 0; i < 16; i++) challenge[i] = (uint8_t)i;
    uint8_t resp1[16], resp2[16], resp3[16];
    vnc_auth_response("secret", challenge, resp1);
    vnc_auth_response("secret", challenge, resp2);
    vnc_auth_response("Secret", challenge, resp3);
    ck(memcmp(resp1, resp2, 16), 0, "auth deterministic");
    ck(memcmp(resp1, resp3, 16) != 0, 1,
       "auth depends on password");
    /* 8 文字を超えた分は使われない (仕様)。 */
    uint8_t resp4[16];
    vnc_auth_response("secretXXextra", challenge, resp4);
    uint8_t resp5[16];
    vnc_auth_response("secretXX", challenge, resp5);
    ck(memcmp(resp4, resp5, 16), 0, "password truncated to 8");

    uint8_t msg[32];
    ck((long)vnc_build_set_pixel_format(msg), 20, "spf len");
    ck(msg[0], 0, "spf type");
    ck(msg[4], 32, "spf bpp");
    ck(msg[5], 24, "spf depth");
    ck(msg[7], 1, "spf true colour");
    ck(msg[14], 16, "spf red shift");
    ck(msg[15], 8, "spf green shift");
    ck(msg[16], 0, "spf blue shift");
    ck((long)vnc_build_set_encodings(msg), 12, "enc len");
    ck(msg[0], 2, "enc type");
    ck(msg[3], 2, "enc count");
    ck(msg[7], 0, "enc raw");
    ck(msg[11], 1, "enc copyrect");
    ck((long)vnc_build_update_request(msg, 1, 0, 0, 800, 600),
       10, "update len");
    ck(msg[0], 3, "update type");
    ck(msg[1], 1, "update incremental");
    ck(msg[6] << 8 | msg[7], 800, "update w");
    ck(msg[8] << 8 | msg[9], 600, "update h");
    ck((long)vnc_build_key_event(msg, 1, 0xFF0D), 8,
       "key len");
    ck(msg[0], 4, "key type");
    ck(msg[1], 1, "key down");
    ck((long)((uint32_t)msg[4] << 24 | (uint32_t)msg[5] << 16 |
              (uint32_t)msg[6] << 8 | msg[7]),
       0xFF0D, "key keysym");
    ck((long)vnc_build_pointer_event(msg, 1, 100, 50), 6,
       "pointer len");
    ck(msg[0], 5, "pointer type");
    ck(msg[1], 1, "pointer mask");
    ck(msg[2] << 8 | msg[3], 100, "pointer x");
    ck(msg[4] << 8 | msg[5], 50, "pointer y");

    ck((long)vnc_keysym_for('a'), 'a', "keysym a");
    ck((long)vnc_keysym_for(' '), ' ', "keysym space");
    ck((long)vnc_keysym_for('\n'), 0xFF0D, "keysym return");
    ck((long)vnc_keysym_for(0x1B), 0xFF1B, "keysym escape");
    ck((long)vnc_keysym_for(0x90), 0xFF52, "keysym up");
    ck((long)vnc_keysym_for(0x81), 0xFFBE, "keysym F1");
    ck((long)vnc_keysym_for(0x8C), 0xFFC9, "keysym F12");
    ck((long)vnc_keysym_for(0x01), 0, "keysym unknown");

    int rx = -1, ry = -1;
    vnc_map_point(0, 0, 800, 600, 1024, 768, &rx, &ry);
    ck(rx, 0, "map origin x");
    ck(ry, 0, "map origin y");
    vnc_map_point(400, 300, 800, 600, 1024, 768, &rx, &ry);
    ck(rx, 512, "map centre x");
    ck(ry, 384, "map centre y");
    vnc_map_point(9999, -5, 800, 600, 1024, 768, &rx, &ry);
    ck(rx, 1023, "map clamp x");
    ck(ry, 0, "map clamp y");

    const uint8_t px[4] = {0x30, 0x20, 0x10, 0xFF};
    ck((long)vnc_pixel_rgb(px), 0x102030, "pixel rgb");

    printf("test_vnccore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
