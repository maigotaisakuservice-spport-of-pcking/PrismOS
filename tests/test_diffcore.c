/* PrismOS — 行単位差分 (kernel/diffcore.c) の
 * ホストテスト。ゲストと同じソースを、既知の差分・
 * 上限・空白無視で確かめ、さらに小さいランダム
 * 入力では素朴な LCS 表と比べて操作列が最小で
 * 整合していることを確かめる。 */
#include <stdio.h>
#include <string.h>

#include "diffcore.h"

static int checks = 0;
static int failures = 0;
static diff_doc doc;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

static int compute(const char *a, const char *b, int options) {
    return diff_compute(&doc, a, strlen(a), b, strlen(b),
                        options);
}

/* 操作列を "E D I" のような文字列にする。 */
static void ops_str(char *out, size_t cap) {
    size_t p = 0;
    for (int i = 0; i < doc.op_count && p + 2 < cap; i++) {
        out[p++] = doc.ops[i].kind == DIFF_OP_EQUAL
                       ? 'E'
                       : doc.ops[i].kind == DIFF_OP_DELETE
                             ? 'D'
                             : 'I';
        out[p++] = ' ';
    }
    if (p > 0) {
        p--;
    }
    out[p] = '\0';
}

static void ops_is(const char *a, const char *b,
                   const char *want, const char *name) {
    int rc = compute(a, b, 0);
    char got[256];
    ops_str(got, sizeof(got));
    checks++;
    if (rc != DIFF_OK || strcmp(got, want) != 0) {
        failures++;
        printf("FAIL: %s rc=%d ops=[%s] want=[%s]\n", name,
               rc, got, want);
    }
}

static void counts_is(const char *a, const char *b,
                      int options, int added, int deleted,
                      int hunks, const char *name) {
    int rc = compute(a, b, options);
    checks++;
    if (rc != DIFF_OK || doc.added_count != added ||
        doc.deleted_count != deleted ||
        doc.hunk_count != hunks) {
        failures++;
        printf("FAIL: %s rc=%d +%d -%d hunks=%d "
               "want +%d -%d hunks=%d\n",
               name, rc, doc.added_count, doc.deleted_count,
               doc.hunk_count, added, deleted, hunks);
    }
}

/* ---- ランダム照合用の素朴な LCS ---- */

static uint32_t rng_state = 123456789u;
static uint32_t rng_next(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 16;
}

/* 行配列 (各行 1 文字 + \n) を作る。 */
static void make_text(char *out, const int *lines, int n) {
    int p = 0;
    for (int i = 0; i < n; i++) {
        out[p++] = (char)('a' + lines[i]);
        out[p++] = '\n';
    }
    out[p] = '\0';
}

static int naive_lcs(const int *a, int na, const int *b,
                     int nb) {
    static int table[16][16];
    for (int i = 0; i <= na; i++) {
        table[i][0] = 0;
    }
    for (int j = 0; j <= nb; j++) {
        table[0][j] = 0;
    }
    for (int i = 1; i <= na; i++) {
        for (int j = 1; j <= nb; j++) {
            if (a[i - 1] == b[j - 1]) {
                table[i][j] = table[i - 1][j - 1] + 1;
            } else {
                table[i][j] = table[i - 1][j] > table[i][j - 1]
                                  ? table[i - 1][j]
                                  : table[i][j - 1];
            }
        }
    }
    return table[na][nb];
}

static void random_rounds(void) {
    for (int round = 0; round < 400; round++) {
        int na = (int)(rng_next() % 13);
        int nb = (int)(rng_next() % 13);
        int la[12];
        int lb[12];
        for (int i = 0; i < na; i++) {
            la[i] = (int)(rng_next() % 4);
        }
        for (int i = 0; i < nb; i++) {
            lb[i] = (int)(rng_next() % 4);
        }
        char ta[64];
        char tb[64];
        make_text(ta, la, na);
        make_text(tb, lb, nb);
        int rc = compute(ta, tb, 0);
        int lcs = naive_lcs(la, na, lb, nb);
        /* 操作列の整合: 左右の行を順にちょうど 1 回ずつ
         * 消費し、等しい行は実際に等しい。 */
        int ai = 0;
        int bi = 0;
        int ok = rc == DIFF_OK;
        for (int i = 0; ok && i < doc.op_count; i++) {
            diff_op op = doc.ops[i];
            if (op.kind == DIFF_OP_EQUAL) {
                ok = op.a == ai && op.b == bi && ai < na &&
                     bi < nb && la[ai] == lb[bi];
                ai++;
                bi++;
            } else if (op.kind == DIFF_OP_DELETE) {
                ok = op.a == ai && op.b == -1 && ai < na;
                ai++;
            } else if (op.kind == DIFF_OP_INSERT) {
                ok = op.b == bi && op.a == -1 && bi < nb;
                bi++;
            } else {
                ok = 0;
            }
        }
        ok = ok && ai == na && bi == nb &&
             doc.equal_count == lcs &&
             doc.deleted_count == na - lcs &&
             doc.added_count == nb - lcs;
        checks++;
        if (!ok) {
            failures++;
            printf("FAIL: random round %d na=%d nb=%d "
                   "lcs=%d eq=%d +%d -%d ai=%d bi=%d\n",
                   round, na, nb, lcs, doc.equal_count,
                   doc.added_count, doc.deleted_count, ai,
                   bi);
            return;
        }
    }
}

