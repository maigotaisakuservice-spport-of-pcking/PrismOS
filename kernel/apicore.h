/* PrismOS — API クライアントの純粋ロジック
 * (110 本プログラム第 27 弾)
 *
 * URL の解析、HTTP リクエストの構築、レスポンスの
 * 解析、履歴・保存リクエストの直列化。ハードウェア
 * に触らないので、ホスト単体テスト
 * (tests/test_apicore.c)、分離ゲスト
 * (apps/app-apiclient.c)、シェル側の委譲フック
 * (kernel/desktop.c の送信前検証) で同じソースを
 * 使う。浮動小数点は使わない。
 *
 * 秘密の扱い: 認証系ヘッダ (Authorization、Cookie、
 * X-Api-Key 等) は api_header_secret() で判定し、
 * 履歴・保存への直列化では既定で落とす
 * (include_secrets を明示したときだけ残す)。URL の
 * クエリにある token= 等の値も同じく既定で伏せる。
 * 送信そのものにはユーザーが入力した値をそのまま
 * 使う (それがこのアプリの仕事)。
 *
 * 上限 (超えたら理由付きで拒否する。黙って切り
 * 捨てない): URL 511 バイト、ホスト 127 バイト、
 * パス 511 バイト、ヘッダ欄 2047 バイト、本文
 * 4095 バイト、リクエスト全体 8192 バイト、
 * レスポンス 32768 バイト (委譲側の上限)。
 */
#ifndef PRISM_APICORE_H
#define PRISM_APICORE_H

#include <stddef.h>
#include <stdint.h>

#define API_METHOD_COUNT 7
/* 0=GET 1=POST 2=PUT 3=PATCH 4=DELETE 5=HEAD
 * 6=OPTIONS。 */
extern const char *const API_METHOD_NAMES[API_METHOD_COUNT];
int api_method_id(const char *s, size_t len);

#define API_URL_MAX 512
#define API_HOST_MAX 128
#define API_PATH_MAX 512
#define API_HEADERS_MAX 2048
#define API_BODY_MAX 4096
#define API_NAME_MAX 64

typedef struct {
    int https; /* 0 = http、1 = https */
    char host[API_HOST_MAX];
    int port; /* 既定 80 / 443 */
    char path[API_PATH_MAX]; /* "/" 始まり、クエリ込み */
} api_url;

/* エラー番号 (0 = 成功、負 = 失敗)。表示文は
 * 呼び出し側が持つ。 */
#define API_OK 0
#define API_ERR_SCHEME (-1)   /* http/https でない */
#define API_ERR_HOST (-2)     /* ホストが読めない */
#define API_ERR_PORT (-3)     /* ポートが範囲外 */
#define API_ERR_USERINFO (-4) /* user:pass@ は未対応 */
#define API_ERR_TOO_LONG (-5) /* 上限超過 */
#define API_ERR_BAD_CHAR (-6) /* 制御文字等 */
#define API_ERR_IPV6 (-7)     /* [IPv6] リテラル未対応 */
#define API_ERR_HEADER (-10)  /* ヘッダ行が読めない */
#define API_ERR_MANAGED (-11) /* Host 等の管理ヘッダ */
#define API_ERR_TOO_BIG (-12) /* リクエストが大きすぎる */
#define API_ERR_RESPONSE (-20) /* レスポンスが読めない */
#define API_ERR_STORE (-30)   /* 保存形式が読めない */

/* URL を解析する。フラグメント (#...) は送らない
 * ので落とす。パスとクエリの非 ASCII バイトと
 * 空白等はパーセント符号化する (日本語クエリを
 * そのまま書ける)。ホストは ASCII の英数字・
 * ハイフン・ドットのみ (国際化ドメインは未対応)。
 * user:pass@ 形式と [IPv6] リテラルは理由付きで
 * 拒否する (資格情報を URL に埋め込ませない)。 */
int api_url_parse(const char *url, api_url *out);

/* ヘッダ欄 (1 行 1 ヘッダ "名前: 値") と本文から
 * リクエスト全体を組み立てる。Host / User-Agent /
 * Accept / Content-Length / Connection: close は
 * ここで付ける (User-Agent と Accept はユーザーが
 * 書いていればそちらを使う)。Host・Content-Length・
 * Connection・Transfer-Encoding をユーザーが書いた
 * 場合は二重送信を防ぐため行番号付きで拒否する。
 * 戻り値はバイト数 (NUL は付けない)、負はエラー。
 * err_line には問題のヘッダ行 (1 起点、無ければ 0)
 * が入る。 */
