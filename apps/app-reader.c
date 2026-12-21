/* PrismOS — スクリーンリーダー (分離ゲスト)
 *
 * 110 本プログラム第 52 弾 (91/110)。画面要素 (この
 * アプリの操作項目とテキストファイル) を一覧し、
 * フォーカス移動のたびに大きな文字で表示して、
 * シェルのナレーターキャプションへも送る。
 * 音声合成エンジンは無いため、音声での読み上げは
 * できない (画面に明記)。速度は自動送りの間隔。
 *
 * 操作: 上下=要素移動、Space=アナウンス、+/-=速度、
 * a=自動送り、n=ナレーター切替、r=再読込。
 */
#include "guilib.h"
#include "../kernel/readcore.h"
#include "../kernel/readcore.c"

static read_state st;
static int narrator_on;
static int ticks;

static void cat_str(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) buf[p++] = *s++;
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}

static void a11y(uint32_t op, const char *text) {
    static gui_a11y_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = op;
    if (text != NULL) {
        size_t i = 0;
        while (text[i] != '\0' && i + 1 < sizeof(io.text)) {
            io.text[i] = text[i];
            i++;
        }
        io.text[i] = '\0';
    }
    if (gui_a11y(&io) == 0) {
        narrator_on = io.narrator != 0;
    }
}

static void announce(const char *what) {
    char text[160];
    read_announce(&st, text, sizeof(text));
    a11y(GUI_A11Y_SAY, text);
    char buf[256];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "reader: ");
    cat_str(buf, sizeof(buf), what);
    cat_str(buf, sizeof(buf), " focus ");
    cat_num(buf, sizeof(buf), st.focus + 1);
    cat_str(buf, sizeof(buf), "/");
    cat_num(buf, sizeof(buf), st.count);
    cat_str(buf, sizeof(buf), " rate ");
    cat_num(buf, sizeof(buf), st.rate);
    cat_str(buf, sizeof(buf), " narrator ");
    cat_num(buf, sizeof(buf), narrator_on);
    cat_str(buf, sizeof(buf), " text ");
    cat_str(buf, sizeof(buf), text);
    gui_log(buf);
}

static void load_elements(void) {
    int rate = st.rate;
    read_init(&st);
    st.rate = rate;
    read_add(&st, L("Move to previous element",
                    "前の要素へ移動"), "control");
    read_add(&st, L("Move to next element",
                    "次の要素へ移動"), "control");
    read_add(&st, L("Announce current element",
                    "現在の要素をアナウンス"), "control");
    read_add(&st, L("Toggle narrator caption",
                    "ナレーター表示の切替"), "control");
    for (int i = 0; i < READ_MAX; i++) {
        gui_file_ent ent;
        if (gui_file_list(".txt", (uint32_t)i, &ent) != 0) {
            break;
        }
        if (read_add(&st, ent.name, "text file") < 0) break;
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Screen Reader",
                            "スクリーンリーダー"),
                   th->accent, (int32_t)th->window_bg);
    char text[160];
    read_announce(&st, text, sizeof(text));
    gui_fill_round(8, 36, 780, 64, 8, th->card);
    gui_text_aa(20, 52, text, th->text,
                (int32_t)th->card, 30);
    int y = 116;
    for (int i = 0; i < st.count &&
                    y < (int)th->surf_h - 4 * cell_h; i++) {
        char line[128];
        line[0] = '\0';
        cat_str(line, sizeof(line),
                i == st.focus ? "> " : "  ");
        cat_str(line, sizeof(line), st.items[i].name);
        cat_str(line, sizeof(line), " (");
        cat_str(line, sizeof(line), st.items[i].kind);
        cat_str(line, sizeof(line), ")");
        gui_text_small(16, (uint32_t)y, line,
                       i == st.focus ? th->text : th->dim,
                       (int32_t)th->window_bg);
        y += cell_h + 4;
    }
    char status[160];
    status[0] = '\0';
    cat_str(status, sizeof(status),
            L("Rate ", "速度 "));
    cat_num(status, sizeof(status), st.rate);
    cat_str(status, sizeof(status),
            L("  Auto ", "  自動送り "));
    cat_str(status, sizeof(status),
            st.auto_advance ? L("on", "入")
                            : L("off", "切"));
    cat_str(status, sizeof(status),
            L("  Narrator caption ", "  ナレーター "));
    cat_str(status, sizeof(status),
            narrator_on ? L("on", "入") : L("off", "切"));
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - 2 * cell_h - 6),
                   status, th->dim,
                   (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Up/Down move, Space announce, +/- rate, a auto, n narrator. No speech synthesis: caption only.",
          "上下=移動、Space=アナウンス、+/-=速度、a=自動送り、n=ナレーター。音声合成は無く表示のみ。"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (c == KEY_DOWN) {
        read_move(&st, 1);
        announce("moved");
    } else if (c == KEY_UP) {
        read_move(&st, -1);
        announce("moved");
    } else if (c == ' ') {
        announce("announced");
    } else if (c == '+' || c == '=') {
        read_set_rate(&st, st.rate + 1);
        announce("rate");
    } else if (c == '-') {
        read_set_rate(&st, st.rate - 1);
        announce("rate");
    } else if (c == 'a' || c == 'A') {
        st.auto_advance = !st.auto_advance;
        ticks = 0;
        announce("auto");
    } else if (c == 'n' || c == 'N') {
        a11y(GUI_A11Y_TOGGLE_NARRATOR, NULL);
        announce("narrator");
    } else if (c == 'r' || c == 'R') {
        load_elements();
        announce("reloaded");
    }
}

void app_main(void) {
    gui_log("reader: isolated app started");
    read_init(&st);
    load_elements();
    a11y(GUI_A11Y_GET, NULL);
    announce("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            if (st.auto_advance &&
                ++ticks >= read_auto_interval(&st)) {
                ticks = 0;
                read_move(&st, 1);
                announce("auto-moved");
                draw();
            }
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("reader: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
