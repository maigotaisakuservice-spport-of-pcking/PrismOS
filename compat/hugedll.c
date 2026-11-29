/* PrismOS 互換トラック段階 C5 の巨大再配置 DLL。
 * ソース自体は無害だが、ビルダーが .reloc 先頭ブロック
 * の大きさを 0x80000000、ディレクトリの大きさを
 * 0xFFFFFFFF に書き換えてから埋め込む。旧検査は
 * 通るがブロックはファイルを大きくはみ出し、項目の
 * 読み取りが範囲外に出た。読み込み側が可視に失敗し、
 * 層が壊れないことを compat-test が照合する。 */
#include <windows.h>

__declspec(dllexport) int huge_fn(void) { return 3; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved) {
    (void)h;
    (void)reason;
    (void)reserved;
    return TRUE;
}
