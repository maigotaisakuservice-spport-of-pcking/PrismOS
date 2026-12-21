/* PrismOS — ファイル完全消去の純粋ロジック
 *
 * 110 本プログラム第 36 弾。上書きパターンの生成と、
 * 上書き長さの決定だけを行う。実際の書き込みと
 * 削除はシェル側。保証範囲の正直な明記はゲスト画面
 * とシェル側コメントを参照。
 */
#ifndef PRISM_SHREDCORE_H
#define PRISM_SHREDCORE_H

#include <stddef.h>
#include <stdint.h>

/* 上書き回数の上限。 */
#define SHREDCORE_MAX_PASSES 7

/* pass 番目 (0 起点) の上書きバイト列を buf へ書く。
 * 0: 全 0、1: 全 1 (0xFF)、2: 0xAA/0x55 交互、
 * 3 以降: 決定的な疑似乱数 (xorshift、種は pass と
 * 位置から作る。暗号用途ではない)。 */
void shredcore_fill(uint8_t *buf, size_t len, int pass);

/* 上書きする長さ。小さいファイル (16KB 以下) は
 * 固定枠全体 (16KB) を上書きして、以前の長い内容の
 * 残りも消す。大きなファイルはセクタ単位に切り上げ
 * る。0 バイトは 0 (上書きなしで削除だけ)。 */
uint64_t shredcore_overwrite_len(uint64_t size);

#endif
