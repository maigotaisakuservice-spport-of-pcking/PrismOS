/* PrismOS — プログラミング学習環境 (分離ゲスト)
 *
 * 110 本プログラム第 51 弾 (89/110)。段階式レッスンと
 * 学習用簡易言語のインタプリタ (自前実装)。言語は
 * let / print / if-else-end / repeat-end と整数演算のみ。
 *
 * 操作: コード入力、矢印=カーソル、F6=実行して判定、
 * Tab=次のレッスン。進捗は proglearn.txt に保存する。
 */
#include "guilib.h"
#include "../kernel/progcore.h"
#include "../kernel/progcore.c"

#define CODE_MAX 1024

static int lesson;
static int cleared[PROG_LESSONS];
static char code[CODE_MAX];
static int cursor;
static char output[PROG_OUT_MAX];
static char errbuf[128];
static int last_ok; /* -1 未実行 0 不正解 1 正解 */

static void cat_str(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}

static int cleared_count(void) {
    int n = 0;
    for (int i = 0; i < PROG_LESSONS; i++) {
        if (cleared[i]) n++;
    }
    return n;
}

static void load_progress(void) {
    char buf[64];
    for (int i = 0; i < PROG_LESSONS; i++) cleared[i] = 0;
    long n = gui_file_read("proglearn.txt", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        for (int i = 0; i < PROG_LESSONS && buf[i] != '\0'; i++) {
            cleared[i] = buf[i] == '1';
        }
    }
}

static void save_progress(void) {
    char buf[PROG_LESSONS + 2];
    for (int i = 0; i < PROG_LESSONS; i++) {
        buf[i] = cleared[i] ? '1' : '0';
    }
    buf[PROG_LESSONS] = '\n';
    buf[PROG_LESSONS + 1] = '\0';
    (void)gui_file_write("proglearn.txt", buf, g_strlen(buf));
}

static void load_lesson(void) {
    const prog_lesson *l = prog_lesson_get(lesson);
    size_t n = g_strlen(l->starter);
    if (n >= CODE_MAX) n = CODE_MAX - 1;
    g_memcpy(code, l->starter, n);
    code[n] = '\0';
    cursor = (int)n;
    output[0] = '\0';
    errbuf[0] = '\0';
    last_ok = -1;
    char buf[160];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "proglearn: ready lesson ");
    cat_num(buf, sizeof(buf), lesson + 1);
    cat_str(buf, sizeof(buf), " ");
    cat_str(buf, sizeof(buf), l->title_en);
    cat_str(buf, sizeof(buf), " cleared ");
    cat_num(buf, sizeof(buf), cleared_count());
    gui_log(buf);
}

