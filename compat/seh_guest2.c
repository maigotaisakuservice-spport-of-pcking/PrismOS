/* PrismOS 互換トラック段階 C5 の SEH 検証用 EXE
 * の分割ファイル。__try1 は固定ラベルを使うため
 * 1 翻訳単位に 1 つしか置けない。ここは整数
 * ゼロ除算 (0xC0000094) の捕捉を担う。 */
#include <stdio.h>
#include <windows.h>
#include <excpt.h>

int seh_filter(EXCEPTION_RECORD *rec);

static int divz(int x) {
    volatile int z = 0;
    return x / z;
}

int test_div(void) {
    int r = 0;
    __try1(seh_filter) {
        r = divz(10);
        printf("seh: no div fault?!\n");
    } __except1 {
        printf("seh: caught div\n");
        r = 7;
    }
    return r;
}
