/* PrismOS 互換トラック段階 C5 の桁あふれ再配置 DLL。
 * ソース自体は無害だが、ビルダーが .reloc を
 * 第 1 ブロック大きさ 8・第 2 ブロック大きさ
 * 0xFFFFFFF8 の 2 ブロック (ディレクトリ大きさ 16)
 * に書き換えてから埋め込む。旧検査は 32 ビット加算
 * done + block_size の桁あふれで第 2 ブロックを通し、
 * 無限ループした。読み込み側が可視に失敗し、層が
 * 壊れないことを compat-test が照合する。 */
#include <windows.h>

__declspec(dllexport) int wrap_fn(void) { return 3; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved) {
    (void)h;
    (void)reason;
    (void)reserved;
    return TRUE;
}
