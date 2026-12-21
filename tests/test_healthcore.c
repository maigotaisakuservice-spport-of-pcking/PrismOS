/* healthcore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "healthcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    health_list list;
    health_init(&list);
    CHECK(list.count == 0);
    CHECK(health_latest(&list) == NULL);
    CHECK(health_put(&list, 20261218, 625, 118, 76, 365,
                     8000) == 0);
    CHECK(health_put(&list, 20261219, 620, 120, 78, 366,
                     10000) == 1);
    CHECK(health_put(&list, 20261220, 615, 0, 0, 0, 0) == 2);
    /* 同日の再登録は置換。 */
    CHECK(health_put(&list, 20261220, 610, 122, 80, 364,
                     12000) == 2);
    CHECK(list.count == 3);
    CHECK(health_put(&list, 20261301, 600, 0, 0, 0, 0) == -1);
    CHECK(health_put(&list, 20261221, 99999, 0, 0, 0, 0) == -1);
    const health_entry *latest = health_latest(&list);
    CHECK(latest != NULL && latest->date == 20261220);
    CHECK(latest->weight10 == 610);
    int w, sys, dia, temp, steps;
    health_averages(&list, &w, &sys, &dia, &temp, &steps);
    CHECK(w == (625 + 620 + 610) / 3);
    CHECK(sys == (118 + 120 + 122) / 3);
    CHECK(dia == (76 + 78 + 80) / 3);
    CHECK(temp == (365 + 366 + 364) / 3);
    CHECK(steps == (8000 + 10000 + 12000) / 3);
    /* 目標体重との差。 */
    CHECK(health_goal_diff(&list) == 0);
    list.goal_weight10 = 600;
    CHECK(health_goal_diff(&list) == 10);
    /* 保存と読み戻し。 */
    char buf[4096];
    int n = health_serialize(&list, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(strstr(buf, "goal\t600\n") == buf);
    health_list back;
    CHECK(health_parse(&back, buf, (size_t)n) == 3);
    CHECK(back.goal_weight10 == 600);
    CHECK(health_goal_diff(&back) == 10);
    CHECK(health_latest(&back)->steps == 12000);
    /* 削除。 */
    CHECK(health_remove(&back, 2) == 0);
    CHECK(back.count == 2);
    CHECK(health_remove(&back, 5) == -1);
    printf("test_healthcore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
