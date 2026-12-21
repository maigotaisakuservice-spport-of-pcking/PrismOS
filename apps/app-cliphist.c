/* PrismOS - クリップボード履歴 (分離版、第37弾 40/110)
 * 委譲型ゲスト (GUI_CLIPHIST = 71)。履歴はシェル側の
 * RAM のみに保持し、ディスクへは書かない (秘密が混ざる
 * ため。再起動で消える)。パスワード等の保護入力欄には
 * コピー経路自体が無い。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_cliphist_io vio;
static uint32_t rows;
static int sel;
static int logged;
static char status[128];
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
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_CLIPHIST_LIST;
    rows = (gui_cliphist(&vio) == 0) ? vio.rows : 0;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "cliphist: rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Clipboard History", "クリップボード履歴"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    char head[256]; head[0] = '\0';
    append(head, sizeof(head),
           vio.enabled ? L("History on (H = off), keep ",
                           "履歴オン (H = オフ)、保持 ")
                       : L("History OFF (H = on), keep ",
                           "履歴オフ (H = オン)、保持 "));
    append_u32(head, sizeof(head), vio.max);
    append(head, sizeof(head), L(" (M), auto-erase ", " 件 (M)、自動消去 "));
    if (vio.expire) {
        append_u32(head, sizeof(head), vio.expire);
        append(head, sizeof(head), L(" min (X)", " 分 (X)"));
    } else {
        append(head, sizeof(head), L("off (X)", "なし (X)"));
    }
    gui_text_small(8, (uint32_t)(8 + ch), head,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 2 * ch),
        L("Enter = copy again, P = pin, D = delete, C = clear all, "
          "Esc = exit. RAM only; gone after restart.",
          "Enter = 再コピー、P = 固定、D = 削除、C = 全消去、"
          "Esc = 閉じる。RAMのみ保持し再起動で消えます"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    for (uint32_t i = 0; i < rows && i < 16; i++) {
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_CLIPHIST_GET; vio.index = i;
        if (gui_cliphist(&vio) != 0 || vio.result != 0) break;
        char buf[320]; buf[0] = '\0';
        append(buf, sizeof(buf), (int)i == sel ? "> " : "  ");
        append(buf, sizeof(buf), vio.pinned ? "[pin] " : "      ");
        /* 改行は空白にして1行表示 */
        char one[200]; size_t p = 0;
        for (size_t k = 0; vio.text[k] && p + 1 < sizeof(one); k++)
            one[p++] = (vio.text[k] == '\n' || vio.text[k] == '\r')
                           ? ' ' : vio.text[k];
        one[p] = '\0';
        append(buf, sizeof(buf), one);
        append(buf, sizeof(buf), "  (");
        append_u32(buf, sizeof(buf), vio.len);
        append(buf, sizeof(buf), " B)");
        gui_text_small(8, (uint32_t)(8 + (4 + (int)i) * ch), buf,
                       (int)i == sel ? g_theme.accent : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    if (rows == 0)
        gui_text_small(8, (uint32_t)(8 + 4 * ch),
                       L("(empty - copy something in another app)",
                         "(空です - 他のアプリでコピーしてください)"),
                       g_theme.dim, (int32_t)g_theme.window_bg);
    if (status[0])
        gui_text_small(8, (uint32_t)(8 + 22 * ch), status,
                       g_theme.accent, (int32_t)g_theme.window_bg);
}
static void do_op(uint32_t op, const char *logmsg) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = op; vio.index = (uint32_t)sel;
    int ok = gui_cliphist(&vio) == 0 && vio.result == 0;
    status[0] = '\0';
    append(status, sizeof(status),
           ok ? L("Done.", "完了しました")
              : L("Failed or refused.", "失敗または拒否されました"));
    if (ok && logmsg) gui_log(logmsg);
}
void app_main(void) {
    gui_log("cliphist: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("cliphist: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == 0x1B) gui_exit(0);
            else if (c == KEY_UP && sel > 0) sel--;
            else if (c == KEY_DOWN && sel + 1 < (int)rows) sel++;
            else if (c == '\n' || c == '\r')
                do_op(GUI_CLIPHIST_RECOPY, "cliphist: recopied");
            else if (c == 'p' || c == 'P')
                do_op(GUI_CLIPHIST_PIN, "cliphist: pin toggled");
            else if (c == 'd' || c == 'D')
                do_op(GUI_CLIPHIST_DELETE, "cliphist: deleted");
            else if (c == 'c' || c == 'C')
                do_op(GUI_CLIPHIST_CLEAR, "cliphist: cleared");
            else if (c == 'h' || c == 'H')
                do_op(GUI_CLIPHIST_TOGGLE, "cliphist: toggled");
            else if (c == 'm' || c == 'M')
                do_op(GUI_CLIPHIST_MAX, NULL);
            else if (c == 'x' || c == 'X')
                do_op(GUI_CLIPHIST_EXPIRE, NULL);
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 4;
            if (row >= 0 && row < (int)rows) sel = row;
        }
        draw();
    }
}
