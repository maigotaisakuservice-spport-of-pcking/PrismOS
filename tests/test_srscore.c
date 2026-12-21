/* srscore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "srscore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static srs_card cards[SRS_MAX_CARDS];
static srs_card cards2[SRS_MAX_CARDS];
static char buf[32768];

int main(void) {
    /* 日付変換。 */
    check(srs_days_from_ymd(1970, 1, 1) == 0, "epoch day");
    check(srs_days_from_ymd(1970, 1, 2) == 1, "epoch+1");
    check(srs_days_from_ymd(2000, 2, 29) == 11016,
          "leap day 2000");
    check(srs_days_from_ymd(2026, 12, 20) == 20807,
          "2026-12-20");
    check(srs_days_from_ymd(2024, 3, 1) -
                  srs_days_from_ymd(2024, 2, 28) ==
              2,
          "leap year feb");
    check(srs_days_from_ymd(2025, 3, 1) -
                  srs_days_from_ymd(2025, 2, 28) ==
              1,
          "non-leap feb");

    /* SM-2 系の間隔遷移 (Good 連打: 1, 6, 15, 37)。 */
    srs_card c;
    memset(&c, 0, sizeof(c));
    strcpy(c.front, "apple");
    strcpy(c.back, "ringo");
    srs_card_init(&c, 100);
    check(c.ease == 250 && c.due == 100 && c.reps == 0,
          "init values");
    check(srs_grade(&c, SRS_GOOD, 100) == 1 && c.due == 101,
          "good first 1 day");
    check(srs_grade(&c, SRS_GOOD, 101) == 6 && c.due == 107,
          "good second 6 days");
    check(srs_grade(&c, SRS_GOOD, 107) == 15 && c.due == 122,
          "good third 6*2.5=15");
    check(srs_grade(&c, SRS_GOOD, 122) == 37 && c.due == 159,
          "good fourth 15*2.5=37");
    check(c.reps == 4 && c.lapses == 0, "reps counted");

    /* Again で今日再出題、ease が下がる。 */
    check(srs_grade(&c, SRS_AGAIN, 159) == 0 && c.due == 159,
          "again due today");
    check(c.reps == 0 && c.lapses == 1 && c.ease == 230,
          "again resets reps, ease-20");
    check(srs_grade(&c, SRS_GOOD, 159) == 1,
          "relearn good 1 day");

    /* Hard は緩やかに伸び、ease が下がる。 */
    srs_card h;
    memset(&h, 0, sizeof(h));
    srs_card_init(&h, 0);
    check(srs_grade(&h, SRS_HARD, 0) == 1 && h.ease == 235,
          "hard first 1 day ease-15");
    check(srs_grade(&h, SRS_HARD, 1) == 2 && h.ease == 220,
          "hard grows at least +1");
    h.interval = 10;
    check(srs_grade(&h, SRS_HARD, 3) == 12,
          "hard 10*1.2=12");

    /* Easy は長く、ease が上がる。 */
    srs_card e;
    memset(&e, 0, sizeof(e));
    srs_card_init(&e, 0);
    check(srs_grade(&e, SRS_EASY, 0) == 4 && e.ease == 265,
          "easy first 4 days ease+15");
    check(srs_grade(&e, SRS_EASY, 4) == 7 && e.ease == 280,
          "easy second 7 days");
    check(srs_grade(&e, SRS_EASY, 11) == 24,
          "easy 7*2.8*1.3=24 (truncated)");
    check(e.ease == SRS_EASE_MAX, "ease capped");

    /* ease の下限。 */
    srs_card lo;
    memset(&lo, 0, sizeof(lo));
    srs_card_init(&lo, 0);
    for (int i = 0; i < 10; i++) {
        srs_grade(&lo, SRS_AGAIN, 0);
    }
    check(lo.ease == SRS_EASE_MIN && lo.lapses == 10,
          "ease floored");

    /* 間隔の上限。 */
    srs_card big;
    memset(&big, 0, sizeof(big));
    srs_card_init(&big, 0);
    big.reps = 9;
    big.interval = 3000;
    check(srs_grade(&big, SRS_GOOD, 0) == SRS_INTERVAL_MAX,
          "interval capped");

    /* 期日の選択。 */
    const char *text =
        "apple\tringo\t2\t0\t250\t6\t107\n"
        "cat\tneko\t0\t0\t250\t0\t100\n"
        "broken line\n"
        "dog\tinu\t1\t1\t230\t1\t99\n"
        "bird\ttori\t3\t0\t260\t15\t130\n";
    int n = srs_parse(text, strlen(text), cards,
                      SRS_MAX_CARDS);
    check(n == 4, "four cards parsed");
    check(cards[0].reps == 2 && cards[0].ease == 250 &&
              cards[0].interval == 6 && cards[0].due == 107,
          "first card fields");
    check(srs_due_count(cards, n, 100) == 2, "due count");
    check(srs_next_due(cards, n, 100) == 2,
          "earliest due first");
    check(srs_next_due(cards, n, 98) == -1, "none due yet");
    check(srs_earliest_due(cards, n) == 99, "earliest due");
    check(srs_earliest_due(cards, 0) == -1, "empty earliest");

    /* 書き出し -> 読み直しの往復。 */
    int len = srs_write(cards, n, buf, sizeof(buf));
    check(len > 0, "write ok");
    int n2 = srs_parse(buf, (size_t)len, cards2,
                       SRS_MAX_CARDS);
    check(n2 == n, "round trip count");
    check(strcmp(cards2[2].front, "dog") == 0 &&
              cards2[2].lapses == 1 && cards2[2].ease == 230 &&
              cards2[2].due == 99,
          "round trip fields");
    check(srs_write(cards, n, buf, 8) == -1,
          "small buffer refused");

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
