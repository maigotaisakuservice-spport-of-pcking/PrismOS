/* flashcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "flashcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static flash_card cards[FLASH_MAX_CARDS];
static flash_card cards2[FLASH_MAX_CARDS];
static char buf[32768];

int main(void) {
    const char *text =
        "# sample\n"
        "apple\tりんご\t3\t1\n"
        "cat\tねこ\n"
        "broken line without tab\n"
        "\t空の表\t0\t0\n"
        "dog\tいぬ\t2\t5\n";
    int n = flash_parse(text, strlen(text), cards,
                        FLASH_MAX_CARDS);
    check(n == 3, "three cards parsed");
    check(strcmp(cards[0].front, "apple") == 0 &&
              strcmp(cards[0].back, "りんご") == 0 &&
              cards[0].correct == 3 && cards[0].wrong == 1,
          "first card fields");
    check(cards[1].correct == 0 && cards[1].wrong == 0,
          "missing counts default zero");
    check(strcmp(cards[2].front, "dog") == 0, "broken skipped");

    int len = flash_write(cards, n, buf, sizeof(buf));
    check(len > 0, "deck written");
    int n2 = flash_parse(buf, (size_t)len, cards2,
                         FLASH_MAX_CARDS);
    check(n2 == n, "round trip count");
    check(strcmp(cards2[0].back, "りんご") == 0 &&
              cards2[0].correct == 3 && cards2[2].wrong == 5,
          "round trip fields");
    check(flash_write(cards, n, buf, 8) == -1,
          "small buffer refused");
    check(flash_parse("", 0, cards, FLASH_MAX_CARDS) == 0,
          "empty deck");

    int order[16];
    flash_shuffle(order, 16, 42);
    int seen[16] = {0};
    int perm = 1;
    for (int i = 0; i < 16; i++) {
        if (order[i] < 0 || order[i] >= 16 || seen[order[i]]) {
            perm = 0;
        }
        seen[order[i]] = 1;
    }
    check(perm, "shuffle is a permutation");
    int order2[16];
    flash_shuffle(order2, 16, 42);
    check(memcmp(order, order2, sizeof(order)) == 0,
          "shuffle deterministic for seed");
    flash_shuffle(order2, 16, 43);
    check(memcmp(order, order2, sizeof(order)) != 0,
          "different seed differs");
    int one[1];
    flash_shuffle(one, 1, 7);
    check(one[0] == 0, "single card shuffle");

    printf("test_flashcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
