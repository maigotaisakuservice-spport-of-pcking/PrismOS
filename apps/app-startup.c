/* PrismOS — スタートアップ管理 (分離版)
 *
 * 110 本プログラム第 31 弾。ログイン時に自動で
 * 開くアプリを一覧し、有効/無効を切り替える委譲型
 * ゲスト (GUI_STARTUP = 62)。アプリ一覧・現在の
 * 設定 (startup.txt)・保存・権限判定はすべて
 * シェル側に残り、ゲストはスナップショットの描画と
 * 選択・切替の依頼だけを行う。
 *
 * 既存の自動起動の仕組みは無かったため、実機能
 * として新設した: 有効にしたアプリは次回ログイン
 * 時に記録順に実際に開く (最大 8 件、最後に開いた
 * ものが前面)。端末は既定画面のため対象外で、
 * このアプリ自身も対象外。非表示・許可リストで
 * 拒否・管理者限定の条件に合わないものは、その
 * 旨を表示し、ログイン時には開かない。
 */
#include "guilib.h"

#define SU_VISIBLE 16

static gui_startup_io vio;
static int sel;
static int scroll;
static char status[128];
static int logged_ready;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }
static int cell_h(void) { return (int)g_theme.cell_h; }

static void line(int row, const char *s, uint32_t fg,
                 uint32_t bg) {
    gui_text_small(8, (uint32_t)(8 + row * cell_h()), s, fg,
                   (int32_t)bg);
}

