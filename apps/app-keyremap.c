/* PrismOS — キーリマップ (分離ゲスト)
 *
 * 110 本プログラム第 53 弾 (95/110)。スキャンコード
 * 層の置き換え表をアクセシビリティ委譲で取得・設定
 * する。変更は管理者のみで、設定ファイルへ保存され
 * デスクトップ起動時に適用される。ログイン画面では
 * まだ効かない (デスクトップ開始後に効く) こと、
 * E0 拡張キー (右Ctrl・矢印等) と USB キーボードは
 * 対象外であることを画面に明記する。
 *
 * 操作: 1〜6=プリセット、0=初期化、上下=キー選択、
 * 左右=割り当て先を切替 (即保存)、クリックも可。
 */
#include "guilib.h"
#include "../kernel/remapcore.h"
#include "../kernel/remapcore.c"

static remap_pair pairs[REMAP_MAX_PAIRS];
static int pair_count;
static int is_admin;
static int last_result; /* GUI_A11Y_REMAP_* */
static int selected;    /* 対象キー一覧の位置 */

#define PRESET_Y 140
#define PRESET_ROW_H 21
#define KEY_Y 230
#define KEY_ROW_H 19
#define COL_X0 16
#define COL_X1 410
#define COL_W 386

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

static const char *key_name(int index) {
    return LANG_JA ? remap_key_name_ja(index)
                   : remap_key_name_en(index);
}

static const char *name_of_sc(uint8_t sc) {
    int i = remap_key_index(sc);
    return i >= 0 ? key_name(i) : "?";
}

