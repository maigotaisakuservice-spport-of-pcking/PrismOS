/* PrismOS - 監査レポート生成 (分離版、第40弾 49/110)
 * 委譲型ゲスト (GUI_AUDITREPORT = 80)。監査ログの
 * 集計・連鎖検証・保存の実行と権限判定はすべてシェル
 * 側。このゲストは整形済みの集計行だけを受け取る。
 * 生ログは渡らず、セキュリティ関連イベントの抜粋
 * (時刻・種別・詳細) だけが集計行に含まれる。復号前
 * (封印中) は中身が渡らず、その旨だけ表示する。
 * 管理者専用で、非管理者には拒否の旨だけが返る。
 *
 * 期間は今日 / 直近7日 / 全期間 / 日付範囲指定。
 * レポートはテキスト (audit-report.txt) と HTML
 * (audit-report.html) で保存でき、既存ファイルの
 * 上書きは確認してから。コピーは通常のクリップボード
 * (1023 バイト上限)。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_auditreport_io vio;
static uint32_t rows;
static int sel;
static int top;
static uint32_t period; /* GUI_AUDITREPORT_* */
static char range_text[32]; /* 指定期間 "YYYY-MM-DD..YYYY-MM-DD" */
static int confirm;      /* 1 = 上書き確認中 */
static int confirm_html; /* 確認中の保存形式 */
static int range_input;  /* 1 = 日付範囲の入力中 */
static char range_edit[32];
static int range_len;
static int logged_period; /* ログ済みの期間 (-1 = 未) */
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
static void append_i32(char *d, size_t cap, int32_t v) {
    if (v < 0) {
        append(d, cap, "-");
        append_u32(d, cap, (uint32_t)(-v));
    } else {
        append_u32(d, cap, (uint32_t)v);
    }
}
static int guest_mode(void) {
    if (confirm) return 1;
    if (range_input) return 2;
    return 0;
}
static void fill_common(gui_auditreport_io *g) {
    g->period = period;
    size_t i = 0;
    while (range_text[i] && i + 1 < sizeof(g->range_text)) {
        g->range_text[i] = range_text[i];
        i++;
    }
    g->range_text[i] = '\0';
}
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_AUDITREPORT_LIST;
    vio.index = (uint32_t)guest_mode();
    fill_common(&vio);
    if (gui_auditreport(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (sel < 0) sel = 0;
    if (logged_period != (int)period) {
        logged_period = (int)period;
        char log[192]; log[0] = '\0';
        append(log, sizeof(log), "auditreport: period=");
        append_u32(log, sizeof(log), period);
        append(log, sizeof(log), " rows=");
        append_u32(log, sizeof(log), rows);
        append(log, sizeof(log), " total=");
        append_u32(log, sizeof(log), vio.total);
        append(log, sizeof(log), " login_ok=");
        append_u32(log, sizeof(log), vio.login_ok);
        append(log, sizeof(log), " login_fail=");
        append_u32(log, sizeof(log), vio.login_fail);
        append(log, sizeof(log), " deny=");
        append_u32(log, sizeof(log), vio.deny);
        append(log, sizeof(log), " security=");
        append_u32(log, sizeof(log), vio.security_total);
        append(log, sizeof(log), " sealed=");
        append_u32(log, sizeof(log), vio.sealed);
        append(log, sizeof(log), " chain=");
        append_i32(log, sizeof(log), vio.verify_rc);
        gui_log(log);
    }
}
static int fetch(uint32_t i, gui_auditreport_io *g) {
    g_memset(g, 0, sizeof(*g));
    g->op = GUI_AUDITREPORT_GET;
    g->index = i;
    fill_common(g);
    return gui_auditreport(g) == 0 && g->result == 0 ? 0 : -1;
}
static const char *period_label(uint32_t p) {
    switch (p) {
    case GUI_AUDITREPORT_TODAY:
        return L("Today", "今日");
    case GUI_AUDITREPORT_LAST7:
        return L("Last 7 days", "直近7日");
    case GUI_AUDITREPORT_CUSTOM:
        return L("Custom range", "指定期間");
    default:
        return L("All entries", "全期間");
    }
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Audit Report", "監査レポート生成"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    char head[256]; head[0] = '\0';
    append(head, sizeof(head), L("Period: ", "期間: "));
    append(head, sizeof(head), period_label(period));
    if (period == GUI_AUDITREPORT_CUSTOM) {
        append(head, sizeof(head), " ");
        append(head, sizeof(head), range_text);
    }
    append(head, sizeof(head),
           L("   1=Today 2=Last 7 days 3=All 4=Range, "
             "S=save text, H=save HTML, C=copy, Esc=exit",
             "   1=今日 2=直近7日 3=全期間 4=範囲指定、"
             "S=テキスト保存、H=HTML保存、C=コピー、"
             "Esc=閉じる"));
    gui_text_small(8, (uint32_t)(8 + ch), head, g_theme.dim,
                   (int32_t)g_theme.window_bg);
    char sum[256]; sum[0] = '\0';
    if (vio.sealed) {
        append(sum, sizeof(sum),
               L("The audit log is sealed (not decrypted "
                 "yet).",
                 "監査ログは復号前 (封印中) で読めません"));
    } else {
        append(sum, sizeof(sum), L("Entries ", "件数 "));
        append_u32(sum, sizeof(sum), vio.total);
        append(sum, sizeof(sum), L(" / login ok ", " / ログイン成功 "));
        append_u32(sum, sizeof(sum), vio.login_ok);
        append(sum, sizeof(sum), L(" / fail ", " / 失敗 "));
        append_u32(sum, sizeof(sum), vio.login_fail);
        append(sum, sizeof(sum), L(" / denials ", " / 拒否 "));
        append_u32(sum, sizeof(sum), vio.deny);
        append(sum, sizeof(sum), L(" / security ", " / セキュリティ関連 "));
        append_u32(sum, sizeof(sum), vio.security_total);
        append(sum, sizeof(sum), L(" / chain ", " / 連鎖 "));
        if (vio.verify_rc == 0) {
            append(sum, sizeof(sum), L("OK", "正常"));
        } else if (vio.verify_rc == -1) {
            append(sum, sizeof(sum), L("BROKEN seq ", "破損 seq "));
            append_i32(sum, sizeof(sum), vio.bad_seq);
        } else {
            append(sum, sizeof(sum), L("unreadable", "読めません"));
        }
    }
    gui_text_small(8, (uint32_t)(8 + 2 * ch), sum, g_theme.dim,
                   (int32_t)g_theme.window_bg);
    if (rows == 0) {
        gui_text_small(8, (uint32_t)(8 + 4 * ch), vio.status,
                       g_theme.text, (int32_t)g_theme.window_bg);
        return;
    }
    int page = 8;
    if (sel < top) top = sel;
    if (sel >= top + page) top = sel - page + 1;
    for (int i = 0; i < page && top + i < (int)rows; i++) {
        gui_auditreport_io g;
        if (fetch((uint32_t)(top + i), &g) != 0) break;
        char buf[384]; buf[0] = '\0';
        append(buf, sizeof(buf), top + i == sel ? "> " : "  ");
        append(buf, sizeof(buf), g.title);
        gui_text_small(8, (uint32_t)(8 + (4 + 2 * i) * ch), buf,
                       top + i == sel ? g_theme.accent
                                      : g_theme.text,
                       (int32_t)g_theme.window_bg);
        char det[384]; det[0] = '\0';
        append(det, sizeof(det), "    ");
        append(det, sizeof(det), g.text);
        gui_text_small(8, (uint32_t)(8 + (5 + 2 * i) * ch), det,
                       g_theme.dim, (int32_t)g_theme.window_bg);
    }
    char foot[384]; foot[0] = '\0';
    if (confirm) {
        append(foot, sizeof(foot),
               confirm_html ? "audit-report.html"
                            : "audit-report.txt");
        append(foot, sizeof(foot),
               L(" exists. Overwrite? Y = overwrite, "
                 "N/Esc = cancel",
                 " があります。上書きしますか? "
                 "Y = 上書き、N/Esc = 取消"));
    } else if (range_input) {
        append(foot, sizeof(foot),
               L("Range YYYY-MM-DD..YYYY-MM-DD: ",
                 "範囲 YYYY-MM-DD..YYYY-MM-DD: "));
        append(foot, sizeof(foot), range_edit);
        append(foot, sizeof(foot),
               L("_  (Enter = apply, Esc = cancel)",
                 "_  (Enter = 適用、Esc = 取消)"));
    } else {
        append(foot, sizeof(foot),
               status[0] ? status : vio.status);
    }
    gui_text_small(8, (uint32_t)(8 + 21 * ch), foot,
                   g_theme.accent, (int32_t)g_theme.window_bg);
}
static void do_save(int html, int overwrite) {
    gui_auditreport_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = html ? GUI_AUDITREPORT_SAVE_HTML
                : GUI_AUDITREPORT_SAVE_TEXT;
    g.index = overwrite ? 1u : 0u;
    fill_common(&g);
    status[0] = '\0';
    if (gui_auditreport(&g) != 0) {
        append(status, sizeof(status),
               L("Save failed.", "保存に失敗しました"));
        return;
    }
    if (g.result == 3) { /* 既存ファイル: 確認へ */
        confirm = 1;
        confirm_html = html;
        return;
    }
    confirm = 0;
    append(status, sizeof(status), g.status);
    if (g.result == 0) {
        gui_log(html ? "auditreport: html saved"
                     : "auditreport: text saved");
    }
}
static void copy_all(void) {
    static char buf[1024];
    buf[0] = '\0';
    append(buf, sizeof(buf),
           L("Audit Report\n", "監査レポート\n"));
    int truncated = 0;
    for (uint32_t i = 0; i < rows; i++) {
        gui_auditreport_io g;
        if (fetch(i, &g) != 0) break;
        char line[384]; line[0] = '\0';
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
        gui_log("auditreport: copied");
    } else {
        append(status, sizeof(status),
               L("Copy failed.", "コピーに失敗しました"));
    }
}
static void set_period(uint32_t p) {
    period = p;
    sel = 0;
    top = 0;
    status[0] = '\0';
}
static void apply_range(void) {
    /* 入力をシェル側で検証してもらう: 指定期間として
     * 一覧を取り直し、不正なら元の期間へ戻す。 */
    uint32_t old_period = period;
    char old_range[32];
    size_t i = 0;
    while (range_text[i] && i + 1 < sizeof(old_range)) {
        old_range[i] = range_text[i];
        i++;
    }
    old_range[i] = '\0';
    period = GUI_AUDITREPORT_CUSTOM;
    i = 0;
    while (range_edit[i] && i + 1 < sizeof(range_text)) {
        range_text[i] = range_edit[i];
        i++;
    }
    range_text[i] = '\0';
    gui_auditreport_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = GUI_AUDITREPORT_LIST;
    g.index = 0;
    fill_common(&g);
    status[0] = '\0';
    if (gui_auditreport(&g) != 0 || g.result != 0) {
        period = old_period;
        i = 0;
        while (old_range[i] && i + 1 < sizeof(range_text)) {
            range_text[i] = old_range[i];
            i++;
        }
        range_text[i] = '\0';
        append(status, sizeof(status),
               g.status[0] ? g.status
                           : L("Invalid range.",
                               "範囲の形式が正しくありません"));
        gui_log("auditreport: range rejected");
    } else {
        sel = 0;
        top = 0;
        gui_log("auditreport: range applied");
    }
    range_input = 0;
}
void app_main(void) {
    gui_log("auditreport: isolated app started");
    period = GUI_AUDITREPORT_LAST7;
    logged_period = -1;
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("auditreport: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (confirm) {
                if (c == 'y' || c == 'Y') {
                    do_save(confirm_html, 1);
                } else if (c == 'n' || c == 'N' || c == 0x1B) {
                    confirm = 0;
                    status[0] = '\0';
                    append(status, sizeof(status),
                           L("Save cancelled.",
                             "保存を取り消しました"));
                    gui_log("auditreport: save cancelled");
                }
            } else if (range_input) {
                if (c == 0x1B) {
                    range_input = 0;
                    status[0] = '\0';
                    append(status, sizeof(status),
                           L("Range input cancelled.",
                             "範囲入力を取り消しました"));
                } else if (c == '\n' || c == '\r') {
                    apply_range();
                } else if (c == 0x08 || c == 0x7F) {
                    if (range_len > 0) {
                        range_edit[--range_len] = '\0';
                    }
                } else if ((c >= '0' && c <= '9') || c == '-' ||
                           c == '.') {
                    if (range_len + 1 <
                        (int)sizeof(range_edit)) {
                        range_edit[range_len++] = (char)c;
                        range_edit[range_len] = '\0';
                    }
                }
            } else if (c == 0x1B) {
                gui_exit(0);
            } else if (c == KEY_UP && sel > 0) {
                sel--;
            } else if (c == KEY_DOWN && sel + 1 < (int)rows) {
                sel++;
            } else if (c == '1') {
                set_period(GUI_AUDITREPORT_TODAY);
            } else if (c == '2') {
                set_period(GUI_AUDITREPORT_LAST7);
            } else if (c == '3') {
                set_period(GUI_AUDITREPORT_ALL);
            } else if (c == '4' || c == 'r' || c == 'R') {
                range_input = 1;
                range_len = 0;
                range_edit[0] = '\0';
                /* 現在の指定があれば初期値にする。 */
                if (period == GUI_AUDITREPORT_CUSTOM) {
                    size_t i = 0;
                    while (range_text[i] &&
                           i + 1 < sizeof(range_edit)) {
                        range_edit[i] = range_text[i];
                        i++;
                    }
                    range_edit[i] = '\0';
                    range_len = (int)i;
                }
            } else if (c == 's' || c == 'S') {
                do_save(0, 0);
            } else if (c == 'h' || c == 'H') {
                do_save(1, 0);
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
