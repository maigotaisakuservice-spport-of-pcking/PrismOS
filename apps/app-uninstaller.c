/* PrismOS — アンインストーラー (分離版)
 *
 * 110 本プログラム第 32 弾。インストール済み
 * アプリの一覧と、実際に削除できるものの削除を
 * 行う委譲型ゲスト (GUI_UNINSTALLER = 63)。
 *
 * 実在する管理情報は 2 つ: Store 導入記録
 * (store-installed.txt) と組み込みアプリ一覧。
 * 削除できるのは Store 導入分だけで、記録と
 * アプリファイルの両方を実際に消す。組み込み
 * アプリはシステムイメージの一部なので削除
 * できず、理由を表示する (非表示化や許可リスト
 * とは別物で、ここでは行わない)。記録が保護
 * ファイル等を指す場合は安全判定で拒否する。
 * 一覧・削除・権限判定はシェル側に残る。
 */
#include "guilib.h"

#define UN_VISIBLE 16

static gui_uninstaller_io vio;
static int sel;
static int scroll;
static int confirm;
static char status[128];
static int logged_ready;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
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

static void append_size(char *dst, size_t cap, uint64_t bytes) {
    static const char *const units[4] = {"B", "KB", "MB",
                                         "GB"};
    uint64_t unit = 1;
    int u = 0;
    while (u < 3 && bytes >= unit * 1024u) {
        unit *= 1024u;
        u++;
    }
    if (u == 0) {
        append_u32(dst, cap, (uint32_t)bytes);
        append(dst, cap, " B");
        return;
    }
    uint64_t tenths = (bytes * 10u) / unit;
    append_u32(dst, cap, (uint32_t)(tenths / 10u));
    append(dst, cap, ".");
    append_u32(dst, cap, (uint32_t)(tenths % 10u));
    append(dst, cap, " ");
    append(dst, cap, units[u]);
}

static void copy_status(const char *s) {
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = s[i];
        i++;
    }
    status[i] = '\0';
}

static const char *reason_text(uint32_t reason) {
    switch (reason) {
    case GUI_UNINSTALLER_R_BUILTIN:
        return L("built-in: part of the system image, "
                 "cannot be removed here",
                 "組み込み: システムイメージの一部で"
                 "ここでは削除できません");
    case GUI_UNINSTALLER_R_UNSAFE:
        return L("record points at a protected file: "
                 "removal refused",
                 "記録が保護ファイルを指すため"
                 "削除を拒否します");
    case GUI_UNINSTALLER_R_POLICY:
        return L("store changes are admin-only by policy",
                 "ポリシーにより管理者のみ変更できます");
    case GUI_UNINSTALLER_R_GUEST:
        return L("guest sessions cannot remove apps",
                 "ゲストセッションでは削除できません");
    default:
        return L("removable", "削除できます");
    }
}

static int fetch_entry(int idx) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_UNINSTALLER_GET_ENTRY;
    vio.index = (uint32_t)idx;
    return gui_uninstaller(&vio) == 0 && vio.result == 0;
}

static void try_remove(void) {
    if (!fetch_entry(sel)) {
        return;
    }
    if (!vio.removable) {
        copy_status(reason_text(vio.reason));
        char log[160];
        log[0] = '\0';
        append(log, sizeof(log), "uninstaller: refused ");
        append(log, sizeof(log), vio.name);
        gui_log(log);
        return;
    }
    confirm = 1;
    char buf[160];
    buf[0] = '\0';
    append(buf, sizeof(buf),
           L("Remove ", "削除しますか: "));
    append(buf, sizeof(buf), vio.name);
    append(buf, sizeof(buf),
           L("?  Y/Enter = remove, N/Esc = cancel",
             "  Y/Enter = 削除、N/Esc = 取消"));
    copy_status(buf);
}

