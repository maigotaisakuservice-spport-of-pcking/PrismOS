/* PrismOS — ディスク使用量アナライザー (分離版)
 *
 * 110 本プログラム第 33 弾。VFS の実ファイル名と
 * 実サイズから、カテゴリ別合計・使用量バー・
 * 大きいファイル順の一覧を表示する委譲型ゲスト
 * (GUI_DISKUSAGE = 64)。ファイルの中身は読まない。
 * 保護ファイルはカテゴリ合計にだけ数え、名前は
 * 一覧に出さない。集計はシェル側 (diskcore)。
 */
#include "guilib.h"

static gui_diskusage_io vio;
static int logged_ready;
static int logged_top;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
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

static const char *cat_name(uint32_t cat) {
    switch (cat) {
    case 0:
        return L("Apps", "アプリ");
    case 1:
        return L("Images", "画像");
    case 2:
        return L("Audio", "音声");
    case 3:
        return L("Video", "動画");
    case 4:
        return L("Documents", "文書");
    case 5:
        return L("Archives", "書庫");
    case 6:
        return L("Data/config", "データ・設定");
    case 7:
        return L("Protected", "保護ファイル");
    default:
        return L("Other", "その他");
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DISKUSAGE_GET_VIEW;
    if (gui_diskusage(&vio) != 0) {
        line(0, L("Disk Usage unavailable.",
                  "ディスク使用量を利用できません"),
             col_text(), col_bg());
        return;
    }
    uint64_t total = vio.total_bytes;
    uint32_t largest = vio.largest_count;
    if (!logged_ready) {
        logged_ready = 1;
        char log[128];
        log[0] = '\0';
        append(log, sizeof(log), "diskusage: files=");
        append_u32(log, sizeof(log), vio.total_count);
        append(log, sizeof(log), " bytes=");
        append_u32(log, sizeof(log), (uint32_t)total);
        append(log, sizeof(log), " largest=");
        append_u32(log, sizeof(log), largest);
        gui_log(log);
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    line(0, L("Disk Usage", "ディスク使用量"), acc, bg);
    {
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Total: ", "合計: "));
        append_u32(buf, sizeof(buf), vio.total_count);
        append(buf, sizeof(buf), L(" files, ", " 件、"));
        append_size(buf, sizeof(buf), total);
        append(buf, sizeof(buf), L("    Built-in: ",
                                   "    組み込み: "));
        append_u32(buf, sizeof(buf), vio.builtin_count);
        append(buf, sizeof(buf), L(" files, ", " 件、"));
        append_size(buf, sizeof(buf), vio.builtin_bytes);
        append(buf, sizeof(buf), L("    User files: ",
                                   "    ユーザー: "));
        append_u32(buf, sizeof(buf), vio.user_count);
        append(buf, sizeof(buf), L(" files, ", " 件、"));
        append_size(buf, sizeof(buf), vio.user_bytes);
        line(1, buf, fg, bg);
    }
    line(2, L("R/click = refresh, Esc = exit. File "
              "contents are not read.",
              "R/クリック = 更新、Esc = 閉じる。"
              "中身は読みません"),
         dim, bg);
    int row = 4;
    for (uint32_t c = 0; c < GUI_DISKUSAGE_CATS; c++) {
        char buf[224];
        buf[0] = '\0';
        append(buf, sizeof(buf), cat_name(c));
        append(buf, sizeof(buf), ": ");
        append_u32(buf, sizeof(buf), vio.cat_count[c]);
        append(buf, sizeof(buf), L(" files, ", " 件、"));
        append_size(buf, sizeof(buf), vio.cat_bytes[c]);
        uint32_t permille =
            total ? (uint32_t)((vio.cat_bytes[c] * 1000u) /
                               total)
                  : 0;
        if (permille > 1000) {
            permille = 1000;
        }
        append(buf, sizeof(buf), " (");
        append_u32(buf, sizeof(buf), permille / 10u);
        append(buf, sizeof(buf), ".");
        append_u32(buf, sizeof(buf), permille % 10u);
        append(buf, sizeof(buf), "%)");
        int y = 8 + row * ch;
        gui_text_small(8, (uint32_t)y, buf, fg, (int32_t)bg);
        /* 使用量バー (最大 360px)。 */
        gui_fill(460, (uint32_t)(y + 2), 360,
                 (uint32_t)(ch - 6), dim);
        uint32_t bw = (permille * 360u) / 1000u;
        if (bw > 0) {
            gui_fill(460, (uint32_t)(y + 2), bw,
                     (uint32_t)(ch - 6), acc);
        }
        row++;
    }
    row++;
    line(row, L("Largest files (protected names are not "
                "shown):",
                "大きいファイル順 (保護ファイル名は"
                "表示しません):"),
         acc, bg);
    row++;
    for (uint32_t i = 0; i < largest && i < 12; i++) {
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_DISKUSAGE_GET_BIG;
        vio.index = i;
        if (gui_diskusage(&vio) != 0 || vio.result != 0) {
            break;
        }
        char buf[224];
        buf[0] = '\0';
        append_u32(buf, sizeof(buf), i + 1);
        append(buf, sizeof(buf), ". ");
        append(buf, sizeof(buf), vio.name);
        append(buf, sizeof(buf), "  ");
        append_size(buf, sizeof(buf), vio.size);
        append(buf, sizeof(buf), "  (");
        append(buf, sizeof(buf), cat_name(vio.cat));
        append(buf, sizeof(buf), ")");
        line(row, buf, fg, bg);
        row++;
        if (i == 0 && !logged_top) {
            logged_top = 1;
            char log[96];
            log[0] = '\0';
            append(log, sizeof(log), "diskusage: largest ");
            append(log, sizeof(log), vio.name);
            append(log, sizeof(log), " bytes=");
            append_u32(log, sizeof(log), (uint32_t)vio.size);
            gui_log(log);
        }
    }
}

void app_main(void) {
    gui_log("diskusage: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("diskusage: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("diskusage: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY && ev.code == 0x1B) {
            gui_exit(0);
        }
        if (ev.type == GUI_EV_MOVE) {
            continue;
        }
        draw();
    }
}
