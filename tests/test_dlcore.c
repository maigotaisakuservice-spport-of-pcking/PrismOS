/* dlcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "dlcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

int main(void) {
    char name[64];
    char req[1024];
    api_url u;
    dl_head h;

    /* ファイル名の提案 */
    dl_suggest_name("/files/report.pdf", name,
                    sizeof(name));
    check(strcmp(name, "report.pdf") == 0, "suggest basic");
    dl_suggest_name("/files/report.pdf?dl=1", name,
                    sizeof(name));
    check(strcmp(name, "report.pdf") == 0,
          "suggest strips query");
    dl_suggest_name("/", name, sizeof(name));
    check(strcmp(name, "download.bin") == 0,
          "suggest root");
    dl_suggest_name("/dir/", name, sizeof(name));
    check(strcmp(name, "download.bin") == 0,
          "suggest trailing slash");
    dl_suggest_name("/a/my%20file%2Etxt", name,
                    sizeof(name));
    check(strcmp(name, "my_file.txt") == 0,
          "suggest percent decode + sanitize");
    dl_suggest_name("/a/.hidden", name, sizeof(name));
    check(strcmp(name, "hidden") == 0,
          "suggest drops leading dot");
    dl_suggest_name("/a/verylongfilename-over31chars.txt",
                    name, sizeof(name));
    check(strlen(name) == DL_NAME_MAX,
          "suggest truncates to 31");

    /* ファイル名の検証 */
    check(dl_name_ok("file.txt") == 1, "name ok");
    check(dl_name_ok("a") == 1, "name single char");
    check(dl_name_ok("") == 0, "name empty");
    check(dl_name_ok(".account") == 0, "name leading dot");
    check(dl_name_ok("..") == 0, "name dotdot");
    check(dl_name_ok("a/b.txt") == 0, "name slash");
    check(dl_name_ok("a b.txt") == 0, "name space");
    check(dl_name_ok("file.") == 0, "name trailing dot");
    check(dl_name_ok("12345678901234567890123456789012") ==
              0,
          "name too long");

    /* 保護ファイル名 */
    check(dl_name_protected("settings.txt") == 1,
          "protected settings");
    check(dl_name_protected("SETTINGS.TXT") == 1,
          "protected case-insensitive");
    check(dl_name_protected("audit.log") == 1,
          "protected audit");
    check(dl_name_protected("secret.key") == 1,
          "protected key suffix");
    check(dl_name_protected("app-files.elf") == 1,
          "protected elf suffix");
    check(dl_name_protected(".usbkeys") == 1,
          "protected usbkeys");
    check(dl_name_protected("report.pdf") == 0,
          "not protected");

    /* URL 解析 (apicore 再利用) とリクエスト構築 */
    check(api_url_parse("http://example.com/a/b.txt", &u) ==
              API_OK,
          "url http");
    int n = dl_build_request(&u, 0, req, sizeof(req));
    check(n > 0 &&
              strstr(req, "GET /a/b.txt HTTP/1.1\r\n") ==
                  req,
          "request line");
    check(strstr(req, "Host: example.com\r\n") != NULL,
          "request host");
    check(strstr(req, "Range:") == NULL,
          "request no range");
    check(strstr(req, "Authorization") == NULL,
          "request no auth header");
    n = dl_build_request(&u, 4096, req, sizeof(req));
    check(n > 0 &&
              strstr(req, "Range: bytes=4096-\r\n") != NULL,
          "request range");
    check(api_url_parse("https://example.com:8443/x", &u) ==
              API_OK,
          "url https port");
    n = dl_build_request(&u, 0, req, sizeof(req));
    check(strstr(req, "Host: example.com:8443\r\n") !=
              NULL,
          "request host with port");
    check(api_url_parse("ftp://example.com/x", &u) !=
              API_OK,
          "url scheme rejected");
    check(api_url_parse("http://user:pass@example.com/x",
                        &u) != API_OK,
          "url userinfo rejected");
    check(api_url_parse("http://example.com/x\r\n"
                        "Injected: 1",
                        &u) != API_OK,
          "url crlf rejected");
    check(api_url_parse("http://example.com:99999/x", &u) !=
              API_OK,
          "url port range rejected");

    /* 応答ヘッダ解析 */
    const char *r200 =
        "HTTP/1.1 200 OK\r\nContent-Length: 1234\r\n"
        "Accept-Ranges: bytes\r\n\r\nBODY";
    check(dl_parse_head(r200, strlen(r200), &h) == 0,
          "head 200 parse");
    check(h.status == 200 && h.content_length == 1234,
          "head 200 fields");
    check(h.accept_ranges == 1 && h.chunked == 0,
          "head accept-ranges");
    check(h.header_len == strlen(r200) - 4,
          "head header_len");
    const char *r206 =
        "HTTP/1.1 206 Partial Content\r\n"
        "Content-Length: 500\r\n"
        "Content-Range: bytes 1000-1499/2000\r\n\r\n";
    check(dl_parse_head(r206, strlen(r206), &h) == 0 &&
              h.status == 206 && h.range_start == 1000 &&
              h.range_end == 1499 && h.range_total == 2000,
          "head 206 content-range");
    const char *r206s =
        "HTTP/1.1 206 Partial Content\r\n"
        "Content-Range: bytes 1000-1499/*\r\n\r\n";
    check(dl_parse_head(r206s, strlen(r206s), &h) == 0 &&
              h.range_total == -1,
          "head 206 unknown total");
    const char *r302 =
        "HTTP/1.1 302 Found\r\n"
        "Location: /new/path.bin\r\n"
        "Content-Length: 0\r\n\r\n";
    check(dl_parse_head(r302, strlen(r302), &h) == 0 &&
              h.status == 302 &&
              strcmp(h.location, "/new/path.bin") == 0,
          "head redirect location");
    const char *rchunk =
        "HTTP/1.1 200 OK\r\n"
        "Transfer-Encoding: chunked\r\n\r\n";
    check(dl_parse_head(rchunk, strlen(rchunk), &h) == 0 &&
              h.chunked == 1 && h.content_length == -1,
          "head chunked");
    const char *rgzip =
        "HTTP/1.1 200 OK\r\n"
        "Content-Encoding: gzip\r\n"
        "Content-Length: 10\r\n\r\n";
    check(dl_parse_head(rgzip, strlen(rgzip), &h) == 0 &&
              h.content_encoded == 1,
          "head content-encoding");
    check(dl_parse_head("HTTP/1.1 200 OK\r\nContent-",
                        27, &h) == 1,
          "head incomplete");
    check(dl_parse_head("GARBAGE\r\n\r\n", 11, &h) == -1,
          "head garbage");
    const char *r100 =
        "HTTP/1.1 100 Continue\r\n\r\n"
        "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc";
    check(dl_parse_head(r100, strlen(r100), &h) == 0 &&
              h.status == 200 && h.content_length == 3,
          "head interim skipped");

    /* リダイレクト解決 */
    check(api_url_parse("http://example.com/a/b.txt", &u) ==
              API_OK,
          "redirect base");
    char out[API_URL_MAX];
    check(dl_resolve_redirect(&u, "/c/d.txt", out,
                              sizeof(out)) == 0 &&
              strcmp(out,
                     "http://example.com/c/d.txt") == 0,
          "redirect absolute path");
    check(dl_resolve_redirect(&u, "e.txt", out,
                              sizeof(out)) == 0 &&
              strcmp(out, "http://example.com/a/e.txt") ==
                  0,
          "redirect relative");
    check(dl_resolve_redirect(&u, "?v=2", out,
                              sizeof(out)) == 0 &&
              strcmp(out,
                     "http://example.com/a/b.txt?v=2") == 0,
          "redirect query only");
    check(dl_resolve_redirect(
              &u, "https://other.example/x.bin", out,
              sizeof(out)) == 0 &&
              strcmp(out,
                     "https://other.example/x.bin") == 0,
          "redirect absolute url");
    check(dl_resolve_redirect(&u, "//cdn.example/x.bin",
                              out, sizeof(out)) == 0 &&
              strcmp(out,
                     "http://cdn.example/x.bin") == 0,
          "redirect scheme relative");
    check(dl_resolve_redirect(&u, "ftp://example.com/x",
                              out, sizeof(out)) != 0,
          "redirect bad scheme rejected");
    check(dl_resolve_redirect(&u, "/x\r\nInjected: 1", out,
                              sizeof(out)) != 0,
          "redirect crlf rejected");

    /* chunked 逐次復号 (少しずつ食わせる) */
    {
        const char *wire =
            "5\r\nhello\r\n6;ext=1\r\n world\r\n"
            "0\r\nX-Trailer: 1\r\n\r\nREST";
        dl_chunk s;
        dl_chunk_init(&s);
        uint8_t body[64];
        size_t blen = 0;
        int rc = 0;
        size_t i = 0;
        while (i < strlen(wire) && rc == 0) {
            size_t consumed = 0, produced = 0;
            rc = dl_chunk_feed(
                &s, (const uint8_t *)wire + i, 3,
                body + blen, sizeof(body) - blen,
                &consumed, &produced);
            check(consumed > 0 || rc != 0,
                  "chunked makes progress");
            i += consumed;
            blen += produced;
        }
        check(rc == 1, "chunked done");
        check(blen == 11 &&
                  memcmp(body, "hello world", 11) == 0,
              "chunked body");
    }
    {
        dl_chunk s;
        dl_chunk_init(&s);
        uint8_t body[16];
        size_t consumed = 0, produced = 0;
        const char *bad = "zz\r\nhello\r\n";
        check(dl_chunk_feed(&s, (const uint8_t *)bad,
                            strlen(bad), body,
                            sizeof(body), &consumed,
                            &produced) == -1,
              "chunked bad size");
    }
    {
        /* 出力先が小さいときは消費を止める。 */
        dl_chunk s;
        dl_chunk_init(&s);
        uint8_t body[4];
        size_t consumed = 0, produced = 0;
        const char *wire = "a\r\n0123456789\r\n0\r\n\r\n";
        int rc = dl_chunk_feed(&s, (const uint8_t *)wire,
                               strlen(wire), body,
                               sizeof(body), &consumed,
                               &produced);
        check(rc == 0 && produced == 4 &&
                  memcmp(body, "0123", 4) == 0,
              "chunked small output");
    }

    /* 進捗と整形 */
    check(dl_percent(0, 100) == 0, "percent 0");
    check(dl_percent(50, 100) == 50, "percent 50");
    check(dl_percent(150, 100) == 100, "percent cap");
    check(dl_percent(50, -1) == -1, "percent unknown");
    check(dl_percent(50, 0) == -1, "percent zero total");
    char buf[32];
    dl_format_bytes(0, buf, sizeof(buf));
    check(strcmp(buf, "0 B") == 0, "fmt 0");
    dl_format_bytes(512, buf, sizeof(buf));
    check(strcmp(buf, "512 B") == 0, "fmt bytes");
    dl_format_bytes(1536, buf, sizeof(buf));
    check(strcmp(buf, "1.5 KB") == 0, "fmt kb");
    dl_format_bytes(4u * 1024u * 1024u, buf, sizeof(buf));
    check(strcmp(buf, "4.0 MB") == 0, "fmt mb");

    printf("test_dlcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