static void do_remove(void) {
    confirm = 0;
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_UNINSTALLER_REMOVE;
    vio.index = (uint32_t)sel;
    if (gui_uninstaller(&vio) == 0) {
        copy_status(vio.status);
        char log[160];
        log[0] = '\0';
        append(log, sizeof(log),
               vio.result == 0 ? "uninstaller: removed "
                               : "uninstaller: failed ");
        append(log, sizeof(log), vio.name);
        gui_log(log);
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_UNINSTALLER_GET_VIEW;
    if (gui_uninstaller(&vio) != 0) {
        line(0, L("Uninstaller unavailable.",
                  "アンインストーラーを利用できません"),
             col_text(), col_bg());
        return;
    }
    uint32_t count = vio.count;
    uint32_t store_count = vio.store_count;
    uint32_t builtin_count = vio.builtin_count;
    uint32_t corrupt = vio.corrupt;
    if (sel >= (int)count) {
        sel = count ? (int)count - 1 : 0;
    }
    if (sel < scroll) {
        scroll = sel;
    }
    if (sel >= scroll + UN_VISIBLE) {
        scroll = sel - UN_VISIBLE + 1;
    }
    if (!logged_ready) {
        logged_ready = 1;
        char log[128];
        log[0] = '\0';
        append(log, sizeof(log), "uninstaller: listed store=");
        append_u32(log, sizeof(log), store_count);
        append(log, sizeof(log), " builtin=");
        append_u32(log, sizeof(log), builtin_count);
        gui_log(log);
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    line(0, L("Uninstaller", "アンインストーラー"), acc, bg);
    {
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Store apps: ",
                                   "Store導入: "));
        append_u32(buf, sizeof(buf), store_count);
        append(buf, sizeof(buf), L(" (removable)    Built-in: ",
                                   " 件 (削除可)    組み込み: "));
        append_u32(buf, sizeof(buf), builtin_count);
        append(buf, sizeof(buf),
               L(" (cannot be removed here)",
                 " 件 (ここでは削除不可)"));
        if (corrupt > 0) {
            append(buf, sizeof(buf),
                   L(" / unreadable records: ",
                     " / 読めない記録: "));
            append_u32(buf, sizeof(buf), corrupt);
        }
        line(1, buf, fg, bg);
    }
    line(2, L("Enter/click = remove (with confirmation), "
              "Up/Down/PgUp/PgDn = select, Esc = exit",
              "Enter/クリック = 削除 (確認あり)、"
              "上下/PgUp/PgDn = 選択、Esc = 閉じる"),
         dim, bg);
    for (int vi = 0; vi < UN_VISIBLE; vi++) {
        int idx = scroll + vi;
        if (idx >= (int)count) {
            break;
        }
        if (!fetch_entry(idx)) {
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
        char left[224];
        left[0] = '\0';
        append(left, sizeof(left),
               vio.kind == GUI_UNINSTALLER_STORE
                   ? L("[Store] ", "[Store] ")
                   : L("[Built-in] ", "[組み込み] "));
        append(left, sizeof(left), vio.name);
        append(left, sizeof(left), "  ");
        append(left, sizeof(left), vio.detail);
        if (vio.kind == GUI_UNINSTALLER_STORE) {
            append(left, sizeof(left), "  ");
            append_size(left, sizeof(left), vio.size);
        }
        if (!vio.removable) {
            append(left, sizeof(left), "  - ");
            append(left, sizeof(left),
                   reason_text(vio.reason));
        }
        gui_text_small(8, (uint32_t)y, left, rowfg, rowbg);
    }
    {
        char buf[96];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Showing ", "表示中 "));
        append_u32(buf, sizeof(buf),
                   count ? (uint32_t)(scroll + 1) : 0);
        append(buf, sizeof(buf), "-");
        uint32_t last = (uint32_t)(scroll + UN_VISIBLE);
        if (last > count) {
            last = count;
        }
        append_u32(buf, sizeof(buf), last);
        append(buf, sizeof(buf), " / ");
        append_u32(buf, sizeof(buf), count);
        line(4 + UN_VISIBLE + 1, buf, dim, bg);
    }
    if (status[0] != '\0') {
        line(4 + UN_VISIBLE + 2, status,
             confirm ? acc : dim, bg);
    }
    line(4 + UN_VISIBLE + 3,
         L("Hiding an app or denying it in the allowlist "
           "is separate and is not done here.",
           "非表示化や許可リストでの拒否は別物で、"
           "ここでは行いません"),
         dim, bg);
}

static void handle_click(int x, int y) {
    (void)x;
    if (confirm) {
        return;
    }
    int ch = cell_h();
    for (int vi = 0; vi < UN_VISIBLE; vi++) {
        int ry = 8 + (4 + vi) * ch;
        if (y >= ry - 2 && y < ry + ch + 2) {
            int idx = scroll + vi;
            if (idx == sel) {
                try_remove();
            } else {
                sel = idx;
            }
            return;
        }
    }
}

void app_main(void) {
    gui_log("uninstaller: isolated app started");
    sel = 0;
    scroll = 0;
    confirm = 0;
    status[0] = '\0';
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("uninstaller: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("uninstaller: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            if (confirm) {
                if (ev.code == 'y' || ev.code == 'Y' ||
                    ev.code == '\n' || ev.code == '\r') {
                    do_remove();
                } else if (ev.code == 'n' ||
                           ev.code == 'N' ||
                           ev.code == 0x1B) {
                    confirm = 0;
                    copy_status(L("Cancelled.",
                                  "取り消しました"));
                }
            } else if (ev.code == 0x1B) {
                gui_exit(0);
            } else if (ev.code == KEY_DOWN) {
                sel++;
            } else if (ev.code == KEY_UP) {
                if (sel > 0) {
                    sel--;
                }
            } else if (ev.code == KEY_PGDN) {
                sel += UN_VISIBLE;
            } else if (ev.code == KEY_PGUP) {
                sel -= UN_VISIBLE;
                if (sel < 0) {
                    sel = 0;
                }
            } else if (ev.code == '\n' || ev.code == '\r' ||
                       ev.code == ' ') {
                try_remove();
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            handle_click((int)ev.x, (int)ev.y);
        }
        if (ev.type == GUI_EV_MOVE) {
            continue;
        }
        draw();
    }
}
