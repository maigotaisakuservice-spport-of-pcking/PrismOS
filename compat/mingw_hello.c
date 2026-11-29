/* PrismOS 互換トラック段階 C2 の実証用ソース。
 * 実物の MinGW クロスコンパイラでビルドし、生成された
 * バイナリをそのまま PrismOS 上で動かす。printf、
 * malloc 往復、ファイル入出力、atexit を使う。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void cleanup(void) { printf("atexit: cleanup ran\n"); }

int main(int argc, char **argv) {
    printf("hello from mingw: argc=%d\n", argc);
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
    FILE *f = fopen("mgwtest.txt", "w");
    if (f == NULL) {
        printf("fopen w failed\n");
        return 2;
    }
    fprintf(f, "file-line %d\n", 42);
    fclose(f);
    f = fopen("mgwtest.txt", "r");
    if (f == NULL) {
        printf("fopen r failed\n");
        return 3;
    }
    char buf[64];
    if (fgets(buf, sizeof(buf), f) != NULL) {
        printf("read back: %s", buf);
    }
    fclose(f);
    atexit(cleanup);
    printf("main done %.2f %d\n", 3.5, 1234567);
    return 7;
}
