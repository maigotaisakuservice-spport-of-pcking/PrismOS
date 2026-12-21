/* PrismOS — 電卓の純粋ロジック (110 本プログラム第 8 弾)
 *
 * 固定小数点の 10 進演算と式の評価。浮動小数点は
 * 使わない。値は int64 に 10^6 倍して保持する
 * (小数部 6 桁、整数部は最大 12 桁まで)。
 * 乗算・除算は 64 ビット同士の積を 128 ビットで
 * 受けてから割るため、途中で桁あふれしない。
 * 結果が保持範囲を超えたらエラーにする (黙って
 * 切り捨てない)。
 *
 * ハードウェアに触らないので、カーネル側ホスト
 * テスト (tests/test_calc.c) と分離ゲスト
 * (apps/app-calculator.c) で同じソースを使う。
 *
 * 式の文法:
 *   expr   := term (('+' | '-') term)*
 *   term   := factor (('*' | '/') factor)*
 *   factor := ('-' | '+') factor | postfix
 *   postfix:= primary ('%' | '^2')*
 *   primary:= 数値 | 'pi' | 'e' | '(' expr ')'
 *            | 'sqrt(' expr ')' | 'sq(' expr ')'
 *            | 'inv(' expr ')'
 * '%' は後置で「100 で割る」(パーセント)。
 * 暗黙の乗算 (2(3+4) 等) は受け付けない。
 */
#ifndef PRISM_CALC_H
#define PRISM_CALC_H

#include <stddef.h>
#include <stdint.h>

/* 倍率 (小数部 6 桁)。 */
#define CALC_SCALE 1000000LL
/* 保持できる絶対値の上限 (整数部 12 桁)。 */
#define CALC_MAX (999999999999LL * CALC_SCALE + 999999LL)

/* エラー番号。 */
#define CALC_OK 0
#define CALC_ERR_SYNTAX (-1)   /* 式が読めない */
#define CALC_ERR_DIV0 (-2)     /* 0 で割った */
#define CALC_ERR_OVERFLOW (-3) /* 保持範囲を超えた */
#define CALC_ERR_DOMAIN (-4)   /* 負の数の平方根など */

/* 式を評価する。成功したら CALC_OK で *out に
 * 固定小数点の値を入れる。 */
int calc_eval(const char *expr, int64_t *out);

/* 固定小数点の値を 10 進文字列にする (末尾の 0 は
 * 落とす)。buf に書けた長さ (NUL 含まず) を返す。
 * 入りきらなければ -1。 */
int calc_format(int64_t value, char *buf, size_t cap);

/* 単体の演算 (テストとゲストの単項ボタン用)。
 * 戻り値は CALC_OK かエラー番号。 */
int calc_add(int64_t a, int64_t b, int64_t *out);
int calc_sub(int64_t a, int64_t b, int64_t *out);
int calc_mul(int64_t a, int64_t b, int64_t *out);
int calc_div(int64_t a, int64_t b, int64_t *out);
int calc_sqrt(int64_t a, int64_t *out);

#endif /* PRISM_CALC_H */
