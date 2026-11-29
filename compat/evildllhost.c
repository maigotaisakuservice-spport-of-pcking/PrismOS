/* PrismOS 互換トラック段階 C5 の悪性系 EXE。
 * baddll.dll を静的インポートする。DllMain の
 * フォルトで起動列の途中に死ぬはずで、main の
 * 印字 ("MUST NOT PRINT") が出たら失敗。 */
#include <stdio.h>
#include <windows.h>

__declspec(dllimport) int bad_fn(void);

int main(void) {
    printf("evildllhost: MUST NOT PRINT %d\n", bad_fn());
    return 1;
}
