/* kakeibocore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "kakeibocore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    kakeibo_list list;
    kakeibo_init(&list);
    CHECK(list.count == 0);
    /* 2026-12: 給与 300000、食費 50000、住居 80000。 */
    CHECK(kakeibo_add(&list, 20261225, KAKEIBO_INCOME, 7,
                      300000, "salary") == 0);
    CHECK(kakeibo_add(&list, 20261201, KAKEIBO_EXPENSE, 0,
                      50000, "groceries") == 0);
    CHECK(kakeibo_add(&list, 20261205, KAKEIBO_EXPENSE, 1,
                      80000, "rent") == 1);
    CHECK(kakeibo_add(&list, 20261130, KAKEIBO_EXPENSE, 0,
                      10000, "nov food") == 0);
    CHECK(kakeibo_add(&list, 20261301, KAKEIBO_EXPENSE, 0,
                      100, "bad") == -1);
    CHECK(kakeibo_add(&list, 20261201, KAKEIBO_EXPENSE, 0,
                      0, "zero") == -1);
    CHECK(kakeibo_add(&list, 20261201, 9, 0, 100, "x") == -1);
    int inc, exp, bal;
    kakeibo_month(&list, 202612, &inc, &exp, &bal);
    CHECK(inc == 300000);
    CHECK(exp == 130000);
    CHECK(bal == 170000);
    kakeibo_month(&list, 202611, &inc, &exp, &bal);
    CHECK(inc == 0 && exp == 10000 && bal == -10000);
    kakeibo_month(&list, 202601, &inc, &exp, &bal);
    CHECK(inc == 0 && exp == 0 && bal == 0);
    CHECK(kakeibo_category_month(&list, 202612, 0,
                                 KAKEIBO_EXPENSE) == 50000);
    CHECK(kakeibo_category_month(&list, 202612, 7,
                                 KAKEIBO_INCOME) == 300000);
    CHECK(kakeibo_category_month(&list, 202612, 7,
                                 KAKEIBO_EXPENSE) == 0);
    int idx[8];
    CHECK(kakeibo_search(&list, "RENT", idx, 8) == 1);
    CHECK(kakeibo_search(&list, "food", idx, 8) == 2);
    CHECK(kakeibo_search(&list, "", idx, 8) == 4);
    CHECK(kakeibo_search(&list, "zzz", idx, 8) == 0);
    /* 保存と読み戻し。 */
    char buf[8192];
    int n = kakeibo_serialize(&list, buf, sizeof(buf));
    CHECK(n > 0);
    kakeibo_list back;
    CHECK(kakeibo_parse(&back, buf, (size_t)n) == 4);
    kakeibo_month(&back, 202612, &inc, &exp, &bal);
    CHECK(bal == 170000);
    CHECK(strcmp(back.entries[3].memo, "salary") == 0);
    /* CSV 書き出し。 */
    n = kakeibo_csv(&list, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(strstr(buf, "date,kind,category,amount,memo\n") == buf);
    CHECK(strstr(buf, "2026-12-25,income,Salary,300000,salary\n") != NULL);
    CHECK(strstr(buf, "2026-12-01,expense,Food,50000,groceries\n") != NULL);
    /* 削除。 */
    CHECK(kakeibo_remove(&back, 0) == 0);
    CHECK(back.count == 3);
    CHECK(kakeibo_remove(&back, 9) == -1);
    printf("test_kakeibocore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
