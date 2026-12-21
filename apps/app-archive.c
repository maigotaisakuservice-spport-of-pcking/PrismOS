/* PrismOS — アーカイブマネージャー (分離版)
 *
 * 110 本プログラムの第 11 弾で、最初から分離ゲスト
 * として作る。Backup (第 9 弾) と同じ委譲型
 * (GUI_ARCHIVE = 60):
 *
 * - ZIP の作成・一覧・展開・プレビューの実行は
 *   すべてシェル側に残る。ゲストはスナップショット
 *   を描画し、キーとクリックを渡すだけ。
 * - 対象はユーザーファイルのみ。保護ファイル
 *   (アカウント・設定・鍵など) は作成の選択肢に
 *   出ず、展開でも同名エントリは弾かれる。展開は
 *   上書きせず衝突時に改名するため、管理者限定
 *   にはしない。
 * - 画面は 4 つ: ZIP 一覧 / 中身一覧 / 作成の
 *   ファイル選択 / テキストプレビュー。
 */
#include "guilib.h"

#define AR_MAX_ROWS 12
#define AR_MAX_BTNS 5

static gui_archive_io vio;
static int scroll;
static int cur_pane;

static int btn_x[AR_MAX_BTNS];
static int btn_w[AR_MAX_BTNS];
static int btn_op[AR_MAX_BTNS];
static int btn_n;
static int btn_y;
static int list_y;
static int row_h;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }
static int cell_h(void) { return (int)g_theme.cell_h; }

static void line(int row, const char *s, uint32_t fg,
                 uint32_t bg) {
    gui_text_small(8, (uint32_t)(8 + row * cell_h()), s, fg,
                   (int32_t)bg);
}

static void append(char *dst, size_t cap, const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_u64(char *dst, size_t cap, uint64_t v) {
    char rev[24];
    int n = 0;
    if (v == 0) {
        append(dst, cap, "0");
        return;
    }
    while (v > 0 && n < (int)sizeof(rev)) {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    char tmp[24];
    int p = 0;
    while (n > 0) {
        tmp[p++] = rev[--n];
    }
    tmp[p] = '\0';
    append(dst, cap, tmp);
}

static void append_size(char *dst, size_t cap, uint64_t bytes) {
    if (bytes >= 1024u * 1024u) {
        append_u64(dst, cap, bytes / (1024u * 1024u));
        append(dst, cap, " MB");
    } else if (bytes >= 1024u) {
        append_u64(dst, cap, bytes / 1024u);
        append(dst, cap, " KB");
    } else {
        append_u64(dst, cap, bytes);
        append(dst, cap, " B");
    }
}

static void do_op(uint32_t op) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = op;
    gui_archive(&vio);
}

static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_ARCHIVE_KEY;
    vio.code = code;
    /* 一覧での Esc (exit_req) はデスクトップ側が
     * ターミナルへ戻す。セッションは残るため
     * ゲストは終了しない。 */
    gui_archive(&vio);
}

