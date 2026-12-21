/* PrismOS — 正規表現エンジン (kernel/regex.c) の
 * ホストテスト。ゲストと同じソースを、期待値との
 * 完全一致で確かめる。悪意あるパターンで固まらない
 * ことと、ステップ上限が効くことも含む。 */
#include <stdio.h>
#include <string.h>

#include "regex.h"

static int checks = 0;
static int failures = 0;
static regex_t re;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

/* 一致位置の確認。want_start < 0 は一致なし。 */
static void match_is(const char *pat, uint32_t flags,
                     const char *text, int want_start,
                     int want_end) {
    int err_pos = -2;
    int rc = regex_compile(&re, pat, flags, &err_pos);
    regex_match m;
    int src = -99;
    if (rc == REGEX_OK) {
        src = regex_search(&re, text, strlen(text), 0, &m);
    }
    checks++;
    int ok;
    if (want_start < 0) {
        ok = rc == REGEX_OK && src == 0;
    } else {
        ok = rc == REGEX_OK && src == 1 &&
             m.start == want_start && m.end == want_end;
    }
    if (!ok) {
        failures++;
        printf("FAIL: /%s/ on \"%s\" -> compile=%d "
               "search=%d %d..%d, want %d..%d\n",
               pat, text, rc, src,
               src == 1 ? m.start : -1,
               src == 1 ? m.end : -1, want_start, want_end);
    }
}

/* キャプチャグループの文字列確認。want NULL は
 * 参加しなかったグループ。 */
static void group_is(const char *pat, const char *text,
                     int group, const char *want) {
    int rc = regex_compile(&re, pat, 0, NULL);
    regex_match m;
    int src = -99;
    if (rc == REGEX_OK) {
        src = regex_search(&re, text, strlen(text), 0, &m);
    }
    checks++;
    int ok = 0;
    if (rc == REGEX_OK && src == 1) {
        int gs = m.caps[2 * group];
        int ge = m.caps[2 * group + 1];
        if (want == NULL) {
            ok = gs < 0;
        } else if (gs >= 0 &&
                   ge - gs == (int)strlen(want) &&
                   memcmp(text + gs, want,
                          (size_t)(ge - gs)) == 0) {
            ok = 1;
        }
    }
    if (!ok) {
        failures++;
        printf("FAIL: /%s/ on \"%s\" group %d, want \"%s\"\n",
               pat, text, group, want ? want : "(none)");
    }
}

static void err_is(const char *pat, int want_rc,
                   int want_detail, int want_pos) {
    int err_pos = -2;
    int rc = regex_compile(&re, pat, 0, &err_pos);
    checks++;
    if (rc != want_rc ||
        regex_error_detail(&re) != want_detail ||
        err_pos != want_pos) {
        failures++;
        printf("FAIL: compile /%s/ -> rc=%d detail=%d "
               "pos=%d, want rc=%d detail=%d pos=%d\n",
               pat, rc, regex_error_detail(&re), err_pos,
               want_rc, want_detail, want_pos);
    }
}

static void replace_is(const char *pat, const char *text,
                       const char *repl, const char *want,
                       int want_count) {
    char out[256];
    int truncated = -1;
    int rc = regex_compile(&re, pat, 0, NULL);
    int n = -99;
    out[0] = '\0';
    if (rc == REGEX_OK) {
        n = regex_replace_all(&re, text, strlen(text), repl,
                              out, sizeof(out), &truncated);
    }
    checks++;
    if (rc != REGEX_OK || n != want_count ||
        strcmp(out, want) != 0 || truncated != 0) {
        failures++;
        printf("FAIL: replace /%s/ \"%s\" -> \"%s\" n=%d, "
               "want \"%s\" n=%d\n",
               pat, text, out, n, want, want_count);
    }
}

