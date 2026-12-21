/* PrismOS — ジェスチャー設定 (分離ゲスト)
 *
 * 110 本プログラム第 54 弾 (100/110)。右ボタンを
 * 押しながらなぞる方向パターン (上下左右) への
 * 操作割り当て。認識と実行はシェル側、設定の保存
 * もシェル側 (settings.txt) で、変更は管理者のみ。
 * 右クリックだけ (なぞらない) では従来どおり
 * メニューが開く。
 *
 * 操作: 上下=選択、左右=操作切替、a=パターン追加
 * (矢印キーで方向入力、Enter=確定)、d=削除、
 * x=既定に戻す。変更はその場で保存される。
 */
#include "guilib.h"
#include "../kernel/gestcore.h"
#include "../kernel/gestcore.c"

static gest_table table;
static int selected;
static int is_admin;
static int input_mode;
static char input_pat[GEST_PATTERN_MAX + 1];
static gui_a11y_io io;

static const char *action_name(int action) {
    switch (action) {
    case GEST_ACT_LAUNCHER:
        return L("Open launcher", "ランチャーを開く");
    case GEST_ACT_TERMINAL:
        return L("Terminal", "ターミナル");
    case GEST_ACT_FILES:
        return L("Files", "ファイル");
    case GEST_ACT_SETTINGS:
        return L("Settings", "設定");
    case GEST_ACT_BROWSER:
        return L("Browser", "ブラウザ");
    case GEST_ACT_NOTES:
        return L("Notes", "メモ");
    default:
        return L("(none)", "(なし)");
    }
}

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

