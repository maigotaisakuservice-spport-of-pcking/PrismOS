/* PrismOS — GIF アニメーションの純粋ロジック
 * (110 本プログラム第 48 弾)。
 *
 * GIF89a の符号化 (LZW 自前実装、256 色 3-3-2 パレット、
 * 無限ループ拡張付き) と復号 (全体/局所パレット、
 * インターレース、グラフィック制御拡張の遅延) を行う。
 * フレームはパレット番号の列で扱う。浮動小数点は
 * 使わない。
 */
#ifndef PRISM_GIFCORE_H
#define PRISM_GIFCORE_H

#include <stddef.h>
#include <stdint.h>

/* 3-3-2 パレット (256 色) を palette (768 バイト) へ。 */
void gif_palette332(uint8_t *palette);
/* RGB888 を 3-3-2 パレット番号へ量子化する。 */
void gif_quantize332(const uint8_t *rgb, size_t pixels,
                     uint8_t *indexed);
/* パレット番号列を RGB888 へ戻す。 */
void gif_indexed_to_rgb(const uint8_t *indexed,
                        const uint8_t *palette, size_t pixels,
                        uint8_t *rgb);

/* GIF89a を符号化する。frames は frame_count 枚分の
 * w*h バイトのパレット番号列が連続したもの。delay_cs は
 * フレーム間隔 (1/100 秒)。戻り値は書いたバイト数、
 * 失敗は -1。 */
int gif_encode(uint8_t *out, size_t cap, int w, int h,
               const uint8_t *frames, int frame_count,
               int delay_cs);

/* GIF を復号する。frames_out へ最大 max_frames 枚、
 * 1 枚 frame_cap バイト間隔でパレット番号列を書く。
 * palette_out (768 バイト) と delays_out (max_frames 個)
 * は NULL 可。成功したらフレーム数を返し、*w_out /
 * *h_out に寸法が入る。失敗は -1。 */
int gif_decode(const uint8_t *data, size_t len,
               uint8_t *frames_out, int max_frames,
               size_t frame_cap, uint8_t *palette_out,
               int *delays_out, int *w_out, int *h_out);

#endif /* PRISM_GIFCORE_H */
