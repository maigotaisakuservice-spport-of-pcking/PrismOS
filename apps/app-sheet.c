/* PrismOS — 表計算アプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_sheet / SHEET のキー・
 * クリック処理) と同じ表示と操作を、自分のアドレス空間で
 * 動くゲストとして実装し直したもの。純粋ロジックは
 * shell/sheet.c をカーネルとホストテストと共有のままゲスト
 * にも組み込む。保存先は内蔵版と同じ sheet.csv で、読み書き
 * は GUI_FILE_READ / GUI_FILE_WRITE で行う (ターンをまたいで
 * ファイルを開いたままにはしない)。入力は内蔵版と同じく
 * ASCII のみ (IME は通らない)。
 *
 * 内蔵版との差: なし (描画は同じ寸法・同じ文言。ツールバー
 * ボタンのホバーはテーマ取得時点のマウス位置で判定する、
 * 他の分離アプリと同じ方式)。
 */
#include "guilib.h"

#include "../shell/sheet.h"
#include "../shell/sheet.c"

/* 内蔵版の描画寸法 (kernel/desktop.c と同じ値)。 */
#define GUTTER 40
#define COL_W 94
#define ROW_H 16
#define VIEW_COLS 10
#define VIEW_ROWS 20
#define HDR_Y(y0) ((y0) + cell_h() + 8)
#define GRID_Y(y0) ((y0) + cell_h() + 8 + ROW_H)
#define UNDO_DEPTH 4
#define CELLS (SHEET_ROWS * SHEET_COLS)
#define IO_CAP 16384 /* VFS のアプリファイル上限と同じ */

#define CTRL(ch) (0xB0 + ((ch) - 'a')) /* PRISM_KEY_CTRL_LETTER_BASE */

static sheet_state grid;
static int sel_col;
static int sel_row;
static int view_col;
static int view_row;
static int dirty;
static int chart_mode;
static int loaded;

static char undo_raw[UNDO_DEPTH][CELLS][SHEET_CELL_MAX + 1];
static char redo_raw[CELLS][SHEET_CELL_MAX + 1];
static int undo_count;
static int redo_valid;

static char edit_buf[SHEET_CELL_MAX + 1];
static int edit_len;
static int editing;
static int btn_x[3];
static int btn_w[3];

static char io_buf[IO_CAP];

/* 検索・置換 (内蔵版の sheet_fr_* と同じ)。 */
static int fr_stage; /* 0 = off, 1 = find, 2 = replace */
static char fr_find[SHEET_CELL_MAX + 1];
static char fr_repl[SHEET_CELL_MAX + 1];
static int fr_len;

static int cell_h(void) {
    return (int)g_theme.cell_h;
}

static int text_rows(void) {
    return ((int)g_theme.surf_h - 16) / cell_h();
}

/* ---- 履歴 (内蔵版の sheet_*_raw と同じ形) ---- */

static void snapshot(char *dst) {
    for (int i = 0; i < CELLS; i++) {
        const char *raw = grid.cells[i].raw;
        char *d = dst + (size_t)i * (SHEET_CELL_MAX + 1);
        size_t k = 0;
        while (raw[k] != '\0' && k < SHEET_CELL_MAX) {
            d[k] = raw[k];
            k++;
        }
        d[k] = '\0';
    }
}

static void restore(const char *src) {
    for (int i = 0; i < CELLS; i++) {
        char *raw = grid.cells[i].raw;
        const char *s = src + (size_t)i * (SHEET_CELL_MAX + 1);
        size_t k = 0;
        while (s[k] != '\0' && k < SHEET_CELL_MAX) {
            raw[k] = s[k];
            k++;
        }
        raw[k] = '\0';
        grid.cells[i].state = 0;
    }
    sheet_recompute(&grid);
}

static void history_push(void) {
    if (undo_count > 0) {
        int same = 1;
        const char *top = &undo_raw[undo_count - 1][0][0];
        for (int i = 0; i < CELLS && same; i++) {
            const char *raw = grid.cells[i].raw;
            const char *t = top + (size_t)i * (SHEET_CELL_MAX + 1);
            size_t k = 0;
            while (raw[k] != '\0' || t[k] != '\0') {
                if (raw[k] != t[k]) {
                    same = 0;
                    break;
                }
                k++;
            }
        }
        if (same) {
            return;
        }
    }
    if (undo_count == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) {
            for (int k = 0; k < CELLS; k++) {
                for (int j = 0; j <= SHEET_CELL_MAX; j++) {
                    undo_raw[i - 1][k][j] = undo_raw[i][k][j];
                }
            }
        }
        undo_count--;
    }
    snapshot(&undo_raw[undo_count][0][0]);
    undo_count++;
    redo_valid = 0;
}

