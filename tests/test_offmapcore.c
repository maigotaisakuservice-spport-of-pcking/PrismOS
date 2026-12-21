/* offmapcore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "offmapcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    offmap_data d;
    offmap_bundled(&d);
    CHECK(d.bundled == 1);
    CHECK(d.place_count == 10);
    CHECK(d.line_count == 5);
    CHECK(strcmp(d.places[2].name, "Tokyo") == 0);
    CHECK(d.places[2].lat100 == 3568);
    CHECK(d.places[2].lon100 == 13969);
    CHECK(d.lines[1].count == 27);
    CHECK(d.lines[1].closed == 1);

    int out[8];
    CHECK(offmap_search(&d, "kyoto", out, 8) == 1);
    CHECK(out[0] == 4);
    CHECK(offmap_search(&d, "OSAKA", out, 8) == 1);
    CHECK(offmap_search(&d, "", out, 8) == 10);
    CHECK(offmap_search(&d, "paris", out, 8) == 0);

    /* 投影: 中心は画面中央、北は上、東は右。 */
    int x, y;
    offmap_project(3568, 13969, 3568, 13969, 3000,
                   780, 460, &x, &y);
    CHECK(x == 390 && y == 230);
    offmap_project(3668, 13969, 3568, 13969, 3000,
                   780, 460, &x, &y);
    CHECK(x == 390 && y == 200); /* 1度北 = 30px上 */
    offmap_project(3568, 14069, 3568, 13969, 3000,
                   780, 460, &x, &y);
    CHECK(x > 390 && x < 420); /* 経度は cos で圧縮 */
    CHECK(y == 230);
    /* 拡大すると距離が2倍になる。 */
    int x2, y2;
    offmap_project(3668, 13969, 3568, 13969, 6000,
                   780, 460, &x2, &y2);
    CHECK(y2 == 170);

    /* map.txt 形式の読み込み。 */
    const char *custom =
        "P\tAlpha\t3500\t13900\n"
        "P\tBeta\t3600\t14000\n"
        "L\t3400,13800;3500,13900;3600,13800\n";
    CHECK(offmap_parse(&d, custom, strlen(custom)) == 2);
    CHECK(d.bundled == 0);
    CHECK(d.place_count == 2);
    CHECK(d.line_count == 1);
    CHECK(d.lines[0].count == 3);
    CHECK(d.lines[0].lat100[1] == 3500);
    CHECK(d.lines[0].lon100[1] == 13900);
    CHECK(offmap_search(&d, "beta", out, 8) == 1);
    CHECK(offmap_parse(&d, "junk\n", 5) == -1);
    CHECK(offmap_parse(&d, NULL, 0) == -1);

    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
