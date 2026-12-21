/* PrismOS — 電卓の純粋ロジックのホストテスト。
 * 固定小数点 (小数部 6 桁) の演算と式評価を、
 * 期待値との完全一致で確かめる。 */
#include <stdio.h>
#include <string.h>

#include "calc.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

/* 式を評価し、整形した結果が期待文字列と一致するか。 */
static void eval_is(const char *expr, const char *want) {
    int64_t v = 0;
    int rc = calc_eval(expr, &v);
    char buf[32];
    buf[0] = '\0';
    if (rc == CALC_OK) {
        calc_format(v, buf, sizeof(buf));
    }
    checks++;
    if (rc != CALC_OK || strcmp(buf, want) != 0) {
        failures++;
        printf("FAIL: eval \"%s\" -> rc=%d \"%s\", want \"%s\"\n",
               expr, rc, buf, want);
    }
}

static void eval_err(const char *expr, int want_rc) {
    int64_t v = 0;
    int rc = calc_eval(expr, &v);
    checks++;
    if (rc != want_rc) {
        failures++;
        printf("FAIL: eval \"%s\" -> rc=%d, want %d\n", expr, rc,
               want_rc);
    }
}

int main(void) {
    /* 四則と優先順位・括弧。 */
    eval_is("7+5", "12");
    eval_is("7-12", "-5");
    eval_is("6*7", "42");
    eval_is("7/2", "3.5");
    eval_is("2+3*4", "14");
    eval_is("(2+3)*4", "20");
    eval_is("10-2-3", "5");
    eval_is("100/10/2", "5");
    eval_is("-3+5", "2");
    eval_is("-(3+5)", "-8");
    eval_is("2*-3", "-6");
    eval_is("--5", "5");
    eval_is(" 12 + 30 ", "42");

    /* 小数と四捨五入 (小数部 6 桁)。 */
    eval_is("0.1+0.2", "0.3");
    eval_is("1/3", "0.333333");
    eval_is("2/3", "0.666667");
    eval_is("1.005*100", "100.5");
    eval_is("0.0000005", "0.000001");
    eval_is("0.0000004", "0");
    eval_is(".5+.25", "0.75");
    eval_is("3.", "3");
    eval_is("10/4", "2.5");
    eval_is("1.2345678", "1.234568");

    /* パーセント・二乗・逆数・平方根・定数。 */
    eval_is("50%", "0.5");
    eval_is("200*10%", "20");
    eval_is("9^2", "81");
    eval_is("sq(1.5)", "2.25");
    eval_is("inv(4)", "0.25");
    eval_is("sqrt(16)", "4");
    eval_is("sqrt(2)", "1.414214");
    eval_is("sqrt(0.25)", "0.5");
    eval_is("sqrt(3)", "1.732051");
    eval_is("pi", "3.141593");
    eval_is("e", "2.718282");
    eval_is("2*pi", "6.283186");

    /* 大きな値 (整数部 12 桁まで)。 */
    eval_is("999999999999", "999999999999");
    eval_is("123456789*9", "1111111101");
    eval_is("999999*999999", "999998000001");
    eval_is("999999999999.999999", "999999999999.999999");
    eval_is("0.000001*0.000001", "0");

    /* エラー。 */
    eval_err("1/0", CALC_ERR_DIV0);
    eval_err("inv(0)", CALC_ERR_DIV0);
    eval_err("sqrt(-1)", CALC_ERR_DOMAIN);
    eval_err("999999999999*9", CALC_ERR_OVERFLOW);
    eval_err("999999999999+1", CALC_ERR_OVERFLOW);
    eval_err("1000000000000", CALC_ERR_OVERFLOW);
    eval_err("", CALC_ERR_SYNTAX);
    eval_err("1+", CALC_ERR_SYNTAX);
    eval_err("(1+2", CALC_ERR_SYNTAX);
    eval_err("1+2)", CALC_ERR_SYNTAX);
    eval_err("2(3)", CALC_ERR_SYNTAX);
    eval_err("abc", CALC_ERR_SYNTAX);
    eval_err("1..2", CALC_ERR_SYNTAX);
    eval_err(".", CALC_ERR_SYNTAX);
    eval_err("sqrt 4", CALC_ERR_SYNTAX);

    /* 整形。 */
    {
        char buf[32];
        check(calc_format(0, buf, sizeof(buf)) == 1 &&
                  strcmp(buf, "0") == 0,
              "format zero");
        check(calc_format(-1500000, buf, sizeof(buf)) > 0 &&
                  strcmp(buf, "-1.5") == 0,
              "format negative");
        check(calc_format(1000001, buf, sizeof(buf)) > 0 &&
                  strcmp(buf, "1.000001") == 0,
              "format small fraction");
        check(calc_format(123456789, buf, 8) == -1,
              "format small cap");
    }

    /* 単体演算の境界。 */
    {
        int64_t r = 0;
        check(calc_add(CALC_MAX, 1, &r) == CALC_ERR_OVERFLOW,
              "add overflow");
        check(calc_sub(-CALC_MAX, 1, &r) == CALC_ERR_OVERFLOW,
              "sub overflow");
        check(calc_mul(CALC_MAX, CALC_SCALE, &r) == CALC_OK &&
                  r == CALC_MAX,
              "mul by one at max");
        check(calc_div(CALC_MAX, CALC_SCALE, &r) == CALC_OK &&
                  r == CALC_MAX,
              "div by one at max");
        check(calc_sqrt(0, &r) == CALC_OK && r == 0,
              "sqrt zero");
        check(calc_sqrt(CALC_MAX, &r) == CALC_OK && r > 0,
              "sqrt at max");
    }

    printf("test_calc: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