static void undo_apply(void) {
    if (undo_count == 0) {
        return;
    }
    snapshot(&redo_raw[0][0]);
    redo_valid = 1;
    undo_count--;
    restore(&undo_raw[undo_count][0][0]);
    dirty = 1;
}

static void redo_apply(void) {
    if (!redo_valid) {
        return;
    }
    if (undo_count < UNDO_DEPTH) {
        snapshot(&undo_raw[undo_count][0][0]);
        undo_count++;
    }
    restore(&redo_raw[0][0]);
    redo_valid = 0;
    dirty = 1;
}

/* ---- 並べ替え (内蔵版の sheet_sort と同じ) ---- */

static int cell_cmp(const sheet_cell *a, const sheet_cell *b) {
    if (a->kind == 0 && b->kind == 0) {
        return 0;
    }
    if (a->kind == 1 && b->kind == 1) {
        if (a->value < b->value) {
            return -1;
        }
        return a->value > b->value ? 1 : 0;
    }
    const char *x = a->raw;
    const char *y = b->raw;
    while (*x != '\0' && *x == *y) {
        x++;
        y++;
    }
    return (unsigned char)*x - (unsigned char)*y;
}

/* 全行を選択列の値で並べ替える。空セルは常に最後。 */
static void sort_rows(int col, int desc) {
    history_push();
    for (int i = 0; i < SHEET_ROWS - 1; i++) {
        int best = i;
        for (int j = i + 1; j < SHEET_ROWS; j++) {
            const sheet_cell *cj = &grid.cells[j * SHEET_COLS + col];
            const sheet_cell *cb = &grid.cells[best * SHEET_COLS + col];
            if (cj->kind == 0) {
                continue; /* 空は後ろのまま */
            }
            if (cb->kind == 0) {
                best = j;
                continue;
            }
            int cmp = cell_cmp(cj, cb);
            if (desc ? (cmp > 0) : (cmp < 0)) {
                best = j;
            }
        }
        if (best != i) {
            for (int c = 0; c < SHEET_COLS; c++) {
                sheet_cell *a = &grid.cells[i * SHEET_COLS + c];
                sheet_cell *b = &grid.cells[best * SHEET_COLS + c];
                char tmp[SHEET_CELL_MAX + 1];
                for (int k = 0; k <= SHEET_CELL_MAX; k++) {
                    tmp[k] = a->raw[k];
                    a->raw[k] = b->raw[k];
                    b->raw[k] = tmp[k];
                }
                a->state = 0;
                b->state = 0;
            }
        }
    }
    sheet_recompute(&grid);
    dirty = 1;
    char msg[48];
    char *p = msg;
    const char *h = "sheet: sorted by column ";
    while (*h != '\0') {
        *p++ = *h++;
    }
    *p++ = (char)('A' + col);
    const char *t = desc ? " desc" : " asc";
    while (*t != '\0') {
        *p++ = *t++;
    }
    *p = '\0';
    gui_log(msg);
}

/* ---- 検索・置換 ---- */

static void fr_execute(void) {
    int fl = 0;
    while (fr_find[fl] != '\0') {
        fl++;
    }
    if (fl == 0) {
        return;
    }
    history_push();
    for (int i = 0; i < CELLS; i++) {
        const char *raw = grid.cells[i].raw;
        if (raw[0] == '\0') {
            continue;
        }
        char out[SHEET_CELL_MAX + 1];
        int op = 0;
        int hit = 0;
        for (int k = 0; raw[k] != '\0'; k++) {
            int m = 0;
            while (m < fl && raw[k + m] == fr_find[m]) {
                m++;
            }
            if (m == fl) {
                hit = 1;
                for (size_t r = 0; fr_repl[r] != '\0' &&
                                   op < SHEET_CELL_MAX;
                     r++) {
                    out[op++] = fr_repl[r];
                }
                k += fl - 1;
            } else if (op < SHEET_CELL_MAX) {
                out[op++] = raw[k];
            }
        }
        out[op] = '\0';
        if (hit) {
            sheet_set(&grid, i % SHEET_COLS, i / SHEET_COLS, out);
        }
    }
    dirty = 1;
}

