/* PrismOS — API クライアント純ロジック
 * (kernel/apicore.c) のホストテスト。URL 解析、
 * リクエスト構築 (管理ヘッダ拒否・注入防止)、
 * 認証系ヘッダの除外、レスポンス解析 (chunked・
 * 中間応答・完了判定)、送信前検証、履歴・保存の
 * 直列化 (秘密を既定で残さないこと) を確かめる。 */
#include <stdio.h>
#include <string.h>

#include "apicore.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

static void check_str(const char *got, const char *want,
                      const char *name) {
    checks++;
    if (strcmp(got, want) != 0) {
        failures++;
        printf("FAIL: %s (got [%s] want [%s])\n", name,
               got, want);
    }
}

int main(void) {
    api_url u;
    char buf[8192];
    int err_line = -1;

    /* ---- URL 解析 ---- */
    check(api_url_parse("http://example.com/", &u) == 0,
          "plain http");
    check(u.https == 0 && u.port == 80, "http defaults");
    check_str(u.host, "example.com", "host");
    check_str(u.path, "/", "root path");
    check(api_url_parse("https://api.example.com:8443"
                        "/v1/items?page=2#frag",
                        &u) == 0,
          "https with port");
    check(u.https == 1 && u.port == 8443, "https port");
    check_str(u.path, "/v1/items?page=2",
              "fragment dropped");
    check(api_url_parse("http://10.0.2.2:18080/echo", &u) ==
              0,
          "ipv4 host");
    check(api_url_parse("http://example.com", &u) == 0 &&
              strcmp(u.path, "/") == 0,
          "no path becomes /");
    check(api_url_parse("http://example.com?x=1", &u) == 0 &&
              strcmp(u.path, "/?x=1") == 0,
          "query only");
    check(api_url_parse("HTTP://Example.COM/A", &u) == 0,
          "scheme case-insensitive");
    check_str(u.host, "Example.COM", "host case kept");
    /* 日本語クエリはパーセント符号化される。 */
    check(api_url_parse("http://example.com/search?q="
                        "\xE3\x81\xAD\xE3\x81\x93",
                        &u) == 0,
          "utf8 query");
    check_str(u.path, "/search?q=%E3%81%AD%E3%81%93",
              "utf8 percent-encoded");
    check(api_url_parse("http://example.com/a b", &u) == 0 &&
              strcmp(u.path, "/a%20b") == 0,
          "space encoded");
    check(api_url_parse("ftp://example.com/", &u) ==
              API_ERR_SCHEME,
          "ftp refused");
    check(api_url_parse("example.com/", &u) ==
              API_ERR_SCHEME,
          "no scheme refused");
    check(api_url_parse("http://user:pass@example.com/",
                        &u) == API_ERR_USERINFO,
          "userinfo refused");
    check(api_url_parse("http://[::1]:8080/", &u) ==
              API_ERR_IPV6,
          "ipv6 literal refused");
    check(api_url_parse("http://example.com:0/", &u) ==
              API_ERR_PORT,
          "port 0 refused");
    check(api_url_parse("http://example.com:65536/", &u) ==
              API_ERR_PORT,
          "port too big refused");
    check(api_url_parse("http://example.com:abc/", &u) ==
              API_ERR_PORT,
          "port text refused");
    check(api_url_parse("http:///path", &u) ==
              API_ERR_HOST,
          "empty host refused");
    check(api_url_parse("http://exa mple.com/", &u) ==
              API_ERR_HOST,
          "space in host refused");
    check(api_url_parse("http://.example.com/", &u) ==
              API_ERR_HOST,
          "leading dot refused");
    check(api_url_parse("http://example..com/", &u) ==
              API_ERR_HOST,
          "double dot refused");
    {
        char big[600];
        strcpy(big, "http://example.com/");
        memset(big + 19, 'a', 550);
        big[569] = '\0';
        check(api_url_parse(big, &u) == API_ERR_TOO_LONG,
              "overlong url refused");
    }

    /* ---- メソッド ---- */
    check(api_method_id("GET", 3) == 0, "method GET");
    check(api_method_id("patch", 5) == 3, "method patch");
    check(api_method_id("FETCH", 5) == -1, "method unknown");
    check(api_method_id("GETX", 4) == -1, "method longer");

    /* ---- リクエスト構築 ---- */
    check(api_url_parse("http://10.0.2.2:18080/echo?x=1",
                        &u) == 0,
          "build url");
    int n = api_build_request(
        1, &u,
        "Content-Type: application/json\n"
        "Authorization: Bearer abc123\n",
        "{\"a\":1}", 7, buf, sizeof(buf) - 1, &err_line);
    check(n > 0, "build post");
    buf[n] = '\0';
    check_str(buf,
              "POST /echo?x=1 HTTP/1.1\r\n"
              "Host: 10.0.2.2:18080\r\n"
              "User-Agent: PrismOS-API-Client\r\n"
              "Accept: */*\r\n"
              "Content-Type: application/json\r\n"
              "Authorization: Bearer abc123\r\n"
              "Content-Length: 7\r\n"
              "Connection: close\r\n"
              "\r\n"
              "{\"a\":1}",
              "post bytes exact");
    /* GET は本文なしなら Content-Length を付けない。 */
    n = api_build_request(0, &u, "", NULL, 0, buf,
                          sizeof(buf) - 1, NULL);
    buf[n] = '\0';
    check(strstr(buf, "Content-Length") == NULL,
          "get has no content-length");
    check(strstr(buf, "GET /echo?x=1 HTTP/1.1\r\n") == buf,
          "get line");
    /* ユーザーの User-Agent / Accept を尊重する。 */
    n = api_build_request(0, &u,
                          "User-Agent: mine/1.0\n"
                          "Accept: application/json\n",
                          NULL, 0, buf, sizeof(buf) - 1,
                          NULL);
    buf[n] = '\0';
    check(strstr(buf, "User-Agent: mine/1.0\r\n") != NULL,
          "user ua kept");
    check(strstr(buf, "PrismOS-API-Client") == NULL,
          "default ua not added");
    /* 既定ポートでは Host にポートを付けない。 */
    check(api_url_parse("https://example.com/a", &u) == 0,
          "https default");
    n = api_build_request(0, &u, "", NULL, 0, buf,
                          sizeof(buf) - 1, NULL);
    buf[n] = '\0';
    check(strstr(buf, "Host: example.com\r\n") != NULL,
          "host without default port");
    /* 管理ヘッダは行番号付きで拒否。 */
    check(api_url_parse("http://example.com/", &u) == 0,
          "managed url");
    check(api_build_request(0, &u, "X-A: 1\nHost: evil\n",
                            NULL, 0, buf, sizeof(buf),
                            &err_line) ==
                  API_ERR_MANAGED &&
              err_line == 2,
          "host header refused with line");
    check(api_build_request(1, &u, "Content-Length: 999\n",
                            "x", 1, buf, sizeof(buf),
                            &err_line) == API_ERR_MANAGED,
          "content-length refused");
    check(api_build_request(0, &u,
                            "Transfer-Encoding: chunked\n",
                            NULL, 0, buf, sizeof(buf),
                            NULL) == API_ERR_MANAGED,
          "transfer-encoding refused");
    check(api_build_request(0, &u, "Connection: keep\n",
                            NULL, 0, buf, sizeof(buf),
                            NULL) == API_ERR_MANAGED,
          "connection refused");
    /* 壊れた行・注入。 */
    check(api_build_request(0, &u, "not a header\n", NULL,
                            0, buf, sizeof(buf),
                            &err_line) == API_ERR_HEADER &&
              err_line == 1,
          "bad header line");
    check(api_build_request(0, &u, "X-A: ok\rInjected: 1\n",
                            NULL, 0, buf, sizeof(buf),
                            NULL) == API_ERR_HEADER,
          "cr injection refused");
    check(api_build_request(0, &u, ": novalue-name\n",
                            NULL, 0, buf, sizeof(buf),
                            NULL) == API_ERR_HEADER,
          "empty name refused");
    /* 大きすぎるリクエスト。 */
    {
        static char big_body[API_BODY_MAX];
        memset(big_body, 'x', sizeof(big_body) - 1);
        check(api_build_request(1, &u, "", big_body,
                                sizeof(big_body) - 1, buf,
                                1024, NULL) ==
                  API_ERR_TOO_BIG,
              "oversize request refused");
    }

    /* ---- 認証系ヘッダ判定と除外 ---- */
    check(api_header_secret("Authorization", 13) == 1,
          "authorization secret");
    check(api_header_secret("authorization", 13) == 1,
          "authorization lower");
    check(api_header_secret("Cookie", 6) == 1,
          "cookie secret");
    check(api_header_secret("X-Api-Key", 9) == 1,
          "x-api-key secret");
    check(api_header_secret("X-Custom-Token", 14) == 1,
          "token in name secret");
    check(api_header_secret("Content-Type", 12) == 0,
          "content-type not secret");
    check(api_header_secret("Accept", 6) == 0,
          "accept not secret");
    const char *hdrs = "Content-Type: application/json\n"
                       "Authorization: Bearer abc123\n"
                       "X-Api-Key: k-999\n"
                       "Accept: */*\n";
    check(api_headers_secret_count(hdrs) == 2,
          "secret count");
    char red[512];
    check(api_headers_redact(hdrs, red, sizeof(red)) == 2,
          "redact dropped 2");
    check_str(red,
              "Content-Type: application/json\n"
              "Accept: */*\n",
              "redacted headers");
    check(strstr(red, "abc123") == NULL &&
              strstr(red, "k-999") == NULL,
          "secrets gone");

    /* ---- URL クエリの伏せ ---- */
    char rurl[640];
    check(api_url_redact_secrets(
              "http://example.com/a?token=abc&page=2&"
              "api_key=xyz",
              rurl, sizeof(rurl)) == 2,
          "query redacted count");
    check_str(rurl,
              "http://example.com/a?token=REDACTED&page=2"
              "&api_key=REDACTED",
              "query redacted");
    check(api_url_redact_secrets("http://example.com/a",
                                 rurl, sizeof(rurl)) == 0,
          "no query no redact");

    /* ---- 送信前検証 ---- */
    check(api_url_parse("http://10.0.2.2:18080/echo", &u) ==
              0,
          "validate url");
    n = api_build_request(1, &u, "X-A: 1\n", "hello", 5,
                          buf, sizeof(buf), NULL);
    check(api_validate_request(buf, (size_t)n, "10.0.2.2",
                               18080, 0) == 0,
          "built request validates");
    check(api_validate_request(buf, (size_t)n, "10.0.2.3",
                               18080, 0) != 0,
          "wrong host refused");
    check(api_validate_request(buf, (size_t)n, "10.0.2.2",
                               9999, 0) != 0,
          "wrong port refused");
    const char *smuggle =
        "GET / HTTP/1.1\r\nHost: example.com\r\n"
        "Content-Length: 4\r\n\r\nGET /evil HTTP/1.1\r\n";
    check(api_validate_request(smuggle, strlen(smuggle),
                               "example.com", 80, 0) != 0,
          "smuggled second request refused");
    const char *nohost =
        "GET / HTTP/1.1\r\nAccept: */*\r\n\r\n";
    check(api_validate_request(nohost, strlen(nohost),
                               "example.com", 80, 0) != 0,
          "missing host refused");
    const char *badmethod =
        "CONNECT example.com:443 HTTP/1.1\r\n"
        "Host: example.com\r\n\r\n";
    check(api_validate_request(badmethod, strlen(badmethod),
                               "example.com", 80, 0) != 0,
          "connect refused");
    const char *barelf =
        "GET / HTTP/1.1\nHost: example.com\n\n";
    check(api_validate_request(barelf, strlen(barelf),
                               "example.com", 80, 0) != 0,
          "bare lf refused");

    /* ---- レスポンス解析 ---- */
    api_response r;
    const char *resp =
        "HTTP/1.1 201 Created\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Content-Length: 7\r\n"
        "X-Req: 42\r\n"
        "\r\n"
        "{\"ok\":1}";
    check(api_parse_response(resp, strlen(resp), &r) == 0,
          "parse response");
    check(r.status == 201, "status 201");
    check(r.content_length == 7, "content length 7");
    check(r.chunked == 0, "not chunked");
    check(strstr(r.content_type, "application/json") ==
              r.content_type,
          "content type");
    check(strcmp(resp + r.body_off, "{\"ok\":1}") == 0,
          "body offset");
    check(api_response_complete(resp, strlen(resp), 1) == 1,
          "complete with length");
    check(api_response_complete(resp, strlen(resp) - 3, 1) ==
              0,
          "incomplete body");
    /* 中間応答 100 Continue を読み飛ばす。 */
    const char *resp100 =
        "HTTP/1.1 100 Continue\r\n\r\n"
        "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
    check(api_parse_response(resp100, strlen(resp100),
                             &r) == 0 &&
              r.status == 200,
          "100 continue skipped");
    check(api_response_complete(resp100, strlen(resp100),
                                1) == 1,
          "100 then complete");
    /* chunked。 */
    char chunked[] =
        "HTTP/1.1 200 OK\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Content-Type: text/plain\r\n"
        "\r\n"
        "5\r\nhello\r\n6;ext=1\r\n world\r\n"
        "0\r\nX-Trailer: t\r\n\r\n";
    check(api_parse_response(chunked, strlen(chunked),
                             &r) == 0 &&
              r.chunked == 1,
          "chunked flagged");
    check(api_response_complete(chunked, strlen(chunked),
                                0) == 1,
          "chunked complete");
    check(api_response_complete(chunked,
                                strlen(chunked) - 10,
                                0) == 0,
          "chunked incomplete");
    size_t out_len = 0;
    check(api_decode_chunked(chunked + r.body_off,
                             strlen(chunked) - r.body_off,
                             &out_len) == 0,
          "chunked decode");
    check(out_len == 11 &&
              memcmp(chunked + r.body_off, "hello world",
                     11) == 0,
          "chunked body exact");
    /* HEAD / 204 はヘッダだけで完了。 */
    const char *head_resp =
        "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n";
    check(api_response_complete(head_resp,
                                strlen(head_resp), 5) == 1,
          "head complete at headers");
    const char *nocontent =
        "HTTP/1.1 204 No Content\r\n\r\n";
    check(api_response_complete(nocontent,
                                strlen(nocontent), 4) == 1,
          "204 complete");
    /* 長さ不明は接続終了待ち。 */
    const char *nolength =
        "HTTP/1.0 200 OK\r\n\r\nhello";
    check(api_response_complete(nolength,
                                strlen(nolength), 0) == 0,
          "no length waits for close");
    check(api_parse_response("garbage\r\n\r\n", 11, &r) ==
              API_ERR_RESPONSE,
          "garbage refused");
    check(api_parse_response("HTTP/1.1 200 OK\r\n", 17,
                             &r) == API_ERR_RESPONSE,
          "truncated headers refused");

    /* ---- 直列化と保存 ---- */
    static char store[65536];
    size_t store_len = 0;
    api_entry e;
    memset(&e, 0, sizeof(e));
    strcpy(e.name, "echo test");
    e.method = 1;
    strcpy(e.url,
           "http://10.0.2.2:18080/echo?token=abc123");
    strcpy(e.headers,
           "Content-Type: application/json\n"
           "Authorization: Bearer secret-xyz\n");
    strcpy(e.body, "{\"a\":1}\nsecond line");
    e.body_len = strlen(e.body);
    e.status = 201;
    check(api_store_append(store, sizeof(store),
                           &store_len, &e, 0, 20) == 0,
          "append redacted");
    store[store_len] = '\0';
    check(strstr(store, "secret-xyz") == NULL,
          "secret header not stored");
    check(strstr(store, "abc123") == NULL,
          "secret query not stored");
    check(strstr(store, "REDACTED") != NULL,
          "query value redacted in store");
    check(api_store_count(store, store_len) == 1,
          "store count 1");
    api_entry got;
    check(api_store_get(store, store_len, 0, &got) == 0,
          "store get");
    check_str(got.name, "echo test", "name round trip");
    check(got.method == 1 && got.status == 201,
          "method/status round trip");
    check_str(got.headers, "Content-Type: application/json\n",
              "headers redacted round trip");
    check(got.body_len == e.body_len &&
              memcmp(got.body, e.body, e.body_len) == 0,
          "body with newline round trip");
    check(got.has_secret == 0, "no secret flag");
    /* 明示すれば秘密も残る (画面で警告する前提)。 */
    check(api_store_append(store, sizeof(store),
                           &store_len, &e, 1, 20) == 0,
          "append with secrets");
    store[store_len] = '\0';
    check(strstr(store, "secret-xyz") != NULL,
          "secret stored when explicit");
    check(api_store_get(store, store_len, 1, &got) == 0 &&
              got.has_secret == 1,
          "secret flag set");
    /* 件数上限で古い順に落ちる。 */
    for (int i = 0; i < 25; i++) {
        char nm[16];
        snprintf(nm, sizeof(nm), "item-%d", i);
        strcpy(e.name, nm);
        e.status = 200 + i;
        check(api_store_append(store, sizeof(store),
                               &store_len, &e, 0, 20) == 0,
              "append many");
    }
    check(api_store_count(store, store_len) == 20,
          "capped at 20");
    check(api_store_get(store, store_len, 0, &got) == 0,
          "oldest after cap");
    /* 最初の 2 件 + item-0..4 が落ち、item-5 が先頭。 */
    check_str(got.name, "item-5", "oldest dropped in order");
    check(api_store_get(store, store_len, 19, &got) == 0 &&
              strcmp(got.name, "item-24") == 0,
          "newest kept");
    /* 削除。 */
    size_t new_len = 0;
    check(api_store_delete(store, store_len, 0, &new_len) ==
              0,
          "delete oldest");
    store_len = new_len;
    check(api_store_count(store, store_len) == 19,
          "count after delete");
    check(api_store_get(store, store_len, 0, &got) == 0 &&
              strcmp(got.name, "item-6") == 0,
          "delete shifted");
    check(api_store_delete(store, store_len, 99, &new_len) !=
              0,
          "delete out of range refused");
    /* 壊れた末尾は数えず、追記で切り落とす。 */
    memcpy(store + store_len, "prism-api-entry 1\nname: x",
           24);
    store_len += 24;
    check(api_store_count(store, store_len) == 19,
          "broken tail not counted");
    strcpy(e.name, "after-broken");
    check(api_store_append(store, sizeof(store),
                           &store_len, &e, 0, 20) == 0,
          "append after broken tail");
    check(api_store_count(store, store_len) == 20,
          "broken tail dropped on append");
    /* 本文に end 行や偽の見出しがあっても壊れない。 */
    strcpy(e.body, "end\nprism-api-entry 1\nbody: 3\nxyz");
    e.body_len = strlen(e.body);
    strcpy(e.name, "tricky");
    check(api_store_append(store, sizeof(store),
                           &store_len, &e, 0, 20) == 0,
          "append tricky body");
    check(api_store_get(store, store_len, 19, &got) == 0 &&
              got.body_len == e.body_len &&
              memcmp(got.body, e.body, e.body_len) == 0,
          "tricky body round trip");

    printf("test_apicore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
