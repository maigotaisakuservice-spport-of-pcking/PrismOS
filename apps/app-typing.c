/* PrismOS — タイピング練習 (分離ゲスト)
 *
 * 110 本プログラム第 51 弾 (88/110)。レベル別課題文の
 * 入力判定、正打率と速度 (WPM) の実測、結果履歴の保存。
 *
 * 操作: そのまま入力、Tab=レベル切替、Enter=次の課題/
 * やり直し。結果は typing-history.txt に追記保存する。
 */
#include "guilib.h"
#include "../kernel/typingcore.h"
#include "../kernel/typingcore.c"

static int level;
static int text_index;
static typing_state st;
static uint32_t start_epoch;
static int started;
static int last_wpm;
static char history[1024];
static int history_lines;

static void cat_str(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (v < 0 && p + 1 < cap) {
        buf[p++] = '-';
        buf[p] = '\0';
        v = -v;
    }
    p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}

static uint32_t now_epoch(void) {
    gui_time t;
    gui_now(&t);
    return (uint32_t)t.epoch;
}

static void load_history(void) {
    history[0] = '\0';
    history_lines = 0;
    long n = gui_file_read("typing-history.txt", history,
                           sizeof(history) - 1);
    if (n > 0) {
        history[n] = '\0';
        for (long i = 0; i < n; i++) {
            if (history[i] == '\n') history_lines++;
        }
    }
}

static void save_result(void) {
    char line[64];
    typing_format_result(line, sizeof(line), level, &st, last_wpm);
    size_t cur = g_strlen(history);
    size_t add = g_strlen(line);
    if (cur + add >= sizeof(history)) {
        /* 古い半分を捨てる。 */
        size_t half = cur / 2;
        while (half < cur && history[half] != '\n') half++;
        if (half < cur) half++;
        g_memcpy(history, history + half, cur - half + 1);
        cur = g_strlen(history);
    }
    cat_str(history, sizeof(history), line);
    history_lines++;
    (void)gui_file_write("typing-history.txt", history,
                         g_strlen(history));
    char buf[160];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "typing: result level ");
    cat_num(buf, sizeof(buf), level + 1);
    cat_str(buf, sizeof(buf), " correct ");
    cat_num(buf, sizeof(buf), st.correct);
    cat_str(buf, sizeof(buf), " incorrect ");
    cat_num(buf, sizeof(buf), st.incorrect);
    cat_str(buf, sizeof(buf), " accuracy ");
    cat_num(buf, sizeof(buf), typing_accuracy_permille(&st) / 10);
    cat_str(buf, sizeof(buf), " wpm ");
    cat_num(buf, sizeof(buf), last_wpm);
    cat_str(buf, sizeof(buf), " history ");
    cat_num(buf, sizeof(buf), history_lines);
    gui_log(buf);
}

static void reset_text(void) {
    typing_init(&st);
    started = 0;
    last_wpm = 0;
    char buf[128];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "typing: ready level ");
    cat_num(buf, sizeof(buf), level + 1);
    cat_str(buf, sizeof(buf), " text ");
    cat_num(buf, sizeof(buf), text_index + 1);
    gui_log(buf);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    char title[96];
    title[0] = '\0';
    cat_str(title, sizeof(title),
            L("Typing Practice  level ", "タイピング練習  レベル "));
    cat_num(title, sizeof(title), level + 1);
    cat_str(title, sizeof(title), " / ");
    cat_num(title, sizeof(title), TYPING_LEVELS);
    gui_text_small(12, 8, title, th->accent,
                   (int32_t)th->window_bg);
    const char *text = typing_text(level, text_index);
    /* 課題文を 1 文字ずつ色分けして描く (等幅 13px)。 */
    int x = 24, y = 70;
    for (int i = 0; text[i] != '\0'; i++) {
        char ch[2] = {text[i], '\0'};
        uint32_t fg = th->dim;
        int32_t bg = (int32_t)th->window_bg;
        if (i < st.pos) {
            fg = 0x2E9E4F;
        } else if (i == st.pos && !st.done) {
            fg = th->text;
            bg = (int32_t)th->accent;
        }
        gui_text_aa((uint32_t)x, (uint32_t)y, ch, fg, bg, 22);
        x += 13;
        if (x > 760) {
            x = 24;
            y += 34;
        }
    }
    char line[192];
    line[0] = '\0';
    cat_str(line, sizeof(line), L("correct ", "正打 "));
    cat_num(line, sizeof(line), st.correct);
    cat_str(line, sizeof(line), L("  mistakes ", "  誤打 "));
    cat_num(line, sizeof(line), st.incorrect);
    cat_str(line, sizeof(line), L("  accuracy ", "  正打率 "));
    cat_num(line, sizeof(line), typing_accuracy_permille(&st) / 10);
    cat_str(line, sizeof(line), "%");
    if (st.done) {
        cat_str(line, sizeof(line), "  WPM ");
        cat_num(line, sizeof(line), last_wpm);
        cat_str(line, sizeof(line),
                L("  (Enter: next)", "  (Enter=次へ)"));
    }
    gui_text_aa(24, 220, line, th->text,
                (int32_t)th->window_bg, 24);
    /* 直近の履歴 (末尾 5 行)。 */
    int hy = 270;
    gui_text_small(24, (uint32_t)hy,
                   L("History (level correct mistakes wpm)",
                     "履歴 (レベル 正打 誤打 WPM)"),
                   th->dim, (int32_t)th->window_bg);
    hy += cell_h + 4;
    int shown = 0;
    const char *p = history;
    /* 末尾 5 行の開始位置を探す。 */
    int total = history_lines;
    int skip = total > 5 ? total - 5 : 0;
    while (*p != '\0' && shown < 5) {
        const char *e = p;
        while (*e != '\0' && *e != '\n') e++;
        if (skip > 0) {
            skip--;
        } else {
            char row[64];
            size_t n = (size_t)(e - p);
            if (n >= sizeof(row)) n = sizeof(row) - 1;
            g_memcpy(row, p, n);
            row[n] = '\0';
            gui_text_small(24, (uint32_t)hy, row, th->text,
                           (int32_t)th->window_bg);
            hy += cell_h + 2;
            shown++;
        }
        p = (*e == '\n') ? e + 1 : e;
    }
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - cell_h - 4),
                   L("Type the text. Tab: level, Enter: next text",
                     "課題文を入力。Tab=レベル、Enter=次の課題"),
                   th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (c == '\t') {
        level = (level + 1) % TYPING_LEVELS;
        text_index = 0;
        reset_text();
        return;
    }
    if (c == '\r' || c == '\n') {
        text_index = (text_index + 1) %
                     typing_text_count(level);
        reset_text();
        return;
    }
    if (st.done) {
        return;
    }
    if (!started && c >= 0x20 && c <= 0x7E) {
        started = 1;
        start_epoch = now_epoch();
    }
    int rc = typing_feed(&st, typing_text(level, text_index), c);
    if (rc >= 0 && st.done) {
        int elapsed = (int)(now_epoch() - start_epoch);
        if (elapsed < 1) elapsed = 1;
        last_wpm = typing_wpm(&st, elapsed);
        save_result();
    }
}

void app_main(void) {
    gui_log("typing: isolated app started");
    level = 0;
    text_index = 0;
    load_history();
    reset_text();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("typing: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
