/* qrcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "qrcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static uint8_t modules[QR_MAX_SIZE * QR_MAX_SIZE];
static uint8_t rgb[320 * 200 * 3];

/* モジュールを静寂帯付きで rgb へ描く。戻り値は寸法。 */
static int render(int size, int scale, int quiet) {
    int dim = (size + quiet * 2) * scale;
    for (int y = 0; y < dim; y++) {
        for (int x = 0; x < dim; x++) {
            int mx = x / scale - quiet;
            int my = y / scale - quiet;
            int dark = mx >= 0 && mx < size && my >= 0 &&
                       my < size &&
                       modules[my * size + mx];
            uint8_t *p = rgb + ((size_t)y * dim + x) * 3u;
            p[0] = p[1] = p[2] = dark ? 0 : 255;
        }
    }
    return dim;
}

static void roundtrip(const char *text, int ec, int scale,
                      const char *msg) {
    int size = 0, version = 0;
    int rc = qr_encode(text, ec, modules, &size, &version);
    check(rc == 0, msg);
    if (rc != 0) {
        return;
    }
    int dim = render(size, scale, 4);
    char out[256];
    int dver = 0, dec = -1;
    int n = qr_decode_image(rgb, dim, dim, out, sizeof(out),
                            &dver, &dec);
    check(n == (int)strlen(text) && strcmp(out, text) == 0,
          msg);
    check(dver == version && dec == ec, msg);
}

int main(void) {
    /* 容量表の代表値 (バイトモード)。 */
    check(qr_byte_capacity(1, QR_EC_L) == 17, "cap V1L");
    check(qr_byte_capacity(1, QR_EC_M) == 14, "cap V1M");
    check(qr_byte_capacity(1, QR_EC_Q) == 11, "cap V1Q");
    check(qr_byte_capacity(1, QR_EC_H) == 7, "cap V1H");
    check(qr_byte_capacity(6, QR_EC_L) == 134, "cap V6L");
    check(qr_byte_capacity(6, QR_EC_H) == 58, "cap V6H");

    roundtrip("HELLO", QR_EC_M, 4, "roundtrip hello M");
    roundtrip("https://gakuboard.f5.si", QR_EC_L, 3,
              "roundtrip url L");
    roundtrip("https://gakuboard.f5.si", QR_EC_H, 3,
              "roundtrip url H");
    roundtrip("PrismOS QR test 12345", QR_EC_Q, 5,
              "roundtrip Q");
    /* 日本語 (UTF-8 バイト列)。 */
    roundtrip("\xE3\x83\x86\xE3\x82\xB9\xE3\x83\x88",
              QR_EC_M, 4, "roundtrip utf8");
    /* 長い文字列でバージョン 6 付近。 */
    char long_text[140];
    memset(long_text, 'A', 130);
    long_text[130] = '\0';
    roundtrip(long_text, QR_EC_L, 3, "roundtrip long L");
    memset(long_text, 'B', 58);
    long_text[58] = '\0';
    roundtrip(long_text, QR_EC_H, 3, "roundtrip long H");
    /* 容量超過は拒否。 */
    memset(long_text, 'C', 135);
    long_text[135] = '\0';
    int size = 0, version = 0;
    check(qr_encode(long_text, QR_EC_L, modules, &size,
                    &version) == -1,
          "over capacity refused");

    /* 誤り訂正: データ領域のモジュールを数個反転しても
     * 復号できる (レベル H)。 */
    check(qr_encode("ERROR-CORRECTION", QR_EC_H, modules,
                    &size, &version) == 0,
          "encode for corruption");
    /* 右下付近 (データ領域) を反転。 */
    modules[(size - 1) * size + (size - 1)] ^= 1;
    modules[(size - 2) * size + (size - 1)] ^= 1;
    modules[(size - 1) * size + (size - 2)] ^= 1;
    modules[(size - 3) * size + (size - 1)] ^= 1;
    modules[(size - 5) * size + (size - 3)] ^= 1;
    modules[(size - 7) * size + (size - 2)] ^= 1;
    int dim = render(size, 4, 4);
    char out[256];
    int n = qr_decode_image(rgb, dim, dim, out, sizeof(out),
                            NULL, NULL);
    check(n == 16 && strcmp(out, "ERROR-CORRECTION") == 0,
          "error correction recovers");

    /* QR でない画像は拒否。 */
    memset(rgb, 255, sizeof(rgb));
    check(qr_decode_image(rgb, 100, 100, out, sizeof(out),
                          NULL, NULL) == -1,
          "blank image refused");
    memset(rgb, 0, sizeof(rgb));
    check(qr_decode_image(rgb, 100, 100, out, sizeof(out),
                          NULL, NULL) == -1,
          "black image refused");

    printf("test_qrcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
