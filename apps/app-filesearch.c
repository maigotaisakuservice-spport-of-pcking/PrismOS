/* PrismOS — 高速ファイル検索 (分離版)
 *
 * 110 本プログラム第 34 弾。VFS の全ファイル名を
 * 部分一致で即時検索する委譲型ゲスト
 * (GUI_FILESEARCH = 65)。ASCII は大文字小文字を
 * 区別せず、日本語は IME (F9) で入力できる。
 * 拡張子とサイズでも絞り込める。ファイルの中身は
 * 読まない。保護ファイルは結果に出さず、除外した
 * 件数だけを表示する。結果は最大 64 件まで保持し、
 * 一致総数と上限を画面に明示する。
 */
#include "guilib.h"

#define KEY_UP 0x90
#define KEY_DOWN 0x91
#define KEY_F9 0x89

static gui_filesearch_io vio;
static gui_ime_io ime;
static char query[64];
static char ext[16];
static uint32_t size_filter;
static int focus_ext; /* 0 = 名前、1 = 拡張子 */
static int sel;
static int scroll;
static uint32_t total;
static uint32_t shown;
static uint32_t scanned;
static uint32_t excluded;
static int logged_ready;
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

static const char *size_name(uint32_t f) {
    switch (f) {
    case 1:
        return L("up to 16KB", "16KB以下");
    case 2:
        return L("16KB-256KB", "16KB超-256KB");
    case 3:
        return L("over 256KB", "256KB超");
    case 4:
        return L("empty", "空ファイル");
    default:
        return L("any size", "サイズ指定なし");
    }
}

static void run_query(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_FILESEARCH_QUERY;
    append(vio.query, sizeof(vio.query), query);
    append(vio.ext, sizeof(vio.ext), ext);
    vio.size_filter = size_filter;
    if (gui_filesearch(&vio) != 0) {
        total = shown = scanned = excluded = 0;
        return;
    }
    total = vio.total;
    shown = vio.shown;
    scanned = vio.scanned;
    excluded = vio.excluded;
    if (sel >= (int)shown) {
        sel = shown ? (int)shown - 1 : 0;
    }
    if (sel < 0) {
        sel = 0;
    }
    if (!logged_ready) {
        logged_ready = 1;
        char log[128];
        log[0] = '\0';
        append(log, sizeof(log), "filesearch: scanned=");
        append_u32(log, sizeof(log), scanned);
        append(log, sizeof(log), " total=");
        append_u32(log, sizeof(log), total);
        append(log, sizeof(log), " shown=");
        append_u32(log, sizeof(log), shown);
        gui_log(log);
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    run_query();
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    line(0, L("File Search", "高速ファイル検索"), acc, bg);
    {
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               focus_ext ? L("  Name: ", "  名前: ")
                         : L("> Name: ", "> 名前: "));
        append(buf, sizeof(buf), query);
        append(buf, sizeof(buf), "_");
        line(1, buf, fg, bg);
        buf[0] = '\0';
        append(buf, sizeof(buf),
               focus_ext ? L("> Ext: ", "> 拡張子: ")
                         : L("  Ext: ", "  拡張子: "));
        append(buf, sizeof(buf), ext);
        append(buf, sizeof(buf), L("   Size (F2): ",
                                   "   サイズ (F2): "));
        append(buf, sizeof(buf), size_name(size_filter));
        line(2, buf, fg, bg);
        buf[0] = '\0';
        append_u32(buf, sizeof(buf), total);
        append(buf, sizeof(buf), L(" matches (showing ",
                                   " 件一致 (表示 "));
        append_u32(buf, sizeof(buf), shown);
        append(buf, sizeof(buf), L(", max 64) of ",
                                   " 件、上限64件) / 全"));
        append_u32(buf, sizeof(buf), scanned);
        append(buf, sizeof(buf), L(" files; ", " 件中。保護"));
        append_u32(buf, sizeof(buf), excluded);
        append(buf, sizeof(buf),
               L(" protected hidden", " 件は非表示"));
        line(3, buf, dim, bg);
    }
    line(4, L("Tab = field, F9 = IME, Up/Down = select, "
              "Enter = open in Files, Ctrl+C = copy name",
              "Tab = 欄切替、F9 = IME、上下 = 選択、"
              "Enter = ファイルで開く、Ctrl+C = 名前コピー"),
         dim, bg);
    int rows = 18;
    if (sel < scroll) {
        scroll = sel;
    }
    if (sel >= scroll + rows) {
        scroll = sel - rows + 1;
    }
    for (int r = 0; r < rows; r++) {
        int i = scroll + r;
        if (i >= (int)shown) {
            break;
        }
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_FILESEARCH_GET;
        vio.index = (uint32_t)i;
        if (gui_filesearch(&vio) != 0 || vio.result != 0) {
            break;
        }
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf), i == sel ? "> " : "  ");
        append(buf, sizeof(buf), vio.name);
        append(buf, sizeof(buf), "  ");
        append_size(buf, sizeof(buf), vio.size);
        if (vio.builtin) {
            append(buf, sizeof(buf),
                   L("  (built-in)", "  (組み込み)"));
        }
        line(6 + r, buf, i == sel ? acc : fg, bg);
    }
    if (ime.on && ime.display[0] != '\0') {
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf), "IME: ");
        append(buf, sizeof(buf), ime.display);
        line(25, buf, acc, bg);
    }
    if (status[0] != '\0') {
        line(26, status, acc, bg);
    }
}

