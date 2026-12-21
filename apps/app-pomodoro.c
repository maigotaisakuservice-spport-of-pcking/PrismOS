/* PrismOS — ポモドーロタイマー (分離ゲスト)
 *
 * 110 本プログラム第 56 弾 (107/110)。作業/休憩/
 * 長休憩のサイクルを 1 秒 tick で数え、フェーズ完了で
 * 画面表示と音 (同梱 melody.wav の再生) で知らせる。
 * 設定と完了記録は pomodoro.txt に保存する。
 * アプリを閉じている間は数えない (画面に明記)。
 *
 * 操作: Space=開始/一時停止、s=次へ、r=リセット、
 * Tab=設定項目、左右=設定変更。
 */
#include "guilib.h"
#include "../kernel/pomodorocore.h"
#include "../kernel/pomodorocore.c"

static pomo_state pomo;
static int field; /* 0 作業 1 休憩 2 長休憩 3 回数 */
static int flash; /* 完了直後の強調表示カウンタ */

static void cat_str(char *b, size_t cap, const char *s) {
    size_t p = g_strlen(b);
    while (*s != '\0' && p + 1 < cap) b[p++] = *s++;
    b[p] = '\0';
}
static void cat_num(char *b, size_t cap, int v) {
    size_t p = g_strlen(b);
    if (v < 0 && p + 13 < cap) {
        b[p++] = '-';
        b[p] = '\0';
        v = -v;
    }
    if (p + 12 < cap) {
        char *e = g_append_u32(b + p, (uint32_t)v);
        *e = '\0';
    }
}

static const char *phase_name(int phase) {
    if (phase == POMO_PHASE_BREAK) return L("Break", "休憩");
    if (phase == POMO_PHASE_LONG) {
        return L("Long break", "長休憩");
    }
    return L("Focus", "作業");
}

static void save_state(void) {
    char buf[128];
    int n = pomo_serialize(&pomo, buf, sizeof(buf));
    if (n > 0) {
        (void)gui_file_write("pomodoro.txt", buf, (size_t)n);
    }
}

static void load_state(void) {
    pomo_init(&pomo);
    static char buf[128];
    long n = gui_file_read("pomodoro.txt", buf,
                           sizeof(buf) - 1);
    if (n > 0) {
        (void)pomo_parse(&pomo, buf, (size_t)n);
    }
    gui_time t;
    gui_now(&t);
    pomo_set_day(&pomo, (int)(t.epoch / 86400));
    pomo_reset(&pomo);
}

