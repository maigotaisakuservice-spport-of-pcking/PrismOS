/* PrismOS — 音声編集の純粋ロジック。
 *
 * WAV (RIFF/WAVE、PCM、8/16 ビット、モノラル/ステレオ) の
 * 解析と、16 ビット領域での音量・フェード処理、8 ビット
 * モノラル WAV への書き出しを担う。カーネル・ゲスト・
 * ホストテストで同じソースを使う。
 *
 * 書き出しを 8 ビットモノラルに固定するのは、音楽アプリが
 * その形式だけを再生できるため (書き出したファイルを
 * そのまま再生できる)。ステレオは左右の平均に落とす。
 * 浮動小数点は使わない。
 */
#ifndef PRISM_AUDEDITCORE_H
#define PRISM_AUDEDITCORE_H

#include <stddef.h>
#include <stdint.h>

#define AUDEDIT_RATE_MIN 4000
#define AUDEDIT_RATE_MAX 48000
/* ゲストのファイル上限 256KB に収まる書き出し上限
 * (ヘッダ 44 バイト + 8 ビットサンプル)。 */
#define AUDEDIT_EXPORT_MAX_FRAMES (256 * 1024 - 44)
#define AUDEDIT_SEG_MAX 16

typedef struct {
    uint16_t channels;    /* 1 or 2 */
    uint16_t bits;        /* 8 or 16 */
    uint32_t sample_rate; /* Hz */
    uint32_t frames;      /* フレーム数 (全チャンネル分) */
    size_t data_off;      /* data チャンク本体の位置 */
} audedit_info;

/* WAV を解析する。対応形式なら 0。非対応は理由コード:
 * -1 = RIFF/WAVE でない、-2 = PCM でない、
 * -3 = チャンネル/ビット数が非対応、
 * -4 = サンプルレート範囲外、-5 = 切り詰め/欠落。 */
int audedit_parse(const uint8_t *data, size_t len,
                  audedit_info *out);

/* 1 フレームをモノラル 16 ビット値に変換する
 * (ステレオは平均、8 ビットは (v-128)<<8)。
 * 範囲外は 0 を返す。 */
int16_t audedit_frame_mono(const uint8_t *data,
                           const audedit_info *info,
                           uint32_t frame);

/* 音量 (百分率 0〜200) とフェードを適用する。
 * fade_in_len > 0 のとき位置 fade_in_pos (0 起点) で
 * 線形に立ち上がり、fade_out_len > 0 のとき区間末尾から
 * fade_out_pos (末尾が 0) で線形に下がる。
 * 整数演算のみ、結果は ±32767 に丸める。 */
int16_t audedit_process(int16_t v, int volume_pct,
                        int fade_in_pos, int fade_in_len,
                        int fade_out_pos, int fade_out_len);

/* フェード長: 区間長と rate/4 (0.25 秒) の小さい方。 */
int audedit_fade_len(int seg_frames, uint32_t sample_rate);

/* 16 ビット値を 8 ビット PCM (無符号) に変換する。 */
uint8_t audedit_to_u8(int16_t v);

/* 8 ビットモノラル WAV ヘッダ (44 バイト) を書く。
 * cap 不足は -1。 */
int audedit_header8(uint8_t *out, size_t cap,
                    uint32_t sample_rate, uint32_t frames);

/* 波形表示用: samples[start..end) の最小/最大。
 * 空区間は min=max=0。 */
void audedit_wave_peak(const int16_t *samples, int start,
                       int end, int16_t *out_min,
                       int16_t *out_max);

/* タイムライン区間 (ファイル番号とフレーム範囲)。 */
typedef struct {
    int file;
    int start; /* 含む */
    int end;   /* 含む */
    int volume_pct;
    int fade_in;
    int fade_out;
} audedit_seg;

int audedit_timeline_frames(const audedit_seg *segs, int count);

#endif /* PRISM_AUDEDITCORE_H */