int api_build_request(int method, const api_url *u,
                      const char *headers,
                      const char *body, size_t body_len,
                      char *out, size_t cap, int *err_line);

/* 認証系ヘッダか (名前の大小文字は区別しない)。
 * Authorization / Proxy-Authorization / Cookie /
 * X-Api-Key / Api-Key / X-Auth-Token 等と、名前に
 * token・secret・password・apikey を含むもの。 */
int api_header_secret(const char *name, size_t len);

/* ヘッダ欄中の認証系ヘッダの件数。 */
int api_headers_secret_count(const char *headers);

/* 認証系ヘッダ行を落としたヘッダ欄を out へ書く。
 * 戻り値は落とした件数、収まらなければ -1。 */
int api_headers_redact(const char *headers, char *out,
                       size_t cap);

/* URL クエリの秘密パラメータ (token / api_key /
 * secret / password / key / auth 等) の値を
 * "REDACTED" に伏せた URL を out へ書く。戻り値は
 * 伏せた件数、収まらなければ -1。 */
int api_url_redact_secrets(const char *url, char *out,
                           size_t cap);

/* シェル側の送信前検証: ゲストが組み立てた
 * リクエストが、宣言した宛先 (host / port / https)
 * への素直な HTTP/1.1 リクエストであることを確か
 * める。メソッドは既知の 7 種、Host は宛先と一致
 * (1 個だけ)、Content-Length は本文長と一致、
 * Transfer-Encoding は不可、ヘッダ行は CRLF 終端
 * で形式が正しいこと。0 = 送ってよい。 */
int api_validate_request(const char *req, size_t len,
                         const char *host, int port,
                         int https);

typedef struct {
    int status;         /* HTTP 状態コード */
    size_t header_len;  /* 状態行+ヘッダの長さ */
    size_t body_off;    /* 本文の開始位置 */
    long content_length; /* -1 = 不明 */
    int chunked;        /* Transfer-Encoding: chunked */
    char content_type[96];
} api_response;

/* レスポンス先頭を解析する。1xx (100 Continue 等、
 * 101 を除く) の中間応答は読み飛ばす。本文その
 * ものは触らない。 */
int api_parse_response(const char *buf, size_t len,
                       api_response *out);

/* レスポンスが最後まで届いたか。1 = 完了、
 * 0 = まだ足りない (または長さ不明で接続終了
 * 待ち)、負 = 形式が壊れている。HEAD と
 * 204 / 304 はヘッダだけで完了とする。 */
int api_response_complete(const char *buf, size_t len,
                          int method);

/* chunked 本文をその場で復号する。戻り値 0 で
 * *out_len に復号後の長さ。壊れていれば負。 */
int api_decode_chunked(char *buf, size_t len,
                       size_t *out_len);

/* ---- 履歴・保存リクエストの直列化 ---- */

typedef struct {
    char name[API_NAME_MAX]; /* 保存名 (履歴は空) */
    int method;
    char url[API_URL_MAX];
    char headers[API_HEADERS_MAX];
    char body[API_BODY_MAX];
    size_t body_len;
    int status;     /* 履歴: 応答の状態。保存: 0 */
    int has_secret; /* 秘密ヘッダ/クエリを含む */
} api_entry;

/* 1 件を直列化する。include_secrets が 0 なら認証
 * 系ヘッダを落とし、URL クエリの秘密値も伏せる
 * (落とした件数は api_headers_secret_count 等で
 * 先に数える)。戻り値はバイト数、負はエラー。 */
int api_entry_serialize(const api_entry *e,
                        int include_secrets, char *out,
                        size_t cap);

/* 直列化テキスト中の件数 (壊れた末尾は数えない)。 */
int api_store_count(const char *text, size_t len);

/* index 番目 (0 = 最古) を読み出す。 */
int api_store_get(const char *text, size_t len, int index,
                  api_entry *out);

/* 末尾へ 1 件足す。max_entries を超えたら古い順に
 * 落とす。text は cap バイトの作業バッファで、
 * *len_io が現在の長さ。収まらなければ負を返し
 * text は変えない。 */
int api_store_append(char *text, size_t cap, size_t *len_io,
                     const api_entry *e,
                     int include_secrets, int max_entries);

/* index 番目を取り除く。 */
int api_store_delete(char *text, size_t len, int index,
                     size_t *new_len);

#endif /* PRISM_APICORE_H */
