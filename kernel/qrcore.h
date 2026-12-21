/* PrismOS — QR コードの純粋ロジック
 * (110 本プログラム第 48 弾)。
 *
 * バイトモード、バージョン 1〜6、誤り訂正レベル
 * L/M/Q/H の符号化と、軸に沿った QR 画像 (明地に暗
 * モジュール、静寂帯あり) からの復号を行う。復号は
 * リードソロモン誤り訂正付きで、バイト/数字/英数字
 * モードのセグメントを読む。カメラ撮影画像のような
 * 傾き・歪みのある画像は未対応。浮動小数点は使わない。
 */
#ifndef PRISM_QRCORE_H
#define PRISM_QRCORE_H

#include <stddef.h>
#include <stdint.h>

#define QR_EC_L 0
#define QR_EC_M 1
#define QR_EC_Q 2
#define QR_EC_H 3
#define QR_MAX_VERSION 6
#define QR_MAX_SIZE (17 + 4 * QR_MAX_VERSION) /* 41 */

/* text (UTF-8 バイト列) を符号化する。modules は
 * QR_MAX_SIZE*QR_MAX_SIZE バイトで、先頭 size*size に
 * 1=暗、0=明が入る。成功したら 0。容量超過は -1。 */
int qr_encode(const char *text, int ec_level,
              uint8_t *modules, int *size_out,
              int *version_out);

/* 指定バージョン・レベルで入る最大バイト数。 */
int qr_byte_capacity(int version, int ec_level);

/* RGB888 画像から QR を復号する。成功したら文字列長
 * (out は NUL 終端)、失敗は -1。 */
int qr_decode_image(const uint8_t *rgb, int w, int h,
                    char *out, size_t cap, int *version_out,
                    int *ec_out);

#endif /* PRISM_QRCORE_H */
