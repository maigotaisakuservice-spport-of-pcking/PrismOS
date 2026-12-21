/* PrismOS — 世界時計 (分離ゲスト)
 *
 * 110 本プログラム第 55 弾 (106/110)。複数都市の
 * 現在時刻を RTC (epoch) と時差計算で表示する。
 * サマータイムは米・欧・豪・NZ の規則に対応し、
 * 切替時刻は UTC 基準の近似であることを UI に明記。
 * 選択中都市はアナログ時計でも表示する。
 *
 * 操作: 上下=選択、a=都市追加、d=削除。
 * 一覧は worldclock.txt に保存する。
 */
#include "guilib.h"
#include "../kernel/wclockcore.h"
#include "../kernel/wclockcore.c"

static int cities[WCLOCK_MAX];
static int city_count;
static int selected;
static int mode; /* 0 一覧 1 追加 */
static int catalog_sel;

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
static void cat_2digit(char *b, size_t cap, int v) {
    if (v < 10) cat_str(b, cap, "0");
    cat_num(b, cap, v);
}
static void cat_offset(char *b, size_t cap, int offset_min) {
    cat_str(b, cap, "UTC");
    cat_str(b, cap, offset_min < 0 ? "-" : "+");
    int v = offset_min < 0 ? -offset_min : offset_min;
    cat_num(b, cap, v / 60);
    if (v % 60 != 0) {
        cat_str(b, cap, ":");
        cat_2digit(b, cap, v % 60);
    }
}

static int64_t now_epoch(void) {
    gui_time t;
    gui_now(&t);
    return (int64_t)t.epoch;
}

static void save_list(void) {
    char buf[512];
    buf[0] = '\0';
    for (int i = 0; i < city_count; i++) {
        cat_str(buf, sizeof(buf),
                wclock_city_at(cities[i])->name_en);
        cat_str(buf, sizeof(buf), "\n");
    }
    (void)gui_file_write("worldclock.txt", buf,
                         g_strlen(buf));
}

static void load_list(void) {
    city_count = 0;
    static char buf[512];
    long n = gui_file_read("worldclock.txt", buf,
                           sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        size_t pos = 0;
        while (pos < (size_t)n &&
               city_count < WCLOCK_MAX) {
            size_t end = pos;
            while (end < (size_t)n && buf[end] != '\n') {
                end++;
            }
            char name[32];
            size_t m = end - pos;
            if (m >= sizeof(name)) m = sizeof(name) - 1;
            for (size_t i = 0; i < m; i++) {
                name[i] = buf[pos + i];
            }
            name[m] = '\0';
            int idx = wclock_city_index(name);
            if (idx >= 0) cities[city_count++] = idx;
            pos = end + 1;
        }
    }
    if (city_count == 0) {
        cities[city_count++] = 0;  /* Tokyo */
        cities[city_count++] = 8;  /* London */
        cities[city_count++] = 9;  /* New York */
        cities[city_count++] = 13; /* Sydney */
        save_list();
    }
    selected = 0;
}

