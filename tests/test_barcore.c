/* barcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "barcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static uint8_t modules[1024];

static int pattern_eq(const uint8_t *m, int pos,
                      const char *pat) {
    for (int i = 0; pat[i] != '\0'; i++) {
        if (m[pos + i] != (pat[i] == '1')) {
            return 0;
        }
    }
    return 1;
}

int main(void) {
    /* チェックデジット (既知の例)。 */
    check(barcode_ean13_check("490123456789") == 4,
          "ean check 490123456789 -> 4");
    check(barcode_ean13_check("978020137962") == 4,
          "ean check isbn -> 4");
    check(barcode_ean13_check("400638133393") == 1,
          "ean check 400638133393 -> 1");
    check(barcode_ean13_check("49012345678") == -1,
          "ean check short refused");
    check(barcode_ean13_check("49012345678A") == -1,
          "ean check non-digit refused");

    char full[14];
    int n = barcode_ean13_modules("490123456789", modules,
                                  sizeof(modules), full);
    check(n == 95, "ean modules 95");
    check(strcmp(full, "4901234567894") == 0, "ean full");
    /* ガードパターン。 */
    check(pattern_eq(modules, 0, "101"), "ean left guard");
    check(pattern_eq(modules, 45, "01010"),
          "ean center guard");
    check(pattern_eq(modules, 92, "101"), "ean right guard");
    /* 先頭 4 の並びは LGLLGG。2 桁目 9 は L: 0001011、
     * 3 桁目 0 は G: 0100111。 */
    check(pattern_eq(modules, 3, "0001011"), "ean digit 9 L");
    check(pattern_eq(modules, 10, "0100111"),
          "ean digit 0 G");
    /* 右側先頭 (8 桁目 5) は R: L(0110001) の反転。 */
    check(pattern_eq(modules, 50, "1001110"), "ean digit 5 R");
    /* 13 桁入力の検証。 */
    check(barcode_ean13_modules("4901234567894", modules,
                                sizeof(modules), full) == 95,
          "ean 13 digits ok");
    check(barcode_ean13_modules("4901234567890", modules,
                                sizeof(modules), full) == -1,
          "ean bad check refused");
    check(barcode_ean13_modules("123", modules,
                                sizeof(modules), full) == -1,
          "ean short refused");

    /* CODE39。 */
    char check_char = 0;
    n = barcode_code39_modules("CODE39", 0, modules,
                               sizeof(modules), NULL);
    /* 1 文字 = 太3+細6 = 12 モジュール、ギャップ 1。
     * 開始+6文字+終了 = 8 文字分 + ギャップ 7。 */
    check(n == 8 * 12 + 7, "code39 length");
    /* 開始文字 * : 010010100 -> 太細展開。 */
    check(pattern_eq(modules, 0, "100101101101"),
          "code39 start pattern");
    check(modules[12] == 0, "code39 gap");
    /* モジュラス 43: CODE39 の値合計
     * C12+O24+D13+E14+3+9=75, 75%43=32 -> W。 */
    n = barcode_code39_modules("CODE39", 1, modules,
                               sizeof(modules), &check_char);
    check(check_char == 'W', "code39 check char W");
    check(n == 9 * 12 + 8, "code39 length with check");
    /* 小文字は大文字化。 */
    int n2 = barcode_code39_modules("code39", 1, modules,
                                    sizeof(modules),
                                    &check_char);
    check(n2 == n && check_char == 'W',
          "code39 lowercase folded");
    /* 記号入り。 */
    check(barcode_code39_modules("A-1 $/+%", 0, modules,
                                 sizeof(modules), NULL) > 0,
          "code39 symbols");
    check(barcode_code39_modules("A@B", 0, modules,
                                 sizeof(modules), NULL) == -1,
          "code39 bad char refused");
    check(barcode_code39_modules("", 0, modules,
                                 sizeof(modules), NULL) == -1,
          "code39 empty refused");
    check(barcode_code39_modules("LONGTEXT", 0, modules, 20,
                                 NULL) == -1,
          "code39 small buffer refused");

    printf("test_barcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
