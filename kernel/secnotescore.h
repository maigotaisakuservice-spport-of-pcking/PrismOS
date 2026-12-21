/* PrismOS - 秘密メモの純粋ロジック (第40弾 50/110)。
 *
 * 暗号化ノートの中身 (タイトルと本文) の直列化・検証・
 * 検索・折り返し。ハードウェアに触らないので、カーネル
 * とホストテストで同じソースを使う。平文は呼び出し側
 * (シェル側) のバッファにだけ置き、ここでは保持しない。
 * 封印は seccore の認証付き暗号化コンテナで行う
 * (マスターパスワードは保管庫と共通、別ファイル
 * secnotes.dat)。
 *
 * 平文形式 (長さ接頭辞付き。タイトル・本文に改行や
 * タブがあっても壊れない):
 *   1 件ごとに "N <tlen> <blen>\n" の後にタイトル
 *   tlen バイト、本文 blen バイト、改行 1 バイト。
 * tlen / blen は 10 進 ASCII。形式が壊れていれば
 * 解析全体を失敗にする (部分的に読んで上書き保存し、
 * 残りを失う事故を防ぐため。呼び出し側は開けない
 * ファイルを上書きしない)。
 */
#ifndef PRISM_SECNOTESCORE_H
#define PRISM_SECNOTESCORE_H

#include <stddef.h>
#include <stdint.h>

#define SECNOTES_MAX_ENTRIES 32
#define SECNOTES_TITLE_CAP 96   /* NUL 含む。最大 95 バイト */
#define SECNOTES_BODY_CAP 2048  /* NUL 含む。最大 2047 バイト */

typedef struct {
    char title[SECNOTES_TITLE_CAP];
    char body[SECNOTES_BODY_CAP];
} secnotes_entry;

/* タイトルとして使えるか (空でなく、制御文字・タブ・
 * 改行なし。UTF-8 の多バイト文字は可)。使えれば 1。 */
int secnotes_title_ok(const char *s);

/* 本文として使えるか (空でもよい。改行とタブは可、
 * その他の制御文字は不可)。使えれば 1。 */
int secnotes_body_ok(const char *s);

/* entries を平文へ直列化する。書いた長さ、入り切ら
 * なければ 0。検証を通らない項目があれば 0。 */
size_t secnotes_serialize(const secnotes_entry *entries,
                          int count, char *out, size_t cap);

/* 平文を entries へ読む。読めた件数。形式が壊れて
 * いれば -1 (entries の中身は不定。呼び出し側は
 * ゼロ化すること)。 */
int secnotes_parse(const char *text, size_t len,
                   secnotes_entry *entries, int cap);

/* 検索: query がタイトルか本文に含まれれば 1。
 * 空の query は常に 1。バイト列の部分一致なので
 * UTF-8 の検索語もそのまま使える。 */
int secnotes_match(const secnotes_entry *e, const char *query);

/* 本文の折り返し: pos から 1 行分 (最大 cols 桁) を
 * 切り取る。line_len にその行のバイト数を書き、次行の
 * 開始位置を返す。改行で終わる行は改行を含めず、
 * 次位置は改行の次。末尾に達したら text の長さを
 * 返し、line_len は残り全部 (空行なら 0)。
 * 桁数の数え方: ASCII は 1 桁、多バイト文字は 2 桁
 * (全角想定の近似)。タブは 1 桁として扱う。 */
size_t secnotes_wrap_next(const char *text, size_t len,
                          size_t pos, int cols,
                          size_t *line_len);

/* 本文全体の表示行数 (cols 桁で折り返したとき)。
 * 空本文は 1 行として数える。 */
int secnotes_line_count(const char *text, int cols);

/* s[0..len) の末尾 1 文字のバイト数 (UTF-8 の継続
 * バイトを遡る)。len が 0 なら 0。バックスペースで
 * 多バイト文字を丸ごと消すために使う。 */
size_t secnotes_utf8_prev_len(const char *s, size_t len);

#endif /* PRISM_SECNOTESCORE_H */
