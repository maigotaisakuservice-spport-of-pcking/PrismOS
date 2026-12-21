/* PrismOS - ファイアウォール管理 (分離版、第39弾 46/110)
 * 委譲型ゲスト (GUI_FIREWALL = 77)。ルール評価・
 * 永続化 (fw.txt)・権限判定・監査はすべてシェル側。
 * 管理者専用で、非管理者はシェルが拒否する。
 * 危険な操作 (削除・全削除・既定を拒否へ) はここで
 * 確認してから送り、シェルが実行直前に再判定する。 */
#include "guilib.h"
static gui_firewall_io vio;
static uint32_t rows;
static int sel;
static int top;
static int mode; /* 0=一覧 1=追加フォーム 2=確認 */
static int confirm_kind; /* 0=削除 1=全削除 2=既定拒否 */
static uint32_t confirm_dir;
static int logged;
/* 追加フォーム */
static int f_field; /* 0=方向 1=動作 2=プロトコル 3=相手 4=ポート */
static uint32_t f_dir;    /* 1=in 2=out 0=both */
static uint32_t f_action; /* 0=allow 1=deny */
static uint32_t f_proto;  /* 0=any 6=tcp 17=udp 1=icmp */
static char f_peer[24];
static char f_port[8];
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
    vio.op = GUI_FIREWALL_LIST;
    vio.index = (uint32_t)mode; /* Esc 配送判定用 */
    if (gui_firewall(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (sel < 0) sel = 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "firewall: rules=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static const char *act_name(uint32_t a) {
    return a ? L("deny", "拒否") : L("allow", "許可");
}
static void draw_list(void) {
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Firewall Manager",
                           "ファイアウォール管理"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    char line[256]; line[0] = '\0';
    append(line, sizeof(line),
           L("Default policy: inbound ", "既定ポリシー: 受信 "));
    append(line, sizeof(line), act_name(vio.default_in));
    append(line, sizeof(line), L(", outbound ", "、送信 "));
    append(line, sizeof(line), act_name(vio.default_out));
    append(line, sizeof(line), L("  (I / O = change)",
                                 "  (I / O = 変更)"));
    gui_text_small(8, (uint32_t)(8 + ch), line,
                   g_theme.text, (int32_t)g_theme.window_bg);
    line[0] = '\0';
    append(line, sizeof(line), L("Hits: default-in ",
                                 "ヒット: 既定受信 "));
    append_u32(line, sizeof(line), vio.default_hits_in);
    append(line, sizeof(line), L(" default-out ",
                                 " 既定送信 "));
    append_u32(line, sizeof(line), vio.default_hits_out);
    append(line, sizeof(line), L(" established ",
                                 " 確立済み "));
    append_u32(line, sizeof(line), vio.established_hits);
    append(line, sizeof(line), L(" exception ",
                                 " 例外 "));
    append_u32(line, sizeof(line), vio.exception_hits);
    gui_text_small(8, (uint32_t)(8 + 2 * ch), line,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 3 * ch),
        L("First matching rule wins. Replies to allowed "
          "outbound traffic pass.",
          "最初に一致したルールで決まります。許可した"
          "送信への戻りは通ります"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 4 * ch),
        L("Always allowed: address setup (DHCP, neighbor "
          "discovery) and ARP. DNS needs a rule under "
          "default-deny.",
          "常に許可: アドレス取得 (DHCP・近隣探索) と "
          "ARP。既定拒否では DNS にも許可ルールが要ります"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 5 * ch), vio.status,
                   g_theme.accent, (int32_t)g_theme.window_bg);
    int page = 14;
    if (sel < top) top = sel;
    if (sel >= top + page) top = sel - page + 1;
    for (int i = 0; i < page && top + i < (int)rows; i++) {
        gui_firewall_io g;
        g_memset(&g, 0, sizeof(g));
        g.op = GUI_FIREWALL_GET;
        g.index = (uint32_t)(top + i);
        if (gui_firewall(&g) != 0 || g.result != 0) break;
        char buf[192]; buf[0] = '\0';
        append(buf, sizeof(buf), top + i == sel ? "> " : "  ");
        append_u32(buf, sizeof(buf), (uint32_t)(top + i + 1));
        append(buf, sizeof(buf), ". ");
        append(buf, sizeof(buf), g.text);
        gui_text_small(8, (uint32_t)(8 + (7 + i) * ch), buf,
                       top + i == sel ? g_theme.accent
                                      : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    if (rows == 0)
        gui_text_small(8, (uint32_t)(8 + 7 * ch),
                       L("(no rules)", "(ルールがありません)"),
                       g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 22 * ch),
        L("A = add, D = delete, Space = on/off, "
          "C = delete all, Esc = exit. Admin only.",
          "A = 追加、D = 削除、Space = 有効/無効、"
          "C = 全削除、Esc = 閉じる。管理者専用"),
        g_theme.dim, (int32_t)g_theme.window_bg);
}
static const char *dir_name(uint32_t d) {
    return d == 1 ? L("inbound", "受信")
           : d == 2 ? L("outbound", "送信")
                    : L("both", "両方向");
}
static const char *proto_name(uint32_t p) {
    return p == 6 ? "TCP" : p == 17 ? "UDP"
           : p == 1 ? "ICMP" : L("any", "すべて");
}
static void draw_form(void) {
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Firewall Manager - add rule",
                           "ファイアウォール管理 - ルール追加"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    const char *labels[5] = {
        L("Direction", "方向"), L("Action", "動作"),
        L("Protocol", "プロトコル"),
        L("Peer (IPv4, addr/prefix, empty = any)",
          "相手 (IPv4、アドレス/プレフィックス、空欄 = any)"),
        L("Service port (empty = any, TCP/UDP only)",
          "サービスポート (空欄 = any、TCP/UDP のみ)")};
    const char *values[5];
    values[0] = dir_name(f_dir);
    values[1] = act_name(f_action);
    values[2] = proto_name(f_proto);
    values[3] = f_peer[0] ? f_peer : L("(any)", "(any)");
    values[4] = f_port[0] ? f_port : L("(any)", "(any)");
    for (int i = 0; i < 5; i++) {
        char buf[192]; buf[0] = '\0';
        append(buf, sizeof(buf), i == f_field ? "> " : "  ");
        append(buf, sizeof(buf), labels[i]);
        append(buf, sizeof(buf), ": ");
        append(buf, sizeof(buf), values[i]);
        if (i == f_field && i >= 3) append(buf, sizeof(buf), "_");
        gui_text_small(8, (uint32_t)(8 + (2 + i * 2) * ch), buf,
                       i == f_field ? g_theme.accent
                                    : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    gui_text_small(8, (uint32_t)(8 + 13 * ch), vio.status,
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 15 * ch),
        L("Up/Down = field, Left/Right = change choice, "
          "type to edit, Enter = add, Esc = cancel.",
          "上下 = 項目、左右 = 選択肢の変更、入力で編集、"
          "Enter = 追加、Esc = 取消"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 16 * ch),
        L("Port is the service port: outbound = "
          "destination, inbound = this device. IPv6 "
          "matches any-peer rules and defaults only.",
          "ポートはサービスポート (送信 = 宛先、受信 = "
          "自機)。IPv6 は相手 any のルールと既定のみ"),
        g_theme.dim, (int32_t)g_theme.window_bg);
}
static void draw_confirm(void) {
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Firewall Manager",
                           "ファイアウォール管理"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    const char *msg;
    if (confirm_kind == 0)
        msg = L("Delete the selected rule?",
                "選択中のルールを削除しますか?");
    else if (confirm_kind == 1)
        msg = L("Delete ALL rules? Default policies "
                "stay as they are.",
                "全ルールを削除しますか? 既定ポリシーは"
                "そのままです");
    else
        msg = L("Set the default policy to DENY? "
                "Traffic without a matching allow rule "
                "will stop (address setup still passes).",
                "既定ポリシーを拒否にしますか? 許可ルールに"
                "一致しない通信は止まります (アドレス取得は"
                "通ります)");
    gui_text_small(8, (uint32_t)(8 + 2 * ch), msg,
                   g_theme.text, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 4 * ch),
                   L("Y = yes, N / Esc = cancel.",
                     "Y = はい、N / Esc = 取消"),
                   g_theme.dim, (int32_t)g_theme.window_bg);
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    if (mode == 1) draw_form();
    else if (mode == 2) draw_confirm();
    else draw_list();
}
static void do_op(uint32_t op) {
    gui_firewall_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = op;
    g.index = (uint32_t)sel;
    (void)gui_firewall(&g);
}
static void submit_add(void) {
    gui_firewall_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = GUI_FIREWALL_ADD;
    g.dir = f_dir;
    g.action = f_action;
    g.proto = f_proto;
    size_t i;
    for (i = 0; f_peer[i] && i + 1 < sizeof(g.peer); i++)
        g.peer[i] = f_peer[i];
    g.peer[i] = '\0';
    for (i = 0; f_port[i] && i + 1 < sizeof(g.port_text); i++)
        g.port_text[i] = f_port[i];
    g.port_text[i] = '\0';
    (void)gui_firewall(&g);
    if (g.result == 0) mode = 0;
}
static void cycle_field(int delta) {
    if (f_field == 0) {
        static const uint32_t dirs[3] = {2, 1, 0};
        int i = f_dir == 2 ? 0 : f_dir == 1 ? 1 : 2;
        i = (i + delta + 3) % 3;
        f_dir = dirs[i];
    } else if (f_field == 1) {
        f_action = f_action ? 0 : 1;
    } else if (f_field == 2) {
        static const uint32_t protos[4] = {6, 17, 1, 0};
        int i = f_proto == 6 ? 0 : f_proto == 17 ? 1
                : f_proto == 1 ? 2 : 3;
        i = (i + delta + 4) % 4;
        f_proto = protos[i];
    }
}
static void type_char(int c) {
    char *buf = f_field == 3 ? f_peer : f_port;
    size_t cap = f_field == 3 ? sizeof(f_peer)
                              : sizeof(f_port);
    size_t n = g_strlen(buf);
    if (c == '\b' || c == 0x7F) {
        if (n) buf[n - 1] = '\0';
        return;
    }
    int ok = (c >= '0' && c <= '9') ||
             (f_field == 3 && (c == '.' || c == '/'));
    if (ok && n + 1 < cap) {
        buf[n] = (char)c;
        buf[n + 1] = '\0';
    }
}
static void confirm_yes(void) {
    if (confirm_kind == 0) {
        do_op(GUI_FIREWALL_DELETE);
    } else if (confirm_kind == 1) {
        do_op(GUI_FIREWALL_CLEAR);
    } else {
        gui_firewall_io g;
        g_memset(&g, 0, sizeof(g));
        g.op = GUI_FIREWALL_SET_DEFAULT;
        g.dir = confirm_dir;
        g.action = 1;
        (void)gui_firewall(&g);
    }
    mode = 0;
}
static void toggle_default(uint32_t dir) {
    uint32_t cur = dir == 1 ? vio.default_in
                            : vio.default_out;
    if (cur == 0) {
        /* 拒否へは危険操作として確認する。 */
        confirm_kind = 2;
        confirm_dir = dir;
        mode = 2;
        return;
    }
    gui_firewall_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = GUI_FIREWALL_SET_DEFAULT;
    g.dir = dir;
    g.action = 0;
    (void)gui_firewall(&g);
}
void app_main(void) {
    gui_log("firewall: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("firewall: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            scan();
            if (mode == 2) {
                if (c == 'y' || c == 'Y') confirm_yes();
                else if (c == 'n' || c == 'N' || c == 0x1B)
                    mode = 0;
            } else if (mode == 1) {
                if (c == 0x1B) mode = 0;
                else if (c == KEY_UP && f_field > 0) f_field--;
                else if (c == KEY_DOWN && f_field < 4)
                    f_field++;
                else if (c == KEY_LEFT) cycle_field(-1);
                else if (c == KEY_RIGHT) cycle_field(1);
                else if (c == '\n' || c == '\r') submit_add();
                else if (f_field >= 3) type_char(c);
            } else {
                if (c == 0x1B) gui_exit(0);
                else if (c == KEY_UP && sel > 0) sel--;
                else if (c == KEY_DOWN && sel + 1 < (int)rows)
                    sel++;
                else if (c == KEY_PGUP) {
                    sel -= 14;
                    if (sel < 0) sel = 0;
                } else if (c == KEY_PGDN) {
                    sel += 14;
                    if (sel >= (int)rows)
                        sel = rows ? (int)rows - 1 : 0;
                } else if (c == 'a' || c == 'A') {
                    f_field = 0;
                    f_dir = 2;
                    f_action = 1;
                    f_proto = 6;
                    f_peer[0] = '\0';
                    f_port[0] = '\0';
                    mode = 1;
                } else if ((c == 'd' || c == 'D') && rows) {
                    confirm_kind = 0;
                    mode = 2;
                } else if (c == ' ' && rows) {
                    do_op(GUI_FIREWALL_TOGGLE);
                } else if (c == 'c' || c == 'C') {
                    confirm_kind = 1;
                    mode = 2;
                } else if (c == 'i' || c == 'I') {
                    toggle_default(1);
                } else if (c == 'o' || c == 'O') {
                    toggle_default(2);
                }
            }
        }
        if (ev.type == GUI_EV_CLICK && mode == 0) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 7;
            if (row >= 0 && top + row < (int)rows)
                sel = top + row;
        }
        draw();
    }
}
