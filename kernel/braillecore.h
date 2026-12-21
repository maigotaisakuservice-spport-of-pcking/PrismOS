/* PrismOS — 点字変換の純粋ロジック
 * (110 本プログラム第 53 弾、98/110)。
 *
 * 6 点点字の 1 マスをビットマスクで表す。点番号と
 * ビットの対応は 点1=0x01、点2=0x02、点3=0x04、
 * 点4=0x08、点5=0x10、点6=0x20 (左列が上から
 * 1・2・3、右列が上から 4・5・6)。
 *
 * 対応範囲:
 * - ひらがな清音・濁音・半濁音・拗音・促音 (っ)・
 *   長音 (ー)・ん・わ・を。濁音は濁点 (5の点)、
 *   半濁音は半濁点 (6の点)、拗音は拗音符 (4の点)、
 *   拗濁音は 4・5 の点、拗半濁音は 4・6 の点を
 *   前置する日本語点字の規則に従う。拗音の本体は
 *   イ段ではなくア/ウ/エ/オ段の清音 (きゃ=拗音符+か)。
 * - カタカナはひらがなと同等に変換する (逆変換では
 *   ひらがなに戻る)。小さい ぁぃぅぇぉ は対応する
 *   母音として扱い、拗音以外の外来語の合拗音
 *   (うぃ・くぁ等) は未対応で「うい」のように
 *   分かれる。
 * - 英字は外字符 (5・6の点) を前置して英字列とし、
 *   大文字は大字符 (6の点) を各文字に前置する
 *   (語全体の大文字化の二重大字符は使わない簡略)。
 * - 数字は数符 (3・4・5・6の点) の後に a-j 対応の
 *   セルを続け、数符は数字セルが続く間だけ有効。
 *   数字の直後にア行・ラ行のかなが続く場合は
 *   第一つなぎ符 (3・6の点) を挟む。桁数の上限や
 *   万・億の挿入は行わない簡略。数字間の小数点と
 *   位取りのカンマは数符を継続する。
 * - 記号は 、(5・6) 。(2・5・6) ・(5) ？(2・6)
 *   ！(2・3・5) ー(2・5) と ASCII の , . ? ! ; ' -
 *   (全角形も可)。、。. の後ろにはマスあけの
 *   空白マスを入れるため、逆変換では空白が入る。
 * - 空白・タブ・改行は空白マス。
 * - 漢字など未対応文字は読みが分からないため
 *   変換できず、「？」相当のセルを置いて未対応数
 *   として数える。
 *
 * 浮動小数点は使わない。
 */
#ifndef PRISM_BRAILLECORE_H
#define PRISM_BRAILLECORE_H

#include <stddef.h>
#include <stdint.h>

#define BRAILLE_DOT1 0x01
#define BRAILLE_DOT2 0x02
#define BRAILLE_DOT3 0x04
#define BRAILLE_DOT4 0x08
#define BRAILLE_DOT5 0x10
#define BRAILLE_DOT6 0x20

#define BRAILLE_CELL_BLANK 0x00
#define BRAILLE_CELL_DAKUTEN 0x10    /* 5の点 */
#define BRAILLE_CELL_HANDAKUTEN 0x20 /* 6の点 */
#define BRAILLE_CELL_YOON 0x08       /* 4の点 */
#define BRAILLE_CELL_YOON_DAKU 0x18  /* 4・5の点 */
#define BRAILLE_CELL_YOON_HANDAKU 0x28 /* 4・6の点 */
#define BRAILLE_CELL_FOREIGN 0x30    /* 外字符 5・6の点 */
#define BRAILLE_CELL_CAPITAL 0x20    /* 大字符 6の点 */
#define BRAILLE_CELL_NUMBER 0x3C     /* 数符 3・4・5・6の点 */
#define BRAILLE_CELL_TSUNAGI 0x24    /* 第一つなぎ符 3・6の点 */
#define BRAILLE_CELL_UNKNOWN 0x22    /* ？ 2・6の点 */

/* UTF-8 テキストを点字セル列へ変換する。cells に
 * 最大 cap マス書き、書いたマス数を返す。cap を
 * 超える場合は -1 (unsupported は数えた分だけ
 * 入る)。unsupported が NULL でなければ未対応
 * 文字数を入れる。 */
int braille_from_text(const char *utf8, uint8_t *cells,
                      int cap, int *unsupported);

/* 点字セル列を UTF-8 テキストへ逆変換する。out は
 * NUL 終端し、バイト数 (NUL を除く) を返す。
 * cap に収まらない場合は -1。unknown が NULL で
 * なければ解釈できないセルの数を入れる (その位置
 * には '?' を置く)。 */
int braille_to_text(const uint8_t *cells, int count,
                    char *out, int cap, int *unknown);

/* セルの点番号を "1-3-5" の形で書く。空白マスは
 * "blank"。書いたバイト数を返し、収まらなければ
 * -1。 */
int braille_cell_dots(uint8_t mask, char *out, int cap);

/* セルを Unicode 点字パターン (U+2800+mask) の
 * UTF-8 3 バイト + NUL で書く。out は 4 バイト
 * 以上必要。 */
void braille_cell_unicode(uint8_t mask, char out[4]);

#endif /* PRISM_BRAILLECORE_H */
