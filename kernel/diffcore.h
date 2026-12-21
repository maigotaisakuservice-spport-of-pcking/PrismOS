/* PrismOS — 行単位差分の純粋ロジック
 * (110 本プログラム第 25 弾)
 *
 * 自前実装の差分計算。ハードウェアに触らないので、
 * ホスト単体テスト (tests/test_diffcore.c) と分離
 * ゲスト (apps/app-diffview.c) で同じソースを使う。
 * 浮動小数点は使わない。
 *
 * 方式: 2 つのテキストを行に分け、各行をハッシュ
 * 化してから、共通の接頭辞・接尾辞を切り落とし、
 * 残りに Hirschberg 法 (LCS の分割統治) を適用する。
 * LCS の表全体を持たず 1 行分の作業領域で済むため、
 * 上限いっぱいの入力でも作業領域は数十 KB に収まる。
 * 計算量は最悪で O(行数A × 行数B) のハッシュ比較
 * (上限 2048 × 2048) で、実用上固まらない。
 *
 * 行の扱い:
 *   改行 (\n) で分ける。行末の \r は比較と表示の
 *   どちらでも落とす (改行コードの違いだけでは
 *   差分にしない)。末尾に改行が無い最終行も 1 行と
 *   数え、空のテキストは 0 行、"a\n" は 1 行、
 *   "a\n\n" は 2 行 (2 行目は空行)。
 *   DIFF_OPT_IGNORE_WS を付けると、行頭・行末の
 *   空白とタブを無視して比較する (表示は元のまま)。
 *
 * 結果は操作列 (等しい / 削除 / 追加) で返す。
 * 「変更」は削除と追加の組として表れるため、呼び
 * 出し側で組にして色分けする。hunks は差分の塊の数
 * (等しい行で隔てられた変更区間の数)。
 *
 * 上限 (超えたらエラー。黙って切り捨てない):
 *   1 テキスト 65535 バイト、1 テキスト 2048 行。
 * diff_doc は大きい (約 130KB)。スタックには置かず、
 * 静的領域に置くこと。入力テキスト自体は保持せず
 * 借用するので、結果を使う間は生かしておくこと。
 */
#ifndef PRISM_DIFFCORE_H
#define PRISM_DIFFCORE_H

#include <stddef.h>
#include <stdint.h>

#define DIFF_MAX_BYTES 65535
#define DIFF_MAX_LINES 2048
#define DIFF_MAX_OPS (2 * DIFF_MAX_LINES)

/* 比較の選択肢。 */
#define DIFF_OPT_IGNORE_WS 1 /* 行頭・行末の空白を無視 */

/* 操作の種類。 */
enum {
    DIFF_OP_EQUAL = 0,  /* 両方にある行 */
    DIFF_OP_DELETE = 1, /* 左だけにある行 */
    DIFF_OP_INSERT = 2  /* 右だけにある行 */
};

/* エラー番号 (0 = 成功)。 */
#define DIFF_OK 0
#define DIFF_ERR_TOO_BIG (-1)       /* バイト数上限超過 */
#define DIFF_ERR_TOO_MANY_LINES (-2) /* 行数上限超過 */
#define DIFF_ERR_BAD_ARG (-3)       /* 引数が不正 */

/* 1 行分。off/len は入力テキスト内の位置 (\r を
 * 落とした長さ)。hash は比較用の行ハッシュ。 */
typedef struct {
    uint32_t off;
    uint32_t len;
    uint32_t hash;
} diff_line;

/* 操作 1 件。a / b は左右の行番号 (0 始まり、
 * 該当なしは -1)。 */
typedef struct {
    int16_t a;
    int16_t b;
    uint8_t kind;
    uint8_t pad;
} diff_op;

typedef struct {
    /* 入力 (借用)。 */
    const char *a_src;
    const char *b_src;
    int options;
    /* 行表。 */
    diff_line a_lines[DIFF_MAX_LINES];
    diff_line b_lines[DIFF_MAX_LINES];
    int a_count;
    int b_count;
    /* 結果。 */
    diff_op ops[DIFF_MAX_OPS];
    int op_count;
    int equal_count;
    int added_count;   /* 追加行数 */
    int deleted_count; /* 削除行数 */
    int hunk_count;    /* 差分の塊の数 */
    /* Hirschberg 法の作業領域 (呼び出し側は触らない)。 */
    uint16_t row_fwd[DIFF_MAX_LINES + 1];
    uint16_t row_rev[DIFF_MAX_LINES + 1];
    uint16_t row_prev[DIFF_MAX_LINES + 1];
    uint16_t row_cur[DIFF_MAX_LINES + 1];
} diff_doc;

/* 左右テキストの差分を計算する。成功で DIFF_OK、
 * 上限超過等は負のエラー番号。失敗時も a_count /
 * b_count には数えた行数が入る (上限超過の行数は
 * 上限 + 1 で止まる)。 */
int diff_compute(diff_doc *doc, const char *a, size_t a_len,
                 const char *b, size_t b_len, int options);

/* 行テキストへのポインタと長さ (side: 0 = 左、
 * 1 = 右)。範囲外は NULL / 0。 */
const char *diff_line_text(const diff_doc *doc, int side,
                           int index, uint32_t *len_out);

#endif /* PRISM_DIFFCORE_H */
