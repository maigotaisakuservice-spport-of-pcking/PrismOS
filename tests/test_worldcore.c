/* worldcore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "worldcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    CHECK(world_count() == 51);
    const world_country *jp = world_get(0);
    CHECK(strcmp(jp->name_en, "Japan") == 0);
    CHECK(strcmp(jp->capital_en, "Tokyo") == 0);
    CHECK(jp->lat10 == 357 && jp->lon10 == 1397);
    int fr = world_find("fran");
    CHECK(fr >= 0 && strcmp(world_get(fr)->capital_en, "Paris") == 0);
    CHECK(world_get(fr)->lat10 == 488 && world_get(fr)->lon10 == 23);
    int br = world_find("BRAZIL");
    CHECK(br >= 0 && strcmp(world_get(br)->capital_en, "Brasilia") == 0);
    CHECK(world_find("atlantis") == -1);
    CHECK(world_find("") == -1);
    /* 全首都が妥当な緯度経度範囲にある。 */
    for (int i = 0; i < world_count(); i++) {
        const world_country *c = world_get(i);
        CHECK(c->lat10 >= -900 && c->lat10 <= 900);
        CHECK(c->lon10 >= -1800 && c->lon10 <= 1800);
        CHECK(c->name_ja[0] != '\0' && c->capital_ja[0] != '\0');
    }
    CHECK(world_lon_wrap(1900) == -1700);
    CHECK(world_lon_wrap(-1900) == 1700);
    CHECK(world_lon_wrap(1397) == 1397);
    int x, y;
    world_project(1397, 357, 1397, 357, 21, &x, &y);
    CHECK(x == 0 && y == 0);
    world_project(1497, 457, 1397, 357, 21, &x, &y);
    CHECK(x == 21 && y == -21);
    /* 日付変更線をまたぐ投影。 */
    world_project(-1700, 0, 1700, 0, 10, &x, &y);
    CHECK(x == 20);
    /* 大陸の内側と大洋。 */
    CHECK(world_is_land(200, 50) == 1);    /* アフリカ中部 */
    CHECK(world_is_land(-1000, 400) == 1); /* 北米 */
    CHECK(world_is_land(-600, -150) == 1); /* 南米 */
    CHECK(world_is_land(900, 500) == 1);   /* アジア */
    CHECK(world_is_land(1340, -250) == 1); /* 豪州 */
    CHECK(world_is_land(-300, 0) == 0);    /* 大西洋 */
    CHECK(world_is_land(-1500, 0) == 0);   /* 太平洋 */
    CHECK(world_is_land(800, -400) == 0);  /* インド洋 */
    char buf[16];
    world_format_deg(357, buf, sizeof(buf));
    CHECK(strcmp(buf, "35.7") == 0);
    world_format_deg(-157, buf, sizeof(buf));
    CHECK(strcmp(buf, "-15.7") == 0);
    world_format_deg(0, buf, sizeof(buf));
    CHECK(strcmp(buf, "0.0") == 0);
    printf("test_worldcore: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
