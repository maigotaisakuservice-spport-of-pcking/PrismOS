/* PrismOS — ポモドーロタイマーの純粋ロジック。 */
#include "pomodorocore.h"

static int clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void pomo_init(pomo_state *p) {
    p->work_min = 25;
    p->break_min = 5;
    p->long_min = 15;
    p->cycles = 4;
    p->phase = POMO_PHASE_WORK;
    p->remaining = 25 * 60;
    p->running = 0;
    p->cycle_pos = 0;
    p->done_sessions = 0;
    p->done_today = 0;
    p->focus_sec = 0;
    p->day = 0;
}

int pomo_phase_seconds(const pomo_state *p, int phase) {
    if (phase == POMO_PHASE_BREAK) return p->break_min * 60;
    if (phase == POMO_PHASE_LONG) return p->long_min * 60;
    return p->work_min * 60;
}

void pomo_configure(pomo_state *p, int work_min,
                    int break_min, int long_min, int cycles) {
    p->work_min = clamp(work_min, 1, 180);
    p->break_min = clamp(break_min, 1, 60);
    p->long_min = clamp(long_min, 1, 120);
    p->cycles = clamp(cycles, 1, 12);
    if (!p->running) {
        p->remaining = pomo_phase_seconds(p, p->phase);
    }
}

void pomo_start(pomo_state *p) { p->running = 1; }
void pomo_pause(pomo_state *p) { p->running = 0; }

void pomo_reset(pomo_state *p) {
    p->running = 0;
    p->phase = POMO_PHASE_WORK;
    p->cycle_pos = 0;
    p->remaining = pomo_phase_seconds(p, p->phase);
}

static int advance(pomo_state *p) {
    int ev = 0;
    if (p->phase == POMO_PHASE_WORK) {
        ev = POMO_EV_WORK_DONE;
        p->done_sessions++;
        p->done_today++;
        p->cycle_pos++;
        p->phase = p->cycle_pos >= p->cycles
                       ? POMO_PHASE_LONG
                       : POMO_PHASE_BREAK;
    } else if (p->phase == POMO_PHASE_BREAK) {
        ev = POMO_EV_BREAK_DONE;
        p->phase = POMO_PHASE_WORK;
    } else {
        ev = POMO_EV_LONG_DONE;
        p->cycle_pos = 0;
        p->phase = POMO_PHASE_WORK;
    }
    p->remaining = pomo_phase_seconds(p, p->phase);
    return ev;
}

int pomo_skip(pomo_state *p) { return advance(p); }

int pomo_tick(pomo_state *p, int seconds) {
    int ev = 0;
    if (!p->running || seconds <= 0) return 0;
    while (seconds > 0) {
        int step = seconds < p->remaining ? seconds
                                           : p->remaining;
        if (p->phase == POMO_PHASE_WORK) {
            p->focus_sec += step;
        }
        p->remaining -= step;
        seconds -= step;
        if (p->remaining == 0) {
            ev |= advance(p);
        }
    }
    return ev;
}

void pomo_set_day(pomo_state *p, int day) {
    if (p->day != day) {
        p->day = day;
        p->done_today = 0;
    }
}

void pomo_format(const pomo_state *p, char *buf, size_t cap) {
    if (cap < 6) {
        if (cap > 0) buf[0] = '\0';
        return;
    }
    int m = p->remaining / 60;
    int s = p->remaining % 60;
    if (m > 99) m = 99;
    buf[0] = (char)('0' + m / 10);
    buf[1] = (char)('0' + m % 10);
    buf[2] = ':';
    buf[3] = (char)('0' + s / 10);
    buf[4] = (char)('0' + s % 10);
    buf[5] = '\0';
}

static int put_num(char *buf, size_t cap, int pos, int v) {
    char tmp[16];
    int n = 0;
    if (v < 0) {
        if (pos + 1 < (int)cap) buf[pos] = '-';
        pos++;
        v = -v;
    }
    if (v == 0) tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n > 0) {
        if (pos + 1 < (int)cap) buf[pos] = tmp[--n];
        else n--;
        pos++;
    }
    return pos;
}

int pomo_serialize(const pomo_state *p, char *buf, size_t cap) {
    int vals[8];
    vals[0] = p->work_min;
    vals[1] = p->break_min;
    vals[2] = p->long_min;
    vals[3] = p->cycles;
    vals[4] = p->done_sessions;
    vals[5] = p->done_today;
    vals[6] = p->focus_sec;
    vals[7] = p->day;
    int pos = 0;
    for (int i = 0; i < 8; i++) {
        if (i > 0) {
            if (pos + 1 < (int)cap) buf[pos] = ' ';
            pos++;
        }
        pos = put_num(buf, cap, pos, vals[i]);
    }
    if (pos + 1 < (int)cap) buf[pos] = '\n';
    pos++;
    if (cap > 0) {
        buf[pos < (int)cap ? pos : (int)cap - 1] = '\0';
    }
    return pos;
}

int pomo_parse(pomo_state *p, const char *buf, size_t len) {
    int vals[8];
    size_t i = 0;
    for (int k = 0; k < 8; k++) {
        while (i < len && (buf[i] == ' ' || buf[i] == '\t' ||
                           buf[i] == '\n' || buf[i] == '\r')) {
            i++;
        }
        int sign = 1;
        if (i < len && buf[i] == '-') {
            sign = -1;
            i++;
        }
        if (i >= len || buf[i] < '0' || buf[i] > '9') {
            return -1;
        }
        long v = 0;
        while (i < len && buf[i] >= '0' && buf[i] <= '9') {
            v = v * 10 + (buf[i] - '0');
            if (v > 100000000L) return -1;
            i++;
        }
        vals[k] = sign * (int)v;
    }
    pomo_configure(p, vals[0], vals[1], vals[2], vals[3]);
    p->done_sessions = vals[4] < 0 ? 0 : vals[4];
    p->done_today = vals[5] < 0 ? 0 : vals[5];
    p->focus_sec = vals[6] < 0 ? 0 : vals[6];
    p->day = vals[7];
    return 0;
}
