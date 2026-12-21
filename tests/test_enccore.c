/* PrismOS — enccore tests (110-app program batch 26).
 *
 * Base64 / URL / hex / charset (UTF-8, Shift_JIS,
 * EUC-JP) / newline conversion: known vectors,
 * round trips (including deterministic random bytes),
 * replacement counts for unconvertible characters,
 * and error positions for invalid input.
 */
#include "../kernel/enccore.h"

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

typedef int (*enc_fn)(const uint8_t *, size_t, uint8_t *,
                      size_t, enc_result *);

static uint8_t out_buf[8192];
static uint8_t back_buf[8192];

/* 文字列入力で変換し、結果を文字列として比べる。 */
static void check_str(enc_fn fn, const char *in,
                      const char *want) {
    enc_result r;
    int rc = fn((const uint8_t *)in, strlen(in), out_buf,
                sizeof(out_buf) - 1, &r);
    out_buf[r.out_len] = '\0';
    CHECK(rc == ENC_OK);
    CHECK(r.replaced == 0);
    CHECK(strcmp((char *)out_buf, want) == 0);
}

static void check_bytes(enc_fn fn, const uint8_t *in,
                        size_t in_len, const uint8_t *want,
                        size_t want_len) {
    enc_result r;
    int rc = fn(in, in_len, out_buf, sizeof(out_buf), &r);
    CHECK(rc == ENC_OK);
    CHECK(r.out_len == want_len);
    CHECK(memcmp(out_buf, want, want_len) == 0);
}

static void check_err(enc_fn fn, const char *in,
                      size_t want_pos) {
    enc_result r;
    int rc = fn((const uint8_t *)in, strlen(in), out_buf,
                sizeof(out_buf), &r);
    CHECK(rc == ENC_ERR_INPUT);
    CHECK(r.err_pos == want_pos);
}

/* 決定的な疑似乱数 (往復確認用)。 */
static uint32_t rng_state = 0x12345678u;
static uint8_t rng_byte(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return (uint8_t)(rng_state >> 24);
}

static void round_trip(enc_fn enc, enc_fn dec, size_t len) {
    static uint8_t src[1024];
    for (size_t i = 0; i < len; i++) {
        src[i] = rng_byte();
    }
    enc_result r1;
    enc_result r2;
    CHECK(enc(src, len, out_buf, sizeof(out_buf), &r1) ==
          ENC_OK);
    CHECK(dec(out_buf, r1.out_len, back_buf,
              sizeof(back_buf), &r2) == ENC_OK);
    CHECK(r2.out_len == len);
    CHECK(memcmp(back_buf, src, len) == 0);
}

