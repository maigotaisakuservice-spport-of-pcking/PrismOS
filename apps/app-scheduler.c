/* PrismOS - タスクスケジューラ (分離版、第37弾 39/110)
 * 委譲型ゲスト (GUI_SCHEDULER = 70)。保存・実行・履歴は
 * シェル側 (schedule.txt、保護ファイル)。実行できる動作は
 * 通知とアプリ起動だけ (実在するもののみ)。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_scheduler_io vio;
static uint32_t rows, hist_rows;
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
static void append_2d(char *d, size_t cap, uint32_t v) {
    if (v < 10) append(d, cap, "0");
    append_u32(d, cap, v);
}
static void append_hhmm(char *d, size_t cap, uint32_t epoch) {
    if (!epoch) { append(d, cap, "--:--"); return; }
    append_2d(d, cap, (epoch / 3600u) % 24u);
    append(d, cap, ":");
    append_2d(d, cap, (epoch / 60u) % 60u);
}
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_SCHEDULER_LIST;
    if (gui_scheduler(&vio) == 0) {
        rows = vio.rows; hist_rows = vio.hist_rows;
    } else rows = hist_rows = 0;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "scheduler: rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Task Scheduler", "タスクスケジューラ"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch),
        L("N = new (notify every 60 min), E = enable/disable, "
          "D = delete, R = run now, Esc = exit",
          "N = 新規 (60分ごとに通知)、E = 有効/無効、"
          "D = 削除、R = 今すぐ実行、Esc = 閉じる"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 2 * ch),
        L("Saved across restarts. Actions: notification or app launch.",
          "再起動後も保持されます。動作は通知またはアプリ起動です"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    for (uint32_t i = 0; i < rows && i < 12; i++) {
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_SCHEDULER_GET; vio.index = i;
        if (gui_scheduler(&vio) != 0 || vio.result != 0) break;
        char buf[256]; buf[0] = '\0';
        append(buf, sizeof(buf), (int)i == sel ? "> " : "  ");
        append(buf, sizeof(buf), vio.enabled ? "[on]  " : "[off] ");
        append(buf, sizeof(buf), vio.name);
        append(buf, sizeof(buf), "  ");
        if (vio.kind == 0) {
            append(buf, sizeof(buf), L("daily ", "毎日 "));
            append_2d(buf, sizeof(buf), vio.hour);
            append(buf, sizeof(buf), ":");
            append_2d(buf, sizeof(buf), vio.minute);
        } else {
            append(buf, sizeof(buf), L("every ", ""));
            append_u32(buf, sizeof(buf), vio.interval);
            append(buf, sizeof(buf), L(" min", "分ごと"));
        }
        append(buf, sizeof(buf),
               vio.action ? L("  launch app #", "  アプリ起動 #")
                          : L("  notify", "  通知"));
        if (vio.action) append_u32(buf, sizeof(buf), vio.app);
        append(buf, sizeof(buf), L("  next ", "  次回 "));
        append_hhmm(buf, sizeof(buf), vio.next_epoch);
        append(buf, sizeof(buf), L("  last ", "  前回 "));
        append_hhmm(buf, sizeof(buf), vio.last_epoch);
        gui_text_small(8, (uint32_t)(8 + (4 + (int)i) * ch), buf,
                       (int)i == sel ? g_theme.accent : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    uint32_t hy = (uint32_t)(8 + 17 * ch);
    gui_text_small(8, hy, L("History", "実行履歴"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    for (uint32_t i = 0; i < hist_rows && i < 5; i++) {
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_SCHEDULER_HIST; vio.index = i;
        if (gui_scheduler(&vio) != 0 || vio.result != 0) break;
        gui_text_small(8, hy + (uint32_t)((1 + (int)i) * ch),
                       vio.hist, g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    if (status[0])
        gui_text_small(8, (uint32_t)(8 + 24 * ch), status,
                       g_theme.accent, (int32_t)g_theme.window_bg);
}
static void do_op(uint32_t op) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = op; vio.index = (uint32_t)sel;
    int ok = gui_scheduler(&vio) == 0 && vio.result == 0;
    status[0] = '\0';
    append(status, sizeof(status),
           ok ? L("Done.", "完了しました")
              : L("Failed or refused.", "失敗または拒否されました"));
    if (ok && op == GUI_SCHEDULER_ADD) gui_log("scheduler: added");
    if (ok && op == GUI_SCHEDULER_RUN) gui_log("scheduler: ran");
}
void app_main(void) {
    gui_log("scheduler: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("scheduler: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == 0x1B) gui_exit(0);
            else if (c == KEY_UP && sel > 0) sel--;
            else if (c == KEY_DOWN && sel + 1 < (int)rows) sel++;
            else if (c == 'n' || c == 'N') do_op(GUI_SCHEDULER_ADD);
            else if (c == 'e' || c == 'E') do_op(GUI_SCHEDULER_TOGGLE);
            else if (c == 'd' || c == 'D') do_op(GUI_SCHEDULER_DELETE);
            else if (c == 'r' || c == 'R') do_op(GUI_SCHEDULER_RUN);
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 4;
            if (row >= 0 && row < (int)rows) sel = row;
        }
        draw();
    }
}
