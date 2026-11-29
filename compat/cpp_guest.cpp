/* PrismOS 互換トラック段階 C5 の C++ 例外の試行。
 * libgcc の _Unwind がホスト実装の RtlLookup
 * FunctionEntry / RtlVirtualUnwind を使って
 * throw / catch できるかを照合する。計画では
 * C++ 例外は範囲外で、届かなければ可視に失敗
 * してよい (結果は報告書に正直に書く)。 */
#include <stdio.h>

static int compute(int x) {
    if (x == 42) {
        throw 42;
    }
    return x;
}

int main(void) {
    int got = 0;
    try {
        compute(42);
        printf("cpp: no throw?!\n");
    } catch (int e) {
        got = e;
        printf("cpp: caught %d\n", e);
    }
    printf("cpp: done got=%d\n", got);
    return got == 42 ? 3 : 4;
}
