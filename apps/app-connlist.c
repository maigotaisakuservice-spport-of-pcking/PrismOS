/* PrismOS - ネットワーク接続一覧
 * (分離版、第43弾 60/110、ネットワークカテゴリ完了)
 * 委譲型ゲスト (GUI_CONNLIST = 91)。現在の TCP
 * 接続・直近の UDP 送受信先・終了済み履歴は
 * シェル側が実台帳から写し、ここでは 1 秒ごとの
 * TICK で取得して表示と選択だけを行う。切断は
 * 管理者のみで、シェル側でも判定と監査記録を
 * 行う。通信そのものは行わない。 */
#include "guilib.h"

static gui_connlist_io cio;
static int have_result;
static int selected; /* 選択中の表示行 (見出し以外) */
static int confirm_disconnect;
static gui_connlist_row confirm_row;

static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}
static void append_u64(char *d, size_t cap, uint64_t v) {
    char rev[24]; int n = 0;
    if (!v) { append(d, cap, "0"); return; }
    while (v) { rev[n++] = (char)('0' + v % 10u); v /= 10u; }
    char t[24]; int p = 0;
    while (n) t[p++] = rev[--n];
    t[p] = '\0'; append(d, cap, t);
}

static int row_selectable(int i) {
    return i >= 0 && i < (int)cio.count &&
           cio.rows[i].proto != 2;
}

static void fix_selection(void) {
    if (row_selectable(selected)) return;
    for (int i = 0; i < (int)cio.count; i++) {
        if (row_selectable(i)) {
            selected = i;
            return;
        }
    }
    selected = -1;
}

static void move_selection(int dir) {
    int i = selected;
    for (;;) {
        i += dir;
        if (i < 0 || i >= (int)cio.count) return;
        if (row_selectable(i)) {
            selected = i;
            return;
        }
    }
}

static void log_sample(void) {
    char log[192];
    log[0] = '\0';
    append(log, sizeof(log), "connlist: sample tcp=");
    append_u64(log, sizeof(log), cio.tcp_count);
    append(log, sizeof(log), " udp=");
    append_u64(log, sizeof(log), cio.udp_count);
    append(log, sizeof(log), " hist=");
    append_u64(log, sizeof(log), cio.hist_count);
    gui_log(log);
    for (int i = 0; i < (int)cio.count; i++) {
        if (cio.rows[i].proto == 2) continue;
        log[0] = '\0';
        append(log, sizeof(log), "connlist: row ");
        append(log, sizeof(log), cio.rows[i].line);
        gui_log(log);
    }
}

static uint32_t logged_tcp, logged_udp, logged_hist;
static int logged_valid;

static void call_op(uint32_t op, int log_it) {
    gui_connlist_row key = confirm_row;
    g_memset(&cio, 0, sizeof(cio));
    cio.op = op;
    if (op == GUI_CONNLIST_DISCONNECT) {
        cio.key_v6 = key.v6;
        cio.key_peer_port = key.peer_port;
        cio.key_local_port = key.local_port;
        for (int i = 0; i < 16; i++) {
            cio.key_peer[i] = key.peer[i];
        }
    }
    if (gui_connlist(&cio) != 0) {
        cio.status[0] = '\0';
        append(cio.status, sizeof(cio.status),
               L("Delegation failed.",
                 "委譲に失敗しました"));
        have_result = 0;
        return;
    }
    have_result = 1;
    fix_selection();
    /* 件数が変わったら自動更新でもログに残す
     * (接続の出現・終了が追える)。 */
    if (log_it || !logged_valid ||
        cio.tcp_count != logged_tcp ||
        cio.udp_count != logged_udp ||
        cio.hist_count != logged_hist) {
        log_sample();
        logged_tcp = cio.tcp_count;
        logged_udp = cio.udp_count;
        logged_hist = cio.hist_count;
        logged_valid = 1;
    }
}