static void log_state(const char *what) {
    int64_t epoch = now_epoch();
    char b[320];
    b[0] = '\0';
    cat_str(b, sizeof(b), "worldclock: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " count ");
    cat_num(b, sizeof(b), city_count);
    cat_str(b, sizeof(b), " epoch ");
    /* epoch は 32bit 範囲で表示する。 */
    cat_num(b, sizeof(b), (int)(epoch / 100000));
    cat_str(b, sizeof(b), "x100000+");
    cat_num(b, sizeof(b), (int)(epoch % 100000));
    if (selected >= 0 && selected < city_count) {
        const wclock_city *city =
            wclock_city_at(cities[selected]);
        wclock_time t;
        wclock_local(city, epoch, &t);
        cat_str(b, sizeof(b), " selected ");
        cat_str(b, sizeof(b), city->name_en);
        cat_str(b, sizeof(b), " offset ");
        cat_num(b, sizeof(b), t.offset_min);
        cat_str(b, sizeof(b), " dst ");
        cat_num(b, sizeof(b), t.dst);
        cat_str(b, sizeof(b), " time ");
        cat_2digit(b, sizeof(b), t.hour);
        cat_str(b, sizeof(b), ":");
        cat_2digit(b, sizeof(b), t.minute);
        cat_str(b, sizeof(b), ":");
        cat_2digit(b, sizeof(b), t.second);
        cat_str(b, sizeof(b), " date ");
        cat_num(b, sizeof(b), t.year);
        cat_str(b, sizeof(b), "-");
        cat_2digit(b, sizeof(b), t.month);
        cat_str(b, sizeof(b), "-");
        cat_2digit(b, sizeof(b), t.day);
    }
    gui_log(b);
}

/* sin x1000 for 0..359 degrees in 6-degree steps. */
static int sin1000(int deg) {
    static const int table[16] = {
        0, 105, 208, 309, 407, 500, 588, 669,
        743, 809, 866, 914, 951, 978, 995, 1000};
    int sign = 1;
    deg %= 360;
    if (deg < 0) deg += 360;
    if (deg >= 180) {
        sign = -1;
        deg -= 180;
    }
    if (deg > 90) deg = 180 - deg;
    int idx = deg / 6;
    int rem = deg % 6;
    int a = table[idx];
    int bb = idx < 15 ? table[idx + 1] : 1000;
    return sign * (a + (bb - a) * rem / 6);
}
static int cos1000_deg(int deg) {
    return sin1000(deg + 90);
}

static void draw_analog(int cx, int cy, int radius,
                        const wclock_time *t) {
    const gui_theme *th = &g_theme;
    for (int deg = 0; deg < 360; deg += 6) {
        int x = cx + sin1000(deg) * radius / 1000;
        int y = cy - cos1000_deg(deg) * radius / 1000;
        int big = deg % 30 == 0;
        gui_fill((uint32_t)(x - (big ? 2 : 1)),
                 (uint32_t)(y - (big ? 2 : 1)),
                 big ? 5 : 3, big ? 5 : 3, th->dim);
    }
    int hour_deg = (t->hour % 12) * 30 + t->minute / 2;
    int min_deg = t->minute * 6 + t->second / 10;
    int sec_deg = t->second * 6;
    gui_line(cx, cy,
             cx + sin1000(hour_deg) * radius * 55 / 100000,
             cy - cos1000_deg(hour_deg) * radius * 55 /
                      100000,
             th->text);
    gui_line(cx, cy,
             cx + sin1000(min_deg) * radius * 80 / 100000,
             cy - cos1000_deg(min_deg) * radius * 80 /
                      100000,
             th->text);
    gui_line(cx, cy,
             cx + sin1000(sec_deg) * radius * 90 / 100000,
             cy - cos1000_deg(sec_deg) * radius * 90 /
                      100000,
             th->accent);
    gui_fill((uint32_t)(cx - 3), (uint32_t)(cy - 3), 7, 7,
             th->accent);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("World Clock", "世界時計"),
                   th->accent, (int32_t)th->window_bg);
    gui_text_small(
        12, 36,
        L("DST rules: US/EU/AU/NZ (UTC-approximated switches).",
          "サマータイム: 米・欧・豪・NZ規則 (切替はUTC近似)。"),
        th->dim, (int32_t)th->window_bg);
    int64_t epoch = now_epoch();
    if (mode == 1) {
        int y = 36 + cell_h + 10;
        for (int i = 0; i < WCLOCK_CITIES &&
                        y < (int)th->surf_h - 2 * cell_h;
             i++) {
            const wclock_city *city = wclock_city_at(i);
            int sel = i == catalog_sel;
            if (sel) {
                gui_fill_round(8, (uint32_t)(y - 2), 500,
                               (uint32_t)(cell_h + 6), 5,
                               th->card);
            }
            char line[160];
            line[0] = '\0';
            cat_str(line, sizeof(line),
                    L(city->name_en, city->name_ja));
            cat_str(line, sizeof(line), "  ");
            cat_offset(line, sizeof(line),
                       city->std_offset_min);
            gui_text_small(16, (uint32_t)y, line,
                           sel ? th->text : th->dim,
                           sel ? (int32_t)th->card
                               : (int32_t)th->window_bg);
            y += cell_h + 6;
        }
        gui_text_small(
            12, (uint32_t)((int)th->surf_h - cell_h - 4),
            L("Up/Down choose, Enter add, Esc cancel",
              "上下=選択、Enter=追加、Esc=取消"),
            th->dim, (int32_t)th->window_bg);
        return;
    }
    int y = 36 + cell_h + 10;
    for (int i = 0; i < city_count &&
                    y < (int)th->surf_h - 2 * cell_h;
         i++) {
        const wclock_city *city = wclock_city_at(cities[i]);
        wclock_time t;
        wclock_local(city, epoch, &t);
        int sel = i == selected;
        if (sel) {
            gui_fill_round(8, (uint32_t)(y - 2), 500,
                           (uint32_t)(cell_h + 6), 5,
                           th->card);
        }
        char line[256];
        line[0] = '\0';
        cat_str(line, sizeof(line),
                L(city->name_en, city->name_ja));
        cat_str(line, sizeof(line), "  ");
        cat_2digit(line, sizeof(line), t.hour);
        cat_str(line, sizeof(line), ":");
        cat_2digit(line, sizeof(line), t.minute);
        cat_str(line, sizeof(line), ":");
        cat_2digit(line, sizeof(line), t.second);
        cat_str(line, sizeof(line), "  ");
        cat_num(line, sizeof(line), t.year);
        cat_str(line, sizeof(line), "-");
        cat_2digit(line, sizeof(line), t.month);
        cat_str(line, sizeof(line), "-");
        cat_2digit(line, sizeof(line), t.day);
        cat_str(line, sizeof(line), "  ");
        cat_offset(line, sizeof(line), t.offset_min);
        if (t.dst) {
            cat_str(line, sizeof(line), " DST");
        }
        gui_text_small(16, (uint32_t)y, line,
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        y += cell_h + 8;
    }
    if (selected >= 0 && selected < city_count) {
        const wclock_city *city =
            wclock_city_at(cities[selected]);
        wclock_time t;
        wclock_local(city, epoch, &t);
        int cx = (int)th->surf_w - 150;
        int cy = 36 + cell_h + 130;
        draw_analog(cx, cy, 110, &t);
        gui_text_small((uint32_t)(cx - 60),
                       (uint32_t)(cy + 125),
                       L(city->name_en, city->name_ja),
                       th->text, (int32_t)th->window_bg);
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Up/Down select, a add city, d delete",
          "上下=選択、a=都市追加、d=削除"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (mode == 1) {
        if (c == KEY_DOWN) {
            if (catalog_sel + 1 < WCLOCK_CITIES) {
                catalog_sel++;
            }
        } else if (c == KEY_UP) {
            if (catalog_sel > 0) catalog_sel--;
        } else if (c == '\r' || c == '\n') {
            int exists = 0;
            for (int i = 0; i < city_count; i++) {
                if (cities[i] == catalog_sel) exists = 1;
            }
            if (!exists && city_count < WCLOCK_MAX) {
                cities[city_count] = catalog_sel;
                selected = city_count;
                city_count++;
                save_list();
                log_state("added");
            } else {
                gui_log("worldclock: add skipped");
            }
            mode = 0;
        } else if (c == 0x1B) {
            mode = 0;
        }
        return;
    }
    if (c == KEY_DOWN) {
        if (selected + 1 < city_count) selected++;
        log_state("selected");
    } else if (c == KEY_UP) {
        if (selected > 0) selected--;
        log_state("selected");
    } else if (c == 'a' || c == 'A') {
        mode = 1;
        catalog_sel = 0;
        gui_log("worldclock: add mode");
    } else if (c == 'd' || c == 'D') {
        if (city_count > 1 && selected >= 0 &&
            selected < city_count) {
            for (int i = selected; i + 1 < city_count; i++) {
                cities[i] = cities[i + 1];
            }
            city_count--;
            if (selected >= city_count) {
                selected = city_count - 1;
            }
            save_list();
            log_state("deleted");
        }
    }
}

void app_main(void) {
    gui_log("worldclock: isolated app started");
    mode = 0;
    load_list();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("worldclock: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_TICK) {
            draw();
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
