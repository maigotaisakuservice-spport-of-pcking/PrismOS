/* PrismOS 互換トラック段階 C5 の壊れた DLL。
 * ソース自体は無害だが、ビルダーが .reloc の
 * ページ RVA を範囲外へ書き換えてから埋め込む。
 * 読み込み側が再配置で可視に失敗し、層が壊れない
 * ことを compat-test が照合する。 */
#include <windows.h>

__declspec(dllexport) int broken_fn(void) { return 3; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved) {
    (void)h;
    (void)reason;
    (void)reserved;
    return TRUE;
}
