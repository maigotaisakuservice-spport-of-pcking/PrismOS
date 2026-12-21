#include <stdio.h>
#include <string.h>
#include "ftpcore.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) {
        failures++;
        printf("FAIL %s: %ld != %ld\n", what, got, want);
    }
}
static void cks(const char *got, const char *want,
                const char *what) {
    checks++;
    if (strcmp(got, want) != 0) {
        failures++;
        printf("FAIL %s: '%s' != '%s'\n", what, got, want);
    }
}
int main(void) {
    int final = -1;
    ck(ftp_reply_code("230 Login successful.", &final), 230,
       "reply 230");
    ck(final, 1, "reply final");
    ck(ftp_reply_code("230-More text", &final), 230,
       "reply multiline");
    ck(final, 0, "reply not final");
    ck(ftp_reply_code("227 Entering Passive Mode "
                      "(10,0,2,2,62,5).",
                      &final),
       227, "reply 227");
    ck(ftp_reply_code("hello", &final), -1, "reply garbage");
    ck(ftp_reply_code("23", &final), -1, "reply short");
    ck(ftp_reply_code("", &final), -1, "reply empty");

    char host[128];
    uint16_t port = 0;
    ck(ftp_parse_pasv("227 Entering Passive Mode "
                      "(10,0,2,2,62,5).",
                      host, sizeof(host), &port),
       0, "pasv parse");
    cks(host, "10.0.2.2", "pasv host");
    ck(port, 62 * 256 + 5, "pasv port");
    ck(ftp_parse_pasv("227 (192,168,1,20,4,1)", host,
                      sizeof(host), &port),
       0, "pasv parse 2");
    cks(host, "192.168.1.20", "pasv host 2");
    ck(port, 1025, "pasv port 2");
    ck(ftp_parse_pasv("227 no parens", host, sizeof(host),
                      &port),
       -1, "pasv no parens");
    ck(ftp_parse_pasv("227 (10,0,2,2,62)", host,
                      sizeof(host), &port),
       -1, "pasv short");
    ck(ftp_parse_pasv("227 (10,0,2,300,62,5)", host,
                      sizeof(host), &port),
       -1, "pasv octet too big");
    ck(ftp_parse_pasv("227 (10,0,2,2,0,0)", host,
                      sizeof(host), &port),
       -1, "pasv port zero");

    ftp_row row;
    ck(ftp_parse_list_line(
           "-rw-r--r-- 1 user group 12345 Jan  1  2026 "
           "hello.txt",
           &row),
       0, "unix file");
    cks(row.name, "hello.txt", "unix file name");
    ck((long)row.size, 12345, "unix file size");
    ck(row.is_dir, 0, "unix file not dir");
    ck(ftp_parse_list_line(
           "drwxr-xr-x 2 user group 4096 Dec 18 10:00 docs",
           &row),
       0, "unix dir");
    cks(row.name, "docs", "unix dir name");
    ck(row.is_dir, 1, "unix dir flag");
    ck(ftp_parse_list_line(
           "-rw-r--r-- 1 user group 7 Jan  1  2026 "
           "name with spaces.txt",
           &row),
       0, "unix spaces");
    cks(row.name, "name with spaces.txt", "unix spaces name");
    ck(ftp_parse_list_line(
           "lrwxrwxrwx 1 user group 4 Jan  1  2026 "
           "link -> target",
           &row),
       0, "unix symlink");
    cks(row.name, "link", "unix symlink name");
    ck(ftp_parse_list_line(
           "drwxr-xr-x 2 user group 4096 Jan  1  2026 .",
           &row),
       -2, "dot excluded");
    ck(ftp_parse_list_line(
           "drwxr-xr-x 2 user group 4096 Jan  1  2026 ..",
           &row),
       -2, "dotdot excluded");
    ck(ftp_parse_list_line("total 42", &row), -1,
       "total line refused");
    ck(ftp_parse_list_line("", &row), -1, "empty refused");
    ck(ftp_parse_list_line(
           "01-01-26  12:00AM <DIR>          docs", &row),
       0, "dos dir");
    cks(row.name, "docs", "dos dir name");
    ck(row.is_dir, 1, "dos dir flag");
    ck(ftp_parse_list_line(
           "12-18-26  10:30PM              54321 data.bin",
           &row),
       0, "dos file");
    cks(row.name, "data.bin", "dos file name");
    ck((long)row.size, 54321, "dos file size");

    ck(ftp_name_ok("hello.txt"), 1, "name ok");
    ck(ftp_name_ok(""), 0, "name empty");
    ck(ftp_name_ok("-rf"), 0, "name leading dash");
    ck(ftp_name_ok("a\r\nDELE x"), 0, "name crlf injection");
    ck(ftp_name_ok("dir/file.txt"), 1, "remote path ok");
    ck(ftp_local_name_ok("hello.txt"), 1, "local ok");
    ck(ftp_local_name_ok("dir/file.txt"), 0, "local slash");
    ck(ftp_local_name_ok(".."), 0, "local dotdot");
    ck(ftp_local_name_ok("a-very-long-file-name-over-31.txt"),
       0, "local too long");

    ck(ftp_parse_target("ftp.example.com", host,
                        sizeof(host), &port),
       0, "target plain");
    ck(port, 21, "target default port");
    ck(ftp_parse_target("10.0.2.2:12121", host,
                        sizeof(host), &port),
       0, "target with port");
    cks(host, "10.0.2.2", "target host");
    ck(port, 12121, "target port");
    ck(ftp_parse_target("host:0", host, sizeof(host), &port),
       -1, "target port zero");
    ck(ftp_parse_target("", host, sizeof(host), &port), -1,
       "target empty");

    printf("test_ftpcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