static void log_state(const char *what) {
    char b[256];
    char mmss[8];
    pomo_format(&pomo, mmss, sizeof(mmss));
    b[0] = '\0';
    cat_str(b, sizeof(b), "pomodoro: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " phase ");
    cat_num(b, sizeof(b), pomo.phase);
    cat_str(b, sizeof(b), " remain ");
    cat_num(b, sizeof(b), pomo.remaining);
    cat_str(b, sizeof(b), " time ");
    cat_str(b, sizeof(b), mmss);
    cat_str(b, sizeof(b), " running ");
    cat_num(b, sizeof(b), pomo.running);
    cat_str(b, sizeof(b), " done ");
    cat_num(b, sizeof(b), pomo.done_sessions);
    cat_str(b, sizeof(b), " today ");
    cat_num(b, sizeof(b), pomo.done_today);
    cat_str(b, sizeof(b), " focus ");
    cat_num(b, sizeof(b), pomo.focus_sec);
    cat_str(b, sizeof(b), " cfg ");
    cat_num(b, sizeof(b), pomo.work_min);
    cat_str(b, sizeof(b), "/");
    cat_num(b, sizeof(b), pomo.break_min);
    cat_str(b, sizeof(b), "/");
    cat_num(b, sizeof(b), pomo.long_min);
    cat_str(b, sizeof(b), "/");
    cat_num(b, sizeof(b), pomo.cycles);
    gui_log(b);
}

static void notify_done(int ev) {
    flash = 5;
    gui_audio_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = GUI_AUDIO_PLAY;
    g_strcpy(a.name, "melody.wav");
    (void)gui_audio(&a);
    if (ev & POMO_EV_WORK_DONE) {
        log_state("work-done");
    } else if (ev & POMO_EV_LONG_DONE) {
        log_state("long-done");
    } else if (ev & POMO_EV_BREAK_DONE) {
        log_state("break-done");
    }
    save_state();
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8,
                   L("Pomodoro Timer", "ポモドーロタイマー"),
                   th->accent, (int32_t)th->window_bg);
    gui_text_small(
        12, 36,
        L("Counts only while this app is open.",
          "このアプリを開いている間だけ数えます。"),
        th->dim, (int32_t)th->window_bg);
    int cx = (int)th->surf_w / 2;
    uint32_t big_col = flash > 0 ? th->accent : th->text;
    gui_text_aa((uint32_t)(cx - 90), 90,
                phase_name(pomo.phase), big_col, -1, 40);
    char mmss[8];
    pomo_format(&pomo, mmss, sizeof(mmss));
    gui_text_aa((uint32_t)(cx - 110), 150, mmss, big_col, -1, 84);
    /* 進捗バー。 */
    int total = pomo_phase_seconds(&pomo, pomo.phase);
    int done = total - pomo.remaining;
    int bw = 420;
    int bx = cx - bw / 2;
    gui_fill_round((uint32_t)bx, 270, (uint32_t)bw, 14, 6,
                   th->card);
    if (total > 0 && done > 0) {
        gui_fill_round((uint32_t)bx, 270,
                       (uint32_t)(bw * done / total), 14, 6,
                       th->accent);
    }
    char line[256];
    line[0] = '\0';
    cat_str(line, sizeof(line),
            pomo.running ? L("Running", "実行中")
                         : L("Paused", "停止中"));
    cat_str(line, sizeof(line), "   ");
    cat_str(line, sizeof(line), L("Cycle ", "サイクル "));
    cat_num(line, sizeof(line), pomo.cycle_pos);
    cat_str(line, sizeof(line), "/");
    cat_num(line, sizeof(line), pomo.cycles);
    cat_str(line, sizeof(line), "   ");
    cat_str(line, sizeof(line), L("Done today ", "今日の完了 "));
    cat_num(line, sizeof(line), pomo.done_today);
    cat_str(line, sizeof(line), "   ");
    cat_str(line, sizeof(line), L("Total ", "累計 "));
    cat_num(line, sizeof(line), pomo.done_sessions);
    cat_str(line, sizeof(line), "   ");
    cat_str(line, sizeof(line), L("Focus ", "作業時間 "));
    cat_num(line, sizeof(line), pomo.focus_sec / 60);
    cat_str(line, sizeof(line), L(" min", " 分"));
    gui_text_small((uint32_t)(cx - 260), 300, line, th->text,
                   (int32_t)th->window_bg);
    /* 設定行。 */
    const char *labels[4];
    int vals[4];
    labels[0] = L("Work", "作業");
    labels[1] = L("Break", "休憩");
    labels[2] = L("Long", "長休憩");
    labels[3] = L("Cycles", "回数");
    vals[0] = pomo.work_min;
    vals[1] = pomo.break_min;
    vals[2] = pomo.long_min;
    vals[3] = pomo.cycles;
    int y = 340;
    for (int i = 0; i < 4; i++) {
        int sel = i == field;
        if (sel) {
            gui_fill_round((uint32_t)(cx - 170),
                           (uint32_t)(y - 2), 340,
                           (uint32_t)(cell_h + 6), 5, th->card);
        }
        char row[128];
        row[0] = '\0';
        cat_str(row, sizeof(row), labels[i]);
        cat_str(row, sizeof(row), ": ");
        cat_num(row, sizeof(row), vals[i]);
        cat_str(row, sizeof(row),
                i == 3 ? "" : L(" min", " 分"));
        gui_text_small((uint32_t)(cx - 160), (uint32_t)y, row,
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        y += cell_h + 8;
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Space start/pause, s skip, r reset, "
          "Tab field, Left/Right change",
          "Space=開始/停止、s=次へ、r=リセット、"
          "Tab=項目、左右=変更"),
        th->dim, (int32_t)th->window_bg);
}

static void adjust(int delta) {
    int w = pomo.work_min, b = pomo.break_min;
    int l = pomo.long_min, c = pomo.cycles;
    if (field == 0) w += delta;
    if (field == 1) b += delta;
    if (field == 2) l += delta;
    if (field == 3) c += delta;
    pomo_configure(&pomo, w, b, l, c);
    save_state();
    log_state("config");
}

static void on_key(int c) {
    if (c == ' ') {
        if (pomo.running) {
            pomo_pause(&pomo);
            log_state("paused");
        } else {
            pomo_start(&pomo);
            log_state("started");
        }
    } else if (c == 's' || c == 'S') {
        int ev = pomo_skip(&pomo);
        notify_done(ev);
    } else if (c == 'r' || c == 'R') {
        pomo_reset(&pomo);
        log_state("reset");
    } else if (c == '\t') {
        field = (field + 1) % 4;
        log_state("field");
    } else if (c == KEY_RIGHT) {
        adjust(1);
    } else if (c == KEY_LEFT) {
        adjust(-1);
    } else if (c == KEY_DOWN) {
        field = (field + 1) % 4;
    } else if (c == KEY_UP) {
        field = (field + 3) % 4;
    }
}

void app_main(void) {
    gui_log("pomodoro: isolated app started");
    field = 0;
    flash = 0;
    load_state();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("pomodoro: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_TICK) {
            if (flash > 0) flash--;
            int done = pomo_tick(&pomo, 1);
            if (done != 0) {
                notify_done(done);
            }
            draw();
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
