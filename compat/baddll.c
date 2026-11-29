/* PrismOS 互換トラック段階 C5 の悪性系 DLL。
 * DllMain (DLL_PROCESS_ATTACH) の中で NULL へ
 * 書き込む。起動列の途中でフォルトしても層が
 * 壊れず、ゲストだけが終わることを compat-test
 * が照合する。 */
#include <windows.h>

__declspec(dllexport) int bad_fn(void) { return 1; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved) {
    (void)h;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        volatile int *p = (volatile int *)0;
        *p = 42;
    }
    return TRUE;
}
