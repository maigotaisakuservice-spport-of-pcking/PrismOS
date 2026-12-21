#include <stdio.h>
#include "fontcore.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) { failures++; printf("FAIL %s: %ld != %ld\n", what, got, want); }
}
int main(void) {
    ck(font_classify('A'), 0, "ascii");
    ck(font_classify(0x3042), 1, "hiragana");
    ck(font_classify(0x30A2), 1, "katakana");
    ck(font_classify(0x6F22), 2, "kanji");
    ck(font_classify(0x1F600), 3, "emoji");
    ck(font_coverage_permille(1, 2), 500, "half");
    ck(font_coverage_permille(6876, 6876), 1000, "full");
    ck(font_coverage_permille(5, 0), 0, "zero total");
    ck(font_next_px(16, 1), 20, "grow");
    ck(font_next_px(16, -1), 12, "shrink");
    ck(font_next_px(48, 1), 48, "max");
    ck(font_next_px(12, -1), 12, "min");
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
