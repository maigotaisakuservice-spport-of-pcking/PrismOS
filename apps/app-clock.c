/* PrismOS — 時計アプリ (分離版)
 *
 * デスクトップ内蔵だった時計を、自分のアドレス空間で動く
 * ゲストとして実装し直したもの。レイアウトと操作は内蔵版
 * (kernel/desktop.c の draw_clockapp / clock_handle_key)
 * と同じ。アラーム設定そのものはシェルが保持し (前景で
 * なくても鳴らすため)、このアプリは GUI_ALARM で読み書き
 * する。タイマーの完了通知も GUI_TIMER_WATCH でシェルに
 * 予約する。
 */
#include "guilib.h"

static int tab; /* 0 時計 1 アラーム 2 タイマー 3 ストップウォッチ */
static int alarm_h, alarm_m, alarm_on, alarm_field;
static int timer_set;   /* 設定秒数 */
static int timer_state; /* 0 停止 1 動作 2 一時停止 */
static uint32_t timer_end;
static int timer_left_hold;
static int timer_field; /* 0=分 1=秒 */
static uint32_t sw_accum;
static uint32_t sw_start;
static int sw_state; /* 0 停止 1 動作 */

static int tab_x[4];
static int tab_w[4];
static int btn_x[2];
static int btn_w[2];
static int btn_y;
static int big_x;

static uint32_t now_epoch(void) {
    gui_time t;
    gui_now(&t);
    return (uint32_t)t.epoch;
}

static int timer_left(void) {
    if (timer_state == 1) {
        uint32_t now = now_epoch();
        return now >= timer_end ? 0 : (int)(timer_end - now);
    }
    if (timer_state == 2) {
        return timer_left_hold;
    }
    return timer_set;
}

static uint32_t sw_elapsed(void) {
    if (sw_state == 1) {
        return sw_accum + (now_epoch() - sw_start);
    }
    return sw_accum;
}

static void fmt_hms(char *buf, uint32_t secs, int with_hour) {
    uint32_t h = secs / 3600;
    uint32_t m = (secs / 60) % 60;
    uint32_t s = secs % 60;
    int p = 0;
    if (with_hour) {
        buf[p++] = (char)('0' + (h / 10) % 10);
        buf[p++] = (char)('0' + h % 10);
        buf[p++] = ':';
    }
    buf[p++] = (char)('0' + (m / 10) % 10);
    buf[p++] = (char)('0' + m % 10);
    buf[p++] = ':';
    buf[p++] = (char)('0' + (s / 10) % 10);
    buf[p++] = (char)('0' + s % 10);
    buf[p] = '\0';
}

static void alarm_sync_from_shell(void) {
    gui_alarm a;
    if (gui_alarm_get(&a) == 0) {
        alarm_h = (int)a.hour;
        alarm_m = (int)a.minute;
        alarm_on = (int)a.on;
    }
}

static void alarm_sync_to_shell(void) {
    gui_alarm a;
    a.hour = (uint32_t)alarm_h;
    a.minute = (uint32_t)alarm_m;
    a.on = (uint32_t)alarm_on;
    gui_alarm_set(&a);
}

static void timer_toggle(void) {
    if (timer_state == 1) {
        timer_left_hold = timer_left();
        timer_state = 2;
        gui_timer_watch(0);
        gui_log("clock: timer paused");
    } else if (timer_state == 2) {
        timer_end = now_epoch() + (uint32_t)timer_left_hold;
        timer_state = 1;
        gui_timer_watch(timer_end);
        gui_log("clock: timer resumed");
    } else if (timer_set > 0) {
        timer_end = now_epoch() + (uint32_t)timer_set;
        timer_state = 1;
        gui_timer_watch(timer_end);
        gui_log("clock: timer started");
    }
}

static void sw_toggle(void) {
    if (sw_state == 1) {
        sw_accum = sw_elapsed();
        sw_state = 0;
        gui_log("clock: stopwatch stopped");
    } else {
        sw_start = now_epoch();
        sw_state = 1;
        gui_log("clock: stopwatch started");
    }
}

