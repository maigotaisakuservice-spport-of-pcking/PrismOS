/* PrismOS - リモートデスクトップ (分離版、第41弾 51/110)
 * 委譲型ゲスト (GUI_VNC = 82)。VNC (RFB 3.8) の接続・
 * 認証・フレームバッファ保持と描画はすべてシェル側。
 * パスワードはシェルが入力を横取りして保持し、この
 * ゲストには長さだけが渡る (保存もしない)。
 *
 * 対応範囲: セキュリティ種別 None / VNC 認証、
 * 32bpp true-colour、Raw / CopyRect のみ。リモート
 * 画面は最大 1024x768 を保持し、超える分は切り取る。
 * 更新は 1 秒ごとの取得のため描画は約 1 秒間隔。
 * 接続中のキーとマウスはリモートへ送る。切断は
 * ボタンか Ctrl+Q。Esc もリモートへ送る。 */
#include "guilib.h"

#define KEY_CTRL_Q 0xC0
#define FRAME_TOP 72
#define FRAME_BOTTOM 40

static gui_vnc_io vio;
static char target[96];
static int target_len;
static int focus; /* 0=接続先 1=パスワード 2=ボタン */
static int connected;
static int logged_connected;
static int last_mx;
static int last_my;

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

static void call_op(uint32_t op) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = op;
    if (op == GUI_VNC_CONNECT) {
        size_t i = 0;
        while (target[i] && i + 1 < sizeof(vio.target)) {
            vio.target[i] = target[i];
            i++;
        }
        vio.target[i] = '\0';
    }
    (void)gui_vnc(&vio);
    connected = vio.state ? 1 : 0;
}

static void set_pwfocus(void) {
    gui_vnc_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = GUI_VNC_SET_PWFOCUS;
    g.flag = (!connected && focus == 1) ? 1u : 0u;
    (void)gui_vnc(&g);
}

static void do_connect(void) {
    set_pwfocus();
    call_op(GUI_VNC_CONNECT);
    if (connected) {
        char log[128]; log[0] = '\0';
        append(log, sizeof(log), "vnc: guest connected ");
        append_u32(log, sizeof(log), vio.remote_w);
        append(log, sizeof(log), "x");
        append_u32(log, sizeof(log), vio.remote_h);
        gui_log(log);
        logged_connected = 1;
        call_op(GUI_VNC_POLL);
        if (vio.result == 0) gui_log("vnc: frame updated");
    } else {
        gui_log("vnc: connect failed");
    }
}

static void do_disconnect(void) {
    call_op(GUI_VNC_DISCONNECT);
    logged_connected = 0;
    gui_log("vnc: guest disconnected");
    set_pwfocus();
}

static void poll(void) {
    if (!connected) return;
    call_op(GUI_VNC_POLL);
    if (vio.result == 0) {
        gui_log("vnc: frame updated");
    } else if (!connected && logged_connected) {
        logged_connected = 0;
        gui_log("vnc: connection lost");
        set_pwfocus();
    }
}

static void draw(void) {
    gui_theme_refresh();
    uint32_t bg = g_theme.window_bg;
    uint32_t fg = g_theme.text;
    uint32_t dim = g_theme.dim;
    uint32_t accent = g_theme.accent;
    int ch = (int)g_theme.cell_h;
    int sw = (int)g_theme.surf_w;
    int sh = (int)g_theme.surf_h;
    gui_clear(bg);
    gui_text_small(8, 8, L("Remote Desktop (VNC)",
                           "リモートデスクトップ (VNC)"),
                   fg, (int32_t)bg);
    if (!connected) {
        char line[256]; line[0] = '\0';
        append(line, sizeof(line),
               focus == 0 ? "> " : "  ");
        append(line, sizeof(line),
               L("Target: ", "接続先: "));
        append(line, sizeof(line), target);
        if (focus == 0) append(line, sizeof(line), "_");
        append(line, sizeof(line),
               L("   (host[:port], display 0-99)",
                 "   (host[:port]、ディスプレイ 0-99)"));
        gui_text_small(8, (uint32_t)(8 + ch), line,
                       focus == 0 ? accent : fg,
                       (int32_t)bg);
        char pw[128]; pw[0] = '\0';
        append(pw, sizeof(pw), focus == 1 ? "> " : "  ");
        append(pw, sizeof(pw),
               L("Password: ", "パスワード: "));
        for (uint32_t i = 0; i < vio.pw_len && i < 32; i++) {
            append(pw, sizeof(pw), "*");
        }
        if (focus == 1) append(pw, sizeof(pw), "_");
        append(pw, sizeof(pw),
               L("   (kept shell-side, never saved)",
                 "   (シェル側で保持、保存しません)"));
        gui_text_small(8, (uint32_t)(8 + 2 * ch), pw,
                       focus == 1 ? accent : fg,
                       (int32_t)bg);
        gui_text_small(8, (uint32_t)(FRAME_TOP + 8),
                       L("Tab = switch field, Enter = connect, "
                         "Esc = back to Terminal.",
                         "Tab = 欄の切替、Enter = 接続、"
                         "Esc = ターミナルへ戻る"),
                       dim, (int32_t)bg);
        gui_text_small(8, (uint32_t)(FRAME_TOP + 8 + ch),
                       L("Supports RFB 3.8, security None / "
                         "VNC authentication, 32bpp, "
                         "Raw / CopyRect only.",
                         "対応: RFB 3.8、セキュリティ None / "
                         "VNC 認証、32bpp、Raw / CopyRect のみ"),
                       dim, (int32_t)bg);
        gui_text_small(8, (uint32_t)(FRAME_TOP + 8 + 2 * ch),
                       L("Remote screen is kept up to "
                         "1024x768 (larger is cropped) and "
                         "refreshes about once a second.",
                         "リモート画面は最大 1024x768 を保持"
                         " (超える分は切り取り)、更新は約1秒間隔"),
                       dim, (int32_t)bg);
    } else {
        char line[256]; line[0] = '\0';
        append(line, sizeof(line), vio.name);
        append(line, sizeof(line), "  ");
        append_u32(line, sizeof(line), vio.remote_w);
        append(line, sizeof(line), "x");
        append_u32(line, sizeof(line), vio.remote_h);
        append(line, sizeof(line),
               L("   Keys/mouse go to the remote. "
                 "Ctrl+Q = disconnect",
                 "   キー・マウスはリモートへ。"
                 "Ctrl+Q = 切断"));
        gui_text_small(8, (uint32_t)(8 + ch), line, fg,
                       (int32_t)bg);
        /* 切断ボタン (右上)。 */
        gui_fill((uint32_t)(sw - 128), 8, 120,
                 (uint32_t)(ch + 8), g_theme.card);
        gui_text_small((uint32_t)(sw - 112), 12,
                       L("Disconnect", "切断"), accent,
                       (int32_t)g_theme.card);
        /* フレーム領域の枠 (中身はシェルが重ね描き)。 */
        gui_fill(8, FRAME_TOP, (uint32_t)(sw - 16),
                 (uint32_t)(sh - FRAME_TOP - FRAME_BOTTOM),
                 0x202830);
    }
    char foot[256]; foot[0] = '\0';
    append(foot, sizeof(foot), vio.status);
    gui_text_small(8, (uint32_t)(sh - FRAME_BOTTOM + 8), foot,
                   accent, (int32_t)bg);
}

