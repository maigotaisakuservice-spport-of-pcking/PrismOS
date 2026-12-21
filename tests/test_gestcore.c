/* gestcore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "gestcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    gest_track t;
    gest_track_init(&t);
    CHECK(gest_track_move(&t, 100, 100) == 0);
    gest_track_begin(&t, 500, 400);
    CHECK(gest_track_move(&t, 510, 400) == 0);
    CHECK(gest_track_move(&t, 460, 400) == 1);
    CHECK(strcmp(t.pattern, "L") == 0);
    /* 同方向の継続は追加されない。 */
    CHECK(gest_track_move(&t, 400, 400) == 0);
    CHECK(strcmp(t.pattern, "L") == 0);
    CHECK(gest_track_move(&t, 400, 340) == 1);
    CHECK(strcmp(t.pattern, "LU") == 0);
    CHECK(gest_track_move(&t, 470, 345) == 1);
    CHECK(strcmp(t.pattern, "LUR") == 0);
    CHECK(gest_track_end(&t) == 3);
    /* 斜めは支配的な軸で決まる。 */
    gest_track_begin(&t, 0, 0);
    CHECK(gest_track_move(&t, 30, 100) == 1);
    CHECK(strcmp(t.pattern, "D") == 0);
    gest_track_begin(&t, 0, 0);
    CHECK(gest_track_move(&t, -100, 30) == 1);
    CHECK(strcmp(t.pattern, "L") == 0);
    /* パターン検証。 */
    CHECK(gest_pattern_valid("UDLR") == 1);
    CHECK(gest_pattern_valid("") == 0);
    CHECK(gest_pattern_valid("UU") == 0);
    CHECK(gest_pattern_valid("UX") == 0);
    CHECK(gest_pattern_valid("UDUDUDUDU") == 0);
    CHECK(gest_pattern_valid(NULL) == 0);
    /* 既定の割り当て。 */
    gest_table table;
    gest_defaults(&table);
    CHECK(table.count == 5);
    CHECK(gest_lookup(&table, "U") == GEST_ACT_LAUNCHER);
    CHECK(gest_lookup(&table, "D") == GEST_ACT_TERMINAL);
    CHECK(gest_lookup(&table, "L") == GEST_ACT_FILES);
    CHECK(gest_lookup(&table, "R") == GEST_ACT_BROWSER);
    CHECK(gest_lookup(&table, "UD") == GEST_ACT_SETTINGS);
    CHECK(gest_lookup(&table, "DU") == GEST_ACT_NONE);
    /* 設定・置換・削除。 */
    CHECK(gest_set(&table, "DU", GEST_ACT_NOTES) == 0);
    CHECK(gest_lookup(&table, "DU") == GEST_ACT_NOTES);
    CHECK(gest_set(&table, "DU", GEST_ACT_FILES) == 0);
    CHECK(table.count == 6);
    CHECK(gest_set(&table, "DU", GEST_ACT_NONE) == 0);
    CHECK(gest_lookup(&table, "DU") == GEST_ACT_NONE);
    CHECK(table.count == 5);
    CHECK(gest_set(&table, "XX", 1) == -1);
    CHECK(gest_set(&table, "U", 99) == -1);
    /* 文字列化と読み戻し。 */
    char buf[GEST_TEXT_CAP];
    int n = gest_serialize(&table, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(strcmp(buf, "U=1,D=2,L=3,R=5,UD=4") == 0);
    gest_table back;
    CHECK(gest_parse(buf, &back) == 5);
    CHECK(gest_lookup(&back, "UD") == GEST_ACT_SETTINGS);
    CHECK(gest_parse("", &back) == 0);
    CHECK(back.count == 0);
    CHECK(gest_parse("L=3,R=4", &back) == 2);
    CHECK(gest_parse("L=9", &back) == -1);
    CHECK(gest_parse("L=", &back) == -1);
    CHECK(gest_parse("L=3,", &back) == -1);
    CHECK(gest_parse("LL=3", &back) == -1);
    CHECK(gest_parse(NULL, &back) == -1);
    printf("test_gestcore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