static void draw_toggle_pill(uint32_t x, uint32_t y, int on) {
    gui_fill_round(x, y, 40, 20, 10,
                   on ? g_theme.accent : 0x3A4763);
    if (on) {
        gui_fill_round(x + 40 - 17, y + 3, 14, 14, 7, 0xFFFFFF);
    } else {
        gui_fill_round(x + 3, y + 3, 14, 14, 7, 0xC8D2E0);
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    uint32_t dim = th->dim;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = (int)((th->surf_h - 16) / (uint32_t)cell_h);
    gui_clear(bg);
    gui_text_small((uint32_t)x0, (uint32_t)y0, L("Clock", "時計"),
                   acc, (int32_t)bg);
    static const char *const tab_en[4] = {"Clock", "Alarm", "Timer",
                                          "Stopwatch"};
    static const char *const tab_ja[4] = {"時計", "アラーム",
                                          "タイマー",
                                          "ストップウォッチ"};
    int tx = x0;
    int ty = y0 + 2 * cell_h;
    for (int i = 0; i < 4; i++) {
        const char *s = LANG_JA ? tab_ja[i] : tab_en[i];
        int w = (int)gui_text_aa_w(s, th->aa_body_px) + 20;
        tab_x[i] = tx;
        tab_w[i] = w;
        uint32_t face = i == tab ? acc : th->title_bg;
        if (i != tab && gui_hover(tx, ty, w, cell_h + 8)) {
            face = th->hover;
        }
        gui_fill((uint32_t)tx, (uint32_t)ty, (uint32_t)w,
                 (uint32_t)(cell_h + 8), face);
        gui_text_small((uint32_t)(tx + 10), (uint32_t)(ty + 4), s,
                       i == tab ? 0xFFFFFF : fg, (int32_t)face);
        tx += w + 8;
    }
    int by = y0 + 5 * cell_h;
    btn_y = y0 + (rows - 3) * cell_h;
    big_x = x0;
    gui_time t;
    gui_now(&t);
    if (tab == 0) {
        char tb[16];
        int p = 0;
        tb[p++] = (char)('0' + (t.hour / 10) % 10);
        tb[p++] = (char)('0' + t.hour % 10);
        tb[p++] = ':';
        tb[p++] = (char)('0' + (t.minute / 10) % 10);
        tb[p++] = (char)('0' + t.minute % 10);
        tb[p++] = ':';
        tb[p++] = (char)('0' + (t.second / 10) % 10);
        tb[p++] = (char)('0' + t.second % 10);
        tb[p] = '\0';
        uint32_t tw = gui_text_aa_w(tb, 56);
        gui_text_aa(th->surf_w / 2 - tw / 2, (uint32_t)by, tb, fg,
                    (int32_t)bg, 56);
        char db[64];
        char *q = db;
        q = g_append_u32(q, t.year);
        if (LANG_JA) {
            const char *parts[3] = {"年", "月", "日"};
            uint32_t vals[2] = {t.month, t.day};
            for (int i = 0; i < 2; i++) {
                const char *s = parts[i];
                while (*s != '\0') {
                    *q++ = *s++;
                }
                q = g_append_2digit(q, vals[i]);
            }
            {
                const char *s = parts[2];
                while (*s != '\0') {
                    *q++ = *s++;
                }
            }
            *q++ = ' ';
            static const char *const wd[7] = {"日", "月", "火",
                                              "水", "木", "金",
                                              "土"};
            const char *w = wd[g_weekday((int)t.year, (int)t.month,
                                         (int)t.day) %
                               7];
            while (*w != '\0') {
                *q++ = *w++;
            }
            *q = '\0';
        } else {
            *q++ = '-';
            q = g_append_2digit(q, t.month);
            *q++ = '-';
            q = g_append_2digit(q, t.day);
        }
        uint32_t dw = gui_text_aa_w(db, 28);
        gui_text_aa(th->surf_w / 2 - dw / 2,
                    (uint32_t)(by + 5 * 20 + 16), db, dim,
                    (int32_t)bg, 28);
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (rows - 1) * cell_h),
                       L("Tab = switch tab", "Tab = タブ切替"), dim,
                       (int32_t)bg);
        return;
    }
    if (tab == 1) {
        char tb[8];
        tb[0] = (char)('0' + (alarm_h / 10) % 10);
        tb[1] = (char)('0' + alarm_h % 10);
        tb[2] = ':';
        tb[3] = (char)('0' + (alarm_m / 10) % 10);
        tb[4] = (char)('0' + alarm_m % 10);
        tb[5] = '\0';
        gui_text_aa((uint32_t)x0, (uint32_t)by, tb, fg, (int32_t)bg,
                    44);
        int uw = (int)gui_text_aa_w("00", 44);
        int ux = x0 + (alarm_field == 0
                           ? 0
                           : uw + (int)gui_text_aa_w(":", 44));
        gui_fill((uint32_t)ux, (uint32_t)(by + 52), (uint32_t)uw, 3,
                 acc);
        int px = x0 + (int)gui_text_aa_w(tb, 44) + 40;
        draw_toggle_pill((uint32_t)px, (uint32_t)(by + 8), alarm_on);
        gui_text_small((uint32_t)(px + 48), (uint32_t)(by + 8),
                       alarm_on ? L("On", "オン") : L("Off", "オフ"),
                       fg, (int32_t)bg);
        gui_text_small((uint32_t)x0, (uint32_t)(by + 6 * cell_h),
                       alarm_on
                           ? L("The alarm will ring at the set time.",
                               "設定した時刻に通知します")
                           : L("The alarm is off.",
                               "アラームはオフです"),
                       dim, (int32_t)bg);
        gui_text_small(
            (uint32_t)x0, (uint32_t)(y0 + (rows - 1) * cell_h),
            L("Left/Right = field  Up/Down = value  Space = on/off",
              "←→ = 欄の移動  ↑↓ = 値  Space = オン/オフ"),
            dim, (int32_t)bg);
        return;
    }
    if (tab == 2) {
        char tb[16];
        fmt_hms(tb, (uint32_t)timer_left(), 0);
        gui_text_aa((uint32_t)x0, (uint32_t)by, tb,
                    timer_state == 1 ? acc : fg, (int32_t)bg, 44);
        if (timer_state == 0) {
            int uw = (int)gui_text_aa_w("00", 44);
            int ux = x0 + (timer_field == 0
                               ? 0
                               : uw + (int)gui_text_aa_w(":", 44));
            gui_fill((uint32_t)ux, (uint32_t)(by + 52),
                     (uint32_t)uw, 3, acc);
        }
        if (timer_set > 0) {
            int bw = (int)th->surf_w - 32;
            int filled = bw * timer_left() / timer_set;
            gui_fill((uint32_t)x0, (uint32_t)(by + 5 * cell_h),
                     (uint32_t)bw, 10, th->title_bg);
            gui_fill((uint32_t)x0, (uint32_t)(by + 5 * cell_h),
                     (uint32_t)filled, 10, acc);
        }
    } else {
        char tb[16];
        fmt_hms(tb, sw_elapsed(), sw_elapsed() >= 3600);
        gui_text_aa((uint32_t)x0, (uint32_t)by, tb,
                    sw_state == 1 ? acc : fg, (int32_t)bg, 44);
    }
    const char *labels[2];
    labels[0] = (tab == 2)
                    ? (timer_state == 1
                           ? L("Pause", "一時停止")
                       : timer_state == 2 ? L("Resume", "再開")
                                          : L("Start", "開始"))
                    : (sw_state == 1 ? L("Stop", "停止")
                                     : L("Start", "開始"));
    labels[1] = L("Reset", "リセット");
    int bx = x0;
    for (int i = 0; i < 2; i++) {
        int w = (int)gui_text_aa_w(labels[i], th->aa_body_px) + 28;
        btn_x[i] = bx;
        btn_w[i] = w;
        uint32_t face = i == 0 ? acc : th->title_bg;
        if (i == 1 && gui_hover(bx, btn_y, w, cell_h + 10)) {
            face = th->hover;
        }
        gui_fill((uint32_t)bx, (uint32_t)btn_y, (uint32_t)w,
                 (uint32_t)(cell_h + 10), face);
        gui_text_small((uint32_t)(bx + 14), (uint32_t)(btn_y + 5),
                       labels[i], i == 0 ? 0xFFFFFF : fg,
                       (int32_t)face);
        bx += w + 10;
    }
    gui_text_small((uint32_t)x0,
                   (uint32_t)(y0 + (rows - 1) * cell_h),
                   tab == 2
                       ? L("Left/Right = field  Up/Down = value  "
                           "Space = start/pause",
                           "←→ = 欄の移動  ↑↓ = 値  Space = "
                           "開始/一時停止")
                       : L("Space = start/stop  R = reset",
                           "Space = 開始/停止  R = リセット"),
                   dim, (int32_t)bg);
}

