/* PrismOS — ポインター支援 (分離ゲスト)
 *
 * 110 本プログラム第 53 弾 (97/110)。カーソル速度・
 * 加速度・滞留クリック・カーソル拡大をアクセシビ
 * リティ委譲で取得・設定する。変更は管理者のみで、
 * 即時適用され設定ファイルへ保存される (次回起動
 * 時にもデスクトップ開始時に適用)。ログイン画面
 * ではまだ効かないことを画面に明記する。
 *
 * 操作: 上下=項目選択、左右=変更、+/-=速度、
 * a=加速度、d=滞留時間、c=カーソル大きさ、
 * 0=既定に戻す、クリックも可。テストボタンは
 * 滞留クリックの確認用 (カーソルを乗せて静止
 * すると、押さなくても数が増える)。
 */
#include "guilib.h"
#include "../kernel/ptrassistcore.h"
#include "../kernel/ptrassistcore.c"

static int cur_speed;
static int cur_accel;
static int cur_dwell;
static int cur_cursor;
static int is_admin;
static int last_result; /* GUI_A11Y_PTR_* */
static int selected;    /* 0=速度 1=加速度 2=滞留 3=大きさ */
static int test_count;

#define ROW_Y 64
#define ROW_H 36
#define ROW_X 16
#define ROW_W 764
#define BTN_MINUS_X 556
#define BTN_PLUS_X 636
#define BTN_W 68
#define TEST_X 16
#define TEST_Y 252
#define TEST_W 380
#define TEST_H 92

static const int dwell_steps[6] = {0, 500, 1000, 1500,
                                   2000, 3000};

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
    char b[256];
    b[0] = '\0';
    cat_str(b, sizeof(b), "pointer: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " speed ");
    cat_num(b, sizeof(b), cur_speed);
    cat_str(b, sizeof(b), " accel ");
    cat_num(b, sizeof(b), cur_accel);
    cat_str(b, sizeof(b), " dwell ");
    cat_num(b, sizeof(b), cur_dwell);
    cat_str(b, sizeof(b), " cursor ");
    cat_num(b, sizeof(b), cur_cursor);
    cat_str(b, sizeof(b), " admin ");
    cat_num(b, sizeof(b), is_admin);
    cat_str(b, sizeof(b), " result ");
    cat_num(b, sizeof(b), last_result);
    gui_log(b);
}

static void a11y_op(uint32_t op) {
    static gui_a11y_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = op;
    if (op == GUI_A11Y_SET_POINTER) {
        io.ptr_speed = (uint32_t)cur_speed;
        io.ptr_accel = (uint32_t)cur_accel;
        io.ptr_dwell_ms = (uint32_t)cur_dwell;
        io.ptr_cursor_size = (uint32_t)cur_cursor;
    }
    if (gui_a11y(&io) != 0) {
        last_result = GUI_A11Y_PTR_ERR_INVALID;
        return;
    }
    last_result = (int)io.ptr_result;
    is_admin = io.ptr_is_admin != 0;
    /* 返ってきた値が現在の実値 (拒否時は変更前の値)。 */
    cur_speed = (int)io.ptr_speed;
    cur_accel = (int)io.ptr_accel;
    cur_dwell = (int)io.ptr_dwell_ms;
    cur_cursor = (int)io.ptr_cursor_size;
}

static void save(void) {
    if (!ptr_settings_valid(cur_speed, cur_accel,
                            cur_dwell, cur_cursor)) {
        last_result = GUI_A11Y_PTR_ERR_INVALID;
        a11y_op(GUI_A11Y_GET_POINTER);
        last_result = GUI_A11Y_PTR_ERR_INVALID;
        log_state("refused");
        return;
    }
    a11y_op(GUI_A11Y_SET_POINTER);
    log_state(last_result == GUI_A11Y_PTR_OK ? "ui saved"
                                             : "refused");
}

