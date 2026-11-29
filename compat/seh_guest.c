/* PrismOS 互換トラック段階 C5 の SEH 検証用 EXE。
 * MinGW の __try1 / __except1 (x64 の .pdata /
 * .xdata に基づく SEH) で、NULL 書き込み
 * (0xC0000005) と整数ゼロ除算 (0xC0000094) を
 * 捕捉して継続できることを照合する。フィルタは
 * 例外コードを印字して EXCEPTION_EXECUTE_HANDLER
 * を返す。__try1 は 1 関数に 1 つだけ置ける
 * (固定ラベルを使うため) ので、試行ごとに
 * 関数を分ける。 */
#include <stdio.h>
#include <windows.h>
#include <excpt.h>

/* フィルタの第 1 引数は EXCEPTION_RECORD への
 * ポインタ (__C_specific_handler の呼び出し規約)。
 * EXCEPTION_POINTERS ではない。 */
int seh_filter(EXCEPTION_RECORD *rec) {
    printf("seh: filter code=0x%lx\n",
           (unsigned long)rec->ExceptionCode);
    return EXCEPTION_EXECUTE_HANDLER;
}

static int boom(void) {
    volatile int *p = (volatile int *)0;
    *p = 42;
    return 1;
}

__attribute__((noinline)) static int test_av(void) {
    int r = 0;
    __try1(seh_filter) {
        r = boom();
        printf("seh: no fault?!\n");
    } __except1 {
        printf("seh: caught av\n");
        r = 5;
    }
    return r;
}

/* ゼロ除算の試行は別ファイル (seh_guest2.c)。
 * __try1 は 1 翻訳単位に 1 つだけ。 */
int test_div(void);

int main(void) {
    int r = test_av();
    printf("seh: after av r=%d\n", r);
    r = test_div();
    printf("seh: final r=%d\n", r);
    return r;
}
