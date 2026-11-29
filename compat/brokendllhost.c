/* PrismOS 互換トラック段階 C5 の壊れた DLL 用 EXE。
 * brokendll.dll を静的インポートする。読み込みが
 * 可視に失敗して起動しないはずで、main の印字
 * ("MUST NOT PRINT") が出たら失敗。 */
#include <stdio.h>
#include <windows.h>

__declspec(dllimport) int broken_fn(void);

int main(void) {
    printf("brokendllhost: MUST NOT PRINT %d\n", broken_fn());
    return 1;
}