static void draw(void) {
    gui_theme_refresh();
    uint32_t bg = g_theme.window_bg;
    uint32_t fg = g_theme.text;
    uint32_t dim = g_theme.dim;
    uint32_t accent = g_theme.accent;
    int ch = (int)g_theme.cell_h;
    int sh = (int)g_theme.surf_h;
    gui_clear(bg);
    gui_text_small(8, 8,
                   L("Connection List",
                     "ネットワーク接続一覧"),
                   fg, (int32_t)bg);
    gui_text_small(
        8, (uint32_t)(8 + ch),
        L("Auto-refresh every second. Up/Down = "
          "select, R = refresh now, D = disconnect "
          "(admin only), Esc = back.",
          "1秒ごとに自動更新。上下 = 選択、R = "
          "今すぐ更新、D = 切断 (管理者のみ)、"
          "Esc = 戻る"),
        dim, (int32_t)bg);
    char head[128];
    head[0] = '\0';
    append(head, sizeof(head),
           L("TCP connections: ", "TCP接続: "));
    append_u64(head, sizeof(head), cio.tcp_count);
    append(head, sizeof(head),
           L("   Recent UDP peers: ",
             "   直近のUDP相手: "));
    append_u64(head, sizeof(head), cio.udp_count);
    append(head, sizeof(head),
           L("   Closed (recent): ",
             "   終了済み (直近): "));
    append_u64(head, sizeof(head), cio.hist_count);
    gui_text_small(8, (uint32_t)(8 + 2 * ch), head,
                   accent, (int32_t)bg);
    int y = 8 + 4 * ch;
    if (have_result && cio.count == 0) {
        gui_text_small(
            8, (uint32_t)y,
            L("(no connections or recent UDP peers)",
              "(接続も直近のUDP相手もありません)"),
            dim, (int32_t)bg);
        y += ch;
    }
    for (int i = 0; i < (int)cio.count &&
                    y < sh - 6 * ch;
         i++) {
        char row[128];
        row[0] = '\0';
        append(row, sizeof(row),
               i == selected ? "> " : "  ");
        append(row, sizeof(row), cio.rows[i].line);
        uint32_t color = fg;
        if (cio.rows[i].proto == 2) {
            color = accent;
        } else if (i == selected) {
            color = accent;
        }
        gui_text_small(8, (uint32_t)y, row, color,
                       (int32_t)bg);
        y += ch;
    }
    /* 注意書き (シェル側が実情を整形して渡す)。 */
    y += ch;
    const char *p = cio.text;
    while (*p && y < sh - 3 * ch) {
        char row[192];
        int n = 0;
        while (*p && *p != '\n' && n < 191) {
            row[n++] = *p++;
        }
        row[n] = '\0';
        if (*p == '\n') p++;
        gui_text_small(8, (uint32_t)y, row, dim,
                       (int32_t)bg);
        y += ch;
    }
    if (confirm_disconnect) {
        char row[192];
        row[0] = '\0';
        append(row, sizeof(row),
               L("Disconnect this connection? "
                 "The owning app will see an error. "
                 "Y = yes, N = no  ",
                 "この接続を切断しますか? 所有アプリは"
                 "エラーとして扱います。Y = はい、"
                 "N = いいえ  "));
        append(row, sizeof(row), confirm_row.line);
        gui_text_small(8, (uint32_t)(sh - 2 * ch), row,
                       accent, (int32_t)bg);
    }
    gui_text_small(8, (uint32_t)(sh - ch), cio.status,
                   accent, (int32_t)bg);
}

/* 表示内容の簡易ハッシュ。変化が無い TICK では
 * 再描画しない (描画中に届いたキーイベントが
 * 次の TICK に上書きされるのを防ぐ)。 */
static uint32_t draw_hash(void) {
    uint32_t h = 2166136261u;
    const uint8_t *p = (const uint8_t *)&cio;
    for (size_t i = 0; i < sizeof(cio); i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    h ^= (uint32_t)(selected + 2) * 2654435761u;
    h ^= (uint32_t)confirm_disconnect * 40503u;
    h ^= (uint32_t)have_result;
    return h;
}

void app_main(void) {
    gui_log("connlist: isolated app started");
    have_result = 0;
    selected = -1;
    confirm_disconnect = 0;
    logged_valid = 0;
    g_memset(&confirm_row, 0, sizeof(confirm_row));
    call_op(GUI_CONNLIST_SAMPLE, 1);
    draw();
    uint32_t shown_hash = draw_hash();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("connlist: faulting now "
                    "(on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_TICK &&
            !confirm_disconnect) {
            call_op(GUI_CONNLIST_SAMPLE, 0);
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (confirm_disconnect) {
                if (c == 'y' || c == 'Y') {
                    confirm_disconnect = 0;
                    call_op(GUI_CONNLIST_DISCONNECT, 1);
                } else if (c == 'n' || c == 'N') {
                    confirm_disconnect = 0;
                    call_op(GUI_CONNLIST_SAMPLE, 0);
                }
            } else if (c == KEY_UP) {
                move_selection(-1);
            } else if (c == KEY_DOWN) {
                move_selection(1);
            } else if (c == 'r' || c == 'R' ||
                       c == '\n' || c == '\r') {
                call_op(GUI_CONNLIST_SAMPLE, 1);
            } else if (c == 'd' || c == 'D') {
                if (row_selectable(selected) &&
                    cio.rows[selected].disconnectable) {
                    confirm_row = cio.rows[selected];
                    confirm_disconnect = 1;
                } else {
                    /* 切断できない行では理由を出す
                     * (状態は次の更新で戻る)。 */
                    cio.status[0] = '\0';
                    append(cio.status,
                           sizeof(cio.status),
                           L("Only a current TCP "
                             "connection can be "
                             "disconnected.",
                             "切断できるのは現在のTCP"
                             "接続だけです"));
                }
            }
        }
        uint32_t h = draw_hash();
        if (h != shown_hash) {
            draw();
            shown_hash = h;
        }
    }
}
