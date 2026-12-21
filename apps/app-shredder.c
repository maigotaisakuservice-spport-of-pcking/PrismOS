/* PrismOS — ファイル完全消去シュレッダー (分離版)
 *
 * 110 本プログラム第 36 弾。選択ファイルを複数回
 * 上書きしてから削除する委譲型ゲスト
 * (GUI_SHREDDER = 67)。上書きと削除はシェル側で、
 * 確認必須、監査記録が残る。保護ファイルと
 * 組み込みは拒否する。
 *
 * 保証範囲 (画面にも明記する): 上書きは現在の
 * ファイル領域に対して行い、回ごとにディスクへ
 * 同期する。ただし復元ポイントの中の写し、以前に
 * 別の場所へ書かれた残り、媒体内部の再配置
 * (ウェアレベリング等) までは消せない。つまり
 * 「このファイル領域からは復元できない」までが
 * 保証で、媒体全体からの完全消去ではない。
 */
#include "guilib.h"

#define KEY_UP 0x90
#define KEY_DOWN 0x91

static gui_shredder_io vio;
static int sel;
static int scroll;
static uint32_t rows;
static uint32_t excluded;
static uint32_t passes = 3;
static int confirming;
static char confirm_name[32];
static int logged_ready;
static char status[160];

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
    vio.op = GUI_SHREDDER_LIST;
    if (gui_shredder(&vio) != 0) {
        rows = excluded = 0;
        return;
    }
    rows = vio.rows;
    excluded = vio.excluded;
    if (sel >= (int)rows) {
        sel = rows ? (int)rows - 1 : 0;
    }
    if (sel < 0) {
        sel = 0;
    }
    if (!logged_ready) {
        logged_ready = 1;
        char log[96];
        log[0] = '\0';
        append(log, sizeof(log), "shredder: rows=");
        append_u32(log, sizeof(log), rows);
        append(log, sizeof(log), " excluded=");
        append_u32(log, sizeof(log), excluded);
        gui_log(log);
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    scan();
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    line(0, L("File Shredder", "ファイル完全消去"), acc,
         bg);
    line(1, L("Overwrites the file area, then deletes. "
              "Copies inside restore points and media-"
              "internal remapping are NOT erased.",
              "ファイル領域を上書きしてから削除します。"
              "復元ポイント内の写しや媒体内部の再配置"
              "までは消えません"),
         dim, bg);
    {
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Passes (P): ", "上書き回数 (P): "));
        append_u32(buf, sizeof(buf), passes);
        append(buf, sizeof(buf),
               L("   Protected/built-in excluded: ",
                 "   保護・組み込みの除外: "));
        append_u32(buf, sizeof(buf), excluded);
        line(2, buf, fg, bg);
    }
    line(3, L("Up/Down = select, S = shred (asks first), "
              "Esc = exit",
              "上下 = 選択、S = 消去 (確認あり)、"
              "Esc = 閉じる"),
         dim, bg);
    int view = 18;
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
        vio.op = GUI_SHREDDER_GET;
        vio.index = (uint32_t)i;
        if (gui_shredder(&vio) != 0 || vio.result != 0) {
            break;
        }
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf), i == sel ? "> " : "  ");
        append(buf, sizeof(buf), vio.name);
        append(buf, sizeof(buf), "  ");
        append_size(buf, sizeof(buf), vio.size);
        line(5 + r, buf, i == sel ? acc : fg, bg);
    }
    if (confirming) {
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Shred ", "完全消去しますか: "));
        append(buf, sizeof(buf), confirm_name);
        append(buf, sizeof(buf), " (");
        append_u32(buf, sizeof(buf), passes);
        append(buf, sizeof(buf),
               L(" passes)?  Y = yes, N = no",
                 " 回上書き)  Y = はい、N = いいえ"));
        line(24, buf, acc, bg);
    } else if (status[0] != '\0') {
        line(24, status, acc, bg);
    }
}

static void ask_shred(void) {
    if (rows == 0) {
        return;
    }
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_SHREDDER_GET;
    vio.index = (uint32_t)sel;
    if (gui_shredder(&vio) != 0 || vio.result != 0) {
        return;
    }
    confirm_name[0] = '\0';
    append(confirm_name, sizeof(confirm_name), vio.name);
    confirming = 1;
}

static void do_shred(void) {
    confirming = 0;
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_SHREDDER_SHRED;
    vio.index = (uint32_t)sel;
    vio.passes = passes;
    append(vio.name, sizeof(vio.name), confirm_name);
    if (gui_shredder(&vio) == 0 && vio.result == 0) {
        status[0] = '\0';
        append(status, sizeof(status),
               L("Shredded: ", "消去しました: "));
        append(status, sizeof(status), confirm_name);
        append(status, sizeof(status), " (");
        append_u32(status, sizeof(status), vio.done_passes);
        append(status, sizeof(status),
               L(" passes, synced: ",
                 " 回上書き、同期: "));
        append(status, sizeof(status),
               vio.synced > 0
                   ? L("yes", "済")
                   : (vio.synced == 0
                          ? L("no disk", "ディスク無し")
                          : L("FAILED", "失敗")));
        append(status, sizeof(status), ")");
        gui_log("shredder: shredded");
    } else {
        status[0] = '\0';
        append(status, sizeof(status),
               L("Shred refused or failed.",
                 "消去は拒否または失敗しました"));
        gui_log("shredder: refused");
    }
}

void app_main(void) {
    gui_log("shredder: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("shredder: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("shredder: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_MOVE) {
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (confirming) {
                if (c == 'y' || c == 'Y') {
                    do_shred();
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
            } else if (c == 'p' || c == 'P') {
                passes = passes % 7 + 1;
            } else if (c == 's' || c == 'S') {
                ask_shred();
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / cell_h() - 5;
            if (row >= 0 && scroll + row < (int)rows) {
                sel = scroll + row;
            }
        }
        draw();
    }
}
