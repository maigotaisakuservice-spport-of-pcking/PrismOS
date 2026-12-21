/* PrismOS — バーコード生成の純粋ロジック
 * (110 本プログラム第 48 弾)。
 *
 * JAN/EAN-13 (チェックデジット計算・検証付き) と
 * CODE39 (開始/終了文字、任意でモジュラス 43
 * チェック文字) のモジュール列 (1=バー、0=スペース)
 * を生成する。浮動小数点は使わない。
 */
#ifndef PRISM_BARCORE_H
#define PRISM_BARCORE_H

#include <stddef.h>
#include <stdint.h>

/* 12 桁の数字から EAN-13 チェックデジットを求める。
 * 形式が違えば -1。 */
int barcode_ean13_check(const char *digits12);

/* EAN-13 の 95 モジュールを modules へ書く。digits は
 * 12 桁 (チェックデジットを補う) または 13 桁
 * (チェックデジットを検証する)。full_out (14 バイト)
 * にはチェックデジット込み 13 桁 + NUL が入る。
 * 成功したら 95、失敗は -1。 */
int barcode_ean13_modules(const char *digits,
                          uint8_t *modules, int cap,
                          char *full_out);

/* CODE39 のモジュール列を書く (細=1、太=2 モジュール、
 * 文字間ギャップ 1)。小文字は大文字化する。
 * add_check が真ならモジュラス 43 チェック文字を
 * 終了文字の前に付け、*check_out へ入れる。
 * 成功したらモジュール数、失敗は -1。 */
int barcode_code39_modules(const char *text, int add_check,
                           uint8_t *modules, int cap,
                           char *check_out);

#endif /* PRISM_BARCORE_H */
