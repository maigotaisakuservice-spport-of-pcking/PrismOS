/* PrismOS — ポモドーロタイマーの純粋ロジック。
 * 作業/休憩/長休憩のサイクル、カウントダウン、
 * 完了セッション記録。整数演算のみ。 */
#ifndef PRISM_POMODOROCORE_H
#define PRISM_POMODOROCORE_H

#include <stddef.h>

#define POMO_PHASE_WORK 0
#define POMO_PHASE_BREAK 1
#define POMO_PHASE_LONG 2

#define POMO_EV_WORK_DONE 1
#define POMO_EV_BREAK_DONE 2
#define POMO_EV_LONG_DONE 4

typedef struct {
    int work_min;
    int break_min;
    int long_min;
    int cycles;       /* 長休憩までの作業回数 */
    int phase;        /* POMO_PHASE_* */
    int remaining;    /* 秒 */
    int running;
    int cycle_pos;    /* 現在サイクルで終えた作業数 */
    int done_sessions;
    int done_today;
    int focus_sec;    /* 累計作業秒 */
    int day;          /* done_today の日 (epoch 日) */
} pomo_state;

void pomo_init(pomo_state *p);
/* 設定変更 (範囲外は丸める)。停止中のみ残り時間を
 * 現在フェーズの設定値へ戻す。 */
void pomo_configure(pomo_state *p, int work_min,
                    int break_min, int long_min, int cycles);
int pomo_phase_seconds(const pomo_state *p, int phase);
void pomo_start(pomo_state *p);
void pomo_pause(pomo_state *p);
void pomo_reset(pomo_state *p);
/* 現在フェーズを完了として次へ進む。戻り値はイベント。 */
int pomo_skip(pomo_state *p);
/* seconds 秒進める。戻り値は完了イベントのビット和。 */
int pomo_tick(pomo_state *p, int seconds);
/* 日が変わっていたら今日の完了数を 0 に戻す。 */
void pomo_set_day(pomo_state *p, int day);
/* "MM:SS" を buf へ書く。 */
void pomo_format(const pomo_state *p, char *buf, size_t cap);
/* 設定と記録を 1 行テキストへ。戻り値は長さ。 */
int pomo_serialize(const pomo_state *p, char *buf, size_t cap);
/* serialize の逆。成功したら 0。 */
int pomo_parse(pomo_state *p, const char *buf, size_t len);

#endif
