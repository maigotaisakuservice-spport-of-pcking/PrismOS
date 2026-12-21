/* PrismOS — キーリマップの純粋ロジック (95/110)
 *
 * スキャンコードセット 1 の通常コード (E0 拡張でない
 * もの) の置き換え表。from -> to の対を最大
 * REMAP_MAX_PAIRS 個持ち、解放コードの 0x80 ビットは
 * 保ったまま置き換える (押下と解放が対になる)。
 * 設定ファイル上の形式は "3a:1d,1d:3a" のような
 * 16 進 2 桁の対のカンマ区切り (空文字列 = 割り当て
 * なし)。ハードウェアにもファイルにも触れない。
 */
#ifndef PRISM_REMAPCORE_H
#define PRISM_REMAPCORE_H

#include <stddef.h>
#include <stdint.h>

#define REMAP_MAX_PAIRS 16
/* シリアライズ文字列の最大長 (NUL 含む)。対 1 個が
 * "xx:yy" の 5 文字 + 区切り 1 文字。 */
#define REMAP_TEXT_CAP (REMAP_MAX_PAIRS * 6)

typedef struct {
    uint8_t from; /* 1..0x7F */
    uint8_t to;   /* 1..0x7F、from と異なる */
} remap_pair;

/* 表の検証。対数が範囲内、各コードが 1..0x7F、
 * from != to、from の重複なしなら 1、そうでなければ 0。 */
int remap_validate(const remap_pair *pairs, int count);

/* スキャンコード 1 個へ表を適用する。解放ビット
 * (0x80) は保つ。表に無いコードはそのまま返す。
 * 0xE0 プレフィクス自体は呼び出し側が先に処理する
 * 前提で、ここでは通常コードとして扱わないよう
 * そのまま返す。 */
uint8_t remap_apply(const remap_pair *pairs, int count,
                    uint8_t sc);

/* 表を "3a:1d,1d:3a" 形式へ書く。書けたバイト数
 * (NUL 含まず) を返し、不正な表や容量不足は -1。 */
int remap_serialize(const remap_pair *pairs, int count,
                    char *buf, size_t cap);

/* "3a:1d,1d:3a" 形式を読む。空文字列は対数 0。
 * 成功したら対数、不正なら -1 (pairs は不定)。 */
int remap_parse(const char *text, remap_pair *pairs,
                int max_pairs);

/* 対を追加・置き換える。from が既にあれば to を
 * 上書きし、to == from ならその対を消す。新しい
 * 対数を返し、不正・満杯は -1。 */
int remap_set(remap_pair *pairs, int count, uint8_t from,
              uint8_t to);

/* from の対の to を返す。無ければ from 自身。 */
uint8_t remap_lookup(const remap_pair *pairs, int count,
                     uint8_t from);

/* ---- 対象キー一覧 (UI の選択肢) ---- */
int remap_key_count(void);
uint8_t remap_key_scancode(int index);
const char *remap_key_name_en(int index);
const char *remap_key_name_ja(int index);
/* スキャンコードから一覧の位置 (無ければ -1)。 */
int remap_key_index(uint8_t sc);

/* ---- プリセット ---- */
int remap_preset_count(void);
const char *remap_preset_name_en(int index);
const char *remap_preset_name_ja(int index);
/* プリセットの対を pairs へ書き、対数を返す。
 * 範囲外は -1。 */
int remap_preset_pairs(int index, remap_pair *pairs,
                       int max_pairs);

#endif /* PRISM_REMAPCORE_H */
