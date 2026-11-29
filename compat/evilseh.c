/* PrismOS 互換トラック段階 C5 の悪性系 SEH ゲスト。
 * フィルタが EXCEPTION_CONTINUE_SEARCH を返すので
 * 例外は未処理になり、ゲストだけが終わって
 * シェルは生き続けることを compat-test が照合する。
 * "MUST NOT PRINT" の行が出たら失敗。 */
#include <stdio.h>
#include <windows.h>
#include <excpt.h>

int deny_filter(EXCEPTION_RECORD *rec) {
    (void)rec;
    printf("evilseh: filter says search\n");
    return EXCEPTION_CONTINUE_SEARCH;
}

static int boom(void) {
    volatile int *p = (volatile int *)0;
    *p = 42;
    return 1;
}

int main(void) {
    int r = 0;
    __try1(deny_filter) {
        r = boom();
    } __except1 {
        printf("evilseh: MUST NOT PRINT\n");
        r = 9;
    }
    printf("evilseh: MUST NOT PRINT EITHER\n");
    return r;
}
