/* PrismOS - セキュリティ診断 (分離版、第40弾 47/110)
 * 委譲型ゲスト (GUI_SECCHECK = 78)。設定の実測と判定、
 * 保存の実行と権限判定はすべてシェル側。このゲストは
 * 整形済みの項目行だけを受け取る。PIN・鍵・トークン
 * などの秘密はシェルからも渡らない (有無と件数だけ)。
 * 管理者専用で、非管理者には拒否の旨だけが返る。
 *
 * Prism Security が整合性・挙動のスキャンなのに対し、
 * こちらは設定の弱点診断であることを画面にも明記する。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_seccheck_io vio;
static uint32_t rows;
static int sel;
static int top;
static int confirm; /* 1 = 上書き確認中 */
static int logged;
static char status[192];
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
static const char *grade_label(uint32_t g) {
    switch (g) {
    case GUI_SECCHECK_OK: return L("[OK] ", "[OK] ");
    case GUI_SECCHECK_WARN: return L("[warn] ", "[注意] ");
    case GUI_SECCHECK_BAD: return L("[fix] ", "[要対応] ");
    default: return L("[?] ", "[確認できない] ");
    }
}
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_SECCHECK_LIST;
    vio.index = confirm ? 1u : 0u; /* 確認中をシェルへ伝える */
    if (gui_seccheck(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (sel < 0) sel = 0;
    if (!logged) {
        logged = 1;
        char log[96]; log[0] = '\0';
        append(log, sizeof(log), "seccheck: rows=");
        append_u32(log, sizeof(log), rows);
        append(log, sizeof(log), " ok=");
        append_u32(log, sizeof(log), vio.ok_count);
        append(log, sizeof(log), " warn=");
        append_u32(log, sizeof(log), vio.warn_count);
        append(log, sizeof(log), " bad=");
        append_u32(log, sizeof(log), vio.bad_count);
        append(log, sizeof(log), " unknown=");
        append_u32(log, sizeof(log), vio.unknown_count);
        gui_log(log);
    }
}
static int fetch(uint32_t i, gui_seccheck_io *g) {
    g_memset(g, 0, sizeof(*g));
    g->op = GUI_SECCHECK_GET;
    g->index = i;
    return gui_seccheck(g) == 0 && g->result == 0 ? 0 : -1;
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Security Check", "セキュリティ診断"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch),
        L("Checks settings for weak points. Prism Security "
          "scans integrity and behaviour instead.",
          "設定の弱点を診断します。整合性・挙動のスキャンは"
          " Prism Security の役割です"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    char sum[160]; sum[0] = '\0';
    append(sum, sizeof(sum), L("OK ", "OK "));
    append_u32(sum, sizeof(sum), vio.ok_count);
    append(sum, sizeof(sum), L(" / warn ", " / 注意 "));
    append_u32(sum, sizeof(sum), vio.warn_count);
    append(sum, sizeof(sum), L(" / fix ", " / 要対応 "));
    append_u32(sum, sizeof(sum), vio.bad_count);
    append(sum, sizeof(sum), L(" / unknown ", " / 確認できない "));
    append_u32(sum, sizeof(sum), vio.unknown_count);
    append(sum, sizeof(sum),
           L("   Up/Down = select, S = save report, "
             "C = copy, Esc = exit",
             "   上下 = 選択、S = レポート保存、"
             "C = コピー、Esc = 閉じる"));
    gui_text_small(8, (uint32_t)(8 + 2 * ch), sum,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    if (rows == 0) {
        gui_text_small(8, (uint32_t)(8 + 4 * ch), vio.status,
                       g_theme.text, (int32_t)g_theme.window_bg);
        return;
    }
    int page = 8;
    if (sel < top) top = sel;
    if (sel >= top + page) top = sel - page + 1;
    for (int i = 0; i < page && top + i < (int)rows; i++) {
        gui_seccheck_io g;
        if (fetch((uint32_t)(top + i), &g) != 0) break;
        char buf[256]; buf[0] = '\0';
        append(buf, sizeof(buf), top + i == sel ? "> " : "  ");
        append(buf, sizeof(buf), grade_label(g.grade));
        append(buf, sizeof(buf), g.title);
        gui_text_small(8, (uint32_t)(8 + (4 + 2 * i) * ch), buf,
                       top + i == sel ? g_theme.accent
                                      : g_theme.text,
                       (int32_t)g_theme.window_bg);
        char det[256]; det[0] = '\0';
        append(det, sizeof(det), "    ");
        append(det, sizeof(det), g.text);
        gui_text_small(8, (uint32_t)(8 + (5 + 2 * i) * ch), det,
                       g_theme.dim, (int32_t)g_theme.window_bg);
    }
    const char *foot = confirm
        ? L("security-check.txt exists. Overwrite? "
            "Y = overwrite, N/Esc = cancel",
            "security-check.txt があります。上書きしますか? "
            "Y = 上書き、N/Esc = 取消")
        : (status[0] ? status : vio.status);
    gui_text_small(8, (uint32_t)(8 + 21 * ch), foot,
                   g_theme.accent, (int32_t)g_theme.window_bg);
}
static void do_save(int overwrite) {
    gui_seccheck_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = GUI_SECCHECK_SAVE;
    g.index = overwrite ? 1u : 0u;
    status[0] = '\0';
    if (gui_seccheck(&g) != 0) {
        append(status, sizeof(status),
               L("Save failed.", "保存に失敗しました"));
        return;
    }
    if (g.result == 3) { /* 既存ファイル: 確認へ */
        confirm = 1;
        return;
    }
    confirm = 0;
    append(status, sizeof(status), g.status);
    if (g.result == 0) gui_log("seccheck: report saved");
}
static void copy_all(void) {
    static char buf[1024];
    buf[0] = '\0';
    append(buf, sizeof(buf),
           L("Security Check report\n",
             "セキュリティ診断レポート\n"));
    int truncated = 0;
    for (uint32_t i = 0; i < rows; i++) {
        gui_seccheck_io g;
        if (fetch(i, &g) != 0) break;
        char line[384]; line[0] = '\0';
        append(line, sizeof(line), grade_label(g.grade));
        append(line, sizeof(line), g.title);
        append(line, sizeof(line), ": ");
        append(line, sizeof(line), g.text);
        append(line, sizeof(line), "\n");
        if (g_strlen(buf) + g_strlen(line) + 1 >= sizeof(buf)) {
            truncated = 1;
            break;
        }
        append(buf, sizeof(buf), line);
    }
    status[0] = '\0';
    if (gui_textclip_set(buf, g_strlen(buf), 0) == 0) {
        append(status, sizeof(status),
               truncated
                   ? L("Copied (first 1023 bytes; clipboard "
                       "limit). Save for the full report.",
                       "コピーしました (クリップボード上限のため"
                       "先頭1023バイト)。全体は保存でどうぞ")
                   : L("Copied.", "コピーしました"));
        gui_log("seccheck: copied");
    } else {
        append(status, sizeof(status),
               L("Copy failed.", "コピーに失敗しました"));
    }
}
void app_main(void) {
    gui_log("seccheck: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("seccheck: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (confirm) {
                if (c == 'y' || c == 'Y') do_save(1);
                else if (c == 'n' || c == 'N' || c == 0x1B) {
                    confirm = 0;
                    status[0] = '\0';
                    append(status, sizeof(status),
                           L("Save cancelled.",
                             "保存を取り消しました"));
                    gui_log("seccheck: save cancelled");
                }
            } else if (c == 0x1B) {
                gui_exit(0);
            } else if (c == KEY_UP && sel > 0) {
                sel--;
            } else if (c == KEY_DOWN && sel + 1 < (int)rows) {
                sel++;
            } else if (c == 's' || c == 'S') {
                do_save(0);
            } else if (c == 'c' || c == 'C') {
                copy_all();
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / (int)g_theme.cell_h;
            int idx = top + (row - 4) / 2;
            if (row >= 4 && idx >= 0 && idx < (int)rows)
                sel = idx;
        }
        draw();
    }
}
