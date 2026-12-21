#include <stdio.h>
#include <string.h>
#include "secnotescore.h"
#include "seccore.h"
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
static secnotes_entry in[SECNOTES_MAX_ENTRIES];
static secnotes_entry out[SECNOTES_MAX_ENTRIES];
static char plain[SECNOTES_MAX_ENTRIES *
                  (SECNOTES_TITLE_CAP + SECNOTES_BODY_CAP + 16)];
int main(void) {
    /* 検証: タイトルは空・制御文字・タブ・改行不可、
     * 日本語 (UTF-8) 可。本文は改行・タブ可。 */
    ck(secnotes_title_ok(""), 0, "empty title refused");
    ck(secnotes_title_ok("hello"), 1, "ascii title ok");
    ck(secnotes_title_ok("秘密メモ"), 1, "utf8 title ok");
    ck(secnotes_title_ok("a\tb"), 0, "tab title refused");
    ck(secnotes_title_ok("a\nb"), 0, "newline title refused");
    ck(secnotes_title_ok("a\x01" "b"), 0, "ctrl title refused");
    ck(secnotes_body_ok(""), 1, "empty body ok");
    ck(secnotes_body_ok("line1\nline2\tend"), 1,
       "newline/tab body ok");
    ck(secnotes_body_ok("日本語の本文です"), 1, "utf8 body ok");
    ck(secnotes_body_ok("a\x02" "b"), 0, "ctrl body refused");
    ck(secnotes_body_ok("a\x7f" "b"), 0, "del body refused");

    /* 直列化と解析の往復 (日本語・改行・タブ・空本文)。 */
    memset(in, 0, sizeof(in));
    strcpy(in[0].title, "first note");
    strcpy(in[0].body, "body one\nsecond line\twith tab");
    strcpy(in[1].title, "秘密の題");
    strcpy(in[1].body, "これは秘密の本文です。\n二行目。");
    strcpy(in[2].title, "empty body");
    in[2].body[0] = '\0';
    size_t plen = secnotes_serialize(in, 3, plain,
                                     sizeof(plain));
    ck(plen > 0, 1, "serialize ok");
    memset(out, 0, sizeof(out));
    ck(secnotes_parse(plain, plen, out, SECNOTES_MAX_ENTRIES),
       3, "parse count");
    cks(out[0].title, "first note", "roundtrip title 0");
    cks(out[0].body, "body one\nsecond line\twith tab",
        "roundtrip body 0");
    cks(out[1].title, "秘密の題", "roundtrip title 1");
    cks(out[1].body, "これは秘密の本文です。\n二行目。",
        "roundtrip body 1");
    cks(out[2].body, "", "roundtrip empty body");
    ck(secnotes_parse(plain, 0, out, SECNOTES_MAX_ENTRIES), 0,
       "empty plain parses to zero");
    ck(secnotes_serialize(in, 0, plain, sizeof(plain)), 0,
       "zero entries serialize to zero");
    /* 上限いっぱい (32 件、最大長に近い本文)。 */
    memset(in, 0, sizeof(in));
    for (int i = 0; i < SECNOTES_MAX_ENTRIES; i++) {
        snprintf(in[i].title, sizeof(in[i].title), "note %d", i);
        memset(in[i].body, 'x', SECNOTES_BODY_CAP - 2);
        in[i].body[SECNOTES_BODY_CAP - 2] = '\0';
    }
    plen = secnotes_serialize(in, SECNOTES_MAX_ENTRIES, plain,
                              sizeof(plain));
    ck(plen > 0, 1, "serialize full set");
    memset(out, 0, sizeof(out));
    ck(secnotes_parse(plain, plen, out, SECNOTES_MAX_ENTRIES),
       SECNOTES_MAX_ENTRIES, "parse full set");
    ck((long)strlen(out[31].body), SECNOTES_BODY_CAP - 2,
       "full body length kept");
    ck(secnotes_serialize(in, SECNOTES_MAX_ENTRIES + 1, plain,
                          sizeof(plain)),
       0, "over max refused");
    ck(secnotes_serialize(in, 3, plain, 16), 0,
       "small buffer refused");
    strcpy(in[0].title, "");
    ck(secnotes_serialize(in, 1, plain, sizeof(plain)), 0,
       "bad title serialize refused");

    /* 壊れた平文は全体を失敗にする (部分読みで上書き
     * 保存して残りを失わないため)。 */
    ck(secnotes_parse("X 1 1\na b\n", 10, out, 32), -1,
       "bad magic refused");
    ck(secnotes_parse("N 5 5\nabc", 10, out, 32), -1,
       "truncated refused");
    ck(secnotes_parse("N 0 1\nx\n", 9, out, 32), -1,
       "empty title in file refused");
    ck(secnotes_parse("N 999 1\nx\n", 11, out, 32), -1,
       "oversize title refused");
    ck(secnotes_parse("N 1 99999\nx\n", 13, out, 32), -1,
       "oversize body refused");
    ck(secnotes_parse("N 3 1\na\tb x\n", 13, out, 32), -1,
       "tab in stored title refused");
    ck(secnotes_parse("N 1 3\na b\x02\n", 11, out, 32), -1,
       "ctrl in stored body refused");
    ck(secnotes_parse("N 1 1\na bX", 10, out, 32), -1,
       "missing terminator refused");
    ck(secnotes_parse("N a b\n", 6, out, 32), -1,
       "non-numeric header refused");

    /* 検索: タイトル・本文・日本語・空検索語。 */
    memset(in, 0, sizeof(in));
    strcpy(in[0].title, "shopping list");
    strcpy(in[0].body, "milk and eggs");
    strcpy(in[1].title, "秘密の題");
    strcpy(in[1].body, "合言葉は山です");
    ck(secnotes_match(&in[0], ""), 1, "empty query matches");
    ck(secnotes_match(&in[0], "shop"), 1, "title match");
    ck(secnotes_match(&in[0], "eggs"), 1, "body match");
    ck(secnotes_match(&in[0], "bread"), 0, "no match");
    ck(secnotes_match(&in[1], "秘密"), 1, "utf8 title match");
    ck(secnotes_match(&in[1], "合言葉"), 1, "utf8 body match");
    ck(secnotes_match(&in[1], "海"), 0, "utf8 no match");
    ck(secnotes_match(&in[0], "shopping list and more"), 0,
       "longer query no match");

    /* 折り返し: ASCII・改行・全角 (2 桁)・長い単語。 */
    size_t ll = 0;
    size_t nx = secnotes_wrap_next("abcdefghij", 10, 0, 4, &ll);
    ck((long)ll, 4, "wrap ascii line len");
    ck((long)nx, 4, "wrap ascii next");
    nx = secnotes_wrap_next("ab\ncdef", 7, 0, 10, &ll);
    ck((long)ll, 2, "wrap stops at newline");
    ck((long)nx, 3, "wrap skips newline");
    /* "あいう" は各 3 バイト 2 桁。4 桁では 2 文字。 */
    nx = secnotes_wrap_next("あいう", 9, 0, 4, &ll);
    ck((long)ll, 6, "wrap wide chars by columns");
    ck((long)nx, 6, "wrap wide next");
    nx = secnotes_wrap_next("あいう", 9, 6, 4, &ll);
    ck((long)ll, 3, "wrap wide remainder");
    ck((long)nx, 9, "wrap wide end");
    nx = secnotes_wrap_next("", 0, 0, 10, &ll);
    ck((long)ll, 0, "wrap empty");
    ck((long)nx, 0, "wrap empty next");
    ck(secnotes_line_count("", 10), 1, "lines empty");
    ck(secnotes_line_count("abc", 10), 1, "lines one");
    ck(secnotes_line_count("abcdefghij", 4), 3, "lines wrap");
    ck(secnotes_line_count("a\nb\nc", 10), 3, "lines newlines");
    ck(secnotes_line_count("a\n", 10), 2, "lines trailing nl");
    ck(secnotes_line_count("あいうえお", 4), 3, "lines wide");

    /* バックスペース用の末尾文字バイト数。 */
    ck((long)secnotes_utf8_prev_len("abc", 3), 1, "prev ascii");
    ck((long)secnotes_utf8_prev_len("あ", 3), 3, "prev wide");
    ck((long)secnotes_utf8_prev_len("aあ", 4), 3,
       "prev mixed");
    ck((long)secnotes_utf8_prev_len("", 0), 0, "prev empty");

    /* seccore コンテナとの組み合わせ: 正しいマスター
     * では開き、違うマスターでは開かない。平文の
     * 断片が封印結果に現れない。 */
    memset(in, 0, sizeof(in));
    strcpy(in[0].title, "secret title xyz");
    strcpy(in[0].body, "secret body xyzzy");
    plen = secnotes_serialize(in, 1, plain, sizeof(plain));
    static uint8_t sealed[8192];
    static uint8_t opened[8192];
    uint8_t salt[SEC_SALT_LEN], iv[SEC_IV_LEN];
    for (int i = 0; i < SEC_SALT_LEN; i++) salt[i] = (uint8_t)i;
    for (int i = 0; i < SEC_IV_LEN; i++) iv[i] = (uint8_t)(i + 7);
    size_t slen = sec_seal(SEC_MAGIC_NOTES, "masterpass1", salt,
                           iv, SEC_DEFAULT_ITERATIONS,
                           (const uint8_t *)plain, plen, sealed,
                           sizeof(sealed));
    ck(slen > plen, 1, "seal ok");
    int leaked = 0;
    for (size_t i = 0; i + 6 <= slen; i++) {
        if (memcmp(sealed + i, "xyzzy", 5) == 0) leaked = 1;
        if (memcmp(sealed + i, "secret", 6) == 0) leaked = 1;
    }
    ck(leaked, 0, "no plaintext fragment in sealed file");
    long n = sec_open(SEC_MAGIC_NOTES, "masterpass1", sealed,
                      slen, opened, sizeof(opened) - 1);
    ck(n, (long)plen, "open with right master");
    ck(memcmp(opened, plain, plen), 0, "opened equals plain");
    ck(sec_open(SEC_MAGIC_NOTES, "wrongpass9", sealed, slen,
                opened, sizeof(opened) - 1),
       -1, "wrong master refused");
    ck(sec_open(SEC_MAGIC_VAULT, "masterpass1", sealed, slen,
                opened, sizeof(opened) - 1),
       -1, "other container magic refused");
    sealed[slen - 1] ^= 1;
    ck(sec_open(SEC_MAGIC_NOTES, "masterpass1", sealed, slen,
                opened, sizeof(opened) - 1),
       -1, "tampered file refused");

    printf("test_secnotescore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
