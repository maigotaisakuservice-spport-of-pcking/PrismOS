/* PrismOS — 重複ファイル検索 (分離版)
 *
 * 110 本プログラム第 35 弾。サイズ一致 → 内容
 * ハッシュ (SHA-256) 一致で重複グループを検出する
 * 委譲型ゲスト (GUI_DUPFINDER = 66)。走査と削除は
 * シェル側。保護ファイルは対象外で名前も出さず、
 * 組み込みは一覧に出るが削除できない (理由表示)。
 * 削除は確認付きで、監査記録が残る。空ファイル
 * 同士は重複として数えない。
 */
#include "guilib.h"

#define KEY_UP 0x90
#define KEY_DOWN 0x91

static gui_dupfinder_io vio;
static int sel;       /* 平坦化した行番号 */
static int scroll;
static uint32_t groups;
static uint32_t rows;
static uint64_t waste;
static uint32_t scanned;
static uint32_t excluded;
static int confirming;
static char confirm_name[32];
static int logged_ready;
static int scan_needed = 1;
static char status[128];

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static int cell_h(void) { return (int)g_theme.cell_h; }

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

static void line(int row, const char *s, uint32_t fg,
                 uint32_t bg) {
    gui_text_small(8, (uint32_t)(8 + row * cell_h()), s, fg,
                   (int32_t)bg);
}

