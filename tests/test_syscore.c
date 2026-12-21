#include <stdio.h>
#include <string.h>
#include "syscore.h"
static int checks, failures;
static void ck(const char *got, const char *want, const char *what) {
    checks++;
    if (strcmp(got, want) != 0) { failures++; printf("FAIL %s: %s != %s\n", what, got, want); }
}
int main(void) {
    char b[64];
    sys_fmt_bytes(b, sizeof(b), 0); ck(b, "0 B", "zero");
    sys_fmt_bytes(b, sizeof(b), 512); ck(b, "512 B", "bytes");
    sys_fmt_bytes(b, sizeof(b), 1536); ck(b, "1.5 KB", "kb");
    sys_fmt_bytes(b, sizeof(b), 256u*1024u*1024u); ck(b, "256.0 MB", "mb");
    sys_fmt_bytes(b, sizeof(b), 3ull*1024*1024*1024); ck(b, "3.0 GB", "gb");
    sys_fmt_uptime(b, sizeof(b), 0); ck(b, "0d 00:00:00", "up0");
    sys_fmt_uptime(b, sizeof(b), 90061); ck(b, "1d 01:01:01", "up1");
    sys_fmt_uptime(b, sizeof(b), 86399); ck(b, "0d 23:59:59", "up2");
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