int main(void) {
    /* ---- Base64 ---- */
    check_str(enc_base64_encode, "", "");
    check_str(enc_base64_encode, "f", "Zg==");
    check_str(enc_base64_encode, "fo", "Zm8=");
    check_str(enc_base64_encode, "foo", "Zm9v");
    check_str(enc_base64_encode, "foob", "Zm9vYg==");
    check_str(enc_base64_encode, "fooba", "Zm9vYmE=");
    check_str(enc_base64_encode, "foobar", "Zm9vYmFy");
    check_str(enc_base64_encode, "Hello, PrismOS!",
              "SGVsbG8sIFByaXNtT1Mh");
    check_str(enc_base64_decode, "Zm9vYmFy", "foobar");
    check_str(enc_base64_decode, "Zg==", "f");
    check_str(enc_base64_decode, "Zm8=", "fo");
    /* 詰め無し・空白入りも受ける。 */
    check_str(enc_base64_decode, "Zg", "f");
    check_str(enc_base64_decode, "Zm9v\n YmFy", "foobar");
    check_str(enc_base64_decode, "", "");
    /* 不正入力は位置付きで拒否。 */
    check_err(enc_base64_decode, "Zm9v!", 4);
    check_err(enc_base64_decode, "Z", 0);
    check_err(enc_base64_decode, "=Zm9", 0);
    check_err(enc_base64_decode, "Zm=v", 2);
    check_err(enc_base64_decode, "Zg==Zg==", 2);
    check_err(enc_base64_decode, "Zg=", 2);
    check_err(enc_base64_decode, "Zg===", 2);
    for (size_t len = 0; len <= 64; len++) {
        round_trip(enc_base64_encode, enc_base64_decode,
                   len);
    }
    round_trip(enc_base64_encode, enc_base64_decode, 1024);

    /* ---- URL ---- */
    check_str(enc_url_encode, "abcXYZ019-._~",
              "abcXYZ019-._~");
    check_str(enc_url_encode, "a b", "a%20b");
    check_str(enc_url_encode, "a+b", "a%2Bb");
    check_str(enc_url_encode, "100%", "100%25");
    check_str(enc_url_encode, "日本",
              "%E6%97%A5%E6%9C%AC");
    check_str(enc_url_decode, "a%20b", "a b");
    check_str(enc_url_decode, "a+b", "a b");
    check_str(enc_url_decode, "%e6%97%a5", "日");
    check_str(enc_url_decode, "plain", "plain");
    check_err(enc_url_decode, "%", 0);
    check_err(enc_url_decode, "ab%2", 2);
    check_err(enc_url_decode, "ab%zz", 2);
    check_err(enc_url_decode, "%2g", 0);
    for (size_t len = 0; len <= 64; len++) {
        round_trip(enc_url_encode, enc_url_decode, len);
    }
    round_trip(enc_url_encode, enc_url_decode, 512);

    /* ---- 16進 ---- */
    check_str(enc_hex_encode, "", "");
    check_str(enc_hex_encode, "AB", "4142");
    {
        const uint8_t bin[] = {0x00, 0xFF, 0x10, 0xAB};
        check_str(enc_hex_encode, "", "");
        enc_result r;
        CHECK(enc_hex_encode(bin, sizeof(bin), out_buf,
                             sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "00ff10ab") == 0);
        check_bytes(enc_hex_decode,
                    (const uint8_t *)"00FF10ab", 8, bin,
                    sizeof(bin));
    }
    check_str(enc_hex_decode, "41 42\n43", "ABC");
    check_err(enc_hex_decode, "414", 2);
    check_err(enc_hex_decode, "41zz", 2);
    check_err(enc_hex_decode, "0x41", 1);
    for (size_t len = 0; len <= 64; len++) {
        round_trip(enc_hex_encode, enc_hex_decode, len);
    }
    round_trip(enc_hex_encode, enc_hex_decode, 1024);

    /* ---- 文字コード: 既知のバイト列 ---- */
    /* 日本語: Shift_JIS 93FA 967B 8CEA /
     * EUC-JP C6FC CBDC B8EC */
    const uint8_t sjis_nihongo[] = {0x93, 0xFA, 0x96,
                                    0x7B, 0x8C, 0xEA};
    const uint8_t euc_nihongo[] = {0xC6, 0xFC, 0xCB,
                                   0xDC, 0xB8, 0xEC};
    check_str(enc_sjis_to_utf8, "", "");
    {
        enc_result r;
        CHECK(enc_sjis_to_utf8(sjis_nihongo,
                               sizeof(sjis_nihongo),
                               out_buf,
                               sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "日本語") == 0);
        CHECK(r.replaced == 0);
        CHECK(enc_euc_to_utf8(euc_nihongo,
                              sizeof(euc_nihongo), out_buf,
                              sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "日本語") == 0);
    }
    check_bytes(enc_utf8_to_sjis,
                (const uint8_t *)"日本語",
                strlen("日本語"), sjis_nihongo,
                sizeof(sjis_nihongo));
    check_bytes(enc_utf8_to_euc,
                (const uint8_t *)"日本語",
                strlen("日本語"), euc_nihongo,
                sizeof(euc_nihongo));
    check_bytes(enc_sjis_to_euc, sjis_nihongo,
                sizeof(sjis_nihongo), euc_nihongo,
                sizeof(euc_nihongo));
    check_bytes(enc_euc_to_sjis, euc_nihongo,
                sizeof(euc_nihongo), sjis_nihongo,
                sizeof(sjis_nihongo));

    /* こんにちは、世界！ の往復 (3 方向すべて)。 */
    const char *ja = "こんにちは、世界！PrismOS 27H2";
    {
        enc_result r1;
        enc_result r2;
        /* UTF-8 -> SJIS -> UTF-8 */
        CHECK(enc_utf8_to_sjis((const uint8_t *)ja,
                               strlen(ja), out_buf,
                               sizeof(out_buf), &r1) ==
              ENC_OK);
        CHECK(r1.replaced == 0);
        CHECK(enc_sjis_to_utf8(out_buf, r1.out_len,
                               back_buf, sizeof(back_buf),
                               &r2) == ENC_OK);
        CHECK(r2.out_len == strlen(ja));
        CHECK(memcmp(back_buf, ja, strlen(ja)) == 0);
        /* UTF-8 -> EUC -> UTF-8 */
        CHECK(enc_utf8_to_euc((const uint8_t *)ja,
                              strlen(ja), out_buf,
                              sizeof(out_buf), &r1) ==
              ENC_OK);
        CHECK(r1.replaced == 0);
        CHECK(enc_euc_to_utf8(out_buf, r1.out_len,
                              back_buf, sizeof(back_buf),
                              &r2) == ENC_OK);
        CHECK(r2.out_len == strlen(ja));
        CHECK(memcmp(back_buf, ja, strlen(ja)) == 0);
        /* SJIS -> EUC -> SJIS */
        static uint8_t sjis_buf[256];
        static uint8_t euc_buf[256];
        CHECK(enc_utf8_to_sjis((const uint8_t *)ja,
                               strlen(ja), sjis_buf,
                               sizeof(sjis_buf), &r1) ==
              ENC_OK);
        size_t sjis_len = r1.out_len;
        CHECK(enc_sjis_to_euc(sjis_buf, sjis_len, euc_buf,
                              sizeof(euc_buf), &r1) ==
              ENC_OK);
        CHECK(r1.replaced == 0);
        CHECK(enc_euc_to_sjis(euc_buf, r1.out_len,
                              back_buf, sizeof(back_buf),
                              &r2) == ENC_OK);
        CHECK(r2.out_len == sjis_len);
        CHECK(memcmp(back_buf, sjis_buf, sjis_len) == 0);
    }

    /* 半角カタカナ: SJIS 1 バイト / EUC 0x8E 付き。 */
    {
        const uint8_t sjis_kana[] = {0xB1, 0xB2, 0xB3};
        const uint8_t euc_kana[] = {0x8E, 0xB1, 0x8E,
                                    0xB2, 0x8E, 0xB3};
        enc_result r;
        CHECK(enc_sjis_to_utf8(sjis_kana, sizeof(sjis_kana),
                               out_buf,
                               sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "ｱｲｳ") == 0);
        check_bytes(enc_utf8_to_sjis,
                    (const uint8_t *)"ｱｲｳ", strlen("ｱｲｳ"),
                    sjis_kana, sizeof(sjis_kana));
        check_bytes(enc_utf8_to_euc,
                    (const uint8_t *)"ｱｲｳ", strlen("ｱｲｳ"),
                    euc_kana, sizeof(euc_kana));
        check_bytes(enc_sjis_to_euc, sjis_kana,
                    sizeof(sjis_kana), euc_kana,
                    sizeof(euc_kana));
    }

    /* ASCII はそのまま (0x5C / 0x7E 含む)。 */
    check_str(enc_utf8_to_sjis, "A\\~z", "A\\~z");
    check_str(enc_utf8_to_euc, "A\\~z", "A\\~z");
    check_str(enc_sjis_to_utf8, "A\\~z", "A\\~z");
    check_str(enc_euc_to_utf8, "A\\~z", "A\\~z");

    /* 変換できない文字は置換して数える。 */
    {
        enc_result r;
        /* 絵文字 (U+1F600) は JIS X 0208 に無い。 */
        CHECK(enc_utf8_to_sjis(
                  (const uint8_t *)"a\xF0\x9F\x98\x80"
                                    "b",
                  6, out_buf, sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "a?b") == 0);
        CHECK(r.replaced == 1);
        /* 不正な UTF-8 バイト。 */
        CHECK(enc_utf8_to_euc((const uint8_t *)"\xFF\xFE",
                              2, out_buf,
                              sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "??") == 0);
        CHECK(r.replaced == 2);
        /* 表に無い Shift_JIS の組 (0xFA40 は拡張)。 */
        const uint8_t ext[] = {0xFA, 0x40, 'A'};
        CHECK(enc_sjis_to_utf8(ext, sizeof(ext), out_buf,
                               sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf,
                     "\xEF\xBF\xBD"
                     "A") == 0);
        CHECK(r.replaced == 1);
        /* 途中で切れた Shift_JIS。 */
        const uint8_t cut[] = {0x93};
        CHECK(enc_sjis_to_utf8(cut, sizeof(cut), out_buf,
                               sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        CHECK(r.replaced == 1);
        /* EUC-JP の JIS X 0212 (0x8F) は未対応。 */
        const uint8_t x0212[] = {0x8F, 0xA2, 0xB7, 'A'};
        CHECK(enc_euc_to_utf8(x0212, sizeof(x0212),
                              out_buf,
                              sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf,
                     "\xEF\xBF\xBD"
                     "A") == 0);
        CHECK(r.replaced == 1);
        /* 不正な EUC バイトは 1 バイトずつ置換。 */
        const uint8_t bad_euc[] = {0xFF, 'A'};
        CHECK(enc_euc_to_utf8(bad_euc, sizeof(bad_euc),
                              out_buf,
                              sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        CHECK(r.replaced == 1);
        /* Shift_JIS -> EUC でも置換を数える。 */
        CHECK(enc_sjis_to_euc(ext, sizeof(ext), out_buf,
                              sizeof(out_buf) - 1, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "?A") == 0);
        CHECK(r.replaced == 1);
    }

    /* ---- 改行コード ---- */
    {
        enc_result r;
        const char *mixed = "a\r\nb\rc\nd";
        CHECK(enc_newline_convert(
                  (const uint8_t *)mixed, strlen(mixed),
                  out_buf, sizeof(out_buf) - 1, ENC_NL_LF,
                  &r) == ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "a\nb\nc\nd") == 0);
        CHECK(enc_newline_convert(
                  (const uint8_t *)mixed, strlen(mixed),
                  out_buf, sizeof(out_buf) - 1,
                  ENC_NL_CRLF, &r) == ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf,
                     "a\r\nb\r\nc\r\nd") == 0);
        CHECK(enc_newline_convert(
                  (const uint8_t *)mixed, strlen(mixed),
                  out_buf, sizeof(out_buf) - 1, ENC_NL_CR,
                  &r) == ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "a\rb\rc\rd") == 0);
        /* 末尾の改行・空入力・不正な行き先。 */
        CHECK(enc_newline_convert(
                  (const uint8_t *)"a\n", 2, out_buf,
                  sizeof(out_buf) - 1, ENC_NL_CRLF, &r) ==
              ENC_OK);
        out_buf[r.out_len] = '\0';
        CHECK(strcmp((char *)out_buf, "a\r\n") == 0);
        CHECK(enc_newline_convert((const uint8_t *)"", 0,
                                  out_buf, sizeof(out_buf),
                                  ENC_NL_LF, &r) == ENC_OK);
        CHECK(r.out_len == 0);
        CHECK(enc_newline_convert((const uint8_t *)"a", 1,
                                  out_buf, sizeof(out_buf),
                                  99, &r) ==
              ENC_ERR_BAD_ARG);
    }

    /* ---- UTF-8 判定 ---- */
    CHECK(enc_utf8_valid((const uint8_t *)"abc", 3) == 1);
    CHECK(enc_utf8_valid((const uint8_t *)"日本語",
                         strlen("日本語")) == 1);
    CHECK(enc_utf8_valid((const uint8_t *)"\xC0\x80", 2) ==
          0); /* 過長形 */
    CHECK(enc_utf8_valid((const uint8_t *)"\xED\xA0\x80",
                         3) == 0); /* 代理文字 */
    CHECK(enc_utf8_valid((const uint8_t *)"\xF4\x90\x80\x80",
                         4) == 0); /* U+110000 */
    CHECK(enc_utf8_valid((const uint8_t *)"\xE6\x97", 2) ==
          0); /* 途中で切れている */
    CHECK(enc_utf8_valid((const uint8_t *)"\x93\xFA", 2) ==
          0); /* Shift_JIS のバイト列 */

    /* ---- 出力先不足・引数不正 ---- */
    {
        enc_result r;
        uint8_t tiny[2];
        CHECK(enc_base64_encode((const uint8_t *)"foobar",
                                6, tiny, sizeof(tiny),
                                &r) ==
              ENC_ERR_OUTPUT_FULL);
        CHECK(r.out_len == 2);
        CHECK(enc_hex_encode(NULL, 0, out_buf,
                             sizeof(out_buf), &r) ==
              ENC_ERR_BAD_ARG);
    }

    printf("enccore tests: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