static void fr_key(int c) {
    char *buf = fr_stage == 1 ? fr_find : fr_repl;
    if (c == 0x1B) {
        fr_stage = 0;
        return;
    }
    if (c == '\n' || c == '\r') {
        buf[fr_len] = '\0';
        if (fr_stage == 1) {
            fr_stage = 2;
            fr_len = 0;
            while (fr_repl[fr_len] != '\0') {
                fr_len++;
            }
        } else {
            fr_stage = 0;
            fr_execute();
        }
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (fr_len > 0) {
            buf[--fr_len] = '\0';
        }
        return;
    }
    if (c >= 32 && c <= 126 && fr_len < SHEET_CELL_MAX) {
        buf[fr_len++] = (char)c;
        buf[fr_len] = '\0';
    }
}

/* ---- 編集・保存・読込 ---- */

static void commit_edit(void) {
    if (!editing) {
        return;
    }
    history_push();
    edit_buf[edit_len] = '\0';
    sheet_set(&grid, sel_col, sel_row, edit_buf);
    editing = 0;
    edit_len = 0;
    dirty = 1;
}

static void save(void) {
    int n = sheet_serialize(&grid, io_buf, sizeof(io_buf));
    if (n < 0) {
        gui_log("sheet: too big to save (sheet.csv)");
        return;
    }
    if (gui_file_write("sheet.csv", io_buf, (size_t)n) != 0) {
        gui_log("sheet: save failed");
        return;
    }
    dirty = 0;
    int count = 0;
    for (int i = 0; i < n; i++) {
        if (io_buf[i] == '\n') {
            count++;
        }
    }
    char msg[64];
    char *p = msg;
    const char *h = "sheet: saved sheet.csv (";
    while (*h != '\0') {
        *p++ = *h++;
    }
    p = g_append_u32(p, (uint32_t)count);
    const char *t = " cells)";
    while (*t != '\0') {
        *p++ = *t++;
    }
    *p = '\0';
    gui_log(msg);
}

static void load(void) {
    long len = gui_file_read("sheet.csv", io_buf, sizeof(io_buf));
    if (len < 0) {
        gui_log("sheet: no sheet.csv yet");
        loaded = 1;
        return;
    }
    int n = sheet_parse(&grid, io_buf, (size_t)len);
    loaded = 1;
    dirty = 0;
    editing = 0;
    edit_len = 0;
    char msg[64];
    char *p = msg;
    const char *h = "sheet: loaded sheet.csv (";
    while (*h != '\0') {
        *p++ = *h++;
    }
    p = g_append_u32(p, (uint32_t)(n < 0 ? 0 : n));
    const char *t = " cells)";
    while (*t != '\0') {
        *p++ = *t++;
    }
    *p = '\0';
    gui_log(msg);
}

/* AA 実幅で切る (内蔵版の aa_truncate と同じ目的)。 */
static void truncate_aa(char *s, int limit_px, uint32_t px) {
    size_t i = 0;
    while (s[i] != '\0') {
        /* UTF-8 の文字境界まで進める。 */
        size_t cl = ((unsigned char)s[i] & 0xE0) == 0xC0   ? 2
                    : ((unsigned char)s[i] & 0xF0) == 0xE0 ? 3
                    : ((unsigned char)s[i] & 0xF8) == 0xF0 ? 4
                                                           : 1;
        char saved = s[i + cl];
        s[i + cl] = '\0';
        int w = (int)gui_text_aa_w(s, px);
        s[i + cl] = saved;
        if (w > limit_px) {
            s[i] = '\0';
            return;
        }
        i += cl;
    }
}

