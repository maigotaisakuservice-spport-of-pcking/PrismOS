/* PrismOS 互換トラック段階 C5 の検証用 EXE。
 * LoadLibrary / GetProcAddress / FreeLibrary の
 * 実ファイル経路を照合する: 同一フォルダの DLL は
 * 読める、パス形式の名前と存在しない DLL は
 * 可視に失敗する (126)、解放後の GetProcAddress
 * は失敗する (127)。 */
#include <stdio.h>
#include <windows.h>

typedef int (*add_fn)(int, int);
typedef int (*bump_fn)(void);

static const char *yn(void *p) { return p ? "set" : "null"; }

int main(void) {
    int ok = 1;
    HMODULE h = LoadLibraryA("plug.dll");
    printf("dlldyn: load=%s\n", yn((void *)h));
    if (h == NULL) {
        printf("dlldyn: err=%lu\n",
               (unsigned long)GetLastError());
        return 21;
    }
    add_fn add = (add_fn)(void *)GetProcAddress(h, "plug_add");
    bump_fn bump =
        (bump_fn)(void *)GetProcAddress(h, "plug_bump");
    int *magic = (int *)(void *)GetProcAddress(h, "plug_magic");
    void *missing = (void *)GetProcAddress(h, "plug_nope");
    printf("dlldyn: add=%d bump=%d magic=%d missing=%s "
           "err=%lu\n",
           add ? add(40, 2) : -1, bump ? bump() : -1,
           magic ? *magic : -1, yn(missing),
           (unsigned long)GetLastError());
    if (!add || add(40, 2) != 42 || !bump || bump() != 102 ||
        !magic || *magic != 20730 || missing != NULL) {
        ok = 0;
    }
    /* パス形式の名前はフォルダ外参照として拒否。 */
    HMODULE bad = LoadLibraryA("..\\plug.dll");
    HMODULE bad2 = LoadLibraryA("subdir/plug.dll");
    HMODULE none = LoadLibraryA("nosuch.dll");
    printf("dlldyn: bad=%s bad2=%s none=%s err=%lu\n",
           yn((void *)bad), yn((void *)bad2),
           yn((void *)none), (unsigned long)GetLastError());
    if (bad != NULL || bad2 != NULL || none != NULL ||
        GetLastError() != 126) {
        ok = 0;
    }
    /* GetModuleHandle は読み込み済みを返す。 */
    HMODULE g = GetModuleHandleA("plug.dll");
    printf("dlldyn: modulehandle=%s\n",
           g == h ? "same" : "diff");
    if (g != h) {
        ok = 0;
    }
    /* 解放すると GetProcAddress は失敗する。 */
    FreeLibrary(h);
    void *after = (void *)GetProcAddress(h, "plug_add");
    printf("dlldyn: after-free=%s\n", yn(after));
    if (after != NULL) {
        ok = 0;
    }
    printf("dlldyn: %s\n", ok ? "OK" : "MISMATCH");
    return ok ? 22 : 23;
}
