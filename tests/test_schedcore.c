#include <stdio.h>
#include "schedcore.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) { failures++; printf("FAIL %s: %ld != %ld\n", what, got, want); }
}
int main(void) {
    /* now = day 10, 08:00 UTC epoch basis */
    uint32_t now = 10u*86400u + 8u*3600u;
    ck(sched_next_run(0, 9, 30, 0, now, 0), 10u*86400u+9u*3600u+1800u, "daily later");
    ck(sched_next_run(0, 7, 0, 0, now, 0), 11u*86400u+7u*3600u, "daily tomorrow");
    ck(sched_next_run(0, 24, 0, 0, now, 0), 0, "bad hour");
    ck(sched_next_run(1, 0, 0, 30, now, 0), now+1800u, "interval new");
    ck(sched_next_run(1, 0, 0, 30, now, now-3600u), now+1800u, "interval catchup");
    ck(sched_next_run(1, 0, 0, 0, now, 0), 0, "bad interval");
    ck(sched_due(now, now), 1, "due");
    ck(sched_due(now+60, now), 0, "not due");
    ck(sched_due(0, now), 0, "no next");
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
