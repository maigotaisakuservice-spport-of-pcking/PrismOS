/* PrismOS - 共有フォルダー管理の純粋ロジック。
 *
 * HTTP リクエスト行の解析と公開パスの判定だけを
 * 持つ。待ち受けと送信はシェル側が既存の TCP
 * スタックで行う。公開できるのは指定した 1 ファイル
 * だけで、保護ファイルはシェル側で拒否する。 */
#ifndef PRISM_SHARECORE_H
#define PRISM_SHARECORE_H

#include <stddef.h>
#include <stdint.h>

/* リクエスト行 "GET /path?k=token HTTP/1.x" を解析し、
 * パス (先頭 '/' なし、空なら "") と k= の値を取り
 * 出す。GET 以外・形式不正は -1。 */
int share_parse_request(const char *line, char *path_out,
                        size_t path_cap, char *token_out,
                        size_t token_cap);

/* 公開ファイル名として使えるか (区切り文字・".."・
 * 制御文字なし 1〜31 文字)。 */
int share_name_ok(const char *name);

/* 拡張子から Content-Type を返す。 */
const char *share_content_type(const char *name);

/* トークン比較 (長さが違えば不一致、定数時間)。 */
int share_token_eq(const char *a, const char *b);

#endif
