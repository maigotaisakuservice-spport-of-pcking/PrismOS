/* PrismOS 互換トラック段階 C5 の検証用 EXE。
 * 静的インポートで plug.dll を読み、DllMain の
 * 実行 (attach=77)、関数呼び出し (add=42)、
 * 静的変数の保持 (bump=101,102)、データ
 * エクスポート (magic=20730) を照合する。 */
#include <stdio.h>
#include <windows.h>

__declspec(dllimport) int plug_add(int a, int b);
__declspec(dllimport) int plug_bump(void);
__declspec(dllimport) int plug_attach_seen(void);
__declspec(dllimport) int plug_magic;

int main(void) {
    int a = plug_add(40, 2);
    int b1 = plug_bump();
    int b2 = plug_bump();
    int at = plug_attach_seen();
    int mg = plug_magic;
    printf("dllhost: add=%d bump=%d,%d attach=%d magic=%d\n",
           a, b1, b2, at, mg);
    if (a == 42 && b1 == 101 && b2 == 102 && at == 77 &&
        mg == 20730) {
        printf("dllhost: OK\n");
        return 11;
    }
    printf("dllhost: MISMATCH\n");
    return 12;
}