static void on_key(uint32_t c) {
    if (c == '\t') {
        tab = (tab + 1) % 4;
        return;
    }
    if (tab == 1) {
        if (c == KEY_LEFT || c == KEY_RIGHT) {
            alarm_field = alarm_field == 0 ? 1 : 0;
        } else if (c == KEY_UP || c == KEY_DOWN) {
            int d = c == KEY_UP ? 1 : -1;
            if (alarm_field == 0) {
                alarm_h = (alarm_h + d + 24) % 24;
            } else {
                alarm_m = (alarm_m + d + 60) % 60;
            }
            alarm_sync_to_shell();
        } else if (c == ' ') {
            alarm_on = !alarm_on;
            alarm_sync_to_shell();
            gui_log(alarm_on ? "clock: alarm on" : "clock: alarm off");
        }
        return;
    }
    if (tab == 2) {
        if (c == ' ') {
            timer_toggle();
        } else if (c == 'r' || c == 'R') {
            timer_state = 0;
            gui_timer_watch(0);
            gui_log("clock: timer reset");
        } else if (timer_state == 0 &&
                   (c == KEY_LEFT || c == KEY_RIGHT)) {
            timer_field = timer_field == 0 ? 1 : 0;
        } else if (timer_state == 0 &&
                   (c == KEY_UP || c == KEY_DOWN)) {
            int d = c == KEY_UP ? 1 : -1;
            int m = timer_set / 60;
            int s = timer_set % 60;
            if (timer_field == 0) {
                m = (m + d + 100) % 100;
            } else {
                s = (s + d + 60) % 60;
            }
            timer_set = m * 60 + s;
        }
        return;
    }
    if (tab == 3) {
        if (c == ' ') {
            sw_toggle();
        } else if (c == 'r' || c == 'R') {
            sw_state = 0;
            sw_accum = 0;
            gui_log("clock: stopwatch reset");
        }
        return;
    }
}

