#include <stdio.h>
#include <string.h>
#include "totpcore.h"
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
    /* RFC 6238 Appendix B の既知ベクトル (8 桁)。
     * SHA-1 秘密 "12345678901234567890" (20 バイト)、
     * SHA-256 秘密 "12345678901234567890123456789012"
     * (32 バイト)。 */
    static const uint64_t times[6] = {
        59ULL, 1111111109ULL, 1111111111ULL,
        1234567890ULL, 2000000000ULL, 20000000000ULL};
    static const uint32_t want_sha1[6] = {
        94287082u, 7081804u, 14050471u,
        89005924u, 69279037u, 65353130u};
    static const uint32_t want_sha256[6] = {
        46119246u, 68084774u, 67062674u,
        91819424u, 90698825u, 77737706u};
    totpapp_entry e;
    memset(&e, 0, sizeof(e));
    memcpy(e.secret, "12345678901234567890", 20);
    e.secret_len = 20;
    e.digits = 8;
    e.period = 30;
    e.algo = TOTPAPP_ALGO_SHA1;
    for (int i = 0; i < 6; i++) {
        ck((long)totpapp_code(&e, times[i]),
           (long)want_sha1[i], "rfc6238 sha1");
    }
    memcpy(e.secret, "12345678901234567890123456789012", 32);
    e.secret_len = 32;
    e.algo = TOTPAPP_ALGO_SHA256;
    for (int i = 0; i < 6; i++) {
        ck((long)totpapp_code(&e, times[i]),
           (long)want_sha256[i], "rfc6238 sha256");
    }
    /* 6 桁は 8 桁の下 6 桁と一致する。 */
    e.digits = 6;
    ck((long)totpapp_code(&e, 59), 119246, "sha256 6 digits");
    /* 残り秒: 周期境界では period、直前では 1。 */
    ck((long)totpapp_remaining(&e, 60), 30, "remaining boundary");
    ck((long)totpapp_remaining(&e, 89), 1, "remaining last sec");
    e.period = 60;
    ck((long)totpapp_remaining(&e, 61), 59, "remaining period60");

    /* Base32 シークレット検証。 */
    uint8_t sec[64];
    int n = totpapp_secret_parse(
        "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", sec, sizeof(sec));
    ck(n, 20, "b32 rfc secret len");
    ck(memcmp(sec, "12345678901234567890", 20) == 0, 1,
       "b32 rfc secret bytes");
    /* 小文字・空白・ハイフン・パディングも受ける。 */
    n = totpapp_secret_parse("gezd gnbv-gy3t qojq", sec,
                             sizeof(sec));
    ck(n, 10, "b32 separators");
    ck(memcmp(sec, "1234567890", 10) == 0, 1, "b32 sep bytes");
    n = totpapp_secret_parse(
        "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
        "GEZA====",
        sec, sizeof(sec));
    ck(n, 32, "b32 padded sha256 secret");
    ck(totpapp_secret_parse("GEZDGNBVGY3TQOJ!", sec,
                            sizeof(sec)),
       -TOTPAPP_ERR_SECRET_B32, "b32 bad char");
    ck(totpapp_secret_parse("GEZDGNBVGY3TQOJQ1", sec,
                            sizeof(sec)),
       -TOTPAPP_ERR_SECRET_B32, "b32 digit 1 invalid");
    ck(totpapp_secret_parse("A", sec, sizeof(sec)),
       -TOTPAPP_ERR_SECRET_B32, "b32 bad length 1");
    ck(totpapp_secret_parse("ABC", sec, sizeof(sec)),
       -TOTPAPP_ERR_SECRET_B32, "b32 bad length 3");
    ck(totpapp_secret_parse("GEZDGNBV", sec, sizeof(sec)),
       -TOTPAPP_ERR_SECRET_SHORT, "b32 too short");
    ck(totpapp_secret_parse("", sec, sizeof(sec)),
       -TOTPAPP_ERR_SECRET_B32, "b32 empty");
    ck(totpapp_secret_parse("GEZD=GNBV", sec, sizeof(sec)),
       -TOTPAPP_ERR_SECRET_B32, "b32 padding in middle");

    /* 手入力。 */
    totpapp_entry m;
    ck(totpapp_entry_manual(
           "Example", "user@example.com",
           "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", &m),
       TOTPAPP_OK, "manual ok");
    cks(m.issuer, "Example", "manual issuer");
    ck(m.digits, 6, "manual digits default");
    ck(m.period, 30, "manual period default");
    ck(m.algo, TOTPAPP_ALGO_SHA1, "manual algo default");
    ck((long)totpapp_code(&m, 59), 287082, "manual code rfc4226");
    ck(totpapp_entry_manual("", "", "GEZDGNBVGY3TQOJQ", &m),
       TOTPAPP_ERR_LABEL, "manual empty label");
    ck(totpapp_entry_manual("Ex\tample", "u",
                            "GEZDGNBVGY3TQOJQ", &m),
       TOTPAPP_ERR_FIELD, "manual tab in issuer");
    ck(m.secret_len, 0, "manual failure zeroes entry");

    /* otpauth URI: 正常系。 */
    totpapp_entry u;
    ck(totpapp_parse_uri(
           "otpauth://totp/Example:user%40example.com"
           "?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
           "&issuer=Example",
           &u),
       TOTPAPP_OK, "uri basic");
    cks(u.issuer, "Example", "uri issuer");
    cks(u.account, "user@example.com", "uri account pct");
    ck(u.secret_len, 20, "uri secret len");
    ck((long)totpapp_code(&u, 59), 287082, "uri code");
    /* issuer パラメータがラベルより優先、%3A 区切り、
     * SHA256 / 8 桁 / 周期指定。 */
    ck(totpapp_parse_uri(
           "otpauth://totp/Old%3Aalice"
           "?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
           "GEZDGNBVGY3TQOJQGEZA&issuer=New%20Issuer"
           "&algorithm=SHA256&digits=8&period=60",
           &u),
       TOTPAPP_OK, "uri sha256");
    cks(u.issuer, "New Issuer", "uri issuer param wins");
    cks(u.account, "alice", "uri account after pct colon");
    ck(u.algo, TOTPAPP_ALGO_SHA256, "uri algo sha256");
    ck(u.digits, 8, "uri digits 8");
    ck(u.period, 60, "uri period 60");
    ck((long)totpapp_code(&u, 119), 46119246, "uri sha256 code");
    /* ラベルがアカウントのみ、未知パラメータは無視。 */
    ck(totpapp_parse_uri(
           "otpauth://totp/bob?secret=GEZDGNBVGY3TQOJQ"
           "&image=http%3A%2F%2Fx",
           &u),
       TOTPAPP_OK, "uri account only");
    cks(u.account, "bob", "uri account only name");
    cks(u.issuer, "", "uri account only issuer empty");

    /* otpauth URI: 異常系は理由付きで拒否。 */
    ck(totpapp_parse_uri("https://totp/x?secret=GEZDGNBVGY3TQOJQ",
                         &u),
       TOTPAPP_ERR_SCHEME, "uri bad scheme");
    ck(totpapp_parse_uri(
           "otpauth://hotp/x?secret=GEZDGNBVGY3TQOJQ&counter=1",
           &u),
       TOTPAPP_ERR_TYPE, "uri hotp refused");
    ck(totpapp_parse_uri("otpauth://totp/x?issuer=Example", &u),
       TOTPAPP_ERR_NO_SECRET, "uri no secret");
    ck(totpapp_parse_uri("otpauth://totp/x?secret=!!!!", &u),
       TOTPAPP_ERR_SECRET_B32, "uri bad secret");
    ck(totpapp_parse_uri("otpauth://totp/x?secret=GEZDGNBV", &u),
       TOTPAPP_ERR_SECRET_SHORT, "uri short secret");
    ck(totpapp_parse_uri(
           "otpauth://totp/x?secret=GEZDGNBVGY3TQOJQ"
           "&algorithm=SHA512",
           &u),
       TOTPAPP_ERR_ALGO, "uri sha512 refused");
    ck(totpapp_parse_uri(
           "otpauth://totp/x?secret=GEZDGNBVGY3TQOJQ&digits=7",
           &u),
       TOTPAPP_ERR_DIGITS, "uri digits 7 refused");
    ck(totpapp_parse_uri(
           "otpauth://totp/x?secret=GEZDGNBVGY3TQOJQ&period=0",
           &u),
       TOTPAPP_ERR_PERIOD, "uri period 0 refused");
    ck(totpapp_parse_uri(
           "otpauth://totp/x?secret=GEZDGNBVGY3TQOJQ&period=abc",
           &u),
       TOTPAPP_ERR_PERIOD, "uri period text refused");
    ck(totpapp_parse_uri(
           "otpauth://totp/%zz?secret=GEZDGNBVGY3TQOJQ", &u),
       TOTPAPP_ERR_ENCODING, "uri bad pct");
    ck(totpapp_parse_uri(
           "otpauth://totp/?secret=GEZDGNBVGY3TQOJQ", &u),
       TOTPAPP_ERR_LABEL, "uri empty label");
    ck(u.secret_len, 0, "uri failure zeroes entry");

    /* 直列化の往復 (封じる平文側)。 */
    totpapp_entry list[2];
    ck(totpapp_entry_manual(
           "Example", "user@example.com",
           "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", &list[0]),
       TOTPAPP_OK, "ser entry 0");
    ck(totpapp_parse_uri(
           "otpauth://totp/Other:alice"
           "?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
           "GEZDGNBVGY3TQOJQGEZA&algorithm=SHA256&digits=8"
           "&period=60",
           &list[1]),
       TOTPAPP_OK, "ser entry 1");
    static char text[1024];
    size_t tl = totpapp_serialize(list, 2, text, sizeof(text));
    ck(tl > 0, 1, "serialize ok");
    totpapp_entry back[4];
    memset(back, 0, sizeof(back));
    ck(totpapp_parse(text, tl, back, 4), 2, "parse count");
    cks(back[0].issuer, "Example", "roundtrip issuer");
    cks(back[1].account, "alice", "roundtrip account");
    ck(back[1].algo, TOTPAPP_ALGO_SHA256, "roundtrip algo");
    ck(back[1].digits, 8, "roundtrip digits");
    ck(back[1].period, 60, "roundtrip period");
    ck(memcmp(back[0].secret, list[0].secret, 20) == 0, 1,
       "roundtrip secret bytes");
    /* 壊れた行は飛ばして残りを読む。 */
    const char *mixed =
        "broken line\n"
        "Example\tuser\tGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
        "\t6\t30\t0\n"
        "Bad\tuser\t!!!!\t6\t30\t0\n";
    ck(totpapp_parse(mixed, strlen(mixed), back, 4), 1,
       "parse skips broken lines");
    ck(totpapp_serialize(list, 2, text, 16), 0,
       "serialize too small refused");

    printf("test_totpcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