static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DUPFINDER_SCAN;
    if (gui_dupfinder(&vio) != 0) {
        groups = rows = scanned = excluded = 0;
        waste = 0;
        return;
    }
    groups = vio.groups;
    rows = vio.rows;
    waste = vio.waste;
    scanned = vio.scanned;
    excluded = vio.excluded;
    if (sel >= (int)rows) {
        sel = rows ? (int)rows - 1 : 0;
    }
    if (sel < 0) {
        sel = 0;
    }
    if (!logged_ready) {
        logged_ready = 1;
        char log[128];
        log[0] = '\0';
        append(log, sizeof(log), "dupfinder: scanned=");
        append_u32(log, sizeof(log), scanned);
        append(log, sizeof(log), " groups=");
        append_u32(log, sizeof(log), groups);
        append(log, sizeof(log), " rows=");
        append_u32(log, sizeof(log), rows);
        append(log, sizeof(log), " waste=");
        append_u32(log, sizeof(log), (uint32_t)waste);
        gui_log(log);
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    if (scan_needed) {
        scan_needed = 0;
        scan();
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    line(0, L("Duplicate Finder", "重複ファイル検索"), acc,
         bg);
    {
        char buf[224];
        buf[0] = '\0';
        append_u32(buf, sizeof(buf), groups);
        append(buf, sizeof(buf),
               L(" duplicate groups, wasted ",
                 " グループの重複、無駄容量 "));
        append_size(buf, sizeof(buf), waste);
        append(buf, sizeof(buf), L(" (scanned ",
                                   " (走査 "));
        append_u32(buf, sizeof(buf), scanned);
        append(buf, sizeof(buf), L(" files; ", " 件、保護"));
        append_u32(buf, sizeof(buf), excluded);
        append(buf, sizeof(buf),
               L(" protected excluded, empty files "
                 "not counted)",
                 " 件は対象外、空ファイルは数えません)"));
        line(1, buf, fg, bg);
    }
    line(2, L("Up/Down = select, D = delete (asks first), "
              "R = rescan, Esc = exit",
              "上下 = 選択、D = 削除 (確認あり)、"
              "R = 再走査、Esc = 閉じる"),
         dim, bg);
    int view = 20;
    if (sel < scroll) {
        scroll = sel;
    }
    if (sel >= scroll + view) {
        scroll = sel - view + 1;
    }
    for (int r = 0; r < view; r++) {
        int i = scroll + r;
        if (i >= (int)rows) {
            break;
        }
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_DUPFINDER_GET;
        vio.index = (uint32_t)i;
        if (gui_dupfinder(&vio) != 0 || vio.result != 0) {
            break;
        }
        char buf[224];
        buf[0] = '\0';
        if (vio.kind == 0) { /* グループ見出し */
            append(buf, sizeof(buf), "== ");
            append_u32(buf, sizeof(buf), vio.count);
            append(buf, sizeof(buf),
                   L(" copies x ", " 部 x "));
            append_size(buf, sizeof(buf), vio.size);
            append(buf, sizeof(buf), L(", waste ",
                                       "、無駄 "));
            append_size(buf, sizeof(buf), vio.waste);
            line(4 + r, buf, acc, bg);
        } else {
            append(buf, sizeof(buf), i == sel ? ">   "
                                              : "    ");
            append(buf, sizeof(buf), vio.name);
            if (vio.builtin) {
                append(buf, sizeof(buf),
                       L("  (built-in, cannot delete)",
                         "  (組み込み、削除不可)"));
            }
            line(4 + r, buf, i == sel ? acc : fg, bg);
        }
    }
    if (confirming) {
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Delete ", "削除しますか: "));
        append(buf, sizeof(buf), confirm_name);
        append(buf, sizeof(buf),
               L("?  Y = yes, N = no",
                 "  Y = はい、N = いいえ"));
        line(25, buf, acc, bg);
    } else if (status[0] != '\0') {
        line(25, status, acc, bg);
    }
}

static int selected_name(char *out, size_t cap,
                         uint32_t *builtin) {
    if (rows == 0) {
        return 0;
    }
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DUPFINDER_GET;
    vio.index = (uint32_t)sel;
    if (gui_dupfinder(&vio) != 0 || vio.result != 0 ||
        vio.kind != 1) {
        return 0;
    }
    out[0] = '\0';
    append(out, cap, vio.name);
    *builtin = vio.builtin;
    return 1;
}

static void ask_delete(void) {
    uint32_t builtin = 0;
    if (!selected_name(confirm_name, sizeof(confirm_name),
                       &builtin)) {
        status[0] = '\0';
        append(status, sizeof(status),
               L("Select a file row first.",
                 "ファイルの行を選んでください"));
        return;
    }
    if (builtin) {
        status[0] = '\0';
        append(status, sizeof(status),
               L("Built-in files cannot be deleted.",
                 "組み込みファイルは削除できません"));
        gui_log("dupfinder: builtin delete refused");
        return;
    }
    confirming = 1;
}

static void do_delete(void) {
    confirming = 0;
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DUPFINDER_DELETE;
    vio.index = (uint32_t)sel;
    append(vio.name, sizeof(vio.name), confirm_name);
    if (gui_dupfinder(&vio) == 0 && vio.result == 0) {
        status[0] = '\0';
        append(status, sizeof(status),
               L("Deleted: ", "削除しました: "));
        append(status, sizeof(status), confirm_name);
        gui_log("dupfinder: deleted");
        scan_needed = 1;
    } else {
        status[0] = '\0';
        append(status, sizeof(status),
               L("Delete refused.", "削除は拒否されました"));
        gui_log("dupfinder: delete refused");
    }
}

void app_main(void) {
    gui_log("dupfinder: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("dupfinder: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("dupfinder: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_MOVE) {
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (confirming) {
                if (c == 'y' || c == 'Y') {
                    do_delete();
                } else {
                    confirming = 0;
                }
                draw();
                continue;
            }
            if (c == 0x1B) {
                gui_exit(0);
            } else if (c == KEY_UP) {
                if (sel > 0) {
                    sel--;
                }
            } else if (c == KEY_DOWN) {
                if (sel + 1 < (int)rows) {
                    sel++;
                }
            } else if (c == 'd' || c == 'D') {
                ask_delete();
            } else if (c == 'r' || c == 'R') {
                logged_ready = 0;
                scan_needed = 1;
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / cell_h() - 4;
            if (row >= 0 && scroll + row < (int)rows) {
                sel = scroll + row;
            }
        }
        draw();
    }
}
