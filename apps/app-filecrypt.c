/* PrismOS - ファイル暗号化ツール (分離版、第38弾 43/110)
 * 委譲型ゲスト (GUI_FILECRYPT = 74)。パスワード入力は
 * シェルが横取りし、このゲストはマスク済みの長さだけを
 * 受け取る。形式: AES-256-CTR + HMAC-SHA-256 の
 * 認証付きコンテナ (.penc)。上限 512KB。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_filecrypt_io vio;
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
    vio.op = GUI_FILECRYPT_LIST;
    if (gui_filecrypt(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "filecrypt: rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("File Encryption", "ファイル暗号化"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch), vio.status,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    if (vio.state != 0) {
        char buf[192]; buf[0] = '\0';
        append(buf, sizeof(buf), vio.name);
        append(buf, sizeof(buf), "  ");
        for (uint32_t i = 0; i < vio.input_len && i < 32; i++)
            append(buf, sizeof(buf), "*");
        gui_text_small(8, (uint32_t)(8 + 3 * ch), buf,
                       g_theme.text, (int32_t)g_theme.window_bg);
        gui_text_small(8, (uint32_t)(8 + 5 * ch),
            L("Enter = OK, Esc = cancel. Password input is "
              "handled by the shell; this app never sees it.",
              "Enter = 決定、Esc = 取消。パスワード入力は"
              "シェル側で処理され、このアプリには届きません"),
            g_theme.dim, (int32_t)g_theme.window_bg);
        return;
    }
    gui_text_small(8, (uint32_t)(8 + 2 * ch),
        L("E = encrypt to .penc (original kept), "
          "D = decrypt, Esc = exit. Limit 512KB. "
          "Protected/built-in files are not listed.",
          "E = .penc へ暗号化(元は残る)、D = 復号、"
          "Esc = 閉じる。上限512KB。保護・組み込みは非表示"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    for (uint32_t i = 0; i < rows && i < 16; i++) {
        gui_filecrypt_io g;
        g_memset(&g, 0, sizeof(g));
        g.op = GUI_FILECRYPT_GET; g.index = i;
        if (gui_filecrypt(&g) != 0 || g.result != 0) break;
        char buf[192]; buf[0] = '\0';
        append(buf, sizeof(buf), (int)i == sel ? "> " : "  ");
        append(buf, sizeof(buf), g.name);
        append(buf, sizeof(buf), "  (");
        append_u32(buf, sizeof(buf), g.size);
        append(buf, sizeof(buf), " B)");
        if (g.is_encrypted)
            append(buf, sizeof(buf),
                   L(" [encrypted]", " [暗号化済み]"));
        gui_text_small(8, (uint32_t)(8 + (4 + (int)i) * ch), buf,
                       (int)i == sel ? g_theme.accent : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    if (rows == 0)
        gui_text_small(8, (uint32_t)(8 + 4 * ch),
                       L("(no files)", "(ファイルがありません)"),
                       g_theme.dim, (int32_t)g_theme.window_bg);
}
static void do_op(uint32_t op) {
    gui_filecrypt_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = op; g.index = (uint32_t)sel;
    (void)gui_filecrypt(&g);
}
void app_main(void) {
    gui_log("filecrypt: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("filecrypt: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == 0x1B) gui_exit(0);
            else if (c == KEY_UP && sel > 0) sel--;
            else if (c == KEY_DOWN && sel + 1 < (int)rows) sel++;
            else if (c == 'e' || c == 'E') do_op(GUI_FILECRYPT_ENCRYPT);
            else if (c == 'd' || c == 'D') do_op(GUI_FILECRYPT_DECRYPT);
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 4;
            if (row >= 0 && row < (int)rows) sel = row;
        }
        draw();
    }
}