static void field_append(const char *s) {
    if (focus_ext) {
        append(ext, sizeof(ext), s);
    } else {
        append(query, sizeof(query), s);
    }
    sel = 0;
    scroll = 0;
}

static void field_backspace(void) {
    char *f = focus_ext ? ext : query;
    size_t n = g_strlen(f);
    if (n == 0) {
        return;
    }
    n--;
    while (n > 0 && ((uint8_t)f[n] & 0xC0) == 0x80) {
        n--;
    }
    f[n] = '\0';
    sel = 0;
    scroll = 0;
}

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        field_append(ime.commit);
    }
    return ime.consumed != 0;
}

static void open_selected(void) {
    if (shown == 0) {
        return;
    }
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_FILESEARCH_OPEN;
    vio.index = (uint32_t)sel;
    if (gui_filesearch(&vio) == 0 && vio.result == 0) {
        gui_log("filesearch: opened in Files");
    }
}

static void copy_selected(void) {
    if (shown == 0) {
        return;
    }
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_FILESEARCH_GET;
    vio.index = (uint32_t)sel;
    if (gui_filesearch(&vio) != 0 || vio.result != 0) {
        return;
    }
    if (gui_textclip_set(vio.name, g_strlen(vio.name), 1) ==
        0) {
        status[0] = '\0';
        append(status, sizeof(status),
               L("Name copied: ", "名前をコピー: "));
        append(status, sizeof(status), vio.name);
        gui_log("filesearch: name copied");
    }
}

void app_main(void) {
    gui_log("filesearch: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("filesearch: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("filesearch: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_MOVE) {
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            ime_query();
            if (c == KEY_F9) {
                g_memset(&ime, 0, sizeof(ime));
                ime.op = GUI_IME_TOGGLE;
                (void)gui_ime(&ime);
                draw();
                continue;
            }
            if (ime.on &&
                (ime.active || (c >= 32 && c <= 126) ||
                 c == '\b' || c == 0x7F)) {
                if (ime_feed_key(c)) {
                    draw();
                    continue;
                }
            }
            if (c == 0x1B) {
                gui_exit(0);
            } else if (c == '\t') {
                focus_ext = !focus_ext;
            } else if (c == 0x82) { /* F2 */
                size_filter = (size_filter + 1) % 5;
                sel = 0;
                scroll = 0;
            } else if (c == KEY_UP) {
                if (sel > 0) {
                    sel--;
                }
            } else if (c == KEY_DOWN) {
                if (sel + 1 < (int)shown) {
                    sel++;
                }
            } else if (c == '\n' || c == '\r') {
                open_selected();
            } else if (c == 0xB2) { /* Ctrl+C */
                copy_selected();
            } else if (c == '\b' || c == 0x7F) {
                field_backspace();
            } else if (c >= 32 && c <= 126) {
                char s[2] = {(char)c, '\0'};
                field_append(s);
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / cell_h() - 6;
            if (row >= 0 && scroll + row < (int)shown) {
                if (sel == scroll + row) {
                    open_selected();
                } else {
                    sel = scroll + row;
                }
            }
        }
        draw();
    }
}