int main(void) {
    /* リテラルと . */
    match_is("abc", 0, "xxabcxx", 2, 5);
    match_is("abc", 0, "abx", -1, -1);
    match_is("a.c", 0, "abc", 0, 3);
    match_is("a.c", 0, "a\nc", -1, -1);
    match_is("", 0, "abc", 0, 0);
    match_is("a{", 0, "a{", 0, 2);
    match_is("a{,3}", 0, "a{,3}", 0, 5);

    /* 文字クラス。 */
    match_is("[a-c]+", 0, "xabcy", 1, 4);
    match_is("[^0-9]+", 0, "12ab34", 2, 4);
    match_is("[]a]+", 0, "]a]b", 0, 3);
    match_is("[a-]+", 0, "ba-a", 1, 4);
    match_is("[-a]+", 0, "b-a", 1, 3);
    match_is("[\\d]+", 0, "ab123", 2, 5);
    match_is("[^\\d]+", 0, "12ab", 2, 4);
    match_is("[a-cx-z]+", 0, "qabxyzq", 1, 6);
    match_is("[\\]\\\\]", 0, "a]b", 1, 2);
    match_is("[\\s]", 0, "a b", 1, 2);

    /* 種別クラスとエスケープ。 */
    match_is("\\d+", 0, "ab123cd", 2, 5);
    match_is("\\w+", 0, "  hi_1 ", 2, 6);
    match_is("\\s+", 0, "a \t b", 1, 4);
    match_is("\\D+", 0, "12ab34", 2, 4);
    match_is("\\W+", 0, "ab !! cd", 2, 6);
    match_is("\\S+", 0, "  abc ", 2, 5);
    match_is("a\\.b", 0, "xa.b", 1, 4);
    match_is("a\\.b", 0, "axb", -1, -1);
    match_is("a\\*b", 0, "a*b", 0, 3);
    match_is("\\x41+", 0, "bAA", 1, 3);
    match_is("a\\nb", 0, "a\nb", 0, 3);
    match_is("\\u3042", 0, "x\xe3\x81\x82y", 1, 4);

    /* 量指定子 (貪欲と非貪欲)。 */
    match_is("a*", 0, "aaab", 0, 3);
    match_is("a*?", 0, "aaab", 0, 0);
    match_is("a+", 0, "baaac", 1, 4);
    match_is("a+?", 0, "aaa", 0, 1);
    match_is("a?", 0, "a", 0, 1);
    match_is("a??", 0, "a", 0, 0);
    match_is("<.*>", 0, "<a><b>", 0, 6);
    match_is("<.*?>", 0, "<a><b>", 0, 3);
    match_is("a{2,3}", 0, "aaaa", 0, 3);
    match_is("a{2,3}?", 0, "aaaa", 0, 2);
    match_is("a{2,}", 0, "aaaa", 0, 4);
    match_is("a{3}", 0, "aaaa", 0, 3);
    match_is("a{3}", 0, "aa", -1, -1);
    match_is("(ab){2}", 0, "xababy", 1, 5);
    match_is("colou?r", 0, "color", 0, 5);
    match_is("colou?r", 0, "colour", 0, 6);

    /* グループと選択。 */
    group_is("(\\d+)-(\\d+)", "x12-34y", 1, "12");
    group_is("(\\d+)-(\\d+)", "x12-34y", 2, "34");
    group_is("((a)(b))", "ab", 1, "ab");
    group_is("((a)(b))", "ab", 2, "a");
    group_is("((a)(b))", "ab", 3, "b");
    group_is("(a)(b)?", "a", 2, NULL);
    group_is("(a)|(b)", "b", 1, NULL);
    group_is("(a)|(b)", "b", 2, "b");
    group_is("(a)+", "aaa", 1, "a");
    match_is("(?:ab)+", 0, "ababab", 0, 6);
    check(regex_compile(&re, "(?:ab)(c)", 0, NULL) ==
                  REGEX_OK &&
              regex_group_count(&re) == 1,
          "non-capturing group not counted");
    match_is("cat|dog", 0, "hotdog", 3, 6);
    match_is("a|ab", 0, "ab", 0, 1);
    match_is("ab|a", 0, "ab", 0, 2);
    match_is("(a*)*", 0, "b", 0, 0);
    /* 空の繰り返しではキャプチャは直前の空でない
     * 繰り返しの値が残る (regex.h に明記)。 */
    group_is("(a?)*b", "aab", 1, "a");
    match_is("(a|)*b", 0, "aab", 0, 3);
    match_is("a|", 0, "b", 0, 0);

    /* アンカーと単語境界。 */
    match_is("^abc", 0, "abcdef", 0, 3);
    match_is("^abc", 0, "xabc", -1, -1);
    match_is("abc$", 0, "xabc", 1, 4);
    match_is("^b", 0, "a\nb", -1, -1);
    match_is("^b", REGEX_F_MULTILINE, "a\nb", 2, 3);
    match_is("a$", REGEX_F_MULTILINE, "a\nb", 0, 1);
    match_is("a$", 0, "a\nb", -1, -1);
    match_is("\\Aabc", REGEX_F_MULTILINE, "x\nabc", -1, -1);
    match_is("abc\\z", REGEX_F_MULTILINE, "abc\nx", -1, -1);
    match_is("\\bword\\b", 0, "a word here", 2, 6);
    match_is("\\bword\\b", 0, "swordfish", -1, -1);
    match_is("\\B", 0, "ab", 1, 1);

    /* 大文字小文字無視。 */
    match_is("abc", REGEX_F_ICASE, "xAbCy", 1, 4);
    match_is("[a-z]+", REGEX_F_ICASE, "1ABC2", 1, 4);
    match_is("[A-Z]+", REGEX_F_ICASE, "1abc2", 1, 4);
    match_is("[^a]", REGEX_F_ICASE, "A", -1, -1);

    /* 日本語 (UTF-8)。 */
    match_is("\xe3\x81\x82.\xe3\x81\x86", 0,
             "x\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86y", 1,
             10);
    match_is("^.$", 0, "\xe3\x81\x82", 0, 3);
    match_is("\\w+", 0, " \xe3\x81\x82\xe3\x81\x84 ", 1,
             7);
    match_is("[\xe3\x81\x82-\xe3\x82\x93]+", 0,
             "x\xe3\x81\x82\xe3\x81\x84y", 1, 7);
    match_is("\\s", 0, "a\xe3\x80\x80" "b", 1, 4);

    /* 検索開始位置。 */
    {
        regex_match m;
        check(regex_compile(&re, "\\d+", 0, NULL) ==
                      REGEX_OK &&
                  regex_search(&re, "a1b22", 5, 3, &m) == 1 &&
                  m.start == 3 && m.end == 5,
              "search from offset");
    }

    /* 全件検索。 */
    {
        regex_match ms[8];
        int truncated = -1;
        check(regex_compile(&re, "\\d+", 0, NULL) ==
                  REGEX_OK,
              "find_all compile");
        int n = regex_find_all(&re, "a12 b3 c456", 11, ms,
                               8, &truncated);
        check(n == 3 && truncated == 0 &&
                  ms[0].start == 1 && ms[0].end == 3 &&
                  ms[1].start == 5 && ms[1].end == 6 &&
                  ms[2].start == 8 && ms[2].end == 11,
              "find_all positions");
        check(regex_compile(&re, "a*", 0, NULL) == REGEX_OK,
              "find_all empty compile");
        n = regex_find_all(&re, "ba", 2, ms, 8, &truncated);
        check(n == 3 && ms[0].start == 0 && ms[0].end == 0 &&
                  ms[1].start == 1 && ms[1].end == 2 &&
                  ms[2].start == 2 && ms[2].end == 2,
              "find_all empty matches");
        check(regex_compile(&re, "\\d", 0, NULL) == REGEX_OK,
              "find_all truncated compile");
        n = regex_find_all(&re, "12345", 5, ms, 2,
                           &truncated);
        check(n == 2 && truncated == 1,
              "find_all truncated flag");
    }

    /* 置換。 */
    replace_is("(\\w+)@(\\w+)", "alice@example bob@test",
               "$2/$1", "example/alice test/bob", 2);
    replace_is("\\d+", "a12b3", "[$&]", "a[12]b[3]", 2);
    replace_is("a", "aaa", "$$", "$$$", 3);
    replace_is("(a)", "a", "${1}x", "ax", 1);
    replace_is("(a)(b)?", "a", "[$2]", "[]", 1);
    replace_is("(a)", "a", "$5", "$5", 1);
    replace_is("z+", "abc", "X", "abc", 0);
    replace_is("a*", "ba", "-", "-b--", 3);
    {
        char out[8];
        int truncated = 0;
        check(regex_compile(&re, "\\d+", 0, NULL) ==
                  REGEX_OK,
              "replace truncated compile");
        int n = regex_replace_all(&re, "a123456789b", 11,
                                  "[$&]", out, sizeof(out),
                                  &truncated);
        check(n == 1 && truncated == 1 &&
                  strlen(out) == sizeof(out) - 1,
              "replace truncated flag");
    }

    /* 構文エラーと未対応構文 (位置付き)。 */
    err_is("(abc", REGEX_ERR_SYNTAX,
           REGEX_DET_UNBALANCED_PAREN, 0);
    err_is("abc)", REGEX_ERR_SYNTAX, REGEX_DET_UNEXPECTED,
           3);
    err_is("[abc", REGEX_ERR_SYNTAX,
           REGEX_DET_UNBALANCED_CLASS, 0);
    err_is("a\\", REGEX_ERR_SYNTAX,
           REGEX_DET_TRAILING_ESCAPE, 1);
    err_is("\\q", REGEX_ERR_SYNTAX, REGEX_DET_BAD_ESCAPE,
           0);
    err_is("\\x4", REGEX_ERR_SYNTAX, REGEX_DET_BAD_ESCAPE,
           0);
    err_is("[z-a]", REGEX_ERR_SYNTAX,
           REGEX_DET_BAD_CLASS_RANGE, 2);
    err_is("*a", REGEX_ERR_SYNTAX, REGEX_DET_BAD_REPEAT, 0);
    err_is("a**", REGEX_ERR_SYNTAX, REGEX_DET_BAD_REPEAT,
           2);
    err_is("^*", REGEX_ERR_SYNTAX, REGEX_DET_BAD_REPEAT, 1);
    err_is("a{3,2}", REGEX_ERR_SYNTAX,
           REGEX_DET_REPEAT_RANGE, 1);
    err_is("a{300}", REGEX_ERR_TOO_BIG,
           REGEX_DET_REPEAT_RANGE, 1);
    err_is("(?=a)b", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 0);
    err_is("(?<=a)b", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 0);
    err_is("(?P<n>a)", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 0);
    err_is("(?i)a", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 0);
    err_is("(?>a)", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 0);
    err_is("(a)\\1", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 3);
    err_is("\\p{L}", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 0);
    err_is("[[:alpha:]]", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 1);
    err_is("a++", REGEX_ERR_UNSUPPORTED,
           REGEX_DET_UNSUPPORTED, 2);
    {
        char pat[256];
        int i = 0;
        for (int g = 0; g < 17; g++) {
            pat[i++] = '(';
            pat[i++] = 'a';
            pat[i++] = ')';
        }
        pat[i] = '\0';
        err_is(pat, REGEX_ERR_TOO_BIG,
               REGEX_DET_TOO_MANY_GROUPS, 48);
        i = 0;
        for (int g = 0; g < 60; g++) {
            pat[i++] = '(';
            pat[i++] = '?';
            pat[i++] = ':';
        }
        pat[i++] = 'a';
        pat[i] = '\0';
        int err_pos = -2;
        int rc = regex_compile(&re, pat, 0, &err_pos);
        check(rc == REGEX_ERR_TOO_BIG &&
                  regex_error_detail(&re) ==
                      REGEX_DET_NESTING,
              "deep nesting refused");
    }

    /* 悪意あるパターン: 指数的にならず、一致なしで
     * 速やかに終わる。ステップ上限を下げると上限
     * 超過として打ち切られる。 */
    {
        char text[64];
        memset(text, 'a', 40);
        text[40] = 'b';
        text[41] = '\0';
        regex_match m;
        check(regex_compile(&re, "(a+)+$", 0, NULL) ==
                  REGEX_OK,
              "evil pattern compiles");
        int rc = regex_search(&re, text, strlen(text), 0,
                              &m);
        check(rc == 0, "evil pattern no match, no hang");
        check(regex_steps_used(&re) <
                  REGEX_DEFAULT_STEP_LIMIT,
              "evil pattern within step limit");
        regex_set_step_limit(&re, 50);
        rc = regex_search(&re, text, strlen(text), 0, &m);
        check(rc == REGEX_ERR_STEPS,
              "step limit stops search");
        /* 全件検索と置換でも上限が効く。 */
        regex_match ms[4];
        check(regex_find_all(&re, text, strlen(text), ms, 4,
                             NULL) == REGEX_ERR_STEPS,
              "step limit stops find_all");
        char out[64];
        check(regex_replace_all(&re, text, strlen(text),
                                "x", out, sizeof(out),
                                NULL) == REGEX_ERR_STEPS,
              "step limit stops replace");
        /* 上限を戻せば通常どおり動く。 */
        regex_set_step_limit(&re, 0);
        check(regex_search(&re, text, strlen(text), 0, &m) ==
                  0,
              "step limit reset");
    }
    {
        /* 長い入力でも再帰で溢れない。 */
        static char text[8192];
        memset(text, 'a', sizeof(text) - 1);
        text[sizeof(text) - 1] = '\0';
        regex_match m;
        check(regex_compile(&re, "a+$", 0, NULL) ==
                  REGEX_OK &&
                  regex_search(&re, text, strlen(text), 0,
                               &m) == 1 &&
                  m.start == 0 &&
                  m.end == (int)strlen(text),
              "long input match");
    }

    printf("test_regex: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
