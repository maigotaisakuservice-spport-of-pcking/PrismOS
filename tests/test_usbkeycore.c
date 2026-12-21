/* USB認証キーの純粋ロジック (usbkeycore) の単体テスト
 * (第40弾 48/110)。登録簿と鍵ファイルの往復、検証子と
 * 回復コードの照合、方式の有効化可否、解錠判定表を
 * 確かめる。 */
#include <stdio.h>
#include <string.h>
#include "usbkeycore.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) {
        failures++;
        printf("FAIL %s: %ld != %ld\n", what, got, want);
    }
}
static usbkey_registry sample(void) {
    usbkey_registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.mode = USBKEY_MODE_REQUIRE;
    reg.count = 2;
    memcpy(reg.keys[0].id, "0123abcd", 9);
    memcpy(reg.keys[0].label, "Main key", 9);
    for (int i = 0; i < USBKEY_SALT_LEN; i++) {
        reg.keys[0].salt[i] = (uint8_t)(i + 1);
    }
    uint8_t secret[USBKEY_SECRET_LEN];
    for (int i = 0; i < USBKEY_SECRET_LEN; i++) {
        secret[i] = (uint8_t)(0xA0 + i);
    }
    usbkey_verifier(reg.keys[0].salt, secret,
                    reg.keys[0].verifier);
    reg.keys[0].created = 1766000000u;
    memcpy(reg.keys[1].id, "fedc9876", 9);
    memcpy(reg.keys[1].label, "Spare-2", 8);
    for (int i = 0; i < USBKEY_SALT_LEN; i++) {
        reg.keys[1].salt[i] = (uint8_t)(0xF0 - i);
    }
    for (int i = 0; i < USBKEY_SECRET_LEN; i++) {
        secret[i] = (uint8_t)i;
    }
    usbkey_verifier(reg.keys[1].salt, secret,
                    reg.keys[1].verifier);
    reg.keys[1].created = 0;
    reg.has_recovery = 1;
    for (int i = 0; i < USBKEY_SALT_LEN; i++) {
        reg.recovery_salt[i] = (uint8_t)(0x40 + i);
    }
    usbkey_recovery_hash(reg.recovery_salt, "0123456789abcdef",
                         reg.recovery_hash);
    return reg;
}
int main(void) {
    usbkey_registry reg = sample();
    /* 登録簿の往復。 */
    char buf[4096];
    int n = usbkey_serialize(&reg, buf, sizeof(buf));
    ck(n > 0, 1, "serialize ok");
    usbkey_registry back;
    ck(usbkey_parse(buf, (size_t)n, &back), 0, "parse ok");
    ck(back.mode, USBKEY_MODE_REQUIRE, "mode roundtrip");
    ck(back.count, 2, "count roundtrip");
    ck(strcmp(back.keys[0].label, "Main key"), 0,
       "label with space roundtrip");
    ck(back.keys[0].created == 1766000000u, 1,
       "created roundtrip");
    ck(back.has_recovery, 1, "recovery roundtrip");
    ck(memcmp(back.keys[1].verifier, reg.keys[1].verifier,
              32),
       0, "verifier roundtrip");
    /* 空は未登録として成功。 */
    ck(usbkey_parse("", 0, &back), 0, "empty ok");
    ck(back.mode, USBKEY_MODE_OFF, "empty is off");
    ck(back.count, 0, "empty count");
    /* 壊れた登録簿は拒否。 */
    ck(usbkey_parse("hello\n", 6, &back), -1, "bad header");
    ck(usbkey_parse("prism-usbkeys 1\nmode bogus\n", 27,
                    &back),
       -1, "bad mode");
    {
        const char *dup =
            "prism-usbkeys 1\nmode off\n"
            "key 0123abcd "
            "01010101010101010101010101010101 "
            "01010101010101010101010101010101"
            "01010101010101010101010101010101 0 A\n"
            "key 0123abcd "
            "01010101010101010101010101010101 "
            "01010101010101010101010101010101"
            "01010101010101010101010101010101 0 B\n";
        ck(usbkey_parse(dup, strlen(dup), &back), -1,
           "duplicate id refused");
    }
    {
        /* 必須方式なのに鍵も回復も無い = 締め出し。 */
        const char *trap = "prism-usbkeys 1\nmode require\n";
        ck(usbkey_parse(trap, strlen(trap), &back), -1,
           "require with no key refused");
    }
    /* 鍵の照合: 正しい秘密だけ通る。 */
    uint8_t secret[USBKEY_SECRET_LEN];
    for (int i = 0; i < USBKEY_SECRET_LEN; i++) {
        secret[i] = (uint8_t)(0xA0 + i);
    }
    ck(usbkey_check(&reg, "0123abcd", secret), 0,
       "right secret accepted");
    secret[0] ^= 1;
    ck(usbkey_check(&reg, "0123abcd", secret), -1,
       "wrong secret refused");
    secret[0] ^= 1;
    ck(usbkey_check(&reg, "fedc9876", secret), -1,
       "secret of another key refused");
    ck(usbkey_check(&reg, "00000000", secret), -1,
       "unknown id refused");
    /* 検証子は秘密そのものではない。 */
    ck(memcmp(reg.keys[0].verifier, secret, 32) != 0, 1,
       "verifier is not the secret");
    /* 回復コード: 区切りと大文字を許し、誤りは拒否。 */
    ck(usbkey_recovery_check(&reg, "0123-4567-89ab-cdef"), 1,
       "recovery grouped ok");
    ck(usbkey_recovery_check(&reg, "0123456789ABCDEF"), 1,
       "recovery upper ok");
    ck(usbkey_recovery_check(&reg, "0123-4567-89ab-cde0"), 0,
       "recovery wrong refused");
    ck(usbkey_recovery_check(&reg, "0123"), 0,
       "recovery short refused");
    ck(usbkey_recovery_check(&reg, "0123456789abcdef0"), 0,
       "recovery long refused");
    reg.has_recovery = 0;
    ck(usbkey_recovery_check(&reg, "0123456789abcdef"), 0,
       "no recovery registered");
    reg.has_recovery = 1;
    /* 媒体側鍵ファイルの往復と改ざん拒否。 */
    char med[256];
    int mn = usbkey_medium_format("0123abcd", secret, med,
                                  sizeof(med));
    ck(mn > 0, 1, "medium format ok");
    char id[USBKEY_ID_LEN + 1];
    uint8_t msecret[USBKEY_SECRET_LEN];
    ck(usbkey_medium_parse(med, (size_t)mn, id, msecret), 0,
       "medium parse ok");
    ck(strcmp(id, "0123abcd"), 0, "medium id");
    ck(memcmp(msecret, secret, USBKEY_SECRET_LEN), 0,
       "medium secret");
    med[20] = med[20] == 'a' ? 'b' : 'a';
    ck(usbkey_medium_parse(med, (size_t)mn, id, msecret), 0,
       "medium still parses after id change");
    ck(usbkey_check(&reg, id, msecret), -1,
       "tampered id refused by registry");
    ck(usbkey_medium_format("xyz", secret, med, sizeof(med)),
       -1, "bad id refused at format");
    ck(usbkey_medium_parse("PRISM-USB-KEY 1\nid 0123abcd\n",
                           30, id, msecret),
       -1, "medium without secret refused");
    /* ラベル。 */
    ck(usbkey_label_ok("Main key"), 1, "label ok");
    ck(usbkey_label_ok(""), 0, "label empty refused");
    ck(usbkey_label_ok(" lead"), 0, "label lead space");
    ck(usbkey_label_ok("trail "), 0, "label trail space");
    ck(usbkey_label_ok("a/b"), 0, "label slash refused");
    ck(usbkey_label_ok("123456789012345678901234"), 1,
       "label 24 ok");
    ck(usbkey_label_ok("1234567890123456789012345"), 0,
       "label 25 refused");
    /* 方式の有効化可否。 */
    ck(usbkey_mode_can_set(USBKEY_MODE_OFF, 0, 1), 0,
       "off always allowed");
    ck(usbkey_mode_can_set(USBKEY_MODE_ALT, 0, 0), -1,
       "alt needs a key");
    ck(usbkey_mode_can_set(USBKEY_MODE_REQUIRE, 1, 1), -2,
       "require blocked by media policy");
    ck(usbkey_mode_can_set(USBKEY_MODE_REQUIRE, 1, 0), 0,
       "require with key ok");
    ck(usbkey_mode_can_set(9, 1, 0), -3, "bad mode value");
    /* 解錠判定表。 */
    ck(usbkey_unlock_allowed(USBKEY_MODE_OFF, 1, 0, 0, 0, 1),
       1, "off login pin");
    ck(usbkey_unlock_allowed(USBKEY_MODE_OFF, 0, 1, 0, 0, 1),
       0, "off login key alone no");
    ck(usbkey_unlock_allowed(USBKEY_MODE_OFF, 0, 0, 0, 1, 0),
       1, "off lock bio");
    ck(usbkey_unlock_allowed(USBKEY_MODE_ALT, 0, 1, 0, 0, 0),
       1, "alt lock key alone");
    ck(usbkey_unlock_allowed(USBKEY_MODE_ALT, 0, 1, 0, 0, 1),
       0, "alt login key alone no");
    ck(usbkey_unlock_allowed(USBKEY_MODE_ALT, 1, 0, 0, 0, 1),
       1, "alt login pin");
    ck(usbkey_unlock_allowed(USBKEY_MODE_REQUIRE, 1, 0, 0, 0,
                             0),
       0, "require lock pin alone no");
    ck(usbkey_unlock_allowed(USBKEY_MODE_REQUIRE, 1, 1, 0, 0,
                             0),
       1, "require lock pin+key");
    ck(usbkey_unlock_allowed(USBKEY_MODE_REQUIRE, 0, 1, 0, 0,
                             0),
       0, "require lock key alone no");
    ck(usbkey_unlock_allowed(USBKEY_MODE_REQUIRE, 0, 0, 1, 0,
                             0),
       1, "require lock recovery alone");
    ck(usbkey_unlock_allowed(USBKEY_MODE_REQUIRE, 1, 0, 1, 0,
                             1),
       1, "require login pin+recovery");
    ck(usbkey_unlock_allowed(USBKEY_MODE_REQUIRE, 0, 0, 1, 0,
                             1),
       0, "require login recovery alone no");
    ck(usbkey_unlock_allowed(USBKEY_MODE_REQUIRE, 0, 0, 0, 1,
                             0),
       0, "require lock bio alone no");
    ck(usbkey_unlock_allowed(USBKEY_MODE_REQUIRE, 1, 0, 0, 1,
                             0),
       0, "require lock pin+bio no");
    printf("test_usbkeycore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