static void adjust(int row, int dir) {
    if (row == 0) {
        cur_speed = ptr_clamp_speed(cur_speed + dir * 25);
    } else if (row == 1) {
        cur_accel = cur_accel ? 0 : 1;
    } else if (row == 2) {
        int idx = 0;
        for (int i = 0; i < 6; i++) {
            if (dwell_steps[i] == cur_dwell) {
                idx = i;
            }
        }
        idx = (idx + dir + 6) % 6;
        cur_dwell = dwell_steps[idx];
    } else {
        cur_cursor = ptr_clamp_cursor(cur_cursor + dir);
    }
    save();
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8,
                   L("Pointer Assist", "ポインター支援"),
                   th->accent, (int32_t)th->window_bg);
    char status[256];
    status[0] = '\0';
    cat_str(status, sizeof(status),
            is_admin
                ? L("Admin: changes apply at once and are saved.",
                    "管理者: 変更は即時適用され保存されます。")
                : L("Admin only: you can view, not change.",
                    "管理者のみ変更できます (閲覧のみ)。"));
    cat_str(status, sizeof(status), "  ");
    if (last_result == GUI_A11Y_PTR_OK) {
        cat_str(status, sizeof(status),
                L("Saved.", "保存済み。"));
    } else if (last_result == GUI_A11Y_PTR_ERR_ADMIN) {
        cat_str(status, sizeof(status),
                L("Refused: not admin.",
                  "拒否: 管理者ではありません。"));
    } else if (last_result == GUI_A11Y_PTR_ERR_SAVE) {
        cat_str(status, sizeof(status),
                L("Could not save.", "保存できませんでした。"));
    } else {
        cat_str(status, sizeof(status),
                L("Invalid value.", "不正な値です。"));
    }
    gui_text_small(12, 34, status, th->dim,
                   (int32_t)th->window_bg);

    const char *labels[4] = {
        L("Cursor speed (25-400%)",
          "カーソル速度 (25-400%)"),
        L("Pointer acceleration",
          "ポインター加速度"),
        L("Dwell click (0=off, 500-3000 ms)",
          "滞留クリック (0=無効、500-3000 ms)"),
        L("Cursor size (1-3)", "カーソル大きさ (1-3)"),
    };
    for (int i = 0; i < 4; i++) {
        int y = ROW_Y + i * ROW_H;
        uint32_t bg = i == selected ? th->accent : th->card;
        uint32_t fg = i == selected ? th->window_bg
                                    : th->text;
        gui_fill_round(ROW_X, (uint32_t)y, ROW_W,
                       ROW_H - 6, 8, bg);
        gui_text_small(ROW_X + 12, (uint32_t)(y + 7),
                       labels[i], fg, (int32_t)bg);
        char val[64];
        val[0] = '\0';
        if (i == 0) {
            cat_num(val, sizeof(val), cur_speed);
            cat_str(val, sizeof(val), "%");
        } else if (i == 1) {
            cat_str(val, sizeof(val),
                    cur_accel ? L("On", "有効")
                              : L("Off", "無効"));
        } else if (i == 2) {
            if (cur_dwell == 0) {
                cat_str(val, sizeof(val),
                        L("Off", "無効"));
            } else {
                cat_num(val, sizeof(val), cur_dwell);
                cat_str(val, sizeof(val), " ms");
            }
        } else {
            cat_num(val, sizeof(val), cur_cursor);
        }
        gui_text_small(430, (uint32_t)(y + 7), val, fg,
                       (int32_t)bg);
        gui_fill_round(BTN_MINUS_X, (uint32_t)(y + 3),
                       BTN_W, ROW_H - 12, 6, th->window_bg);
        gui_text_small(BTN_MINUS_X + 28,
                       (uint32_t)(y + 7), "-", th->text,
                       (int32_t)th->window_bg);
        gui_fill_round(BTN_PLUS_X, (uint32_t)(y + 3),
                       BTN_W, ROW_H - 12, 6, th->window_bg);
        gui_text_small(BTN_PLUS_X + 28, (uint32_t)(y + 7),
                       "+", th->text,
                       (int32_t)th->window_bg);
    }

    /* 滞留クリックのテストボタン。 */
    gui_text_small(12, TEST_Y - 22,
                   L("Dwell test: rest the cursor on the "
                     "button without pressing.",
                     "滞留テスト: ボタンの上でカーソルを"
                     "静止させてください (押さない)。"),
                   th->text, (int32_t)th->window_bg);
    gui_fill_round(TEST_X, TEST_Y, TEST_W, TEST_H, 10,
                   th->card);
    gui_stroke_round(TEST_X, TEST_Y, TEST_W, TEST_H, 10,
                     th->accent);
    char tline[128];
    tline[0] = '\0';
    cat_str(tline, sizeof(tline),
            L("Test button - clicks: ",
              "テストボタン - クリック数: "));
    cat_num(tline, sizeof(tline), test_count);
    gui_text_small(TEST_X + 16, TEST_Y + 16, tline,
                   th->text, (int32_t)th->card);
    gui_text_small(
        TEST_X + 16, TEST_Y + 16 + (uint32_t)cell_h,
        cur_dwell > 0
            ? L("Dwell click is on: staying still clicks "
                "once. Move away to re-arm.",
                "滞留クリック有効: 静止で1回クリック。"
                "大きく動くと再び有効になります。")
            : L("Dwell click is off. Press d to enable.",
                "滞留クリック無効。d キーで有効化。"),
        th->dim, (int32_t)th->card);

    int note_y = TEST_Y + TEST_H + 16;
    gui_text_small(
        12, (uint32_t)note_y,
        L("Acceleration: slow moves stay precise, fast "
          "moves go up to 2.5x further.",
          "加速度: ゆっくりした動きは正確なまま、速い"
          "動きは最大2.5倍進みます。"),
        th->dim, (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)(note_y + 18),
        L("Applies after login, on the desktop and in "
          "apps. Not on the login screen.",
          "ログイン後、デスクトップとアプリで効きます。"
          "ログイン画面では効きません。"),
        th->dim, (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)(note_y + 36),
        L("Dwell click does not fire while a button is "
          "held or while dragging.",
          "ボタン押下中・ドラッグ中は滞留クリックは"
          "発火しません。"),
        th->dim, (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Up/Down select, Left/Right change, +/- speed, "
          "a accel, d dwell, c cursor, 0 reset, Esc back",
          "上下=選択、左右=変更、+/-=速度、a=加速度、"
          "d=滞留、c=大きさ、0=既定、Esc=戻る"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (c == KEY_DOWN) {
        if (selected < 3) {
            selected++;
        }
    } else if (c == KEY_UP) {
        if (selected > 0) {
            selected--;
        }
    } else if (c == KEY_RIGHT) {
        adjust(selected, 1);
    } else if (c == KEY_LEFT) {
        adjust(selected, -1);
    } else if (c == '+' || c == '=') {
        adjust(0, 1);
    } else if (c == '-') {
        adjust(0, -1);
    } else if (c == 'a') {
        adjust(1, 1);
    } else if (c == 'd') {
        adjust(2, 1);
    } else if (c == 'c') {
        cur_cursor = cur_cursor >= 3 ? 1 : cur_cursor + 1;
        save();
    } else if (c == '0') {
        cur_speed = PTR_SPEED_DEFAULT;
        cur_accel = 0;
        cur_dwell = 0;
        cur_cursor = 1;
        save();
    }
}

static void on_click(int mx, int my) {
    if (mx >= TEST_X && mx < TEST_X + TEST_W &&
        my >= TEST_Y && my < TEST_Y + TEST_H) {
        test_count++;
        char b[96];
        b[0] = '\0';
        cat_str(b, sizeof(b), "pointer: test button count ");
        cat_num(b, sizeof(b), test_count);
        gui_log(b);
        return;
    }
    for (int i = 0; i < 4; i++) {
        int y = ROW_Y + i * ROW_H;
        if (my < y || my >= y + ROW_H - 6) {
            continue;
        }
        if (mx >= BTN_MINUS_X &&
            mx < BTN_MINUS_X + BTN_W) {
            selected = i;
            adjust(i, -1);
            return;
        }
        if (mx >= BTN_PLUS_X && mx < BTN_PLUS_X + BTN_W) {
            selected = i;
            adjust(i, 1);
            return;
        }
        if (mx >= ROW_X && mx < ROW_X + ROW_W) {
            selected = i;
            return;
        }
    }
}

void app_main(void) {
    gui_log("pointer: isolated app started");
    cur_speed = PTR_SPEED_DEFAULT;
    cur_accel = 0;
    cur_dwell = 0;
    cur_cursor = 1;
    selected = 0;
    test_count = 0;
    last_result = GUI_A11Y_PTR_OK;
    a11y_op(GUI_A11Y_GET_POINTER);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("pointer: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        } else if (ev.type == GUI_EV_CLICK) {
            gui_theme_refresh();
            on_click(g_theme.mouse_x, g_theme.mouse_y);
        }
        draw();
    }
}
