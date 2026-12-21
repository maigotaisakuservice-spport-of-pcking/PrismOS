/* PrismOS - システム情報 (分離版、第37弾 37/110)
 * 委譲型ゲスト (GUI_SYSINFO = 68)。実測値はシェル側で
 * 集め、測れない項目は「不明」と明記して渡す。
 * デバイスマネージャーが機器の状態一覧なのに対し、
 * こちらは詳細スペックのテキスト表示とコピーが役割。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_sysinfo_io vio;
static int scroll;
static uint32_t rows;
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
static int fetch(uint32_t i, char *out, size_t cap) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_SYSINFO_GET; vio.index = i;
    if (gui_sysinfo(&vio) != 0 || vio.result != 0) return -1;
    out[0] = '\0'; append(out, cap, vio.line);
    return 0;
}
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_SYSINFO_LIST;
    rows = (gui_sysinfo(&vio) == 0) ? vio.rows : 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "sysinfo: rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("System Information", "システム情報"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch),
        L("Measured values only; unknown items say so. "
          "Up/Down = scroll, C = copy text, Esc = exit",
          "実測値のみ表示し、不明な項目は不明と明記します。"
          "上下 = スクロール、C = テキストをコピー、Esc = 閉じる"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    int view = 20;
    if (scroll > (int)rows - view) scroll = (int)rows - view;
    if (scroll < 0) scroll = 0;
    for (int r = 0; r < view; r++) {
        int i = scroll + r;
        if (i >= (int)rows) break;
        char buf[192];
        if (fetch((uint32_t)i, buf, sizeof(buf)) != 0) break;
        gui_text_small(8, (uint32_t)(8 + (3 + r) * ch), buf,
                       g_theme.text, (int32_t)g_theme.window_bg);
    }
    if (status[0])
        gui_text_small(8, (uint32_t)(8 + 24 * ch), status,
                       g_theme.accent, (int32_t)g_theme.window_bg);
}
static void copy_all(void) {
    static char buf[1024];
    buf[0] = '\0';
    int truncated = 0;
    for (uint32_t i = 0; i < rows; i++) {
        char line[192];
        if (fetch(i, line, sizeof(line)) != 0) break;
        if (g_strlen(buf) + g_strlen(line) + 2 >= sizeof(buf)) {
            truncated = 1; break;
        }
        append(buf, sizeof(buf), line);
        append(buf, sizeof(buf), "\n");
    }
    status[0] = '\0';
    if (gui_textclip_set(buf, g_strlen(buf), 0) == 0) {
        append(status, sizeof(status),
               truncated ? L("Copied (first 1023 bytes; clipboard limit).",
                             "コピーしました (クリップボード上限のため先頭1023バイト)")
                         : L("Copied.", "コピーしました"));
        gui_log("sysinfo: copied");
    } else {
        append(status, sizeof(status),
               L("Copy failed.", "コピーに失敗しました"));
    }
}
void app_main(void) {
    gui_log("sysinfo: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("sysinfo: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == 0x1B) gui_exit(0);
            else if (c == KEY_UP && scroll > 0) scroll--;
            else if (c == KEY_DOWN) scroll++;
            else if (c == 'c' || c == 'C') copy_all();
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 3;
            if (row >= 0) scroll = row;
        }
        draw();
    }
}