static void on_click(int x, int y) {
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    int y0 = 8;
    int ty = y0 + 2 * cell_h;
    if (y >= ty && y < ty + cell_h + 8) {
        for (int i = 0; i < 4; i++) {
            if (x >= tab_x[i] && x < tab_x[i] + tab_w[i]) {
                tab = i;
                return;
            }
        }
    }
    int by = y0 + 5 * cell_h;
    if (tab == 1) {
        if (y >= by && y < by + cell_h + 8 && x >= big_x + 270 &&
            x < big_x + 400) {
            alarm_on = !alarm_on;
            alarm_sync_to_shell();
            gui_log(alarm_on ? "clock: alarm on"
                             : "clock: alarm off");
        }
        return;
    }
    if ((tab == 2 || tab == 3) && y >= btn_y &&
        y < btn_y + cell_h + 10) {
        for (int i = 0; i < 2; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i == 0) {
                    if (tab == 2) {
                        timer_toggle();
                    } else {
                        sw_toggle();
                    }
                } else if (tab == 2) {
                    timer_state = 0;
                    gui_timer_watch(0);
                    gui_log("clock: timer reset");
                } else {
                    sw_state = 0;
                    sw_accum = 0;
                    gui_log("clock: stopwatch reset");
                }
                return;
            }
        }
    }
}

void app_main(void) {
    gui_log("clock: isolated app started");
    alarm_sync_from_shell();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        switch (ev.type) {
        case GUI_EV_INIT:
        case GUI_EV_RESIZE:
        case GUI_EV_REDRAW:
            alarm_sync_from_shell();
            break;
        case GUI_EV_KEY:
            on_key(ev.code);
            break;
        case GUI_EV_CLICK:
            on_click(ev.x, ev.y);
            break;
        case GUI_EV_TICK:
            if (timer_state == 1 && timer_left() == 0) {
                timer_state = 0; /* 完了通知はシェル側が出す */
            }
            break;
        default:
            break;
        }
        draw();
    }
}
