/* PrismOS 互換トラック段階 C5 の巨大再配置 DLL 用 EXE。
 * hugedll.dll を静的インポートする。読み込みが
 * 可視に失敗して起動しないはずで、main の印字
 * ("MUST NOT PRINT") が出たら失敗。 */
#include <stdio.h>
#include <windows.h>

__declspec(dllimport) int huge_fn(void);

int main(void) {
    printf("hugedllhost: MUST NOT PRINT %d\n", huge_fn());
    return 1;
}