static void log_state(const char *what) {
    char map[REMAP_TEXT_CAP];
    if (remap_serialize(pairs, pair_count, map,
                        sizeof(map)) < 0) {
        map[0] = '\0';
    }
    char b[320];
    b[0] = '\0';
    cat_str(b, sizeof(b), "keyremap: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " count ");
    cat_num(b, sizeof(b), pair_count);
    cat_str(b, sizeof(b), " admin ");
    cat_num(b, sizeof(b), is_admin);
    cat_str(b, sizeof(b), " result ");
    cat_num(b, sizeof(b), last_result);
    cat_str(b, sizeof(b), " map ");
    cat_str(b, sizeof(b), map[0] != '\0' ? map : "none");
    gui_log(b);
}

static void a11y_op(uint32_t op) {
    static gui_a11y_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = op;
    if (op == GUI_A11Y_SET_REMAP) {
        io.remap_count = (uint32_t)pair_count;
        for (int i = 0; i < pair_count; i++) {
            io.remap_from[i] = pairs[i].from;
            io.remap_to[i] = pairs[i].to;
        }
    }
    if (gui_a11y(&io) != 0) {
        last_result = GUI_A11Y_REMAP_ERR_INVALID;
        return;
    }
    last_result = (int)io.remap_result;
    is_admin = io.remap_is_admin != 0;
    /* 返ってきた表が現在の実表 (拒否時は変更前の表)。 */
    pair_count = io.remap_count <= REMAP_MAX_PAIRS
                     ? (int)io.remap_count
                     : 0;
    for (int i = 0; i < pair_count; i++) {
        pairs[i].from = io.remap_from[i];
        pairs[i].to = io.remap_to[i];
    }
}

static void apply_preset(int index) {
    int n = remap_preset_pairs(index, pairs,
                               REMAP_MAX_PAIRS);
    if (n < 0) {
        return;
    }
    pair_count = n;
    a11y_op(GUI_A11Y_SET_REMAP);
    log_state(last_result == GUI_A11Y_REMAP_OK
                  ? "saved"
                  : "refused");
}

static void reset_all(void) {
    a11y_op(GUI_A11Y_RESET_REMAP);
    log_state(last_result == GUI_A11Y_REMAP_OK
                  ? "saved"
                  : "refused");
}

/* 選択中のキーの割り当て先を一覧順に回す。自分自身に
 * 戻ると割り当てが消える。変更は即保存する。 */
static void cycle_target(int dir) {
    uint8_t from = remap_key_scancode(selected);
    uint8_t cur = remap_lookup(pairs, pair_count, from);
    int idx = remap_key_index(cur);
    if (idx < 0) {
        idx = selected;
    }
    int n = remap_key_count();
    idx = (idx + dir + n) % n;
    int next = remap_set(pairs, pair_count, from,
                         remap_key_scancode(idx));
    if (next < 0) {
        last_result = GUI_A11Y_REMAP_ERR_INVALID;
        log_state("refused");
        return;
    }
    pair_count = next;
    a11y_op(GUI_A11Y_SET_REMAP);
    log_state(last_result == GUI_A11Y_REMAP_OK
                  ? "saved"
                  : "refused");
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Key Remap", "キーリマップ"),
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
    if (last_result == GUI_A11Y_REMAP_OK) {
        cat_str(status, sizeof(status),
                L("Saved.", "保存済み。"));
    } else if (last_result == GUI_A11Y_REMAP_ERR_ADMIN) {
        cat_str(status, sizeof(status),
                L("Refused: not admin.",
                  "拒否: 管理者ではありません。"));
    } else if (last_result == GUI_A11Y_REMAP_ERR_SAVE) {
        cat_str(status, sizeof(status),
                L("Could not save.", "保存できませんでした。"));
    } else {
        cat_str(status, sizeof(status),
                L("Invalid mapping.", "不正な割り当てです。"));
    }
    gui_text_small(12, 34, status, th->dim,
                   (int32_t)th->window_bg);
    /* 現在の割り当て。 */
    gui_fill_round(8, 58, 780, 52, 8, th->card);
    gui_text_small(20, 66,
                   L("Current assignments",
                     "現在の割り当て"),
                   th->text, (int32_t)th->card);
    if (pair_count == 0) {
        gui_text_small(20, 88,
                       L("None (every key is itself).",
                         "なし (全キーが本来の割り当て)。"),
                       th->dim, (int32_t)th->card);
    } else {
        int x = 20;
        int y = 88;
        for (int i = 0; i < pair_count; i++) {
            char line[96];
            line[0] = '\0';
            cat_str(line, sizeof(line),
                    name_of_sc(pairs[i].from));
            cat_str(line, sizeof(line), " -> ");
            cat_str(line, sizeof(line),
                    name_of_sc(pairs[i].to));
            gui_text_small((uint32_t)x, (uint32_t)y, line,
                           th->accent, (int32_t)th->card);
            x += 260;
            if (x > 560) {
                x = 20;
                y += cell_h;
            }
        }
    }
    /* プリセット (2 列)。 */
    gui_text_small(12, PRESET_Y - 22,
                   L("Presets (keys 1-6, 0 = reset)",
                     "プリセット (1〜6、0=初期化)"),
                   th->text, (int32_t)th->window_bg);
    for (int i = 0; i < remap_preset_count(); i++) {
        int x = (i % 2 == 0) ? COL_X0 : COL_X1;
        int y = PRESET_Y + (i / 2) * PRESET_ROW_H;
        gui_fill_round((uint32_t)x, (uint32_t)y, COL_W,
                       PRESET_ROW_H - 4, 6, th->card);
        char line[128];
        line[0] = '\0';
        cat_num(line, sizeof(line), i + 1);
        cat_str(line, sizeof(line), ". ");
        cat_str(line, sizeof(line),
                LANG_JA ? remap_preset_name_ja(i)
                        : remap_preset_name_en(i));
        gui_text_small((uint32_t)(x + 10),
                       (uint32_t)(y + 3), line, th->text,
                       (int32_t)th->card);
    }
    /* 対象キー一覧 (2 列)。 */
    gui_text_small(12, KEY_Y - 22,
                   L("Keys (Up/Down select, Left/Right change target)",
                     "キー一覧 (上下=選択、左右=割り当て先)"),
                   th->text, (int32_t)th->window_bg);
    int rows = (remap_key_count() + 1) / 2;
    for (int i = 0; i < remap_key_count(); i++) {
        int x = i < rows ? COL_X0 : COL_X1;
        int y = KEY_Y + (i % rows) * KEY_ROW_H;
        uint8_t from = remap_key_scancode(i);
        uint8_t to = remap_lookup(pairs, pair_count, from);
        if (i == selected) {
            gui_fill_round((uint32_t)x, (uint32_t)y, COL_W,
                           KEY_ROW_H - 4, 6, th->accent);
        } else {
            gui_fill_round((uint32_t)x, (uint32_t)y, COL_W,
                           KEY_ROW_H - 4, 6, th->card);
        }
        char line[128];
        line[0] = '\0';
        cat_str(line, sizeof(line), key_name(i));
        cat_str(line, sizeof(line), " -> ");
        cat_str(line, sizeof(line),
                to == from
                    ? L("(itself)", "(本来のキー)")
                    : name_of_sc(to));
        gui_text_small((uint32_t)(x + 10),
                       (uint32_t)(y + 3), line,
                       i == selected ? th->window_bg
                                     : th->text,
                       (int32_t)(i == selected
                                     ? th->accent
                                     : th->card));
    }
    int note_y = KEY_Y + rows * KEY_ROW_H + 8;
    gui_text_small(
        12, (uint32_t)note_y,
        L("Applies after login, on the desktop and in apps. "
          "Not on the login screen.",
          "ログイン後、デスクトップとアプリで効きます。"
          "ログイン画面では効きません。"),
        th->dim, (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)(note_y + 18),
        L("Extended keys (right Ctrl, arrows) and USB "
          "keyboards are not remapped.",
          "拡張キー (右Ctrl・矢印等) と USB キーボードは"
          "対象外です。"),
        th->dim, (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("1-6 preset, 0 reset, Up/Down select, "
          "Left/Right change, Esc back",
          "1〜6=プリセット、0=初期化、上下=選択、"
          "左右=変更、Esc=戻る"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (c >= '1' && c <= '6') {
        apply_preset(c - '1');
    } else if (c == '0') {
        reset_all();
    } else if (c == KEY_DOWN) {
        if (selected + 1 < remap_key_count()) {
            selected++;
        }
        log_state("selected");
    } else if (c == KEY_UP) {
        if (selected > 0) {
            selected--;
        }
        log_state("selected");
    } else if (c == KEY_RIGHT) {
        cycle_target(1);
    } else if (c == KEY_LEFT) {
        cycle_target(-1);
    }
}

static void on_click(int mx, int my) {
    for (int i = 0; i < remap_preset_count(); i++) {
        int x = (i % 2 == 0) ? COL_X0 : COL_X1;
        int y = PRESET_Y + (i / 2) * PRESET_ROW_H;
        if (mx >= x && mx < x + COL_W && my >= y &&
            my < y + PRESET_ROW_H - 4) {
            apply_preset(i);
            return;
        }
    }
    int rows = (remap_key_count() + 1) / 2;
    for (int i = 0; i < remap_key_count(); i++) {
        int x = i < rows ? COL_X0 : COL_X1;
        int y = KEY_Y + (i % rows) * KEY_ROW_H;
        if (mx >= x && mx < x + COL_W && my >= y &&
            my < y + KEY_ROW_H - 4) {
            if (selected == i) {
                cycle_target(1);
            } else {
                selected = i;
                log_state("selected");
            }
            return;
        }
    }
}

void app_main(void) {
    gui_log("keyremap: isolated app started");
    pair_count = 0;
    selected = 0;
    last_result = GUI_A11Y_REMAP_OK;
    a11y_op(GUI_A11Y_GET_REMAP);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("keyremap: faulting now (on purpose)");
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
