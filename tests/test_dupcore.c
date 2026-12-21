/* dupcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "dupcore.h"

static int checks;
static int failures;

static void check(int cond, const char *what) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static dupcore_entry ent(const char *name, uint64_t size,
                         uint8_t hash_byte, int has_hash) {
    dupcore_entry e;
    memset(&e, 0, sizeof(e));
    size_t n = strlen(name);
    if (n >= sizeof(e.name)) {
        n = sizeof(e.name) - 1;
    }
    memcpy(e.name, name, n);
    e.size = size;
    memset(e.hash, hash_byte, sizeof(e.hash));
    e.has_hash = has_hash ? 1 : 0;
    return e;
}

int main(void) {
    dupcore_entry es[8];
    dupcore_group gs[DUPCORE_MAX_GROUPS];
    uint64_t waste = 0;
    es[0] = ent("b.txt", 100, 0xAA, 1);
    es[1] = ent("a.txt", 100, 0xAA, 1);
    es[2] = ent("c.txt", 100, 0xBB, 1);
    es[3] = ent("d.txt", 50, 0xAA, 1);
    es[4] = ent("e.txt", 50, 0xAA, 1);
    es[5] = ent("f.txt", 50, 0xAA, 1);
    es[6] = ent("g.txt", 0, 0xAA, 1);
    es[7] = ent("h.txt", 0, 0xAA, 1);
    int n = dupcore_group_entries(es, 8, gs, &waste);
    check(n == 2, "two groups");
    check(gs[0].size == 100 && gs[0].count == 2 &&
              gs[0].waste == 100,
          "big group first");
    check(gs[1].size == 50 && gs[1].count == 3 &&
              gs[1].waste == 100,
          "triple group waste");
    check(waste == 200, "total waste");
    check(strcmp(es[gs[0].first].name, "a.txt") == 0,
          "sorted by name in group");
    /* ハッシュ未計算は対象外。 */
    es[0] = ent("x", 10, 0xAA, 0);
    es[1] = ent("y", 10, 0xAA, 0);
    n = dupcore_group_entries(es, 2, gs, &waste);
    check(n == 0 && waste == 0, "no hash no group");
    /* サイズ一致でもハッシュ違いは別。 */
    es[0] = ent("x", 10, 0xAA, 1);
    es[1] = ent("y", 10, 0xAB, 1);
    n = dupcore_group_entries(es, 2, gs, &waste);
    check(n == 0, "hash differs");
    check(dupcore_group_entries(NULL, 0, gs, &waste) == 0,
          "null entries");
    check(dupcore_group_entries(es, 0, gs, NULL) == 0,
          "empty");
    printf("test_dupcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