static void run_code(void) {
    int rc = prog_run(code, output, sizeof(output),
                      errbuf, sizeof(errbuf));
    const prog_lesson *l = prog_lesson_get(lesson);
    last_ok = (rc == 0 &&
               prog_output_matches(output, l->expected))
                  ? 1
                  : 0;
    if (last_ok && !cleared[lesson]) {
        cleared[lesson] = 1;
        save_progress();
    }
    char buf[256];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "proglearn: run lesson ");
    cat_num(buf, sizeof(buf), lesson + 1);
    cat_str(buf, sizeof(buf), last_ok ? " correct" : " wrong");
    cat_str(buf, sizeof(buf), " output ");
    /* 出力の改行は / に替えて 1 行で記録する。 */
    size_t p = g_strlen(buf);
    for (int i = 0; output[i] != '\0' && p + 1 < sizeof(buf); i++) {
        buf[p++] = output[i] == '\n' ? '/' : output[i];
    }
    buf[p] = '\0';
    if (rc != 0) {
        cat_str(buf, sizeof(buf), " error ");
        cat_str(buf, sizeof(buf), errbuf);
    }
    cat_str(buf, sizeof(buf), " cleared ");
    cat_num(buf, sizeof(buf), cleared_count());
    gui_log(buf);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    const prog_lesson *l = prog_lesson_get(lesson);
    char title[192];
    title[0] = '\0';
    cat_str(title, sizeof(title),
            L("Programming Lessons  ", "プログラミング学習  "));
    cat_num(title, sizeof(title), lesson + 1);
    cat_str(title, sizeof(title), "/");
    cat_num(title, sizeof(title), PROG_LESSONS);
    cat_str(title, sizeof(title), "  ");
    cat_str(title, sizeof(title),
            LANG_JA ? l->title_ja : l->title_en);
    if (cleared[lesson]) {
        cat_str(title, sizeof(title), L("  [cleared]", "  [クリア済]"));
    }
    gui_text_small(12, 8, title, th->accent,
                   (int32_t)th->window_bg);
    gui_text_small(12, 8 + cell_h + 4,
                   LANG_JA ? l->goal_ja : l->goal_en, th->text,
                   (int32_t)th->window_bg);
    /* コード欄。 */
    int code_y = 8 + 2 * (cell_h + 6);
    gui_fill_round(12, (uint32_t)code_y, 760, 240, 6, th->card);
    int x = 24, y = code_y + 10;
    for (int i = 0;; i++) {
        if (i == cursor) {
            gui_fill((uint32_t)x, (uint32_t)y, 8, 18, th->accent);
        }
        if (code[i] == '\0') break;
        if (code[i] == '\n') {
            x = 24;
            y += 22;
            continue;
        }
        char ch[2] = {code[i], '\0'};
        gui_text_aa((uint32_t)x, (uint32_t)y, ch, th->text,
                    (int32_t)th->card, 18);
        x += 10;
        if (x > 740) {
            x = 24;
            y += 22;
        }
    }
    /* 出力欄。 */
    int out_y = code_y + 252;
    gui_text_small(12, (uint32_t)out_y, L("Output", "出力"),
                   th->dim, (int32_t)th->window_bg);
    int oy = out_y + cell_h + 2;
    const char *p = output;
    while (*p != '\0' && oy < (int)th->surf_h - 2 * cell_h - 16) {
        const char *e = p;
        while (*e != '\0' && *e != '\n') e++;
        char row[96];
        size_t n = (size_t)(e - p);
        if (n >= sizeof(row)) n = sizeof(row) - 1;
        g_memcpy(row, p, n);
        row[n] = '\0';
        gui_text_small(24, (uint32_t)oy, row, th->text,
                       (int32_t)th->window_bg);
        oy += cell_h + 2;
        p = (*e == '\n') ? e + 1 : e;
    }
    if (errbuf[0] != '\0') {
        gui_text_small(24, (uint32_t)oy, errbuf, 0xD00000,
                       (int32_t)th->window_bg);
        oy += cell_h + 2;
    }
    if (last_ok >= 0) {
        gui_text_aa(400, (uint32_t)out_y,
                    last_ok ? L("Correct!", "正解!")
                            : L("Not yet - check the goal",
                                "まだです。目標を確認しよう"),
                    last_ok ? 0x2E9E4F : 0xD00000,
                    (int32_t)th->window_bg, 22);
    }
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - cell_h - 4),
                   L("F6 run/check, Tab next lesson. Language: let/print/if/repeat, integers",
                     "F6=実行・判定、Tab=次のレッスン。言語: let/print/if/repeat、整数のみ"),
                   th->dim, (int32_t)th->window_bg);
}

static void insert_char(int c) {
    int n = (int)g_strlen(code);
    if (n + 1 >= CODE_MAX) return;
    for (int i = n; i > cursor; i--) {
        code[i] = code[i - 1];
    }
    code[cursor++] = (char)c;
    code[n + 1] = '\0';
}

static void on_key(int c) {
    int n = (int)g_strlen(code);
    if (c == KEY_F6) {
        run_code();
    } else if (c == '\t') {
        lesson = (lesson + 1) % PROG_LESSONS;
        load_lesson();
    } else if (c == KEY_LEFT) {
        if (cursor > 0) cursor--;
    } else if (c == KEY_RIGHT) {
        if (cursor < n) cursor++;
    } else if (c == KEY_UP || c == KEY_DOWN) {
        /* 同じ列の前後の行へ。 */
        int col = 0;
        for (int i = cursor - 1; i >= 0 && code[i] != '\n'; i--) {
            col++;
        }
        if (c == KEY_UP) {
            int i = cursor - col - 1;
            if (i < 0) return;
            int start = i;
            while (start > 0 && code[start - 1] != '\n') start--;
            int len = i - start;
            cursor = start + (col < len ? col : len);
        } else {
            int i = cursor;
            while (i < n && code[i] != '\n') i++;
            if (i >= n) return;
            int start = i + 1;
            int len = 0;
            while (start + len < n && code[start + len] != '\n') {
                len++;
            }
            cursor = start + (col < len ? col : len);
        }
    } else if (c == 0x08 || c == 0x7F) {
        if (cursor > 0) {
            for (int i = cursor - 1; i < n; i++) {
                code[i] = code[i + 1];
            }
            cursor--;
        }
    } else if (c == '\r' || c == '\n') {
        insert_char('\n');
    } else if (c >= 0x20 && c <= 0x7E) {
        insert_char(c);
    }
}

void app_main(void) {
    gui_log("proglearn: isolated app started");
    lesson = 0;
    load_progress();
    load_lesson();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("proglearn: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
