#include <stdio.h>
#include <string.h>
#include "seccore.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) {
        failures++;
        printf("FAIL %s: %ld != %ld\n", what, got, want);
    }
}
int main(void) {
    /* HMAC-SHA-256 の既知ベクトル (RFC 4231 case 1) */
    uint8_t key[20];
    memset(key, 0x0b, sizeof(key));
    uint8_t mac[32];
    sec_hmac_sha256(key, sizeof(key),
                    (const uint8_t *)"Hi There", 8, mac);
    static const uint8_t want_mac[32] = {
        0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53,
        0x5c, 0xa8, 0xaf, 0xce, 0xaf, 0x0b, 0xf1, 0x2b,
        0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7,
        0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7};
    ck(memcmp(mac, want_mac, 32) == 0, 1, "hmac rfc4231");
    ck(sec_ct_equal(mac, want_mac, 32), 1, "ct equal");
    mac[0] ^= 1;
    ck(sec_ct_equal(mac, want_mac, 32), 0, "ct differ");

    uint8_t salt[16], iv[16];
    for (int i = 0; i < 16; i++) {
        salt[i] = (uint8_t)(i * 7 + 1);
        iv[i] = (uint8_t)(i * 13 + 3);
    }
    const char *plain = "service\tuser\tsecret-pw\tmemo\n";
    size_t plen = strlen(plain);
    static uint8_t sealed[512];
    size_t slen = sec_seal(SEC_MAGIC_VAULT, "master-pass", salt, iv,
                           1000, (const uint8_t *)plain, plen,
                           sealed, sizeof(sealed));
    ck(slen == plen + SEC_OVERHEAD, 1, "seal length");
    ck(memcmp(sealed, "PRSMVLT1", 8) == 0, 1, "magic");
    /* 平文がそのまま入っていない */
    int found = 0;
    for (size_t i = 0; i + 9 <= slen; i++)
        if (memcmp(sealed + i, "secret-pw", 9) == 0) found = 1;
    ck(found, 0, "no plaintext in sealed");

    static uint8_t out[512];
    memset(out, 0xAA, sizeof(out));
    long n = sec_open(SEC_MAGIC_VAULT, "master-pass", sealed, slen,
                      out, sizeof(out));
    ck(n == (long)plen, 1, "open length");
    ck(memcmp(out, plain, plen) == 0, 1, "roundtrip");

    /* 誤パスワードでは開かず、出力にも書かない */
    memset(out, 0xAA, sizeof(out));
    n = sec_open(SEC_MAGIC_VAULT, "wrong-pass", sealed, slen, out,
                 sizeof(out));
    ck(n, -1, "wrong password refused");
    ck(out[0], 0xAA, "no output on wrong password");

    /* 改ざん (暗号文・ヘッダ・MAC) は全部弾く */
    for (size_t pos = 0; pos < slen; pos += 17) {
        uint8_t saved = sealed[pos];
        sealed[pos] ^= 0x40;
        memset(out, 0xAA, sizeof(out));
        n = sec_open(SEC_MAGIC_VAULT, "master-pass", sealed, slen,
                     out, sizeof(out));
        ck(n, -1, "tamper refused");
        ck(out[0], 0xAA, "no output on tamper");
        sealed[pos] = saved;
    }
    /* magic 違い・切り詰め・反復回数の細工 */
    ck(sec_open(SEC_MAGIC_FILE, "master-pass", sealed, slen, out,
                sizeof(out)),
       -1, "wrong magic refused");
    ck(sec_open(SEC_MAGIC_VAULT, "master-pass", sealed, slen - 1,
                out, sizeof(out)),
       -1, "truncated refused");
    sealed[8 + 16] = 0xFF; /* iterations を巨大化 */
    ck(sec_open(SEC_MAGIC_VAULT, "master-pass", sealed, slen, out,
                sizeof(out)),
       -1, "huge iterations refused");
    sealed[8 + 16] = 0;

    /* 空の平文も封じられる (空の保管庫) */
    slen = sec_seal(SEC_MAGIC_VAULT, "pw123456", salt, iv, 1000,
                    NULL, 0, sealed, sizeof(sealed));
    ck(slen == SEC_OVERHEAD, 1, "empty seal");
    ck(sec_open(SEC_MAGIC_VAULT, "pw123456", sealed, slen, out,
                sizeof(out)),
       0, "empty open");
    ck(sec_open(SEC_MAGIC_VAULT, "pw654321", sealed, slen, out,
                sizeof(out)),
       -1, "empty wrong password");

    /* 保管庫の直列化と解析 */
    sec_vault_entry entries[3];
    memset(entries, 0, sizeof(entries));
    strcpy(entries[0].service, "mail");
    strcpy(entries[0].id, "user@example");
    strcpy(entries[0].password, "p@ss w0rd");
    strcpy(entries[0].memo, "main");
    strcpy(entries[1].service, "bank");
    strcpy(entries[1].id, "12345");
    strcpy(entries[1].password, "9876");
    char text[1024];
    size_t tlen = sec_vault_serialize(entries, 2, text, sizeof(text));
    ck(tlen > 0, 1, "serialize");
    sec_vault_entry back[3];
    int cnt = sec_vault_parse(text, tlen, back, 3);
    ck(cnt, 2, "parse count");
    ck(strcmp(back[0].password, "p@ss w0rd") == 0, 1,
       "parse password");
    ck(strcmp(back[1].service, "bank") == 0, 1, "parse service");
    ck(sec_field_ok("abc"), 1, "field ok");
    ck(sec_field_ok("a\tb"), 0, "field tab refused");
    ck(sec_field_ok("a\nb"), 0, "field newline refused");
    /* 壊れた行は飛ばす */
    const char *mixed = "broken line\nok\tid\tpw\tmemo\n";
    cnt = sec_vault_parse(mixed, strlen(mixed), back, 3);
    ck(cnt, 1, "broken line skipped");

    /* パスワード生成 */
    char charset[96];
    int cs = sec_pw_charset(SEC_PW_LOWER | SEC_PW_DIGIT,
                            charset, sizeof(charset));
    ck(cs, 36, "charset size");
    ck(sec_pw_charset(0, charset, sizeof(charset)), 0,
       "empty classes");
    cs = sec_pw_charset(SEC_PW_LOWER | SEC_PW_UPPER |
                        SEC_PW_DIGIT | SEC_PW_SYMBOL,
                        charset, sizeof(charset));
    ck(cs, 26 + 26 + 10 + 25, "full charset size");
    /* 棄却サンプリング: 集合36では 252 以上を捨てる */
    uint8_t rnd[] = {252, 255, 0, 35, 36, 71};
    char pw[16];
    long used = sec_pw_generate("abcdefghijklmnopqrstuvwxyz"
                                "0123456789", 36, 4, rnd,
                                sizeof(rnd), pw, sizeof(pw));
    ck(used, 6, "rejection consumed");
    ck(strcmp(pw, "a9a9") == 0, 1, "rejection mapping");
    ck(sec_pw_generate(charset, cs, 8, rnd, 2, pw, sizeof(pw)),
       -1, "not enough randomness");
    ck(sec_pw_classes_present("aB3!", SEC_PW_LOWER |
                              SEC_PW_UPPER | SEC_PW_DIGIT |
                              SEC_PW_SYMBOL), 1, "classes present");
    ck(sec_pw_classes_present("abc", SEC_PW_LOWER |
                              SEC_PW_DIGIT), 0, "class missing");
    /* エントロピー: 16文字 x log2(87)=約103ビット */
    int bits = sec_pw_entropy_bits(87, 16);
    ck(bits >= 100 && bits <= 104, 1, "entropy estimate");
    ck(sec_pw_entropy_bits(10, 4), 13, "entropy digits");
    ck(sec_pw_entropy_bits(2, 128), 128, "entropy binary");

    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
