/* PrismOS 互換トラック段階 C3 の実証用ソース。
 * 実物の MinGW クロスコンパイラで UCRT リンク
 * (-lucrt) してビルドし、api-ms-win-crt-* の分割
 * インポートを持つバイナリをそのまま PrismOS 上で
 * 動かす。mingw_hello.c と同じ処理に加えて、
 * LoadLibraryA / GetProcAddress の動的解決を
 * 明示的に使う。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static void cleanup(void) { printf("atexit: cleanup ran\n"); }

typedef size_t (*strlen_fn)(const char *);

int main(int argc, char **argv) {
    printf("hello from ucrt: argc=%d\n", argc);
    for (int i = 0; i < argc; i++) {
        printf("argv[%d]=%s\n", i, argv[i]);
    }
    char *p = (char *)malloc(64);
    if (p == NULL) {
        printf("malloc failed\n");
        return 1;
    }
    strcpy(p, "heap-ok");
    printf("malloc: %s (%zu)\n", p, strlen(p));
    free(p);
    FILE *f = fopen("ugwtest.txt", "w");
    if (f == NULL) {
        printf("fopen w failed\n");
        return 2;
    }
    fprintf(f, "file-line %d\n", 42);
    fclose(f);
    f = fopen("ugwtest.txt", "r");
    if (f == NULL) {
        printf("fopen r failed\n");
        return 3;
    }
    char buf[64];
    if (fgets(buf, sizeof(buf), f) != NULL) {
        printf("read back: %s", buf);
    }
    fclose(f);
    /* 動的解決: ucrtbase.dll を開いて strlen を取り、
     * インポート経由と同じ結果になることを確かめる。 */
    HMODULE h = LoadLibraryA("ucrtbase.dll");
    if (h == NULL) {
        printf("loadlibrary failed\n");
        return 4;
    }
    strlen_fn dyn_strlen = (strlen_fn)GetProcAddress(h, "strlen");
    if (dyn_strlen == NULL) {
        printf("getprocaddress failed\n");
        return 5;
    }
    printf("dynamic strlen: %zu\n", dyn_strlen("dynamic-ok"));
    if (dyn_strlen("dynamic-ok") != strlen("dynamic-ok")) {
        printf("dynamic mismatch\n");
        return 6;
    }
    FreeLibrary(h);
    atexit(cleanup);
    printf("main done %.2f %d\n", 3.5, 1234567);
    return 7;
}
