/* PrismOS — 抽選/ルーレット (分離ゲスト)
 *
 * 110 本プログラム第 56 弾 (108/110)。候補を登録し、
 * 棄却サンプリングで偏りなく抽選する。乱数の種は
 * RTC 時刻と tick 数・抽選回数を混ぜる (暗号用途では
 * ないことを画面に明記)。候補と履歴は roulette.txt
 * に保存する。
 *
 * 操作: Space=抽選、a=候補追加、d=削除、上下=選択。
 */
#include "guilib.h"
#include "imecommon.h"
#include "../kernel/roulettecore.h"
#include "../kernel/roulettecore.c"

static roulette_state roul;
static int selected;
static int last_pick;
static int adding;
static char input[ROULETTE_NAME];
static uint32_t tick_count;

static void cat_str(char *b, size_t cap, const char *s) {
    size_t p = g_strlen(b);
    while (*s != '\0' && p + 1 < cap) b[p++] = *s++;
    b[p] = '\0';
}
static void cat_num(char *b, size_t cap, int v) {
    size_t p = g_strlen(b);
    if (p + 12 < cap) {
        char *e = g_append_u32(b + p, (uint32_t)v);
        *e = '\0';
    }
}

static void save_state(void) {
    static char buf[2048];
    int n = roulette_serialize(&roul, buf, sizeof(buf));
    if (n > 0) {
        (void)gui_file_write("roulette.txt", buf, (size_t)n);
    }
}

static uint32_t make_seed(void) {
    gui_time t;
    gui_now(&t);
    uint32_t s = (uint32_t)t.epoch;
    s ^= tick_count * 2654435761u;
    s ^= (uint32_t)(roul.draws + 1) * 2246822519u;
    s ^= s >> 13;
    s *= 3266489917u;
    s ^= s >> 16;
    return s != 0 ? s : 0x9E3779B9u;
}

static void load_state(void) {
    roulette_init(&roul, make_seed());
    static char buf[2048];
    long n = gui_file_read("roulette.txt", buf,
                           sizeof(buf) - 1);
    if (n > 0) {
        (void)roulette_parse(&roul, buf, (size_t)n);
    }
    if (roul.count == 0) {
        roulette_add(&roul, "Alice");
        roulette_add(&roul, "Bob");
        roulette_add(&roul, "Carol");
        roulette_add(&roul, "Dave");
        save_state();
    }
    selected = 0;
    last_pick = roul.history_count > 0 ? roul.history[0] : -1;
}