void app_main(void) {
    gui_log("vnc: isolated app started");
    target[0] = '\0';
    target_len = 0;
    focus = 0;
    connected = 0;
    logged_connected = 0;
    last_mx = -100;
    last_my = -100;
    call_op(GUI_VNC_STATUS);
    connected = vio.state ? 1 : 0;
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("vnc: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
        }
        if (ev.type == GUI_EV_TICK) {
            if (connected) {
                poll();
            } else {
                call_op(GUI_VNC_STATUS);
            }
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (connected) {
                if (c == KEY_CTRL_Q) {
                    do_disconnect();
                } else {
                    gui_vnc_io g;
                    g_memset(&g, 0, sizeof(g));
                    g.op = GUI_VNC_KEY;
                    g.key = (uint32_t)c;
                    (void)gui_vnc(&g);
                    gui_log("vnc: key sent");
                    poll();
                }
            } else if (c == '\t') {
                focus = (focus + 1) % 2;
                set_pwfocus();
            } else if (c == '\n' || c == '\r') {
                do_connect();
            } else if (focus == 0) {
                if (c == 0x08 || c == 0x7F) {
                    if (target_len > 0) {
                        target[--target_len] = '\0';
                    }
                } else if (c >= 0x20 && c < 0x7F &&
                           target_len + 1 <
                               (int)sizeof(target)) {
                    target[target_len++] = (char)c;
                    target[target_len] = '\0';
                }
            }
            /* パスワード欄の文字はシェルが横取りする。 */
        }
        if (ev.type == GUI_EV_CLICK) {
            int sw = (int)g_theme.surf_w;
            int sh = (int)g_theme.surf_h;
            int ch = (int)g_theme.cell_h;
            if (connected) {
                if (ev.x >= sw - 128 && ev.y < 8 + ch + 8) {
                    do_disconnect();
                } else if (ev.y >= FRAME_TOP &&
                           ev.y < sh - FRAME_BOTTOM) {
                    gui_vnc_io g;
                    g_memset(&g, 0, sizeof(g));
                    g.op = GUI_VNC_POINTER;
                    g.x = ev.x - 8;
                    g.y = ev.y - FRAME_TOP;
                    g.dw = (uint32_t)(sw - 16);
                    g.dh = (uint32_t)(sh - FRAME_TOP -
                                      FRAME_BOTTOM);
                    g.mask = 1;
                    (void)gui_vnc(&g);
                    g.mask = 0;
                    (void)gui_vnc(&g);
                    gui_log("vnc: pointer sent");
                    poll();
                }
            } else {
                if (ev.y >= 8 + ch && ev.y < 8 + 2 * ch) {
                    focus = 0;
                } else if (ev.y >= 8 + 2 * ch &&
                           ev.y < 8 + 3 * ch) {
                    focus = 1;
                }
                set_pwfocus();
            }
        }
        if (ev.type == GUI_EV_MOVE && connected) {
            int sw = (int)g_theme.surf_w;
            int sh = (int)g_theme.surf_h;
            if (ev.y >= FRAME_TOP &&
                ev.y < sh - FRAME_BOTTOM &&
                (ev.x - last_mx >= 4 || last_mx - ev.x >= 4 ||
                 ev.y - last_my >= 4 || last_my - ev.y >= 4)) {
                last_mx = ev.x;
                last_my = ev.y;
                gui_vnc_io g;
                g_memset(&g, 0, sizeof(g));
                g.op = GUI_VNC_POINTER;
                g.x = ev.x - 8;
                g.y = ev.y - FRAME_TOP;
                g.dw = (uint32_t)(sw - 16);
                g.dh = (uint32_t)(sh - FRAME_TOP -
                                  FRAME_BOTTOM);
                g.mask = 0;
                (void)gui_vnc(&g);
            }
            continue;
        }
        draw();
    }
}