static void log_state(const char *what) {
    char text[GEST_TEXT_CAP];
    gest_serialize(&table, text, sizeof(text));
    char b[384];
    b[0] = '\0';
    cat_str(b, sizeof(b), "gesture: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " binds ");
    cat_num(b, sizeof(b), table.count);
    cat_str(b, sizeof(b), " admin ");
    cat_num(b, sizeof(b), is_admin);
    cat_str(b, sizeof(b), " table ");
    cat_str(b, sizeof(b), text[0] != '\0' ? text : "none");
    if (selected >= 0 && selected < table.count) {
        cat_str(b, sizeof(b), " selected ");
        cat_str(b, sizeof(b), table.binds[selected].pattern);
        cat_str(b, sizeof(b), " action ");
        cat_num(b, sizeof(b), table.binds[selected].action);
    }
    gui_log(b);
}

static void load_table(void) {
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_A11Y_GET_GESTURE;
    if (gui_a11y(&io) == 0 &&
        gest_parse(io.gest_text, &table) >= 0) {
        is_admin = io.gest_is_admin ? 1 : 0;
    } else {
        gest_defaults(&table);
        is_admin = 0;
    }
    selected = table.count > 0 ? 0 : -1;
}

static void save_table(const char *what) {
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_A11Y_SET_GESTURE;
    gest_serialize(&table, io.gest_text,
                   sizeof(io.gest_text));
    if (gui_a11y(&io) != 0 ||
        io.gest_result != GUI_A11Y_GEST_OK) {
        gui_log("gesture: save refused");
        load_table();
        log_state("reloaded");
        return;
    }
    log_state(what);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8,
                   L("Gesture Settings", "ジェスチャー設定"),
                   th->accent, (int32_t)th->window_bg);
    gui_text_small(
        12, 36,
        L("Hold the right button and trace a direction pattern.",
          "右ボタンを押しながら方向をなぞると実行します。"),
        th->dim, (int32_t)th->window_bg);
    gui_text_small(
        12, 36 + cell_h + 4,
        L("A plain right click still opens the menu.",
          "なぞらない右クリックではメニューが開きます。"),
        th->dim, (int32_t)th->window_bg);
    int y = 36 + 2 * (cell_h + 4) + 16;
    for (int i = 0; i < table.count &&
                    y < (int)th->surf_h - 4 * cell_h; i++) {
        int sel = i == selected;
        if (sel) {
            gui_fill_round(8, (uint32_t)(y - 2), 764,
                           (uint32_t)(cell_h + 6), 5, th->card);
        }
        char line[224];
        line[0] = '\0';
        cat_str(line, sizeof(line), table.binds[i].pattern);
        cat_str(line, sizeof(line), "  ->  ");
        cat_str(line, sizeof(line),
                action_name(table.binds[i].action));
        gui_text_small(16, (uint32_t)y, line,
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        y += cell_h + 10;
    }
    if (input_mode) {
        char line[224];
        line[0] = '\0';
        cat_str(line, sizeof(line),
                L("Pattern (arrow keys): ",
                  "パターン (矢印キー): "));
        cat_str(line, sizeof(line), input_pat);
        cat_str(line, sizeof(line), "_");
        gui_text_aa(16,
                    (uint32_t)((int)th->surf_h - 3 * cell_h),
                    line, th->text, (int32_t)th->window_bg, 22);
    }
    if (!is_admin) {
        gui_text_small(
            12, (uint32_t)((int)th->surf_h - 2 * cell_h - 10),
            L("Changes need an admin account.",
              "変更には管理者アカウントが必要です。"),
            th->dim, (int32_t)th->window_bg);
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Up/Down select, Left/Right action, a add, d delete, x defaults",
          "上下=選択、左右=操作切替、a=追加、d=削除、x=既定"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (input_mode) {
        char dir = '\0';
        if (c == KEY_UP) dir = 'U';
        if (c == KEY_DOWN) dir = 'D';
        if (c == KEY_LEFT) dir = 'L';
        if (c == KEY_RIGHT) dir = 'R';
        if (dir != '\0') {
            size_t n = g_strlen(input_pat);
            if (n < GEST_PATTERN_MAX &&
                (n == 0 || input_pat[n - 1] != dir)) {
                input_pat[n] = dir;
                input_pat[n + 1] = '\0';
            }
            log_state("pattern-input");
            return;
        }
        if (c == '\r' || c == '\n') {
            input_mode = 0;
            if (gest_set(&table, input_pat,
                         GEST_ACT_LAUNCHER) == 0) {
                for (int i = 0; i < table.count; i++) {
                    if (g_strlen(table.binds[i].pattern) ==
                            g_strlen(input_pat) &&
                        table.binds[i].pattern[0] ==
                            input_pat[0]) {
                        selected = i;
                    }
                }
                save_table("added");
            } else {
                log_state("add-failed");
            }
            return;
        }
        if (c == 0x1B) {
            input_mode = 0;
            log_state("add-cancelled");
        }
        return;
    }
    if (c == KEY_DOWN) {
        if (selected + 1 < table.count) selected++;
        log_state("selected");
    } else if (c == KEY_UP) {
        if (selected > 0) selected--;
        log_state("selected");
    } else if ((c == KEY_RIGHT || c == KEY_LEFT) &&
               selected >= 0) {
        int a = table.binds[selected].action;
        a += c == KEY_RIGHT ? 1 : -1;
        if (a > GEST_ACT_MAX) a = 1;
        if (a < 1) a = GEST_ACT_MAX;
        table.binds[selected].action = a;
        save_table("action-changed");
    } else if (c == 'a' || c == 'A') {
        input_mode = 1;
        input_pat[0] = '\0';
        log_state("pattern-input");
    } else if (c == 'd' || c == 'D') {
        if (selected >= 0 &&
            gest_set(&table, table.binds[selected].pattern,
                     GEST_ACT_NONE) == 0) {
            if (selected >= table.count) {
                selected = table.count - 1;
            }
            save_table("deleted");
        }
    } else if (c == 'x' || c == 'X') {
        gest_defaults(&table);
        selected = table.count > 0 ? 0 : -1;
        save_table("defaults");
    }
}

void app_main(void) {
    gui_log("gesture: isolated app started");
    input_mode = 0;
    load_table();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("gesture: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
