/* PrismOS - フォント管理 (分離版、第37弾 38/110)
 * 委譲型ゲスト (GUI_FONTMGR = 69)。搭載フォントの一覧と
 * カバレッジはシェル側の実テーブルから渡し、プレビューは
 * ゲストが実描画する。追加フォントの導入機構は現状
 * 存在しないため、その旨を画面に明記する。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_fontmgr_io vio;
static uint32_t rows;
static int sel;
static uint32_t px = 24;
static int bold;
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
static int fetch(uint32_t i, char *out, size_t cap) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_FONTMGR_GET; vio.index = i;
    if (gui_fontmgr(&vio) != 0 || vio.result != 0) return -1;
    out[0] = '\0'; append(out, cap, vio.line);
    return 0;
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_FONTMGR_LIST;
    rows = (gui_fontmgr(&vio) == 0) ? vio.rows : 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "fontmgr: rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Font Manager", "フォント管理"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch),
        L("Up/Down = font, +/- = preview size, B = bold, Esc = exit. "
          "Installing extra fonts is not supported yet.",
          "上下 = フォント、+/- = プレビュー寸法、B = 太字、Esc = 閉じる。"
          "追加フォントの導入は未対応です"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    for (uint32_t i = 0; i < rows && i < 8; i++) {
        char buf[192];
        if (fetch(i, buf, sizeof(buf)) != 0) break;
        char line[224]; line[0] = '\0';
        append(line, sizeof(line), (int)i == sel ? "> " : "  ");
        append(line, sizeof(line), buf);
        gui_text_small(8, (uint32_t)(8 + (3 + (int)i) * ch), line,
                       (int)i == sel ? g_theme.accent : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    uint32_t y = (uint32_t)(8 + 12 * ch);
    char head[96]; head[0] = '\0';
    append(head, sizeof(head), L("Preview ", "プレビュー "));
    append_u32(head, sizeof(head), px);
    append(head, sizeof(head), bold ? "px bold" : "px");
    gui_text_small(8, y, head, g_theme.dim,
                   (int32_t)g_theme.window_bg);
    y += (uint32_t)ch + 4;
    gui_text_aa_b(8, y, "PrismOS ABC abc 0123456789",
                  g_theme.text, -1, px, bold);
    y += px + 8;
    gui_text_aa_b(8, y,
                  "あいうえお アイウエオ 漢字表示",
                  g_theme.text, -1, px, bold);
    y += px + 8;
    gui_text_aa_b(8, y, "The quick brown fox jumps over 13 lazy dogs.",
                  g_theme.text, -1, px > 20 ? 20 : px, bold);
}
void app_main(void) {
    gui_log("fontmgr: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("fontmgr: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == 0x1B) gui_exit(0);
            else if (c == KEY_UP && sel > 0) sel--;
            else if (c == KEY_DOWN && sel + 1 < (int)rows) sel++;
            else if (c == '+' || c == '=') {
                px = px < 16 ? 16 : px < 20 ? 20 : px < 24 ? 24
                     : px < 32 ? 32 : 48;
                gui_log("fontmgr: size up");
            } else if (c == '-') {
                px = px > 32 ? 32 : px > 24 ? 24 : px > 20 ? 20
                     : px > 16 ? 16 : 12;
            } else if (c == 'b' || c == 'B') {
                bold = !bold;
                gui_log("fontmgr: bold toggled");
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 3;
            if (row >= 0 && row < (int)rows) sel = row;
        }
        draw();
    }
}