static void append(char *dst, size_t cap, const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_u32(char *dst, size_t cap, uint32_t v) {
    char rev[12];
    int n = 0;
    if (v == 0) {
        append(dst, cap, "0");
        return;
    }
    while (v > 0 && n < (int)sizeof(rev)) {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    char tmp[12];
    int p = 0;
    while (n > 0) {
        tmp[p++] = rev[--n];
    }
    tmp[p] = '\0';
    append(dst, cap, tmp);
}

static void copy_status(const char *s) {
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = s[i];
        i++;
    }
    status[i] = '\0';
}

static int fetch_view(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_STARTUP_GET_VIEW;
    return gui_startup(&vio) == 0;
}

static void toggle_sel(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_STARTUP_TOGGLE;
    vio.index = (uint32_t)sel;
    if (gui_startup(&vio) == 0) {
        copy_status(vio.status);
        char log[160];
        log[0] = '\0';
        append(log, sizeof(log), "startup: toggled ");
        append(log, sizeof(log), vio.key);
        append(log, sizeof(log),
               vio.enabled ? " on" : " off");
        gui_log(log);
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    if (!fetch_view()) {
        line(0, L("Startup Manager unavailable.",
                  "スタートアップ管理を利用できません"),
             col_text(), col_bg());
        return;
    }
    uint32_t count = vio.count;
    uint32_t enabled = vio.enabled_count;
    uint32_t corrupt = vio.corrupt;
    if (sel >= (int)count) {
        sel = count ? (int)count - 1 : 0;
    }
    if (sel < scroll) {
        scroll = sel;
    }
    if (sel >= scroll + SU_VISIBLE) {
        scroll = sel - SU_VISIBLE + 1;
    }
    if (!logged_ready) {
        logged_ready = 1;
        char log[96];
        log[0] = '\0';
        append(log, sizeof(log), "startup: listed apps=");
        append_u32(log, sizeof(log), count);
        append(log, sizeof(log), " enabled=");
        append_u32(log, sizeof(log), enabled);
        gui_log(log);
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    line(0, L("Startup Manager", "スタートアップ管理"),
         acc, bg);
    {
        char buf[192];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Apps opened at login: ",
                 "ログイン時に開くアプリ: "));
        append_u32(buf, sizeof(buf), enabled);
        append(buf, sizeof(buf),
               L(" enabled (first 8 launch, in the "
                 "order enabled)",
                 " 件有効 (有効にした順に最大8件まで起動)"));
        if (corrupt > 0) {
            append(buf, sizeof(buf),
                   L(" / unreadable lines: ",
                     " / 読めない行: "));
            append_u32(buf, sizeof(buf), corrupt);
        }
        line(1, buf, fg, bg);
    }
    line(2, L("Space/Enter or click = on/off, "
              "Up/Down/PgUp/PgDn = select, Esc = exit",
              "スペース/Enter・クリック = 有効/無効、"
              "上下/PgUp/PgDn = 選択、Esc = 閉じる"),
         dim, bg);
    for (int vi = 0; vi < SU_VISIBLE; vi++) {
        int idx = scroll + vi;
        if (idx >= (int)count) {
            break;
        }
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_STARTUP_GET_ENTRY;
        vio.index = (uint32_t)idx;
        if (gui_startup(&vio) != 0 || vio.result != 0) {
            break;
        }
        int r = 4 + vi;
        int y = 8 + r * ch;
        int is_sel = idx == sel;
        if (is_sel) {
            gui_fill(4, (uint32_t)(y - 2),
                     g_theme.surf_w - 16,
                     (uint32_t)(ch + 4), col_title());
        }
        uint32_t rowfg = is_sel ? acc : fg;
        int32_t rowbg = (int32_t)(is_sel ? col_title() : bg);
        char left[160];
        left[0] = '\0';
        append(left, sizeof(left),
               vio.enabled ? "[x] " : "[ ] ");
        append(left, sizeof(left), vio.name);
        append(left, sizeof(left), "  (");
        append(left, sizeof(left), vio.key);
        append(left, sizeof(left), ")");
        if (!vio.visible) {
            append(left, sizeof(left),
                   L("  hidden: will not launch",
                     "  非表示のため起動しません"));
        } else if (!vio.allowed) {
            append(left, sizeof(left),
                   L("  denied by allowlist",
                     "  許可リストで拒否されています"));
        } else if (vio.admin_only && !vio.is_admin) {
            append(left, sizeof(left),
                   L("  admin only",
                     "  管理者のみ開けます"));
        }
        gui_text_small(8, (uint32_t)y, left, rowfg, rowbg);
        const char *state =
            vio.enabled ? L("ON", "有効") : L("OFF", "無効");
        uint32_t sw = gui_text_aa_w(state, g_theme.aa_body_px);
        gui_text_small(g_theme.surf_w - 16 - sw, (uint32_t)y,
                       state, vio.enabled ? acc : dim, rowbg);
    }
    {
        char buf[96];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Showing ", "表示中 "));
        append_u32(buf, sizeof(buf),
                   count ? (uint32_t)(scroll + 1) : 0);
        append(buf, sizeof(buf), "-");
        uint32_t last = (uint32_t)(scroll + SU_VISIBLE);
        if (last > count) {
            last = count;
        }
        append_u32(buf, sizeof(buf), last);
        append(buf, sizeof(buf), " / ");
        append_u32(buf, sizeof(buf), count);
        line(4 + SU_VISIBLE + 1, buf, dim, bg);
    }
    if (status[0] != '\0') {
        line(4 + SU_VISIBLE + 2, status, dim, bg);
    }
    line(4 + SU_VISIBLE + 3,
         L("Terminal is the default screen and this app "
           "itself are not listed.",
           "端末は既定画面のため、このアプリ自身と"
           "あわせて一覧に出しません"),
         dim, bg);
}

static void handle_click(int x, int y) {
    (void)x;
    int ch = cell_h();
    for (int vi = 0; vi < SU_VISIBLE; vi++) {
        int ry = 8 + (4 + vi) * ch;
        if (y >= ry - 2 && y < ry + ch + 2) {
            int idx = scroll + vi;
            if (idx == sel) {
                toggle_sel();
            } else {
                sel = idx;
            }
            return;
        }
    }
}

void app_main(void) {
    gui_log("startup: isolated app started");
    sel = 0;
    scroll = 0;
    status[0] = '\0';
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("startup: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("startup: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            if (ev.code == 0x1B) {
                gui_exit(0);
            } else if (ev.code == KEY_DOWN) {
                sel++;
            } else if (ev.code == KEY_UP) {
                if (sel > 0) {
                    sel--;
                }
            } else if (ev.code == KEY_PGDN) {
                sel += SU_VISIBLE;
            } else if (ev.code == KEY_PGUP) {
                sel -= SU_VISIBLE;
                if (sel < 0) {
                    sel = 0;
                }
            } else if (ev.code == ' ' || ev.code == '\n' ||
                       ev.code == '\r') {
                toggle_sel();
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            handle_click((int)ev.x, (int)ev.y);
        }
        if (ev.type == GUI_EV_MOVE &&
            gui_hover(0, 0, (int)g_theme.surf_w,
                      (int)g_theme.surf_h)) {
            /* ホバー再描画はしない (一覧は静的)。 */
            continue;
        }
        draw();
    }
}
