/* recipecore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "recipecore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    recipe_list list;
    recipe_init(&list);
    CHECK(list.count == 0);
    int curry = recipe_add(&list, "Curry Rice", 2,
                           "Fry onion;Add water;Simmer");
    CHECK(curry == 0);
    CHECK(recipe_add_ing(&list, curry, "Rice", 300, 1,
                         "g") == 0);
    CHECK(recipe_add_ing(&list, curry, "Water", 3, 2,
                         "cup") == 0);
    CHECK(recipe_add_ing(&list, curry, "Curry roux", 2, 4,
                         "box") == 0);
    /* 2/4 は 1/2 に約分される。 */
    CHECK(list.entries[0].ings[2].num == 1);
    CHECK(list.entries[0].ings[2].den == 2);
    int soup = recipe_add(&list, "Miso Soup", 4, "Boil;Serve");
    CHECK(soup == 1);
    CHECK(recipe_add_ing(&list, soup, "Miso", 4, 1,
                         "tbsp") == 0);
    CHECK(recipe_add(&list, "", 2, "") == -1);
    CHECK(recipe_add(&list, "X", 0, "") == -1);
    CHECK(recipe_add_ing(&list, curry, "Bad", 0, 1, "g") == -1);
    CHECK(recipe_add_ing(&list, 9, "Bad", 1, 1, "g") == -1);

    /* 人数換算: 2人分 -> 4人分は2倍、-> 3人分は1.5倍。 */
    int num, den;
    const recipe_ing *rice = &list.entries[0].ings[0];
    const recipe_ing *water = &list.entries[0].ings[1];
    CHECK(recipe_scale(rice, 2, 4, &num, &den) == 0);
    CHECK(num == 600 && den == 1);
    CHECK(recipe_scale(rice, 2, 3, &num, &den) == 0);
    CHECK(num == 450 && den == 1);
    CHECK(recipe_scale(water, 2, 3, &num, &den) == 0);
    CHECK(num == 9 && den == 4);
    CHECK(recipe_scale_x100(water, 2, 3) == 225);
    CHECK(recipe_scale_x100(water, 2, 1) == 75);
    CHECK(recipe_scale(rice, 0, 3, &num, &den) == -1);

    /* 分量入力の解析。 */
    CHECK(recipe_parse_qty("2", &num, &den) == 0);
    CHECK(num == 2 && den == 1);
    CHECK(recipe_parse_qty("1.5", &num, &den) == 0);
    CHECK(num == 3 && den == 2);
    CHECK(recipe_parse_qty("3/4", &num, &den) == 0);
    CHECK(num == 3 && den == 4);
    CHECK(recipe_parse_qty("0.25", &num, &den) == 0);
    CHECK(num == 1 && den == 4);
    CHECK(recipe_parse_qty("abc", &num, &den) == -1);
    CHECK(recipe_parse_qty("1/0", &num, &den) == -1);
    CHECK(recipe_parse_qty("", &num, &den) == -1);

    /* 検索: 題名と材料名、大文字小文字を区別しない。 */
    int out[8];
    CHECK(recipe_search(&list, "curry", out, 8) == 1);
    CHECK(out[0] == 0);
    CHECK(recipe_search(&list, "MISO", out, 8) == 1);
    CHECK(out[0] == 1);
    CHECK(recipe_search(&list, "", out, 8) == 2);
    CHECK(recipe_search(&list, "pizza", out, 8) == 0);

    /* TSV 保存と読み戻し。 */
    char buf[4096];
    int n = recipe_serialize(&list, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(strstr(buf, "R\tCurry Rice\t2\t") != NULL);
    CHECK(strstr(buf, "I\tWater\t3\t2\tcup") != NULL);
    recipe_list back;
    CHECK(recipe_parse(&back, buf, (size_t)n) == 2);
    CHECK(strcmp(back.entries[0].title, "Curry Rice") == 0);
    CHECK(back.entries[0].servings == 2);
    CHECK(back.entries[0].ing_count == 3);
    CHECK(back.entries[1].ings[0].num == 4);
    CHECK(strcmp(back.entries[1].steps, "Boil;Serve") == 0);

    CHECK(recipe_remove(&list, 0) == 0);
    CHECK(list.count == 1);
    CHECK(strcmp(list.entries[0].title, "Miso Soup") == 0);
    CHECK(recipe_remove(&list, 5) == -1);

    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