static void draw_button(int idx, int x, int y,
                        const char *label, int op) {
    int ch = cell_h();
    int bw = (int)gui_text_aa_w(label, g_theme.aa_body_px) + 20;
    uint32_t face = col_title();
    if (gui_hover(x, y, bw, ch + 6)) {
        face = col_hover();
    }
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)bw,
             (uint32_t)(ch + 6), face);
    gui_text_small((uint32_t)(x + 10), (uint32_t)(y + 3),
                   label, col_text(), (int32_t)face);
    btn_x[idx] = x;
    btn_w[idx] = bw;
    btn_op[idx] = op;
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_ARCHIVE_GET_VIEW;
    if (gui_archive(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    int pane = (int)vio.pane;
    if (pane != cur_pane) {
        cur_pane = pane;
        scroll = 0;
    }
    int count = (int)vio.count;
    int sel = vio.sel;
    if (sel < scroll) {
        scroll = sel;
    }
    if (sel >= scroll + AR_MAX_ROWS) {
        scroll = sel - AR_MAX_ROWS + 1;
    }
    if (scroll < 0) {
        scroll = 0;
    }

    char title[128];
    title[0] = '\0';
    append(title, sizeof(title),
           L("Archive Manager", "アーカイブマネージャー"));
    if (pane == 1 || pane == 3) {
        append(title, sizeof(title), " - ");
        append(title, sizeof(title), vio.zip_name);
    } else if (pane == 2) {
        append(title, sizeof(title),
               L(" - New archive", " - 新規作成"));
    }
    line(0, title, acc, bg);

    char sub[192];
    sub[0] = '\0';
    if (pane == 0) {
        append(sub, sizeof(sub),
               L("Archives: ", "アーカイブ: "));
        append_u64(sub, sizeof(sub), vio.total);
        if (vio.total > vio.count) {
            append(sub, sizeof(sub),
                   L(" (showing first ", " (先頭 "));
            append_u64(sub, sizeof(sub), vio.count);
            append(sub, sizeof(sub),
                   L(")", " 件を表示)"));
        }
        append(sub, sizeof(sub),
               L("   Protected files are never included.",
                 "   保護ファイルは含まれません"));
    } else if (pane == 1) {
        append(sub, sizeof(sub),
               L("Entries: ", "エントリ: "));
        append_u64(sub, sizeof(sub), vio.total);
        if (vio.total > vio.count) {
            append(sub, sizeof(sub),
                   L(" (showing first ", " (先頭 "));
            append_u64(sub, sizeof(sub), vio.count);
            append(sub, sizeof(sub),
                   L(")", " 件を表示)"));
        }
        append(sub, sizeof(sub),
               L("   Extract never overwrites.",
                 "   展開は上書きしません"));
    } else if (pane == 2) {
        append(sub, sizeof(sub),
               L("Selected: ", "選択中: "));
        append_u64(sub, sizeof(sub), vio.checked);
        append(sub, sizeof(sub), L(" files, ", " 件、"));
        append_size(sub, sizeof(sub), vio.checked_bytes);
        append(sub, sizeof(sub),
               L("   Limit: 64 files, archive under 4 MB.",
                 "   上限: 64 件、アーカイブ 4MB 未満"));
        if (vio.total > vio.count) {
            append(sub, sizeof(sub),
                   L(" (", " (候補 "));
            append_u64(sub, sizeof(sub), vio.total);
            append(sub, sizeof(sub),
                   L(" candidates, showing first ",
                     " 件中 先頭 "));
            append_u64(sub, sizeof(sub), vio.count);
            append(sub, sizeof(sub), L(")", " 件)"));
        }
    } else {
        append(sub, sizeof(sub),
               vio.preview_binary
                   ? L("Binary data (no preview).",
                       "バイナリのため表示できません")
                   : L("Text preview (first 64 lines).",
                       "テキストプレビュー (先頭 64 行)"));
    }
    line(1, sub, fg, bg);

    list_y = 8 + 2 * ch;
    row_h = ch + 4;
    if (count == 0 && pane != 3) {
        gui_text_small(
            8, (uint32_t)list_y,
            pane == 0
                ? L("No ZIP archives yet. Press C to create one.",
                    "ZIP がまだありません。C で作成できます")
                : pane == 1
                      ? L("No entries (empty or damaged).",
                          "エントリがありません (空か破損)")
                      : L("No user files to select.",
                          "選択できるユーザーファイルが"
                          "ありません"),
            dim, (int32_t)bg);
    }
    if (pane == 3 && vio.preview_binary) {
        gui_text_small(8, (uint32_t)list_y,
                       L("(binary)", "(バイナリ)"), dim,
                       (int32_t)bg);
    }
    for (int r = 0; r < AR_MAX_ROWS; r++) {
        int i = scroll + r;
        if (i >= count) {
            break;
        }
        int y = list_y + r * row_h;
        char buf[192];
        buf[0] = '\0';
        if (pane == 3) {
            gui_archive_io e;
            g_memset(&e, 0, sizeof(e));
            e.op = GUI_ARCHIVE_GET_PREVIEW;
            e.index = (uint32_t)i;
            if (gui_archive(&e) != 0) {
                continue;
            }
            append(buf, sizeof(buf), e.text);
            gui_text_small(14, (uint32_t)(y + 2), buf, fg,
                           (int32_t)bg);
            continue;
        }
        gui_archive_io e;
        g_memset(&e, 0, sizeof(e));
        e.op = GUI_ARCHIVE_GET_ROW;
        e.index = (uint32_t)i;
        if (gui_archive(&e) != 0) {
            continue;
        }
        uint32_t face = i == sel ? acc : bg;
        uint32_t rfg = i == sel ? 0xFFFFFF : fg;
        if (i == sel) {
            gui_fill(8, (uint32_t)y,
                     (uint32_t)((int)g_theme.surf_w - 16),
                     (uint32_t)row_h, face);
        }
        if (pane == 2) {
            append(buf, sizeof(buf),
                   (e.flags & 1) ? "[x] " : "[ ] ");
        }
        append(buf, sizeof(buf), e.name);
        append(buf, sizeof(buf), "   ");
        if (pane == 0) {
            append_size(buf, sizeof(buf), e.size);
            append(buf, sizeof(buf), "   ");
            append_u64(buf, sizeof(buf), e.comp_size);
            append(buf, sizeof(buf),
                   L(" entries", " 件"));
        } else if (pane == 1) {
            append_size(buf, sizeof(buf), e.size);
            append(buf, sizeof(buf), " -> ");
            append_size(buf, sizeof(buf), e.comp_size);
            if (e.flags & 4) {
                append(buf, sizeof(buf),
                       L("  (folder)", "  (フォルダ)"));
            } else if (e.flags & 2) {
                append(buf, sizeof(buf),
                       L("  (cannot extract)",
                         "  (展開不可)"));
            }
        } else {
            append_size(buf, sizeof(buf), e.size);
        }
        gui_text_small(14, (uint32_t)(y + 2), buf, rfg,
                       (int32_t)face);
    }

    int status_row = 2 + AR_MAX_ROWS + 1;
    {
        char status[128];
        size_t i = 0;
        while (vio.status[i] != '\0' &&
               i + 1 < sizeof(status)) {
            status[i] = vio.status[i];
            i++;
        }
        status[i] = '\0';
        line(status_row, status, dim, bg);
    }

    btn_y = 8 + (status_row + 1) * ch + 4;
    btn_n = 0;
    int bx = 8;
    if (pane == 0) {
        const char *labels[3] = {L("Open", "開く"),
                                 L("Create", "作成"),
                                 L("Back", "戻る")};
        const int ops[3] = {GUI_ARCHIVE_OPEN,
                            GUI_ARCHIVE_CREATE_BEGIN, -1};
        for (int i = 0; i < 3; i++) {
            draw_button(btn_n, bx, btn_y, labels[i], ops[i]);
            bx += btn_w[btn_n] + 10;
            btn_n++;
        }
    } else if (pane == 1) {
        const char *labels[4] = {
            L("Preview", "プレビュー"), L("Extract", "展開"),
            L("Extract all", "すべて展開"),
            L("Back", "戻る")};
        const int ops[4] = {GUI_ARCHIVE_PREVIEW,
                            GUI_ARCHIVE_EXTRACT,
                            GUI_ARCHIVE_EXTRACT_ALL,
                            GUI_ARCHIVE_BACK};
        for (int i = 0; i < 4; i++) {
            draw_button(btn_n, bx, btn_y, labels[i], ops[i]);
            bx += btn_w[btn_n] + 10;
            btn_n++;
        }
    } else if (pane == 2) {
        const char *labels[4] = {
            L("Select", "選択"), L("Select all", "すべて選択"),
            L("Create", "作成"), L("Back", "戻る")};
        const int ops[4] = {GUI_ARCHIVE_TOGGLE,
                            GUI_ARCHIVE_SELECT_ALL,
                            GUI_ARCHIVE_CREATE,
                            GUI_ARCHIVE_BACK};
        for (int i = 0; i < 4; i++) {
            draw_button(btn_n, bx, btn_y, labels[i], ops[i]);
            bx += btn_w[btn_n] + 10;
            btn_n++;
        }
    } else {
        draw_button(0, bx, btn_y, L("Back", "戻る"),
                    GUI_ARCHIVE_BACK);
        btn_n = 1;
    }
    line(status_row + 3,
         pane == 0
             ? L("Enter = open, C = create, "
                 "Up/Down = select, Esc = exit",
                 "Enter = 開く、C = 作成、"
                 "上下 = 選択、Esc = 閉じる")
             : pane == 1
                   ? L("P = preview, E = extract, "
                       "X = extract all, Esc = back",
                       "P = プレビュー、E = 展開、"
                       "X = すべて展開、Esc = 戻る")
                   : pane == 2
                         ? L("Space = select, A = all, "
                             "Enter = create, Esc = back",
                             "スペース = 選択、A = すべて、"
                             "Enter = 作成、Esc = 戻る")
                         : L("Up/Down = scroll, Esc = back",
                             "上下 = スクロール、Esc = 戻る"),
         dim, bg);
}

static void on_key(uint32_t c) {
    if (cur_pane == 0) {
        if (c == 'c' || c == 'C') {
            do_op(GUI_ARCHIVE_CREATE_BEGIN);
        } else if (c == '\n' || c == '\r' || c == 'o' ||
                   c == 'O') {
            do_op(GUI_ARCHIVE_OPEN);
        } else {
            send_key(c);
        }
    } else if (cur_pane == 1) {
        if (c == 'p' || c == 'P' || c == '\n' || c == '\r') {
            do_op(GUI_ARCHIVE_PREVIEW);
        } else if (c == 'e' || c == 'E') {
            do_op(GUI_ARCHIVE_EXTRACT);
        } else if (c == 'x' || c == 'X') {
            do_op(GUI_ARCHIVE_EXTRACT_ALL);
        } else {
            send_key(c);
        }
    } else if (cur_pane == 2) {
        if (c == ' ') {
            do_op(GUI_ARCHIVE_TOGGLE);
        } else if (c == 'a' || c == 'A') {
            do_op(GUI_ARCHIVE_SELECT_ALL);
        } else if (c == '\n' || c == '\r') {
            do_op(GUI_ARCHIVE_CREATE);
        } else {
            send_key(c);
        }
    } else {
        send_key(c);
    }
}

static void on_click(int x, int y) {
    int ch = cell_h();
    if (y >= btn_y && y < btn_y + ch + 6) {
        for (int i = 0; i < btn_n; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (btn_op[i] < 0) {
                    gui_exit(0);
                } else {
                    do_op((uint32_t)btn_op[i]);
                }
                return;
            }
        }
        return;
    }
    if (cur_pane != 3 && y >= list_y &&
        y < list_y + AR_MAX_ROWS * row_h && x >= 8) {
        int r = (y - list_y) / row_h;
        int target = scroll + r;
        /* 選択位置はシェル側が持つため、上下キーで
         * 目標まで寄せる。 */
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_ARCHIVE_GET_VIEW;
        if (gui_archive(&vio) != 0) {
            return;
        }
        int sel = vio.sel;
        int count = (int)vio.count;
        if (target < 0 || target >= count) {
            return;
        }
        while (sel < target) {
            send_key(KEY_DOWN);
            sel++;
        }
        while (sel > target) {
            send_key(KEY_UP);
            sel--;
        }
    }
}

void app_main(void) {
    gui_log("archive: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("archive: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("archive: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key(ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
