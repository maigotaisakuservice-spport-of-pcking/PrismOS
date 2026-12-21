/* PrismOS — エンコード変換の純粋ロジック
 * (110 本プログラム第 26 弾)
 *
 * Base64 / URL パーセント / 16進 / 文字コード
 * (UTF-8・Shift_JIS・EUC-JP) / 改行コードの変換。
 * ハードウェアに触らないので、ホスト単体テスト
 * (tests/test_enccore.c) と分離ゲスト
 * (apps/app-encode.c) で同じソースを使う。
 * 浮動小数点は使わない。
 *
 * 文字コード変換表は既存の shell/charset_tables.h
 * (JIS X 0208、Shift_JIS 6879 件・EUC-JP 6805 件)
 * を流用する。逆向き (UTF-8 から) は表を反転した
 * 索引を初回に作って引く。対応範囲:
 *   - JIS X 0208 の範囲のみ。機種依存文字などの
 *     拡張は含まない (表に無いものは変換できない)。
 *   - 半角カタカナ (U+FF61〜U+FF9F) は Shift_JIS
 *     では 1 バイト、EUC-JP では 0x8E 付き 2 バイト。
 *   - JIS X 0212 (EUC-JP の 0x8F 始まり) は未対応。
 *   - ASCII 範囲はそのまま通す (0x5C はバックス
 *     ラッシュ、0x7E はチルダとして扱う)。
 *   - 変換できない文字は黙って落とさない。UTF-8
 *     へは U+FFFD、Shift_JIS / EUC-JP へは '?' に
 *     置換し、置換した件数を enc_result.replaced
 *     に数える。
 *
 * 不正入力 (Base64 / URL / 16進のデコード) は
 * ENC_ERR_INPUT を返し、err_pos に問題のバイト
 * 位置を入れる。出力が収まらない場合は
 * ENC_ERR_OUTPUT_FULL で、out_len は書けた分。
 */
#ifndef PRISM_ENCCORE_H
#define PRISM_ENCCORE_H

#include <stddef.h>
#include <stdint.h>

/* エラー番号 (0 = 成功)。 */
#define ENC_OK 0
#define ENC_ERR_INPUT (-1)       /* 入力が不正 */
#define ENC_ERR_OUTPUT_FULL (-2) /* 出力先が足りない */
#define ENC_ERR_BAD_ARG (-3)     /* 引数が不正 */

/* 改行コード変換の行き先。 */
enum {
    ENC_NL_LF = 0,
    ENC_NL_CRLF = 1,
    ENC_NL_CR = 2
};

typedef struct {
    size_t out_len;  /* 書いたバイト数 */
    size_t replaced; /* 置換した文字数 (文字コード変換) */
    size_t err_pos;  /* ENC_ERR_INPUT のときの入力位置 */
} enc_result;

/* Base64。エンコードは改行を入れない標準形
 * (A-Za-z0-9+/ と = 詰め)。デコードは空白
 * (空白・タブ・改行) を読み飛ばし、= 詰めが
 * 無い末尾 (2〜3 文字) も受ける。それ以外の
 * 文字や詰めの位置違いは ENC_ERR_INPUT。 */
int enc_base64_encode(const uint8_t *in, size_t in_len,
                      uint8_t *out, size_t out_cap,
                      enc_result *res);
int enc_base64_decode(const uint8_t *in, size_t in_len,
                      uint8_t *out, size_t out_cap,
                      enc_result *res);

/* URL パーセント符号化。エンコードは非予約文字
 * (A-Za-z0-9 と - . _ ~) 以外を %XX (大文字
 * 16進) にする (空白は %20)。デコードは %XX を
 * 戻し、+ は空白として読む (フォーム形式)。
 * % の後ろが 16進 2 桁でなければ ENC_ERR_INPUT。 */
int enc_url_encode(const uint8_t *in, size_t in_len,
                   uint8_t *out, size_t out_cap,
                   enc_result *res);
int enc_url_decode(const uint8_t *in, size_t in_len,
                   uint8_t *out, size_t out_cap,
                   enc_result *res);

/* 16進。エンコードは小文字で区切りなし。
 * デコードは大文字小文字どちらも受け、空白を
 * 読み飛ばす。16進でない文字や奇数桁は
 * ENC_ERR_INPUT。 */
int enc_hex_encode(const uint8_t *in, size_t in_len,
                   uint8_t *out, size_t out_cap,
                   enc_result *res);
int enc_hex_decode(const uint8_t *in, size_t in_len,
                   uint8_t *out, size_t out_cap,
                   enc_result *res);

/* 文字コード変換 (対応範囲は冒頭のとおり)。
 * Shift_JIS と EUC-JP の相互変換は Unicode を
 * 経由する。 */
int enc_utf8_to_sjis(const uint8_t *in, size_t in_len,
                     uint8_t *out, size_t out_cap,
                     enc_result *res);
int enc_sjis_to_utf8(const uint8_t *in, size_t in_len,
                     uint8_t *out, size_t out_cap,
                     enc_result *res);
int enc_utf8_to_euc(const uint8_t *in, size_t in_len,
                    uint8_t *out, size_t out_cap,
                    enc_result *res);
int enc_euc_to_utf8(const uint8_t *in, size_t in_len,
                    uint8_t *out, size_t out_cap,
                    enc_result *res);
int enc_sjis_to_euc(const uint8_t *in, size_t in_len,
                    uint8_t *out, size_t out_cap,
                    enc_result *res);
int enc_euc_to_sjis(const uint8_t *in, size_t in_len,
                    uint8_t *out, size_t out_cap,
                    enc_result *res);

/* 改行コード変換。入力の CRLF / CR / LF をまず
 * 1 つの改行として読み、target の形で書く。
 * 改行でないバイトはそのまま通す。 */
int enc_newline_convert(const uint8_t *in, size_t in_len,
                        uint8_t *out, size_t out_cap,
                        int target, enc_result *res);

/* 厳密な UTF-8 判定 (過長形・代理文字・範囲外を
 * 弾く)。表示可否の判定などに使う。 */
int enc_utf8_valid(const uint8_t *in, size_t in_len);

#endif /* PRISM_ENCCORE_H */
