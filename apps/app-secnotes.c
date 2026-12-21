/* PrismOS - 秘密メモ (分離版、第40弾 50/110)
 * 委譲型ゲスト (GUI_SECNOTES = 81)。タイトルも本文も
 * マスターパスワードもこのゲストには届かない: 入力は
 * シェルが横取りし (日本語入力の確定文字列もシェル側
 * で受け取る)、一覧・表示・編集の平文はシェルが
 * サーフェスの上に重ね描きする。ここでは枠・見出し・
 * 操作案内・選択印だけを描く。保管は保管庫と同じ
 * マスターパスワードで封じた secnotes.dat
 * (保護ファイル)。コピーは履歴に残らない経路。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
#define LIST_ROWS 16
static gui_secnotes_io vio;
static uint32_t rows;
static int sel;
static int top;
static int view_scroll;
static int logged;
static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}
static void append_u32(char *d, size_t cap, uint32_t v) {
    char rev[12]; int n = 0;
    if (!v) { append(d, cap, "0"); return; }
    while (v) { rev[n++] = (char)('0' + v % 10u); v /= 10u; }
    char t[12]; int p = 0;
    while (n) t[p++] = rev[--n];
    t[p] = '\0'; append(d, cap, t);
}
static void append_masked(char *d, size_t cap, uint32_t n) {
    for (uint32_t i = 0; i < n && i < 48; i++)
        append(d, cap, "*");
}
static void scan(void) {
    if (sel >= (int)rows && rows > 0) sel = (int)rows - 1;
    if (sel < 0) sel = 0;
    if (sel < top) top = sel;
    if (sel >= top + LIST_ROWS) top = sel - LIST_ROWS + 1;
    if (top < 0) top = 0;
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_SECNOTES_LIST;
    /* シェルの重ね描きがゲストの表示範囲と合うよう、
     * 先頭行 (表示画面では表示開始行) を伝える。 */
    vio.index = (uint32_t)top;
    vio.field = (uint32_t)view_scroll;
    if (gui_secnotes(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "secnotes: rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static void line(int row, const char *s, uint32_t fg) {
    gui_text_small(8, (uint32_t)(8 + row * (int)g_theme.cell_h),
                   s, fg, (int32_t)g_theme.window_bg);
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    line(0, L("Secret Notes", "秘密メモ"), g_theme.accent);
    line(1, vio.status, g_theme.dim);
    if (vio.state <= 2) {
        /* 作成・確認・解錠: マスター入力はシェル側。 */
        char buf[96]; buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Master password: ", "マスターパスワード: "));
        append_masked(buf, sizeof(buf), vio.input_len);
        line(3, buf, g_theme.text);
        line(5, L("Same master password as the Password "
                  "Manager; unlocking and locking are shared.",
                  "パスワードマネージャーと同じマスター"
                  "パスワードで、解錠・ロックも共通です"),
             g_theme.dim);
        line(6, L("Enter = OK, Esc = exit. Input is handled "
                  "by the shell; this app never sees it.",
                  "Enter = 決定、Esc = 閉じる。入力はシェル側で"
                  "処理され、このアプリには届きません"),
             g_theme.dim);
        return;
    }
    if (vio.state == 5) {
        /* 編集: 平文はシェルが重ね描きする。ここでは
         * 項目名と操作案内だけ。 */
        line(2, vio.field == 0
                    ? L("> Title (max 95 bytes)",
                        "> タイトル (最大95バイト)")
                    : L("  Title (max 95 bytes)",
                        "  タイトル (最大95バイト)"),
             vio.field == 0 ? g_theme.accent : g_theme.dim);
        line(4, vio.field == 1
                    ? L("> Body (max 2047 bytes)",
                        "> 本文 (最大2047バイト)")
                    : L("  Body (max 2047 bytes)",
                        "  本文 (最大2047バイト)"),
             vio.field == 1 ? g_theme.accent : g_theme.dim);
        line(20, L("Tab = switch field, Enter in title = "
                   "body, Enter in body = new line, "
                   "Ctrl+S = save, Ctrl+V = paste, "
                   "Esc = cancel.",
                   "Tab = 項目切替、タイトルで Enter = 本文へ、"
                   "本文で Enter = 改行、Ctrl+S = 保存、"
                   "Ctrl+V = 貼り付け、Esc = 取消"),
             g_theme.dim);
        line(21, L("Text is kept and drawn by the shell; "
                   "this app never sees it. Japanese input: "
                   "F9 toggles the IME. Editing appends at "
                   "the end; Backspace deletes.",
                   "本文はシェルが保持・描画し、このアプリには"
                   "届きません。日本語入力は F9 で IME 切替。"
                   "編集は末尾への追加で、Backspace で消します"),
             g_theme.dim);
        return;
    }
    if (vio.state == 4) {
        /* 表示: タイトル (行3) と本文 (行4から) は
         * シェルが重ね描きする。 */
        char buf[128]; buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Up/Down = scroll, E = edit, C = copy body "
                 "(not kept in clipboard history), "
                 "D = delete, Esc = back. Body ",
                 "上下 = スクロール、E = 編集、C = 本文をコピー "
                 "(履歴には残りません)、D = 削除、"
                 "Esc = 戻る。本文 "));
        append_u32(buf, sizeof(buf), vio.body_len);
        append(buf, sizeof(buf), L(" bytes / ", " バイト / "));
        append_u32(buf, sizeof(buf), vio.body_lines);
        append(buf, sizeof(buf), L(" lines.", " 行"));
        line(2, buf, g_theme.dim);
        return;
    }
    if (vio.state == 7) {
        line(3, L("Delete this note? Y = yes, other key = no.",
                  "このメモを削除しますか。Y = はい、他 = いいえ"),
             g_theme.text);
        return;
    }
    /* 一覧 (3) と検索 (6)。タイトルはシェルが各行へ
     * 重ね描きする。ここでは選択印だけを描く。 */
    if (vio.state == 6) {
        line(2, L("Search (title and body): type to filter, "
                  "Up/Down = select, Enter/Esc = done. "
                  "Japanese input: F9 toggles the IME.",
                  "検索 (タイトルと本文): 入力で絞り込み、"
                  "上下 = 選択、Enter/Esc = 終了。"
                  "日本語入力は F9 で IME 切替"),
             g_theme.dim);
    } else {
        char buf[160]; buf[0] = '\0';
        append(buf, sizeof(buf),
               L("N = new, Enter = view, E = edit, "
                 "C = copy body, D = delete, / = search, "
                 "X = clear search, L = lock, Esc = exit. ",
                 "N = 新規、Enter = 表示、E = 編集、"
                 "C = 本文をコピー、D = 削除、/ = 検索、"
                 "X = 検索解除、L = ロック、Esc = 閉じる。"));
        append_u32(buf, sizeof(buf), vio.total);
        append(buf, sizeof(buf),
               L("/32 notes, title 95 bytes, body 2047 bytes.",
                 "/32件、タイトル95バイト、本文2047バイト"));
        line(2, buf, g_theme.dim);
    }
    for (int i = 0; i < LIST_ROWS; i++) {
        int idx = top + i;
        if (idx >= (int)rows) break;
        line(4 + i, idx == sel ? "> " : "  ",
             idx == sel ? g_theme.accent : g_theme.text);
    }
    if (rows == 0)
        line(4, vio.state == 6
                    ? L("(no matching notes)",
                        "(一致するメモがありません)")
                    : L("(no notes yet. N to create one)",
                        "(メモがありません。N で新規作成)"),
             g_theme.dim);
}
static void do_op(uint32_t op, uint32_t index) {
    gui_secnotes_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = op; g.index = index;
    (void)gui_secnotes(&g);
    vio.state = g.state;
    rows = g.rows;
}
void app_main(void) {
    gui_log("secnotes: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("secnotes: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (vio.state == 4) {
                /* 表示中。Esc はシェルが一覧へ戻す。 */
                if (c == KEY_UP && view_scroll > 0)
                    view_scroll--;
                else if (c == KEY_DOWN)
                    view_scroll++;
                else if (c == 'e' || c == 'E')
                    do_op(GUI_SECNOTES_BEGIN_EDIT,
                          (uint32_t)sel);
                else if (c == 'c' || c == 'C')
                    do_op(GUI_SECNOTES_COPY, (uint32_t)sel);
                else if (c == 'd' || c == 'D')
                    do_op(GUI_SECNOTES_DELETE, (uint32_t)sel);
            } else if (vio.state == 3) {
                if (c == 0x1B) gui_exit(0);
                else if (c == KEY_UP && sel > 0) sel--;
                else if (c == KEY_DOWN &&
                         sel + 1 < (int)rows) sel++;
                else if (c == 'n' || c == 'N')
                    do_op(GUI_SECNOTES_BEGIN_ADD, 0);
                else if ((c == '\n' || c == '\r') && rows > 0) {
                    view_scroll = 0;
                    do_op(GUI_SECNOTES_VIEW, (uint32_t)sel);
                } else if ((c == 'e' || c == 'E') && rows > 0)
                    do_op(GUI_SECNOTES_BEGIN_EDIT,
                          (uint32_t)sel);
                else if ((c == 'c' || c == 'C') && rows > 0)
                    do_op(GUI_SECNOTES_COPY, (uint32_t)sel);
                else if ((c == 'd' || c == 'D') && rows > 0)
                    do_op(GUI_SECNOTES_DELETE, (uint32_t)sel);
                else if (c == '/')
                    do_op(GUI_SECNOTES_SEARCH, 0);
                else if (c == 'x' || c == 'X') {
                    do_op(GUI_SECNOTES_CLEAR_SEARCH, 0);
                    sel = 0; top = 0;
                } else if (c == 'l' || c == 'L')
                    do_op(GUI_SECNOTES_LOCK, 0);
            } else if (vio.state == 6) {
                /* 検索中: 文字入力はシェルが横取りする。
                 * ここへ届くのは上下キーだけ。 */
                if (c == KEY_UP && sel > 0) sel--;
                else if (c == KEY_DOWN &&
                         sel + 1 < (int)rows) sel++;
            }
            /* 作成・解錠・編集・削除確認のキーはすべて
             * シェルが横取りするのでここへは届かない。 */
        }
        if (ev.type == GUI_EV_CLICK &&
            (vio.state == 3 || vio.state == 6)) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 4;
            if (row >= 0 && top + row < (int)rows)
                sel = top + row;
        }
        draw();
    }
}
