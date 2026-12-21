/* ポモドーロタイマーの単体テスト。 */
#include <stdio.h>
#include <string.h>
#include "pomodorocore.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void) {
    pomo_state p;
    pomo_init(&p);
    CHECK(p.work_min == 25 && p.break_min == 5);
    CHECK(p.remaining == 1500 && p.phase == POMO_PHASE_WORK);
    char buf[128];
    pomo_format(&p, buf, sizeof(buf));
    CHECK(strcmp(buf, "25:00") == 0);
    /* 停止中は進まない。 */
    CHECK(pomo_tick(&p, 60) == 0 && p.remaining == 1500);
    pomo_start(&p);
    CHECK(pomo_tick(&p, 60) == 0);
    CHECK(p.remaining == 1440 && p.focus_sec == 60);
    pomo_format(&p, buf, sizeof(buf));
    CHECK(strcmp(buf, "24:00") == 0);
    /* 作業完了で休憩へ、記録が増える。 */
    int ev = pomo_tick(&p, 1440);
    CHECK(ev == POMO_EV_WORK_DONE);
    CHECK(p.phase == POMO_PHASE_BREAK && p.remaining == 300);
    CHECK(p.done_sessions == 1 && p.done_today == 1);
    CHECK(p.focus_sec == 1500);
    /* 休憩完了で作業へ。 */
    ev = pomo_tick(&p, 300);
    CHECK(ev == POMO_EV_BREAK_DONE);
    CHECK(p.phase == POMO_PHASE_WORK && p.cycle_pos == 1);
    /* サイクル数に達したら長休憩。 */
    pomo_configure(&p, 1, 1, 2, 2);
    pomo_reset(&p);
    pomo_start(&p);
    ev = pomo_tick(&p, 60 + 60 + 60);
    CHECK((ev & POMO_EV_WORK_DONE) != 0);
    CHECK(p.phase == POMO_PHASE_LONG && p.remaining == 120);
    CHECK(p.done_sessions == 3);
    ev = pomo_tick(&p, 120);
    CHECK(ev == POMO_EV_LONG_DONE);
    CHECK(p.phase == POMO_PHASE_WORK && p.cycle_pos == 0);
    /* スキップも完了として数える。 */
    ev = pomo_skip(&p);
    CHECK(ev == POMO_EV_WORK_DONE && p.done_sessions == 4);
    /* 設定の丸め。 */
    pomo_configure(&p, 0, 999, -5, 99);
    CHECK(p.work_min == 1 && p.break_min == 60);
    CHECK(p.long_min == 1 && p.cycles == 12);
    /* 日替わりで今日の数が戻る。 */
    pomo_set_day(&p, 20000);
    CHECK(p.done_today == 0 && p.day == 20000);
    pomo_set_day(&p, 20000);
    CHECK(p.done_today == 0);
    /* 保存と復元。 */
    pomo_configure(&p, 30, 10, 20, 3);
    int n = pomo_serialize(&p, buf, sizeof(buf));
    CHECK(n > 0);
    pomo_state q;
    pomo_init(&q);
    CHECK(pomo_parse(&q, buf, (size_t)n) == 0);
    CHECK(q.work_min == 30 && q.break_min == 10);
    CHECK(q.long_min == 20 && q.cycles == 3);
    CHECK(q.done_sessions == p.done_sessions);
    CHECK(q.focus_sec == p.focus_sec && q.day == 20000);
    CHECK(pomo_parse(&q, "x y", 3) != 0);
    CHECK(pomo_parse(&q, "1 2 3", 5) != 0);
    printf("test_pomodorocore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