/* ---- 描画 (内蔵版の draw_sheet と同じ構成) ---- */

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    uint32_t dim = th->dim;
    int x0 = 8;
    int y0 = 8;
    int ch = cell_h();
    int rows = text_rows();
    gui_clear(bg);
    if (!loaded) {
        load();
    }
    if (chart_mode) {
        char title[48];
        size_t tp = 0;
        const char *thd = L("Chart: column ", "グラフ: 列 ");
        while (*thd != '\0' && tp + 1 < sizeof(title)) {
            title[tp++] = *thd++;
        }
        title[tp++] = (char)('A' + sel_col);
        title[tp] = '\0';
        gui_text_small((uint32_t)x0, (uint32_t)y0, title, acc,
                       (int32_t)bg);
        int64_t vals[SHEET_ROWS];
        int rows_of[SHEET_ROWS];
        int n = 0;
        int64_t vmax = 0;
        int64_t vmin = 0;
        for (int r = 0; r < SHEET_ROWS && n < 30; r++) {
            const sheet_cell *cell = &grid.cells[r * SHEET_COLS + sel_col];
            if (cell->kind == 1) {
                vals[n] = cell->value;
                rows_of[n] = r;
                if (cell->value > vmax) {
                    vmax = cell->value;
                }
                if (cell->value < vmin) {
                    vmin = cell->value;
                }
                n++;
            }
        }
        int plot_y = y0 + 3 * ch;
        int plot_h = (rows - 6) * ch;
        int winw = (int)th->surf_w;
        if (n == 0 || vmax - vmin <= 0) {
            gui_text_small((uint32_t)x0, (uint32_t)plot_y,
                           L("No numeric data in this column.",
                             "この列に数値データがありません"),
                           fg, (int32_t)bg);
        } else {
            int zero_y = plot_y + (int)((int64_t)plot_h * vmax /
                                        (vmax - vmin));
            gui_fill((uint32_t)x0, (uint32_t)zero_y,
                     (uint32_t)(winw - 16), 1, dim);
            int bw = (winw - 32) / n;
            if (bw > 48) {
                bw = 48;
            }
            if (bw < 4) {
                bw = 4;
            }
            for (int i = 0; i < n; i++) {
                int bx = x0 + 8 + i * ((winw - 32) / n);
                int bh = (int)((int64_t)plot_h *
                               (vals[i] >= 0 ? vals[i] : -vals[i]) /
                               (vmax - vmin));
                if (bh == 0) {
                    bh = 1;
                }
                if (vals[i] >= 0) {
                    gui_fill((uint32_t)bx, (uint32_t)(zero_y - bh),
                             (uint32_t)(bw - 2), (uint32_t)bh, acc);
                } else {
                    gui_fill((uint32_t)bx, (uint32_t)(zero_y + 1),
                             (uint32_t)(bw - 2), (uint32_t)bh, acc);
                }
                char rn[4];
                int rnum = rows_of[i] + 1;
                rn[0] = (char)('0' + (rnum / 10) % 10);
                rn[1] = (char)('0' + rnum % 10);
                rn[2] = '\0';
                gui_text_small((uint32_t)bx,
                               (uint32_t)(plot_y + plot_h + 2), rn,
                               dim, (int32_t)bg);
            }
        }
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (rows - 1) * ch),
                       L("G = back to grid", "G = 表に戻る"), dim,
                       (int32_t)bg);
        return;
    }
    /* 数式バー。 */
    char bar[64];
    size_t p = 0;
    if (fr_stage > 0) {
        const char *lab = fr_stage == 1 ? L("Find: ", "検索: ")
                                        : L("Replace with: ", "置換: ");
        const char *val = fr_stage == 1 ? fr_find : fr_repl;
        while (*lab != '\0' && p + 1 < sizeof(bar)) {
            bar[p++] = *lab++;
        }
        while (*val != '\0' && p + 1 < sizeof(bar)) {
            bar[p++] = *val++;
        }
        bar[p] = '\0';
    } else {
        bar[p++] = (char)('A' + sel_col);
        int rn = sel_row + 1;
        if (rn >= 10) {
            bar[p++] = (char)('0' + (rn / 10));
        }
        bar[p++] = (char)('0' + (rn % 10));
        bar[p++] = ':';
        bar[p++] = ' ';
        const char *shown = editing ? edit_buf
                                    : sheet_raw(&grid, sel_col, sel_row);
        if (shown != NULL) {
            while (*shown != '\0' && p + 1 < sizeof(bar)) {
                bar[p++] = *shown++;
            }
        }
        bar[p] = '\0';
    }
    gui_text_small((uint32_t)x0, (uint32_t)y0, bar, acc, (int32_t)bg);
    /* ツールバー (数式バーの右端、内蔵版と同じ並び)。 */
    {
        static const char *const sb_en[3] = {"Save", "Chart", "Find"};
        static const char *const sb_ja[3] = {"保存", "グラフ", "検索"};
        int bx = x0 + (int)th->surf_w - 16;
        for (int i = 2; i >= 0; i--) {
            const char *s = LANG_JA ? sb_ja[i] : sb_en[i];
            int bw = (int)gui_text_aa_w(s, th->aa_body_px) + 14;
            bx -= bw;
            btn_x[i] = bx;
            btn_w[i] = bw;
            uint32_t face = gui_hover(bx, y0, bw, ch - 4) ? th->hover
                                                          : th->title_bg;
            gui_fill((uint32_t)bx, (uint32_t)y0, (uint32_t)bw,
                     (uint32_t)(ch - 4), face);
            gui_text_small((uint32_t)(bx + 7), (uint32_t)(y0 - 2), s,
                           fg, (int32_t)face);
            bx -= 6;
        }
    }
    /* ビューを選択セルに追尾させる。 */
    if (sel_col < view_col) {
        view_col = sel_col;
    }
    if (sel_col >= view_col + VIEW_COLS) {
        view_col = sel_col - VIEW_COLS + 1;
    }
    if (sel_row < view_row) {
        view_row = sel_row;
    }
    if (sel_row >= view_row + VIEW_ROWS) {
        view_row = sel_row - VIEW_ROWS + 1;
    }
    /* 列見出し。 */
    int hy = HDR_Y(y0);
    for (int col = 0; col < VIEW_COLS; col++) {
        int cx = x0 + GUTTER + col * COL_W;
        char hdr[2];
        hdr[0] = (char)('A' + view_col + col);
        hdr[1] = '\0';
        gui_text_small((uint32_t)(cx + COL_W / 2 - 3), (uint32_t)hy,
                       hdr, dim, (int32_t)bg);
    }
    /* セル。 */
    int grid_y = GRID_Y(y0);
    for (int row = 0; row < VIEW_ROWS; row++) {
        int ry = grid_y + row * ROW_H;
        char num[4];
        int ni = 0;
        int v = view_row + row + 1;
        if (v >= 10) {
            num[ni++] = (char)('0' + (v / 10));
        }
        num[ni++] = (char)('0' + (v % 10));
        num[ni] = '\0';
        gui_text_small(
            (uint32_t)(x0 + GUTTER - 6 - ni * 6), (uint32_t)ry, num,
            dim, (int32_t)bg);
        for (int col = 0; col < VIEW_COLS; col++) {
            int acol = view_col + col;
            int arow = view_row + row;
            int cx = x0 + GUTTER + col * COL_W;
            int selected = (acol == sel_col && arow == sel_row);
            uint32_t cell_bg = selected ? acc : bg;
            uint32_t cell_fg = selected ? 0xFFFFFFu : fg;
            if (selected) {
                gui_fill((uint32_t)cx, (uint32_t)ry, COL_W, ROW_H,
                         acc);
            }
            char disp[32];
            if (selected && editing) {
                size_t i = 0;
                while (edit_buf[i] != '\0' && i + 1 < sizeof(disp)) {
                    disp[i] = edit_buf[i];
                    i++;
                }
                if (i + 1 < sizeof(disp)) {
                    disp[i++] = '_';
                }
                disp[i] = '\0';
            } else {
                (void)sheet_display(&grid, acol, arow, disp,
                                    sizeof(disp));
            }
            char shown[64];
            size_t i = 0;
            while (disp[i] != '\0' && i + 1 < sizeof(shown)) {
                shown[i] = disp[i];
                i++;
            }
            shown[i] = '\0';
            truncate_aa(shown, COL_W - 4, th->aa_body_px);
            gui_text_small((uint32_t)(cx + 2), (uint32_t)ry, shown,
                           cell_fg, (int32_t)cell_bg);
        }
    }
    /* 罫線。 */
    for (int col = 0; col <= VIEW_COLS; col++) {
        int lx = x0 + GUTTER + col * COL_W;
        gui_fill((uint32_t)lx, (uint32_t)grid_y, 1,
                 (uint32_t)(VIEW_ROWS * ROW_H), dim);
    }
    for (int row = 0; row <= VIEW_ROWS; row++) {
        int ly = grid_y + row * ROW_H;
        gui_fill((uint32_t)(x0 + GUTTER), (uint32_t)ly,
                 (uint32_t)(VIEW_COLS * COL_W), 1, dim);
    }
    gui_text_small(
        (uint32_t)x0, (uint32_t)(y0 + (rows - 1) * ch),
        L("Arrows = move, type = edit, s = save, l = load, o/O = "
          "sort, g = chart",
          "矢印 = 移動、入力 = 編集、s = 保存、l = 読込、o/O = "
          "並べ替え、g = グラフ"),
        dim, (int32_t)bg);
}

