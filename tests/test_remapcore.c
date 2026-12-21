/* remapcore の単体テスト。 */
#include <stdio.h>
#include <string.h>
#include "remapcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, \
                       __LINE__, #cond); } } while (0)

int main(void) {
    remap_pair pairs[REMAP_MAX_PAIRS];
    /* CapsLock -> 左Ctrl: 押下も解放も置き換わる。 */
    int n = remap_parse("3a:1d", pairs, REMAP_MAX_PAIRS);
    CHECK(n == 1);
    CHECK(remap_apply(pairs, n, 0x3A) == 0x1D);
    CHECK(remap_apply(pairs, n, 0xBA) == 0x9D);
    CHECK(remap_apply(pairs, n, 0x1E) == 0x1E);
    CHECK(remap_apply(pairs, n, 0xE0) == 0xE0);
    CHECK(remap_lookup(pairs, n, 0x3A) == 0x1D);
    CHECK(remap_lookup(pairs, n, 0x01) == 0x01);
    /* 入れ替えは 1 回だけ適用 (連鎖しない)。 */
    n = remap_parse("3a:1d,1d:3a", pairs, REMAP_MAX_PAIRS);
    CHECK(n == 2);
    CHECK(remap_apply(pairs, n, 0x3A) == 0x1D);
    CHECK(remap_apply(pairs, n, 0x1D) == 0x3A);
    char buf[REMAP_TEXT_CAP];
    CHECK(remap_serialize(pairs, n, buf, sizeof(buf)) == 11);
    CHECK(strcmp(buf, "3a:1d,1d:3a") == 0);
    /* 空・不正な入力。 */
    CHECK(remap_parse("", pairs, REMAP_MAX_PAIRS) == 0);
    CHECK(remap_serialize(pairs, 0, buf, sizeof(buf)) == 0);
    CHECK(buf[0] == '\0');
    CHECK(remap_parse("3a:3a", pairs, REMAP_MAX_PAIRS) == -1);
    CHECK(remap_parse("3a:1d,3a:01", pairs,
                      REMAP_MAX_PAIRS) == -1);
    CHECK(remap_parse("00:1d", pairs, REMAP_MAX_PAIRS) == -1);
    CHECK(remap_parse("e0:1d", pairs, REMAP_MAX_PAIRS) == -1);
    CHECK(remap_parse("3a1d", pairs, REMAP_MAX_PAIRS) == -1);
    CHECK(remap_parse("3a:1d,", pairs, REMAP_MAX_PAIRS) == -1);
    CHECK(remap_parse("zz:1d", pairs, REMAP_MAX_PAIRS) == -1);
    /* 追加・上書き・削除。 */
    n = 0;
    n = remap_set(pairs, n, 0x3A, 0x1D);
    CHECK(n == 1 && pairs[0].to == 0x1D);
    n = remap_set(pairs, n, 0x3A, 0x01);
    CHECK(n == 1 && pairs[0].to == 0x01);
    n = remap_set(pairs, n, 0x7B, 0x01);
    CHECK(n == 2);
    n = remap_set(pairs, n, 0x3A, 0x3A);
    CHECK(n == 1 && pairs[0].from == 0x7B);
    CHECK(remap_set(pairs, n, 0x00, 0x01) == -1);
    /* 対象キーとプリセット。 */
    CHECK(remap_key_count() >= 14);
    CHECK(remap_key_scancode(remap_key_index(0x3A)) == 0x3A);
    CHECK(remap_key_index(0x7B) >= 0);
    CHECK(remap_key_index(0x02) == -1);
    CHECK(remap_preset_count() == 6);
    n = remap_preset_pairs(0, pairs, REMAP_MAX_PAIRS);
    CHECK(n == 1 && pairs[0].from == 0x3A &&
          pairs[0].to == 0x1D);
    n = remap_preset_pairs(3, pairs, REMAP_MAX_PAIRS);
    CHECK(n == 2 && remap_validate(pairs, n) == 1);
    CHECK(remap_preset_pairs(99, pairs,
                             REMAP_MAX_PAIRS) == -1);
    printf("test_remapcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
