/* PrismOS — 動画編集の純粋ロジック。
 *
 * 既存の動画形式 PV1 (kernel/video.h: 1 ファイル =
 * 1 フレーム、4 fps、RGB565、キーフレーム + 差分、
 * 任意の 8 ビット PCM 音声) を読み書きする。
 * ここにあるのは PV1 フレームの符号化と、クリップ
 * (接頭辞つきフレーム連番) の名前解析・区間計算だけ。
 * ファイル入出力と描画はゲスト側が行う。
 * 浮動小数点は使わない。
 */
#ifndef PRISM_VIDEDITCORE_H
#define PRISM_VIDEDITCORE_H

#include <stddef.h>
#include <stdint.h>

#include "video.h"

/* 書き出し 1 フレームの上限 (ゲストのファイル書き込み
 * 上限 256KB に収める)。 */
#define VIDEDIT_FRAME_MAX (256 * 1024)
/* タイムラインに置ける区間の上限。 */
#define VIDEDIT_SEG_MAX 16
/* 書き出しフレーム総数の上限 (再生側の上限と同じ)。 */
#define VIDEDIT_OUT_MAX VIDEO_MAX_FRAMES

/* フレームファイル名 "<prefix>-<NN>.pv1" を解析する。
 * prefix は英数字と '_' のみ、NN は 1〜2 桁の数字。
 * 成功すれば prefix を prefix_out (cap バイト) へ、
 * 番号を *num_out へ入れて 0 を返す。違えば -1。 */
int videdit_parse_name(const char *name, char *prefix_out,
                       size_t cap, int *num_out);

/* "<prefix>-<NN>.pv1" を out (cap バイト) に作る。
 * NN は 2 桁ゼロ埋め。成功すれば 0。 */
int videdit_make_name(const char *prefix, int num, char *out,
                      size_t cap);

/* RGB565 画素列を PV1 キーフレームに符号化する。
 * audio は任意 (NULL / 0 で無し、最大
 * PV1_AUDIO_MAX_SAMPLES)。raw は作業領域
 * (width*height*2 バイト以上)。戻り値は書いた
 * バイト数、失敗は -1。 */
int videdit_encode_key(const uint16_t *pixels, uint16_t width,
                       uint16_t height, const uint8_t *audio,
                       size_t audio_len, uint8_t *raw,
                       size_t raw_cap, uint8_t *out,
                       size_t out_cap);

/* 前フレーム prev からの差分フレームに符号化する。
 * raw は差分操作列の作業領域。最悪でも
 * (width*height*2 + 操作列) バイト要るため、
 * 呼び出し側は十分な大きさを渡すこと。 */
int videdit_encode_diff(const uint16_t *prev,
                        const uint16_t *pixels, uint16_t width,
                        uint16_t height, const uint8_t *audio,
                        size_t audio_len, uint8_t *raw,
                        size_t raw_cap, uint8_t *out,
                        size_t out_cap);

/* タイムラインの 1 区間: クリップ clip の
 * [start, end] フレーム (両端含む、0 起点)。 */
typedef struct {
    int clip;
    int start;
    int end;
} videdit_seg;

/* 区間のフレーム数。不正なら 0。 */
int videdit_seg_frames(const videdit_seg *seg);

/* タイムライン全体のフレーム数。 */
int videdit_timeline_frames(const videdit_seg *segs, int count);

/* 出力フレーム番号 out_frame がどの区間の何番目かを
 * 引く。成功すれば区間番号を返し、*offset_out に
 * 区間内の位置を入れる。範囲外は -1。 */
int videdit_timeline_locate(const videdit_seg *segs, int count,
                            int out_frame, int *offset_out);

/* 区間をクリップのフレーム数内に収める。
 * 収まらなければ -1。 */
int videdit_seg_clamp(videdit_seg *seg, int clip_frames);

/* RGB565 を 0xRRGGBB に広げる (プレビュー描画用)。 */
uint32_t videdit_rgb565_to_rgb(uint16_t px);

/* 0xRRGGBB を RGB565 に落とす (録画の縮小用)。 */
uint16_t videdit_rgb_to_rgb565(uint32_t rgb);

#endif /* PRISM_VIDEDITCORE_H */
