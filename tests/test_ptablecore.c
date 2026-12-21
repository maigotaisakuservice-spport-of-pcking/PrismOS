/* ptablecore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "ptablecore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

int main(void) {
    const ptable_element *h = ptable_get(1);
    check(h != NULL && strcmp(h->symbol, "H") == 0 &&
              h->mass_milli == 1008 && h->group == 1 &&
              h->period == 1,
          "hydrogen");
    const ptable_element *fe = ptable_get(26);
    check(fe != NULL && strcmp(fe->symbol, "Fe") == 0 &&
              strcmp(fe->name_en, "iron") == 0 &&
              fe->mass_milli == 55845 && fe->group == 8 &&
              fe->period == 4 &&
              fe->category == PTABLE_CAT_TRANSITION,
          "iron");
    const ptable_element *au = ptable_get(79);
    check(au != NULL && strcmp(au->symbol, "Au") == 0 &&
              au->mass_milli == 196970 && au->group == 11,
          "gold");
    const ptable_element *og = ptable_get(118);
    check(og != NULL && strcmp(og->symbol, "Og") == 0 &&
              og->group == 18 && og->period == 7,
          "oganesson");
    check(ptable_get(0) == NULL && ptable_get(119) == NULL,
          "out of range");

    check(ptable_find_symbol("Fe") == 26, "find Fe");
    check(ptable_find_symbol("fe") == 26, "find fe lower");
    check(ptable_find_symbol("FE") == 26, "find FE upper");
    check(ptable_find_symbol("U") == 92, "find U");
    check(ptable_find_symbol("Xx") == 0, "find none");
    check(ptable_find_symbol("") == 0, "find empty");

    /* 格子位置: He は右上、ランタノイドは行 8。 */
    check(ptable_at(18, 1) == 2, "He at 18,1");
    check(ptable_at(1, 1) == 1, "H at 1,1");
    check(ptable_at(2, 1) == 0, "empty cell");
    check(ptable_at(3, 8) == 57, "La in lanthanide row");
    check(ptable_at(17, 8) == 71, "Lu end of row 8");
    check(ptable_at(3, 9) == 89, "Ac in actinide row");
    check(ptable_at(18, 7) == 118, "Og corner");
    /* 全元素が一意な格子位置を持つ。 */
    int seen[19][10];
    memset(seen, 0, sizeof(seen));
    int dup = 0;
    for (int z = 1; z <= PTABLE_COUNT; z++) {
        const ptable_element *e = ptable_get(z);
        if (e->col < 1 || e->col > 18 || e->row < 1 ||
            e->row > 9 || seen[e->col][e->row]) {
            dup = 1;
        }
        seen[e->col][e->row] = z;
    }
    check(!dup, "unique grid positions");
    /* 族と周期の整合 (f ブロック以外)。 */
    int bad = 0;
    for (int z = 1; z <= PTABLE_COUNT; z++) {
        const ptable_element *e = ptable_get(z);
        if (e->group != 0 &&
            (e->col != e->group || e->row != e->period)) {
            bad = 1;
        }
        if (e->mass_milli <= 0) {
            bad = 1;
        }
    }
    check(!bad, "group/period consistent");

    check(strcmp(ptable_category_name(PTABLE_CAT_NOBLE, 0),
                 "noble gas") == 0,
          "category name");
    char buf[24];
    ptable_format_mass(55845, buf, sizeof(buf));
    check(strcmp(buf, "55.845") == 0, "mass format Fe");
    ptable_format_mass(4003, buf, sizeof(buf));
    check(strcmp(buf, "4.003") == 0, "mass format He");
    ptable_format_mass(98000, buf, sizeof(buf));
    check(strcmp(buf, "98") == 0, "mass format integer");

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