static void log_state(const char *what) {
    char b[256];
    b[0] = '\0';
    cat_str(b, sizeof(b), "roulette: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " count ");
    cat_num(b, sizeof(b), roul.count);
    cat_str(b, sizeof(b), " draws ");
    cat_num(b, sizeof(b), roul.draws);
    cat_str(b, sizeof(b), " pick ");
    if (last_pick >= 0 && last_pick < roul.count) {
        cat_str(b, sizeof(b), roul.names[last_pick]);
    } else {
        cat_str(b, sizeof(b), "-");
    }
    cat_str(b, sizeof(b), " history ");
    cat_num(b, sizeof(b), roul.history_count);
    gui_log(b);
}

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

static void draw_wheel(int cx, int cy, int radius) {
    const gui_theme *th = &g_theme;
    static const uint32_t cols[6] = {
        0xE05252, 0xE08A3C, 0xD9C441,
        0x4FA653, 0x3C7BD9, 0x8A4FD9};
    int n = roul.count > 0 ? roul.count : 1;
    for (int i = 0; i < n; i++) {
        int a0 = i * 360 / n;
        int a1 = (i + 1) * 360 / n;
        uint32_t col = cols[i % 6];
        if (i == last_pick) col = th->accent;
        /* 扇形を細い三角形の集まりで塗る。 */
        for (int a = a0; a < a1; a += 3) {
            int x = cx + sin1000(a) * radius / 1000;
            int y = cy - sin1000(a + 90) * radius / 1000;
            gui_line(cx, cy, x, y, col);
        }
        int mid = (a0 + a1) / 2;
        int lx = cx + sin1000(mid) * radius * 68 / 100000;
        int ly = cy - sin1000(mid + 90) * radius * 68 / 100000;
        if (roul.count > 0) {
            gui_text_small((uint32_t)(lx - 24),
                           (uint32_t)(ly - 8),
                           roul.names[i], 0xFFFFFF, -1);
        }
    }
    gui_fill((uint32_t)(cx - 8), (uint32_t)(cy - 8), 16, 16,
             th->text);
    /* 上部のポインター。 */
    gui_fill((uint32_t)(cx - 6),
             (uint32_t)(cy - radius - 18), 12, 14,
             th->accent);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Roulette", "抽選ルーレット"),
                   th->accent, (int32_t)th->window_bg);
    gui_text_small(
        12, 36,
        L("Unbiased draw (rejection sampling). "
          "Not for cryptographic use.",
          "偏りのない抽選 (棄却サンプリング)。"
          "暗号用途ではありません。"),
        th->dim, (int32_t)th->window_bg);
    draw_wheel(240, 300, 170);
    int x = 470;
    int y = 90;
    if (last_pick >= 0 && last_pick < roul.count) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("Winner", "当選"), th->dim,
                       (int32_t)th->window_bg);
        gui_text_aa((uint32_t)x, (uint32_t)(y + 24),
                    roul.names[last_pick], th->accent, -1, 44);
    }
    y += 110;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Candidates", "候補"), th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 6;
    for (int i = 0; i < roul.count &&
                    y < (int)th->surf_h - 3 * cell_h;
         i++) {
        int sel = i == selected;
        if (sel) {
            gui_fill_round((uint32_t)(x - 4),
                           (uint32_t)(y - 2), 300,
                           (uint32_t)(cell_h + 6), 5, th->card);
        }
        gui_text_small((uint32_t)x, (uint32_t)y,
                       roul.names[i],
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        y += cell_h + 6;
    }
    if (roul.history_count > 0) {
        char line[256];
        line[0] = '\0';
        cat_str(line, sizeof(line), L("History: ", "履歴: "));
        for (int i = 0; i < roul.history_count && i < 6; i++) {
            if (i > 0) cat_str(line, sizeof(line), ", ");
            cat_str(line, sizeof(line),
                    roul.names[roul.history[i]]);
        }
        gui_text_small((uint32_t)x,
                       (uint32_t)((int)th->surf_h - 2 * cell_h - 8),
                       line, th->dim, (int32_t)th->window_bg);
    }
    if (adding) {
        char line[128];
        line[0] = '\0';
        cat_str(line, sizeof(line),
                L("New candidate: ", "新しい候補: "));
        cat_str(line, sizeof(line), input);
        cat_str(line, sizeof(line), "_");
        gui_text_small(12,
                       (uint32_t)((int)th->surf_h - 2 * cell_h - 8),
                       line, th->text, (int32_t)th->window_bg);
        ime_draw_panel((int)th->surf_h - cell_h - 8);
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        adding ? L("Enter add, Esc cancel (F9 IME)",
                   "Enter=追加、Esc=取消 (F9=IME)")
               : L("Space draw, a add, d delete, "
                   "Up/Down select",
                   "Space=抽選、a=追加、d=削除、上下=選択"),
        th->dim, (int32_t)th->window_bg);
}

static void do_draw(void) {
    roul.rng ^= make_seed();
    if (roul.rng == 0) roul.rng = 0x9E3779B9u;
    int pick = roulette_draw(&roul);
    if (pick >= 0) {
        last_pick = pick;
        selected = pick;
        save_state();
        log_state("drawn");
    } else {
        gui_log("roulette: draw failed (no candidates)");
    }
}

static void on_key(int c) {
    if (adding) {
        if (c == 0x1B) {
            adding = 0;
            return;
        }
        if (c == '\r' || c == '\n') {
            int idx = roulette_add(&roul, input);
            if (idx >= 0) {
                selected = idx;
                save_state();
                log_state("added");
            } else {
                gui_log("roulette: add failed");
            }
            adding = 0;
            input[0] = '\0';
            return;
        }
        if (c == 0x7F || c == 0x08) {
            ime_backspace(input);
            return;
        }
        if (ime_feed_into(c, input, sizeof(input))) {
            return;
        }
        if (c >= 0x20 && c < 0x7F) {
            char one[2] = {(char)c, '\0'};
            ime_append(input, sizeof(input), one);
        }
        return;
    }
    if (c == ' ' || c == '\r' || c == '\n') {
        do_draw();
    } else if (c == 'a' || c == 'A') {
        adding = 1;
        input[0] = '\0';
        gui_log("roulette: add mode");
    } else if (c == 'd' || c == 'D') {
        if (roulette_remove(&roul, selected) == 0) {
            if (selected >= roul.count) {
                selected = roul.count > 0 ? roul.count - 1 : 0;
            }
            last_pick = roul.history_count > 0
                            ? roul.history[0]
                            : -1;
            save_state();
            log_state("deleted");
        }
    } else if (c == KEY_DOWN) {
        if (selected + 1 < roul.count) selected++;
    } else if (c == KEY_UP) {
        if (selected > 0) selected--;
    }
}

void app_main(void) {
    gui_log("roulette: isolated app started");
    selected = 0;
    last_pick = -1;
    adding = 0;
    input[0] = '\0';
    tick_count = 0;
    load_state();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("roulette: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_TICK) {
            tick_count++;
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
