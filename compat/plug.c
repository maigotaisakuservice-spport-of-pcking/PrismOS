/* PrismOS 互換トラック段階 C5 の検証用 DLL。
 * 実 MinGW でビルドし、EXE と同一フォルダに置いて
 * 読み込ませる。DllMain の実行、関数の呼び出し、
 * DLL 内の静的変数の保持、データエクスポートを
 * ゲスト側 (dllhost / dlldyn) が照合する。 */
#include <windows.h>

static int attach_seen;
static int counter;

__declspec(dllexport) int plug_magic = 20730;

__declspec(dllexport) int plug_add(int a, int b) {
    return a + b;
}

__declspec(dllexport) int plug_bump(void) {
    counter++;
    return counter;
}

__declspec(dllexport) int plug_attach_seen(void) {
    return attach_seen;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved) {
    (void)h;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        attach_seen = 77;
        counter = 100;
    }
    if (reason == DLL_PROCESS_DETACH) {
        attach_seen = 99;
    }
    return TRUE;
}
