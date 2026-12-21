/* graphcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "graphcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

#define Q GRAPH_ONE
static int32_t ev(const char *expr, int32_t x, int *rc) {
    int32_t v = 0;
    *rc = graph_eval(expr, x, &v);
    return v;
}
static int near(int32_t v, int32_t want, int32_t tol) {
    int32_t d = v - want;
    if (d < 0) d = -d;
    return d <= tol;
}

int main(void) {
    int rc;
    check(ev("1+2*3", 0, &rc) == 7 * Q && rc == GRAPH_OK,
          "precedence");
    check(ev("(1+2)*3", 0, &rc) == 9 * Q, "parens");
    check(ev("10/4", 0, &rc) == 5 * Q / 2, "division");
    check(ev("-x+1", 3 * Q, &rc) == -2 * Q, "unary minus");
    check(ev("x^2+2*x+1", 3 * Q, &rc) == 16 * Q, "quadratic");
    check(ev("2^3^2", 0, &rc) == 512 * Q, "power right assoc");
    check(ev("2^-2", 0, &rc) == Q / 4, "negative exponent");
    check(ev("(-2)^3", 0, &rc) == -8 * Q, "negative base int");
    check(near(ev("0.1+0.2", 0, &rc), 3 * Q / 10, 2),
          "decimal add");
    check(ev("1.5*x", 2 * Q, &rc) == 3 * Q, "decimal mul");

    check(near(ev("pi", 0, &rc), GRAPH_PI, 0), "pi const");
    check(near(ev("sin(pi/2)", 0, &rc), Q, Q / 100),
          "sin(pi/2)=1");
    check(near(ev("sin(0)", 0, &rc), 0, Q / 100), "sin0");
    check(near(ev("cos(0)", 0, &rc), Q, Q / 100), "cos0");
    check(near(ev("cos(pi)", 0, &rc), -Q, Q / 100),
          "cos(pi)=-1");
    check(near(ev("tan(pi/4)", 0, &rc), Q, Q / 50),
          "tan(pi/4)=1");
    check(near(ev("sin(x)^2+cos(x)^2", Q, &rc), Q, Q / 100),
          "sin^2+cos^2=1");
    check(near(ev("sqrt(2)", 0, &rc), 92682, Q / 100),
          "sqrt2");
    check(ev("sqrt(9)", 0, &rc) == 3 * Q, "sqrt9 exact");
    check(near(ev("log(1000)", 0, &rc), 3 * Q, Q / 100),
          "log1000=3");
    check(near(ev("ln(e)", 0, &rc), Q, Q / 100), "ln e=1");
    check(near(ev("exp(1)", 0, &rc), GRAPH_E, Q / 100),
          "exp1=e");
    check(near(ev("exp(ln(5))", 0, &rc), 5 * Q, Q / 50),
          "exp ln round trip");
    check(ev("abs(0-3)", 0, &rc) == 3 * Q, "abs");
    check(near(ev("asin(1)", 0, &rc), GRAPH_PI / 2, Q / 100),
          "asin1");
    check(near(ev("atan(1)", 0, &rc), GRAPH_PI / 4, Q / 100),
          "atan1");
    check(near(ev("acos(0)", 0, &rc), GRAPH_PI / 2, Q / 100),
          "acos0");
    check(near(ev("4^0.5", 0, &rc), 2 * Q, Q / 100),
          "fractional power");
    check(near(ev("sin(100)", 0, &rc), -33185, Q / 20),
          "sin range reduction");

    ev("1/0", 0, &rc);
    check(rc == GRAPH_ERR_DOMAIN, "div zero");
    ev("sqrt(-1)", 0, &rc);
    check(rc == GRAPH_ERR_DOMAIN, "sqrt negative");
    ev("ln(0)", 0, &rc);
    check(rc == GRAPH_ERR_DOMAIN, "ln zero");
    ev("1+", 0, &rc);
    check(rc == GRAPH_ERR_SYNTAX, "trailing operator");
    ev("foo(1)", 0, &rc);
    check(rc == GRAPH_ERR_SYNTAX, "unknown function");
    ev("", 0, &rc);
    check(rc == GRAPH_ERR_SYNTAX, "empty");
    ev("x y", 0, &rc);
    check(rc == GRAPH_ERR_SYNTAX, "trailing junk");
    ev("((((((((((((((((((((((((((((((((((1", 0, &rc);
    check(rc == GRAPH_ERR_SYNTAX, "deep nesting refused");
    check(graph_check("x^2") == GRAPH_OK, "check ok");
    check(graph_check("x+") == GRAPH_ERR_SYNTAX,
          "check syntax");

    char buf[32];
    graph_format(3 * Q / 2, buf, sizeof(buf));
    check(strcmp(buf, "1.5") == 0, "format 1.5");
    graph_format(-Q / 4, buf, sizeof(buf));
    check(strcmp(buf, "-0.25") == 0, "format -0.25");
    graph_format(0, buf, sizeof(buf));
    check(strcmp(buf, "0") == 0, "format 0");
    graph_format(GRAPH_PI, buf, sizeof(buf));
    check(strcmp(buf, "3.1416") == 0, "format pi");
    int32_t v;
    check(graph_parse_number("-2.5", &v) && v == -5 * Q / 2,
          "parse number");
    check(!graph_parse_number("abc", &v), "parse reject");

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
