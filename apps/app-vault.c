/* PrismOS - パスワードマネージャー (分離版、第38弾 41/110)
 * 委譲型ゲスト (GUI_VAULT = 72)。秘密情報はシェル側
 * のみで扱い、このゲストはマスク済みの長さと非秘密
 * フィールドだけを受け取って描画する。マスター
 * パスワードと項目パスワードの入力はシェルが横取り
 * するので、キーイベントとしても届かない。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_vault_io vio;
static uint32_t rows;
static int sel;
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
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_VAULT_LIST;
    if (gui_vault(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "vault: state=");
        append_u32(log, sizeof(log), vio.state);
        append(log, sizeof(log), " rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static void mask(char *d, size_t cap, uint32_t n) {
    d[0] = '\0';
    for (uint32_t i = 0; i < n && i < 32; i++)
        append(d, cap, "*");
    if (n == 0) append(d, cap, L("(empty)", "(空)"));
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Password Manager",
                           "パスワードマネージャー"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch), vio.status,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    uint32_t st = vio.state;
    if (st <= 2) {
        /* 作成・確認・解錠: マスクだけ表示 */
        char buf[128]; buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Master password: ", "マスターパスワード: "));
        char m[40]; mask(m, sizeof(m), vio.input_len);
        append(buf, sizeof(buf), m);
        gui_text_small(8, (uint32_t)(8 + 3 * ch), buf,
                       g_theme.text, (int32_t)g_theme.window_bg);
        gui_text_small(8, (uint32_t)(8 + 5 * ch),
            L("Enter = OK, Esc = exit. Input is handled by "
              "the shell; this app never sees it.",
              "Enter = 決定、Esc = 閉じる。入力はシェル側で"
              "処理され、このアプリには届きません"),
            g_theme.dim, (int32_t)g_theme.window_bg);
        return;
    }
    if (st == 4) {
        const char *labels[4] = {
            L("Service: ", "サービス名: "),
            L("ID: ", "ID: "),
            L("Password: ", "パスワード: "),
            L("Memo: ", "メモ: ")};
        const char *vals[4] = {vio.service, vio.id, NULL, vio.memo};
        for (int i = 0; i < 4; i++) {
            char buf[256]; buf[0] = '\0';
            append(buf, sizeof(buf),
                   (uint32_t)i == vio.index ? "> " : "  ");
            append(buf, sizeof(buf), labels[i]);
            if (i == 2) {
                char m[40]; mask(m, sizeof(m), vio.input_len);
                append(buf, sizeof(buf), m);
            } else {
                append(buf, sizeof(buf), vals[i]);
            }
            gui_text_small(8, (uint32_t)(8 + (3 + i) * ch), buf,
                           (uint32_t)i == vio.index
                               ? g_theme.accent : g_theme.text,
                           (int32_t)g_theme.window_bg);
        }
        return;
    }
    gui_text_small(8, (uint32_t)(8 + 2 * ch),
        L("N = add, E = edit, D = delete, R = reveal (10s), "
          "C = copy, S = search, A = all, L = lock, Esc = exit",
          "N = 追加、E = 編集、D = 削除、R = 表示(10秒)、"
          "C = コピー、S = 検索、A = 全件、L = ロック、Esc = 閉じる"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    if (vio.memo[0]) {
        char buf[128]; buf[0] = '\0';
        append(buf, sizeof(buf), L("Search: ", "検索: "));
        append(buf, sizeof(buf), vio.memo);
        gui_text_small(8, (uint32_t)(8 + 3 * ch), buf,
                       g_theme.accent, (int32_t)g_theme.window_bg);
    }
    for (uint32_t i = 0; i < rows && i < 14; i++) {
        gui_vault_io g;
        g_memset(&g, 0, sizeof(g));
        g.op = GUI_VAULT_GET; g.index = i;
        if (gui_vault(&g) != 0 || g.result != 0) break;
        char buf[320]; buf[0] = '\0';
        append(buf, sizeof(buf), (int)i == sel ? "> " : "  ");
        append(buf, sizeof(buf), g.service);
        append(buf, sizeof(buf), "  ");
        append(buf, sizeof(buf), g.id);
        append(buf, sizeof(buf), "  ");
        char m[40]; mask(m, sizeof(m), g.input_len);
        append(buf, sizeof(buf), m);
        if (g.memo[0]) {
            append(buf, sizeof(buf), "  ");
            append(buf, sizeof(buf), g.memo);
        }
        gui_text_small(8, (uint32_t)(8 + (5 + (int)i) * ch), buf,
                       (int)i == sel ? g_theme.accent : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    if (rows == 0)
        gui_text_small(8, (uint32_t)(8 + 5 * ch),
                       L("(no entries - press N to add)",
                         "(項目がありません - N で追加)"),
                       g_theme.dim, (int32_t)g_theme.window_bg);
    /* 表示中のパスワードはシェルがこの行へ重ね描きする */
}
static void do_op(uint32_t op) {
    gui_vault_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = op; g.index = (uint32_t)sel;
    (void)gui_vault(&g);
}
void app_main(void) {
    gui_log("vault: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("vault: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == 0x1B) gui_exit(0);
            else if (c == KEY_UP && sel > 0) sel--;
            else if (c == KEY_DOWN && sel + 1 < (int)rows) sel++;
            else if (c == 'n' || c == 'N') do_op(GUI_VAULT_BEGIN_ADD);
            else if (c == 'e' || c == 'E') do_op(GUI_VAULT_BEGIN_EDIT);
            else if (c == 'd' || c == 'D') do_op(GUI_VAULT_DELETE);
            else if (c == 'r' || c == 'R') do_op(GUI_VAULT_REVEAL);
            else if (c == 'c' || c == 'C') do_op(GUI_VAULT_COPY);
            else if (c == 's' || c == 'S') do_op(GUI_VAULT_SEARCH);
            else if (c == 'a' || c == 'A') do_op(GUI_VAULT_CLEAR_SEARCH);
            else if (c == 'l' || c == 'L') do_op(GUI_VAULT_LOCK);
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 5;
            if (row >= 0 && row < (int)rows) sel = row;
        }
        draw();
    }
}
