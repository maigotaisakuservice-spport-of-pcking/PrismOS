/* wclockcore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "wclockcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

/* 2026-01-15T00:00:00Z and 2026-07-15T00:00:00Z. */
#define JAN15 1768435200LL
#define JUL15 1784073600LL

int main(void) {
    const wclock_city *tokyo = wclock_city_at(0);
    const wclock_city *london = wclock_city_at(8);
    const wclock_city *ny = wclock_city_at(9);
    const wclock_city *sydney = wclock_city_at(13);
    const wclock_city *delhi = wclock_city_at(4);
    CHECK(tokyo != NULL && tokyo->std_offset_min == 540);
    CHECK(wclock_city_at(WCLOCK_CITIES) == NULL);
    CHECK(wclock_city_index("Tokyo") == 0);
    CHECK(wclock_city_index("New York") == 9);
    CHECK(wclock_city_index("Paris") == -1);

    int dst;
    /* 東京は常に UTC+9。 */
    CHECK(wclock_offset_at(tokyo, JAN15, &dst) == 540);
    CHECK(dst == 0);
    CHECK(wclock_offset_at(tokyo, JUL15, &dst) == 540);
    /* ロンドン: 冬 0、夏 +60。 */
    CHECK(wclock_offset_at(london, JAN15, &dst) == 0);
    CHECK(dst == 0);
    CHECK(wclock_offset_at(london, JUL15, &dst) == 60);
    CHECK(dst == 1);
    /* ニューヨーク: 冬 -300、夏 -240。 */
    CHECK(wclock_offset_at(ny, JAN15, &dst) == -300);
    CHECK(wclock_offset_at(ny, JUL15, &dst) == -240);
    CHECK(dst == 1);
    /* シドニー: 南半球で1月が夏 (+660)、7月は +600。 */
    CHECK(wclock_offset_at(sydney, JAN15, &dst) == 660);
    CHECK(dst == 1);
    CHECK(wclock_offset_at(sydney, JUL15, &dst) == 600);
    CHECK(dst == 0);
    /* デリーは半時間オフセット。 */
    CHECK(wclock_offset_at(delhi, JAN15, &dst) == 330);

    /* 現地時刻変換。 */
    wclock_time t;
    wclock_local(tokyo, JAN15, &t);
    CHECK(t.year == 2026 && t.month == 1 && t.day == 15);
    CHECK(t.hour == 9 && t.minute == 0 && t.second == 0);
    wclock_local(ny, JAN15, &t);
    CHECK(t.year == 2026 && t.month == 1 && t.day == 14);
    CHECK(t.hour == 19 && t.minute == 0);
    wclock_local(ny, JUL15, &t);
    CHECK(t.day == 14 && t.hour == 20 && t.dst == 1);
    wclock_local(delhi, JAN15, &t);
    CHECK(t.hour == 5 && t.minute == 30);
    wclock_local(sydney, JAN15, &t);
    CHECK(t.day == 15 && t.hour == 11 && t.dst == 1);

    /* うるう年と年末年始の繰り上がり。 */
    wclock_civil(1709164800LL, 540, &t); /* 2024-02-29T00Z */
    CHECK(t.year == 2024 && t.month == 2 && t.day == 29);
    CHECK(t.hour == 9);
    wclock_civil(1767225600LL, -300, &t); /* 2026-01-01T00Z */
    CHECK(t.year == 2025 && t.month == 12 && t.day == 31);
    CHECK(t.hour == 19);

    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
