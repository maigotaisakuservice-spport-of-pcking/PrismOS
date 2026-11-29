/* PrismOS 互換トラック段階 C5 の桁あふれ再配置 DLL 用 EXE。
 * wrapdll.dll を静的インポートする。読み込みが
 * 可視に失敗して起動しないはずで、main の印字
 * ("MUST NOT PRINT") が出たら失敗。 */
#include <stdio.h>
#include <windows.h>

__declspec(dllimport) int wrap_fn(void);

int main(void) {
    printf("wrapdllhost: MUST NOT PRINT %d\n", wrap_fn());
    return 1;
}
