/* PrismOS - USB認証キー管理 (分離版、第40弾 48/110)
 * 委譲型ゲスト (GUI_USBKEY = 79)。登録・失効・方式変更・
 * 媒体の読み書き・権限判定はすべてシェル側。このゲストは
 * 整形済みの行だけを受け取る。鍵の秘密・検証子・回復
 * コード・管理者PINはシェルから渡らない (PIN入力と
 * 回復コード表示はシェル側オーバーレイ)。管理者専用で、
 * 非管理者には拒否の旨だけが返る。
 *
 * 方式:
 *   off     使わない
 *   alt     画面ロックは PIN か鍵 (ログインは PIN のみ)
 *   require ログインと画面ロックで PIN+鍵。鍵を失くした
 *           ときは回復コードで開け、方式は off に戻る。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_usbkey_io vio;
static uint32_t rows;
static int sel;
static int top;
static int state; /* 0=一覧 1=ラベル入力 2=失効確認
                   * 3=方式変更確認 */
static int pending_mode;
static int logged;
static char label[25];
static int label_len;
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
static const char *mode_label(uint32_t m) {
    switch (m) {
    case 1: return L("PIN or key (screen lock)",
                     "PINか鍵 (画面ロック)");
    case 2: return L("PIN + key (login and screen lock)",
                     "PIN+鍵 (ログインと画面ロック)");
    default: return L("off", "オフ");
    }
}
static const char *medium_label(void) {
    if (vio.media_blocked) {
        return L("external media is blocked by policy",
                 "外部メディア制限中");
    }
    switch (vio.medium) {
    case GUI_USBKEY_MED_NOTFAT:
        return L("USB storage found, but not FAT16 "
                 "(key cannot be stored)",
                 "USBストレージはありますがFAT16では"
                 "ありません (鍵を置けません)");
    case GUI_USBKEY_MED_NOKEY:
        return L("USB storage (FAT16) found, no key file "
                 "yet: R = register this medium",
                 "USBストレージ (FAT16) あり、鍵ファイル"
                 "なし: R = この媒体を登録");
    case GUI_USBKEY_MED_KEY:
        return vio.present
            ? L("registered key is connected",
                "登録済みの鍵が接続されています")
            : L("key file found, but not registered here",
                "鍵ファイルはありますが未登録です");
    default:
        return L("no USB storage (insert before power-on; "
                 "there is no hot-plug detection)",
                 "USBストレージなし (電源投入前に挿して"
                 "ください。抜き差し検知はありません)");
    }
}
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_USBKEY_LIST;
    vio.index = (uint32_t)state;
    if (gui_usbkey(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (sel < 0) sel = 0;
    if (!logged) {
        logged = 1;
        char log[96]; log[0] = '\0';
        append(log, sizeof(log), "usbkey: keys=");
        append_u32(log, sizeof(log), rows);
        append(log, sizeof(log), " mode=");
        append_u32(log, sizeof(log), vio.mode);
        append(log, sizeof(log), " medium=");
        append_u32(log, sizeof(log), vio.medium);
        gui_log(log);
    }
}
static int fetch(uint32_t i, gui_usbkey_io *g) {
    g_memset(g, 0, sizeof(*g));
    g->op = GUI_USBKEY_GET;
    g->index = i;
    return gui_usbkey(g) == 0 && g->result == 0 ? 0 : -1;
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("USB Key Manager", "USB認証キー管理"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    char head[256]; head[0] = '\0';
    append(head, sizeof(head), L("Mode: ", "方式: "));
    append(head, sizeof(head), mode_label(vio.mode));
    append(head, sizeof(head), L("   Keys: ", "   鍵: "));
    append_u32(head, sizeof(head), rows);
    gui_text_small(8, (uint32_t)(8 + ch), head,
                   g_theme.text, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 2 * ch), medium_label(),
                   g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 3 * ch),
        L("R = register medium, D = revoke, M = change "
          "mode, Esc = exit. Changes ask for the admin "
          "PIN (shell overlay).",
          "R = 媒体を登録、D = 失効、M = 方式変更、"
          "Esc = 閉じる。変更時は管理者PINを確認します"
          " (シェル側表示)"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    if (rows == 0) {
        gui_text_small(8, (uint32_t)(8 + 5 * ch),
            vio.is_admin
                ? L("No keys registered yet.",
                    "登録済みの鍵はまだありません")
                : vio.status,
            g_theme.text, (int32_t)g_theme.window_bg);
    }
    int page = 6;
    if (sel < top) top = sel;
    if (sel >= top + page) top = sel - page + 1;
    for (int i = 0; i < page && top + i < (int)rows; i++) {
        gui_usbkey_io g;
        if (fetch((uint32_t)(top + i), &g) != 0) break;
        char buf[256]; buf[0] = '\0';
        append(buf, sizeof(buf), top + i == sel ? "> " : "  ");
        append(buf, sizeof(buf), g.title);
        if (vio.present == (uint32_t)(top + i + 1)) {
            append(buf, sizeof(buf),
                   L("  [connected]", "  [接続中]"));
        }
        gui_text_small(8, (uint32_t)(8 + (5 + 2 * i) * ch), buf,
                       top + i == sel ? g_theme.accent
                                      : g_theme.text,
                       (int32_t)g_theme.window_bg);
        char det[256]; det[0] = '\0';
        append(det, sizeof(det), "    ");
        append(det, sizeof(det), g.text);
        gui_text_small(8, (uint32_t)(8 + (6 + 2 * i) * ch), det,
                       g_theme.dim, (int32_t)g_theme.window_bg);
    }
    gui_text_small(8, (uint32_t)(8 + 18 * ch),
        L("Lost key: in PIN+key mode the recovery code "
          "(shown once when enabling) unlocks and turns "
          "the mode off. Keep it apart from the key.",
          "鍵を失くしたら: PIN+鍵方式では、有効化時に"
          "一度だけ表示される回復コードで開け、方式は"
          "オフに戻ります。鍵とは別に保管してください"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    const char *foot;
    char form[256];
    if (state == 1) {
        form[0] = '\0';
        append(form, sizeof(form),
               L("Label for this key: ", "この鍵の名前: "));
        append(form, sizeof(form), label);
        append(form, sizeof(form),
               L("_  (Enter = register, Esc = cancel)",
                 "_  (Enter = 登録、Esc = 取消)"));
        foot = form;
    } else if (state == 2) {
        foot = L("Revoke the selected key? It will stop "
                 "working on this machine. "
                 "Y = revoke, N/Esc = cancel",
                 "選択中の鍵を失効させますか? この本体では"
                 "使えなくなります。Y = 失効、N/Esc = 取消");
    } else if (state == 3) {
        form[0] = '\0';
        append(form, sizeof(form),
               L("Change mode to: ", "方式を変更: "));
        append(form, sizeof(form),
               mode_label((uint32_t)pending_mode));
        append(form, sizeof(form),
               L("?  Y = change, N/Esc = cancel",
                 "  Y = 変更、N/Esc = 取消"));
        foot = form;
    } else {
        foot = status[0] ? status : vio.status;
    }
    gui_text_small(8, (uint32_t)(8 + 20 * ch), foot,
                   g_theme.accent, (int32_t)g_theme.window_bg);
}
static void request(uint32_t op, uint32_t index) {
    gui_usbkey_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = op;
    g.index = index;
    if (op == GUI_USBKEY_REGISTER) {
        size_t i = 0;
        while (label[i] && i + 1 < sizeof(g.label)) {
            g.label[i] = label[i];
            i++;
        }
        g.label[i] = '\0';
    }
    status[0] = '\0';
    if (gui_usbkey(&g) != 0) {
        append(status, sizeof(status),
               L("Request failed.", "要求に失敗しました"));
        return;
    }
    append(status, sizeof(status), g.status);
    if (g.result == 3) {
        gui_log("usbkey: admin PIN requested");
    }
}
void app_main(void) {
    gui_log("usbkey: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("usbkey: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (state == 1) {
                if (c == 0x1B) {
                    state = 0;
                    gui_log("usbkey: register cancelled");
                } else if (c == '\n' || c == '\r') {
                    state = 0;
                    request(GUI_USBKEY_REGISTER, 0);
                } else if (c == '\b' || c == 0x7F) {
                    if (label_len > 0) {
                        label[--label_len] = '\0';
                    }
                } else if (c >= 32 && c < 127 &&
                           label_len < 24) {
                    label[label_len++] = (char)c;
                    label[label_len] = '\0';
                }
            } else if (state == 2) {
                if (c == 'y' || c == 'Y') {
                    state = 0;
                    request(GUI_USBKEY_REVOKE, (uint32_t)sel);
                } else if (c == 'n' || c == 'N' || c == 0x1B) {
                    state = 0;
                    gui_log("usbkey: revoke cancelled");
                }
            } else if (state == 3) {
                if (c == 'y' || c == 'Y') {
                    state = 0;
                    request(GUI_USBKEY_SETMODE,
                            (uint32_t)pending_mode);
                } else if (c == 'n' || c == 'N' || c == 0x1B) {
                    state = 0;
                    gui_log("usbkey: mode change cancelled");
                }
            } else if (c == 0x1B) {
                gui_exit(0);
            } else if (c == KEY_UP && sel > 0) {
                sel--;
            } else if (c == KEY_DOWN && sel + 1 < (int)rows) {
                sel++;
            } else if (c == 'r' || c == 'R') {
                state = 1;
                label_len = 0;
                label[0] = '\0';
            } else if ((c == 'd' || c == 'D') && rows > 0) {
                state = 2;
            } else if (c == 'm' || c == 'M') {
                pending_mode = (int)((vio.mode + 1) % 3);
                state = 3;
            }
        }
        if (ev.type == GUI_EV_CLICK && state == 0) {
            int row = (ev.y - 8) / (int)g_theme.cell_h;
            int idx = top + (row - 5) / 2;
            if (row >= 5 && idx >= 0 && idx < (int)rows)
                sel = idx;
        }
        draw();
    }
}
