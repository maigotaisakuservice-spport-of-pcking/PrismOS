#include <stdio.h>
#include "clipcore.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) { failures++; printf("FAIL %s: %ld != %ld\n", what, got, want); }
}
int main(void) {
    ck(clip_expired(1000, 1000+600, 10, 0), 1, "expired");
    ck(clip_expired(1000, 1000+599, 10, 0), 0, "not yet");
    ck(clip_expired(1000, 999999, 10, 1), 0, "pinned kept");
    ck(clip_expired(1000, 999999, 0, 0), 0, "no expiry");
    ck(clip_trim_count(25, 20), 5, "trim");
    ck(clip_trim_count(10, 20), 0, "no trim");
    ck(clip_next_max(5), 10, "max cycle");
    ck(clip_next_max(32), 5, "max wrap");
    ck(clip_next_expire(0), 10, "expire cycle");
    ck(clip_next_expire(60), 0, "expire wrap");
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