/* ---- 入力 (内蔵版の SHEET キー処理と同じ) ---- */

static void on_key(int c) {
    if (fr_stage > 0) {
        fr_key(c);
        return;
    }
    if (c == CTRL('f')) {
        commit_edit();
        fr_stage = 1;
        fr_len = 0;
        while (fr_find[fr_len] != '\0') {
            fr_len++;
        }
        return;
    }
    if (c == CTRL('z')) { /* Ctrl+Z */
        commit_edit();
        undo_apply();
        gui_log("sheet: undo");
        return;
    }
    if (c == CTRL('y')) { /* Ctrl+Y */
        redo_apply();
        return;
    }
    if (c == KEY_UP) {
        commit_edit();
        if (sel_row > 0) {
            sel_row--;
        }
        return;
    }
    if (c == KEY_DOWN) {
        commit_edit();
        if (sel_row + 1 < SHEET_ROWS) {
            sel_row++;
        }
        return;
    }
    if (c == KEY_LEFT) {
        commit_edit();
        if (sel_col > 0) {
            sel_col--;
        }
        return;
    }
    if (c == KEY_RIGHT) {
        commit_edit();
        if (sel_col + 1 < SHEET_COLS) {
            sel_col++;
        }
        return;
    }
    if (c == '\t') {
        commit_edit();
        if (sel_col + 1 < SHEET_COLS) {
            sel_col++;
        } else if (sel_row + 1 < SHEET_ROWS) {
            sel_col = 0;
            sel_row++;
        }
        return;
    }
    if (c == '\n' || c == '\r') {
        if (editing) {
            commit_edit();
        } else {
            editing = 1;
            edit_len = 0;
            edit_buf[0] = '\0';
        }
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (editing && edit_len > 0) {
            edit_len--;
            edit_buf[edit_len] = '\0';
        }
        return;
    }
    if (!editing && (c == 'g' || c == 'G')) {
        chart_mode = !chart_mode;
        gui_log(chart_mode ? "sheet: chart on" : "sheet: chart off");
        return;
    }
    if (chart_mode) {
        return; /* グラフ表示中は他のキーを受けない */
    }
    if (!editing && (c == 'o' || c == 'O')) {
        commit_edit();
        sort_rows(sel_col, c == 'O');
        return;
    }
    if (!editing && (c == 's' || c == 'S')) {
        save();
        return;
    }
    if (!editing && (c == 'l' || c == 'L')) {
        load();
        return;
    }
    if (c >= 32 && c <= 126) {
        if (!editing) {
            editing = 1;
            edit_len = 0;
            edit_buf[0] = '\0';
        }
        if (edit_len < SHEET_CELL_MAX) {
            edit_buf[edit_len++] = (char)c;
            edit_buf[edit_len] = '\0';
        }
        return;
    }
}

static void on_click(int x, int y) {
    if (chart_mode) {
        return; /* 内蔵版もグラフ表示中はクリックを受けない */
    }
    gui_theme_refresh();
    int y0 = 8;
    int x0 = 8;
    int ch = cell_h();
    if (y >= y0 && y < y0 + ch) {
        for (int i = 0; i < 3; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i == 0) {
                    save();
                } else if (i == 1) {
                    chart_mode = 1;
                } else {
                    on_key(CTRL('f'));
                }
                return;
            }
        }
    }
    int gy = GRID_Y(y0);
    int gx = x0 + GUTTER;
    if (y >= gy && x >= gx) {
        int col = (x - gx) / COL_W;
        int row = (y - gy) / ROW_H;
        if (col >= 0 && col < VIEW_COLS && row >= 0 &&
            row < VIEW_ROWS) {
            commit_edit();
            sel_col = view_col + col;
            sel_row = view_row + row;
        }
    }
}

void app_main(void) {
    gui_log("sheet: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        switch (ev.type) {
        case GUI_EV_KEY:
            on_key((int)ev.code);
            break;
        case GUI_EV_CLICK:
            on_click(ev.x, ev.y);
            break;
        default:
            break;
        }
        draw();
    }
}
