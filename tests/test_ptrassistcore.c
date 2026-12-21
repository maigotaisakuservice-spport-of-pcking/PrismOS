/* ptrassistcore の単体テスト。期待値は曲線の定義
 * (大きさ 3 以下は 100%、以降 1 ごとに +6%、上限
 * 250%) と滞留判定の仕様から独立に計算した値。 */
#include <stdio.h>
#include <string.h>
#include "ptrassistcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, \
                       __LINE__, #cond); } } while (0)

static int apply_eq(int dx, int dy, int en, int ex, int ey) {
    int ox = 9999, oy = 9999;
    ptr_accel_apply(dx, dy, en, &ox, &oy);
    return ox == ex && oy == ey;
}

int main(void) {
    /* 加速度曲線: 小さい動きは等倍、単調、上限あり。 */
    CHECK(ptr_accel_factor_pct(0) == 100);
    CHECK(ptr_accel_factor_pct(1) == 100);
    CHECK(ptr_accel_factor_pct(3) == 100);
    CHECK(ptr_accel_factor_pct(4) == 106);
    CHECK(ptr_accel_factor_pct(10) == 142);
    CHECK(ptr_accel_factor_pct(20) == 202);
    CHECK(ptr_accel_factor_pct(27) == 244);
    CHECK(ptr_accel_factor_pct(28) == 250);
    CHECK(ptr_accel_factor_pct(100) == 250);
    {
        int prev = 100;
        int mono = 1;
        for (int m = 0; m <= 200; m++) {
            int f = ptr_accel_factor_pct(m);
            if (f < prev || f > 250) {
                mono = 0;
            }
            prev = f;
        }
        CHECK(mono);
    }
    /* 無効時は入力そのまま (従来動作と一致)。 */
    CHECK(apply_eq(10, -7, 0, 10, -7));
    CHECK(apply_eq(0, 0, 0, 0, 0));
    CHECK(apply_eq(-100, 55, 0, -100, 55));
    /* 有効時: 小さい動きは等倍のまま。 */
    CHECK(apply_eq(2, 1, 1, 2, 1));
    CHECK(apply_eq(-3, 0, 1, -3, 0));
    CHECK(apply_eq(0, 0, 1, 0, 0));
    /* 大きい動きは倍率がかかる (切り捨て)。 */
    CHECK(apply_eq(4, 0, 1, 4, 0));     /* 106% */
    CHECK(apply_eq(6, 0, 1, 7, 0));     /* 118% */
    CHECK(apply_eq(10, 0, 1, 14, 0));   /* 142% */
    CHECK(apply_eq(10, 10, 1, 17, 17)); /* 大きさ15, 172% */
    CHECK(apply_eq(-20, 0, 1, -40, 0)); /* 202% */
    CHECK(apply_eq(100, 0, 1, 250, 0)); /* 上限 250% */
    CHECK(apply_eq(0, -10, 1, 0, -14));

    /* 設定値の範囲検証。 */
    CHECK(ptr_settings_valid(100, 0, 0, 1));
    CHECK(ptr_settings_valid(25, 1, 500, 3));
    CHECK(ptr_settings_valid(400, 1, 3000, 2));
    CHECK(!ptr_settings_valid(24, 0, 0, 1));
    CHECK(!ptr_settings_valid(401, 0, 0, 1));
    CHECK(!ptr_settings_valid(100, 2, 0, 1));
    CHECK(!ptr_settings_valid(100, -1, 0, 1));
    CHECK(!ptr_settings_valid(100, 0, 499, 1));
    CHECK(!ptr_settings_valid(100, 0, 1, 1));
    CHECK(!ptr_settings_valid(100, 0, 3001, 1));
    CHECK(!ptr_settings_valid(100, 0, -500, 1));
    CHECK(!ptr_settings_valid(100, 0, 0, 0));
    CHECK(!ptr_settings_valid(100, 0, 0, 4));
    CHECK(ptr_clamp_speed(1) == 25);
    CHECK(ptr_clamp_speed(999) == 400);
    CHECK(ptr_clamp_speed(100) == 100);
    CHECK(ptr_clamp_dwell(0) == 0);
    CHECK(ptr_clamp_dwell(-5) == 0);
    CHECK(ptr_clamp_dwell(100) == 500);
    CHECK(ptr_clamp_dwell(9999) == 3000);
    CHECK(ptr_clamp_dwell(1500) == 1500);
    CHECK(ptr_clamp_cursor(0) == 1);
    CHECK(ptr_clamp_cursor(9) == 3);
    CHECK(ptr_clamp_cursor(2) == 2);

    /* シリアライズ / パース。 */
    {
        char buf[64];
        int n = ptr_serialize(125, 1, 500, 3, buf,
                              sizeof(buf));
        CHECK(n == 11);
        CHECK(strcmp(buf, "125,1,500,3") == 0);
        int sp = 0, ac = 0, dw = 0, cu = 0;
        CHECK(ptr_parse(buf, &sp, &ac, &dw, &cu) == 0);
        CHECK(sp == 125 && ac == 1 && dw == 500 &&
              cu == 3);
        CHECK(ptr_serialize(100, 0, 0, 1, buf,
                            sizeof(buf)) == 9);
        CHECK(strcmp(buf, "100,0,0,1") == 0);
        CHECK(ptr_serialize(24, 0, 0, 1, buf,
                            sizeof(buf)) == -1);
        CHECK(ptr_serialize(100, 0, 0, 1, buf, 5) == -1);
        CHECK(ptr_parse("100,0,0", &sp, &ac, &dw,
                        &cu) == -1);
        CHECK(ptr_parse("100,0,0,1x", &sp, &ac, &dw,
                        &cu) == -1);
        CHECK(ptr_parse("100,0,499,1", &sp, &ac, &dw,
                        &cu) == -1);
        CHECK(ptr_parse("-100,0,0,1", &sp, &ac, &dw,
                        &cu) == -1);
        CHECK(ptr_parse("", &sp, &ac, &dw, &cu) == -1);
        CHECK(ptr_parse(NULL, &sp, &ac, &dw, &cu) == -1);
    }

    /* 滞留判定: 静止 500ms で 1 回だけ発火。 */
    {
        ptr_dwell_state st;
        ptr_dwell_reset(&st);
        CHECK(ptr_dwell_update(&st, 100, 100, 1000, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 1499, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 1500, 500,
                               0) == 1);
        /* その場に留まっても再発火しない。 */
        CHECK(ptr_dwell_update(&st, 102, 101, 3000, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 110, 100, 4000, 500,
                               0) == 0);
        /* 大きく離れると再武装し、改めて静止で発火。 */
        CHECK(ptr_dwell_update(&st, 200, 100, 4100, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 200, 100, 4599, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 200, 100, 4600, 500,
                               0) == 1);
    }
    /* 半径内の微動は静止扱い、半径外で数え直し。 */
    {
        ptr_dwell_state st;
        ptr_dwell_reset(&st);
        CHECK(ptr_dwell_update(&st, 100, 100, 0, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 104, 103, 400, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 104, 103, 500, 500,
                               0) == 1);
        ptr_dwell_reset(&st);
        CHECK(ptr_dwell_update(&st, 100, 100, 0, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 120, 100, 400, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 120, 100, 500, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 120, 100, 900, 500,
                               0) == 1);
    }
    /* 無効 (0) では発火しない。blocked 中も発火せず、
     * 解除後は数え直す。 */
    {
        ptr_dwell_state st;
        ptr_dwell_reset(&st);
        CHECK(ptr_dwell_update(&st, 100, 100, 0, 0,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 100000, 0,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 0, 500,
                               1) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 10000, 500,
                               1) == 0);
        /* blocked の最後の呼び出し (10000) から数える。 */
        CHECK(ptr_dwell_update(&st, 100, 100, 10100, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 10499, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 10500, 500,
                               0) == 1);
    }
    /* 物理クリック直後はその場で滞留発火しない。 */
    {
        ptr_dwell_state st;
        ptr_dwell_reset(&st);
        ptr_dwell_mark_fired(&st, 100, 100, 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 10000, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 200, 100, 10100, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 200, 100, 10600, 500,
                               0) == 1);
    }
    /* 時計の巻き戻しで即発火しない。 */
    {
        ptr_dwell_state st;
        ptr_dwell_reset(&st);
        CHECK(ptr_dwell_update(&st, 100, 100, 5000, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 100, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 599, 500,
                               0) == 0);
        CHECK(ptr_dwell_update(&st, 100, 100, 600, 500,
                               0) == 1);
    }

    printf("test_ptrassistcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
