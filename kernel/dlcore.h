/* PrismOS - ダウンロードマネージャーの純粋ロジック
 * (110 本プログラム第 43 弾、59/110)
 *
 * URL 解析は API クライアントの apicore (api_url_parse)
 * を再利用し、ここでは保存ファイル名の提案・検証、
 * GET リクエスト (Range 付き) の構築、応答ヘッダの
 * 解析 (Content-Length / Content-Range / Location /
 * chunked)、chunked 本文の逐次復号、リダイレクト先
 * の解決、進捗計算と表示整形だけを持つ。
 * ハードウェアに触らないのでホスト単体テスト
 * (tests/test_dlcore.c)、分離ゲスト
 * (apps/app-download.c)、シェル側委譲フック
 * (kernel/desktop.c) で同じソースを使う。
 * 浮動小数点は使わない。
 *
 * 認証情報は扱わない: リクエストに付けるのは Host /
 * User-Agent / Accept / Range / Connection だけで、
 * URL の user:pass@ 形式は apicore が拒否する。
 */
#ifndef PRISM_DLCORE_H
#define PRISM_DLCORE_H

#include <stddef.h>
#include <stdint.h>

#include "apicore.h"

/* 1 ファイルの上限。VFS の上限 (4MB) と同じ。 */
#define DL_MAX_FILE 4194304u
/* 保存ファイル名の上限 (VFS の名前上限と同じ)。 */
#define DL_NAME_MAX 31
/* キュー件数の上限 (履歴も同じ一覧に残る)。 */
#define DL_QUEUE_MAX 8

/* URL のパス末尾から保存ファイル名を提案する。
 * クエリは落とし、%XX は復号し、使えない文字は
 * '_' に置き換える。末尾が '/' 等で名前が取れ
 * なければ "download.bin"。out は DL_NAME_MAX+1
 * バイト以上を渡すこと。 */
void dl_suggest_name(const char *path, char *out,
                     size_t cap);

/* 保存ファイル名として使えるか。1 = 使える。
 * 1..31 文字、英数字と '.' '-' '_' のみ、先頭は
 * 英数字、末尾は '.' でないこと。 */
int dl_name_ok(const char *name);

/* 保護ファイル名か (compat_path_protected の集合と
 * *.key / *.elf)。大文字小文字は区別しない。
 * 1 = 保護対象で保存先にできない。 */
int dl_name_protected(const char *name);

/* GET リクエストを組み立てる。range_from が 0 より
 * 大きければ "Range: bytes=N-" を付ける。戻り値は
 * バイト数 (NUL は付けない)、収まらなければ -1。 */
int dl_build_request(const api_url *u, uint32_t range_from,
                     char *out, size_t cap);

typedef struct {
    int status;           /* HTTP 状態コード */
    size_t header_len;    /* 状態行+ヘッダの長さ */
    int64_t content_length; /* -1 = 不明 */
    int chunked;          /* Transfer-Encoding: chunked */
    int accept_ranges;    /* Accept-Ranges: bytes */
    int content_encoded;  /* Content-Encoding あり (未対応) */
    int64_t range_start;  /* Content-Range の開始、-1 = 無し */
    int64_t range_end;    /* Content-Range の終了、-1 = 無し */
    int64_t range_total;  /* Content-Range の全体、-1 = 不明 */
    char location[API_URL_MAX]; /* Location (無ければ空) */
} dl_head;

/* 応答ヘッダを解析する。戻り値 0 = 解析できた
 * (header_len までがヘッダ)、1 = まだヘッダが
 * 揃っていない、-1 = 形式が壊れている。
 * 1xx の中間応答は読み飛ばす。 */
int dl_parse_head(const char *buf, size_t len,
                  dl_head *out);

/* リダイレクト先 Location を絶対 URL へ解決する。
 * 絶対 URL、//host/path、/path、相対パス、?query
 * に対応。解決結果は api_url_parse で検証してから
 * 返す。0 = 成功。 */
int dl_resolve_redirect(const api_url *base,
                        const char *location, char *out,
                        size_t cap);

/* chunked 本文の逐次復号器。接続から届いた分を
 * 少しずつ食わせ、復号済み本文を取り出す。 */
typedef struct {
    int state; /* 0=サイズ行 1=本文 2=本文後のCRLF
                  3=トレーラ 4=完了 */
    uint32_t chunk_left;
    char line[32];
    size_t line_len;
    int saw_cr;
} dl_chunk;

void dl_chunk_init(dl_chunk *s);
/* in の先頭から最大 len バイトを食わせ、復号済みを
 * out (cap バイト) へ書く。*consumed / *produced に
 * 消費・生成バイト数が入る。戻り値 0 = 継続、
 * 1 = 本文完了、-1 = 形式が壊れている。 */
int dl_chunk_feed(dl_chunk *s, const uint8_t *in,
                  size_t len, uint8_t *out, size_t cap,
                  size_t *consumed, size_t *produced);

/* 進捗パーセント (0..100)。全体が不明 (total<=0)
 * なら -1。 */
int dl_percent(uint32_t received, int64_t total);

/* バイト数を "123 B" / "12.3 KB" / "4.0 MB" 形式に
 * 整形する。小数 1 桁 (切り捨て)。 */
size_t dl_format_bytes(uint64_t v, char *out, size_t cap);

#endif /* PRISM_DLCORE_H */