int main(void) {
    /* ---- 基本 ---- */
    ops_is("", "", "", "both empty");
    ops_is("a\n", "a\n", "E", "identical one line");
    ops_is("a\nb\nc\n", "a\nb\nc\n", "E E E",
           "identical three lines");
    ops_is("", "a\nb\n", "I I", "all inserted");
    ops_is("a\nb\n", "", "D D", "all deleted");
    ops_is("a\nb\nc\n", "a\nx\nc\n", "E D I E",
           "one line changed");
    ops_is("a\nc\n", "a\nb\nc\n", "E I E",
           "one line inserted");
    ops_is("a\nb\nc\n", "a\nc\n", "E D E",
           "one line deleted");
    ops_is("a\nb\n", "b\na\n", "D E I",
           "swapped lines keep one");
    ops_is("x\na\nb\ny\n", "a\nb\n", "D E E D",
           "trim both ends");
    counts_is("a\nb\nc\nd\ne\n", "a\nx\nc\ny\ne\n", 0, 2, 2,
              2, "two hunks");
    counts_is("a\nb\nc\n", "x\ny\nz\n", 0, 3, 3, 1,
              "nothing in common is one hunk");
    counts_is("same\n", "same\n", 0, 0, 0, 0,
              "identical has no hunks");

    /* 末尾改行の有無と空行。 */
    check(compute("a", "a\n", 0) == DIFF_OK &&
              doc.equal_count == 1,
          "trailing newline does not matter");
    check(compute("a\n\n", "a\n", 0) == DIFF_OK &&
              doc.a_count == 2 && doc.deleted_count == 1,
          "trailing empty line counts");
    check(compute("", "", 0) == DIFF_OK &&
              doc.a_count == 0 && doc.b_count == 0,
          "empty text is zero lines");
    check(compute("\n", "\n", 0) == DIFF_OK &&
              doc.a_count == 1 && doc.equal_count == 1,
          "one empty line");

    /* 改行コードの違いだけでは差分にしない。 */
    counts_is("a\r\nb\r\n", "a\nb\n", 0, 0, 0, 0,
              "CRLF versus LF is equal");
    counts_is("a\r\nb\n", "a\nc\n", 0, 1, 1, 1,
              "CRLF with a real change");

    /* 繰り返し行。 */
    counts_is("a\na\na\n", "a\na\n", 0, 0, 1, 1,
              "repeated lines delete one");
    counts_is("a\nb\na\nb\n", "b\na\nb\na\n", 0, 1, 1, 2,
              "repeated pattern shifts");

    /* 日本語の行 (バイト列として比べる)。 */
    ops_is("あ\nい\nう\n", "あ\nえ\nう\n", "E D I E",
           "japanese lines");

    /* ---- 空白無視 ---- */
    counts_is("  a\nb\t\n", "a\n b\n", 0, 2, 2, 1,
              "whitespace matters by default");
    counts_is("  a\nb\t\n", "a\n b\n",
              DIFF_OPT_IGNORE_WS, 0, 0, 0,
              "ignore leading/trailing whitespace");
    counts_is("a b\n", "a  b\n", DIFF_OPT_IGNORE_WS, 1, 1,
              1, "inner whitespace still matters");
    counts_is("   \n", "\n", DIFF_OPT_IGNORE_WS, 0, 0, 0,
              "blank versus spaces ignored");

    /* ---- 行テキスト取得 ---- */
    check(compute("one\ntwo\r\nthree", "one\n", 0) ==
                  DIFF_OK,
          "line text setup");
    {
        uint32_t len = 0;
        const char *p = diff_line_text(&doc, 0, 1, &len);
        check(p != NULL && len == 3 &&
                  memcmp(p, "two", 3) == 0,
              "line text drops CR");
        p = diff_line_text(&doc, 0, 2, &len);
        check(p != NULL && len == 5 &&
                  memcmp(p, "three", 5) == 0,
              "last line without newline");
        check(diff_line_text(&doc, 0, 3, &len) == NULL,
              "line text out of range");
        check(diff_line_text(&doc, 1, 0, &len) != NULL &&
                  len == 3,
              "right side line text");
    }

    /* ---- 上限 ---- */
    {
        static char big[DIFF_MAX_BYTES + 2];
        memset(big, 'x', sizeof(big) - 1);
        big[sizeof(big) - 1] = '\0';
        check(diff_compute(&doc, big, DIFF_MAX_BYTES + 1,
                           "", 0, 0) == DIFF_ERR_TOO_BIG,
              "byte limit refused");
        check(diff_compute(&doc, big, DIFF_MAX_BYTES, "",
                           0, 0) == DIFF_OK &&
                  doc.a_count == 1,
              "byte limit edge is one long line");
    }
    {
        static char many[(DIFF_MAX_LINES + 1) * 2 + 1];
        int p = 0;
        for (int i = 0; i < DIFF_MAX_LINES + 1; i++) {
            many[p++] = 'x';
            many[p++] = '\n';
        }
        many[p] = '\0';
        check(diff_compute(&doc, many, (size_t)p, "", 0,
                           0) == DIFF_ERR_TOO_MANY_LINES,
              "line limit refused");
        check(doc.a_count == DIFF_MAX_LINES + 1,
              "line count stops at limit plus one");
        many[DIFF_MAX_LINES * 2] = '\0';
        check(diff_compute(&doc, many,
                           DIFF_MAX_LINES * 2, many,
                           DIFF_MAX_LINES * 2,
                           0) == DIFF_OK &&
                  doc.equal_count == DIFF_MAX_LINES,
              "line limit edge identical");
    }
    check(diff_compute(NULL, "", 0, "", 0, 0) ==
              DIFF_ERR_BAD_ARG,
          "null doc refused");
    check(diff_compute(&doc, NULL, 3, "", 0, 0) ==
              DIFF_ERR_BAD_ARG,
          "null text with length refused");
    check(diff_compute(&doc, NULL, 0, NULL, 0, 0) ==
                  DIFF_OK &&
              doc.op_count == 0,
          "null empty texts are fine");

    /* 大きめの入力: 2000 行のうち 10 行だけ違う。
     * 接頭辞・接尾辞の切り落としで速く終わるはず
     * (ここでは結果だけ確かめる)。 */
    {
        static char la[2000 * 12];
        static char lb[2000 * 12];
        int pa = 0;
        int pb = 0;
        for (int i = 0; i < 2000; i++) {
            pa += sprintf(la + pa, "line%d\n", i);
            if (i % 200 == 100) {
                pb += sprintf(lb + pb, "changed%d\n", i);
            } else {
                pb += sprintf(lb + pb, "line%d\n", i);
            }
        }
        check(diff_compute(&doc, la, (size_t)pa, lb,
                           (size_t)pb, 0) == DIFF_OK &&
                  doc.added_count == 10 &&
                  doc.deleted_count == 10 &&
                  doc.hunk_count == 10 &&
                  doc.equal_count == 1990,
              "2000 lines with 10 changes");
    }

    /* 全部違う 2048 行同士 (最悪ケースの形)。 */
    {
        static char la[2048 * 12];
        static char lb[2048 * 12];
        int pa = 0;
        int pb = 0;
        for (int i = 0; i < 2048; i++) {
            pa += sprintf(la + pa, "aaa%d\n", i);
            pb += sprintf(lb + pb, "bbb%d\n", i);
        }
        check(diff_compute(&doc, la, (size_t)pa, lb,
                           (size_t)pb, 0) == DIFF_OK &&
                  doc.added_count == 2048 &&
                  doc.deleted_count == 2048 &&
                  doc.equal_count == 0 &&
                  doc.hunk_count == 1,
              "2048 lines all different");
    }

    random_rounds();

    printf("test_diffcore: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
