/* progcore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "progcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

static char out[PROG_OUT_MAX], err[128];

int main(void) {
    CHECK(prog_lesson_count() == 6);
    CHECK(prog_run("print \"hello\"\n", out, sizeof(out),
                   err, sizeof(err)) == 0);
    CHECK(strcmp(out, "hello\n") == 0);
    CHECK(prog_run("let x = 7\nprint x + 5\n", out, sizeof(out),
                   err, sizeof(err)) == 0);
    CHECK(strcmp(out, "12\n") == 0);
    CHECK(prog_run("print (3 + 4) * 2 - 1\n", out, sizeof(out),
                   err, sizeof(err)) == 0);
    CHECK(strcmp(out, "13\n") == 0);
    CHECK(prog_run("print 17 % 5\nprint -3 * 4\n",
                   out, sizeof(out), err, sizeof(err)) == 0);
    CHECK(strcmp(out, "2\n-12\n") == 0);
    /* レッスン 4〜6 の模範解答が期待出力と一致する。 */
    const char *sol4 =
        "let i = 1\nrepeat 3\nprint i\nlet i = i + 1\nend\n";
    CHECK(prog_run(sol4, out, sizeof(out), err, sizeof(err)) == 0);
    CHECK(prog_output_matches(out, prog_lesson_get(3)->expected));
    CHECK(prog_run(prog_lesson_get(4)->starter, out, sizeof(out),
                   err, sizeof(err)) == 0);
    CHECK(prog_output_matches(out, prog_lesson_get(4)->expected));
    CHECK(prog_run(prog_lesson_get(5)->starter, out, sizeof(out),
                   err, sizeof(err)) == 0);
    CHECK(strcmp(out, "55\n") == 0);
    /* else 側。 */
    CHECK(prog_run("let x = 3\nif x > 10\nprint \"big\"\nelse\n"
                   "print \"small\"\nend\n",
                   out, sizeof(out), err, sizeof(err)) == 0);
    CHECK(strcmp(out, "small\n") == 0);
    /* 入れ子 repeat。 */
    CHECK(prog_run("let s = 0\nrepeat 3\nrepeat 4\n"
                   "let s = s + 1\nend\nend\nprint s\n",
                   out, sizeof(out), err, sizeof(err)) == 0);
    CHECK(strcmp(out, "12\n") == 0);
    /* エラー系。 */
    CHECK(prog_run("print y\n", out, sizeof(out),
                   err, sizeof(err)) != 0);
    CHECK(strstr(err, "line 1") != NULL);
    CHECK(prog_run("print 1 / 0\n", out, sizeof(out),
                   err, sizeof(err)) != 0);
    CHECK(prog_run("repeat 2\nprint 1\n", out, sizeof(out),
                   err, sizeof(err)) != 0);
    CHECK(prog_run("dance\n", out, sizeof(out),
                   err, sizeof(err)) != 0);
    CHECK(prog_output_matches("12\n", "12\n") == 1);
    CHECK(prog_output_matches("12", "12\n") == 1);
    CHECK(prog_output_matches("13\n", "12\n") == 0);
    printf("test_progcore: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
