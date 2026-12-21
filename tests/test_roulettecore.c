/* 抽選/ルーレットの単体テスト。 */
#include <stdio.h>
#include <string.h>
#include "roulettecore.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void) {
    roulette_state r;
    roulette_init(&r, 12345);
    CHECK(r.count == 0);
    CHECK(roulette_draw(&r) == -1);
    CHECK(roulette_add(&r, "Alice") == 0);
    CHECK(roulette_add(&r, "Bob") == 1);
    CHECK(roulette_add(&r, "") == -1);
    CHECK(roulette_add(&r, NULL) == -1);
    /* 同じ種では同じ列になる。 */
    roulette_state a, b;
    roulette_init(&a, 999);
    roulette_init(&b, 999);
    for (int i = 0; i < 6; i++) {
        char name[8] = {'N', (char)('0' + i), '\0'};
        roulette_add(&a, name);
        roulette_add(&b, name);
    }
    int same = 1;
    int seen[6] = {0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 600; i++) {
        int pa = roulette_draw(&a);
        int pb = roulette_draw(&b);
        if (pa != pb) same = 0;
        if (pa >= 0 && pa < 6) seen[pa]++;
    }
    CHECK(same);
    CHECK(a.draws == 600 && a.history_count == 16);
    /* 分布が大きく偏らない (期待 100、許容 60..140)。 */
    for (int i = 0; i < 6; i++) {
        CHECK(seen[i] >= 60 && seen[i] <= 140);
    }
    /* below の範囲。 */
    roulette_init(&a, 7);
    int in_range = 1;
    for (int i = 0; i < 1000; i++) {
        int v = roulette_below(&a, 3);
        if (v < 0 || v >= 3) in_range = 0;
    }
    CHECK(in_range);
    CHECK(roulette_below(&a, 1) == 0);
    /* 削除で履歴番号が詰まる。 */
    roulette_init(&r, 42);
    roulette_add(&r, "A");
    roulette_add(&r, "B");
    roulette_add(&r, "C");
    r.history[0] = 2;
    r.history[1] = 1;
    r.history[2] = 0;
    r.history_count = 3;
    CHECK(roulette_remove(&r, 1) == 0);
    CHECK(r.count == 2 && strcmp(r.names[1], "C") == 0);
    CHECK(r.history_count == 2);
    CHECK(r.history[0] == 1 && r.history[1] == 0);
    CHECK(roulette_remove(&r, 5) == -1);
    /* 保存と復元。 */
    r.draws = 17;
    char buf[1024];
    int n = roulette_serialize(&r, buf, sizeof(buf));
    CHECK(n > 0);
    roulette_state q;
    roulette_init(&q, 1);
    CHECK(roulette_parse(&q, buf, (size_t)n) == 0);
    CHECK(q.count == 2 && strcmp(q.names[0], "A") == 0);
    CHECK(q.draws == 17 && q.history_count == 2);
    CHECK(roulette_parse(&q, "garbage\n", 8) == -1);
    /* 上限。 */
    roulette_init(&r, 3);
    int added = 0;
    for (int i = 0; i < 40; i++) {
        if (roulette_add(&r, "x") >= 0) added++;
    }
    CHECK(added == ROULETTE_MAX);
    printf("test_roulettecore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
