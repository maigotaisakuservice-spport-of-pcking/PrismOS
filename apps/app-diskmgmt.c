/* PrismOS — ディスク管理 (分離版)
 *
 * 接続ディスク・パーティション・ファイル使用量・
 * 復元ポイントを表示し、ディスクへの同期を実行
 * できるアプリ。110 本プログラムの第 4 弾で、
 * 最初から分離ゲストとして作る。監査ログ
 * ビューアー (第 3 弾) と同じ委譲型 (遠隔描画)
 * とした (GUI_DISKMGMT = 54):
 *
 * - ディスクの実測 (機器・容量・モデル)、MBR の
 *   解析、ファイル使用量の集計、同期の実行、
 *   管理者判定はすべてシェル側に残る。ゲストは
 *   GET_VIEW / GET_DEV / GET_PART / GET_SNAP の
 *   スナップショットで表示し、キーとクリックを
 *   シェル側へ渡すだけ。開けるのは管理者だけ
 *   (シェル側で判定)。
 * - 表示するのは実データのみ: 容量はブロック層の
 *   セクタ数、パーティションはその場で読んだ MBR
 *   の解析結果、使用量は VFS ファイルの実総容量。
 * - 「今すぐ同期」はシェル側で書き戻しをその場で
 *   実行する実操作。フォーマットやパーティション
 *   編集はここでは行わない (初期化はインストーラ
 *   と回復モードの担当)。
 *
 * セッション開始に失敗すれば内蔵版は無く、開けない
 * 旨の代替表示になる。ゲストが異常終了したら
 * シェルが端末へ戻す。
 */
#include "guilib.h"

/* 一覧の表示行数 (接続ディスクは最大 6 台)。 */
#define DM_VISIBLE 6
#define DM_PARTS 4

static gui_diskmgmt_io vio;

/* 描画時に記録する形状 (内容相対)。 */
static int row_y[DM_VISIBLE];
static int row_idx[DM_VISIBLE];
static int sync_x;
static int sync_w;
static int refresh_x;
static int refresh_w;
static int btn_y;
static int back_x;
static int back_w;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }

static int cell_h(void) { return (int)g_theme.cell_h; }

/* 監査ログビューアー版の line と同じ (内容原点は
 * 余白 (8, 8))。 */
static void line(int row, const char *s, uint32_t fg,
                 uint32_t bg) {
    gui_text_small(8, (uint32_t)(8 + row * cell_h()), s, fg,
                   (int32_t)bg);
}

static void append(char *dst, size_t cap, const char *src) {
    if (cap == 0) {
        return;
    }
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_u64(char *dst, size_t cap, uint64_t v) {
    char rev[24];
    int n = 0;
    if (v == 0) {
        append(dst, cap, "0");
        return;
    }
    while (v > 0 && n < (int)sizeof(rev)) {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    char tmp[24];
    int p = 0;
    while (n > 0) {
        tmp[p++] = rev[--n];
    }
    tmp[p] = '\0';
    append(dst, cap, tmp);
}

static void append_u32(char *dst, size_t cap, uint32_t v) {
    append_u64(dst, cap, (uint64_t)v);
}

/* バイト数を読みやすい単位で (整数演算のみ、
 * 小数 1 桁)。 */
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
        append_u64(dst, cap, bytes);
        append(dst, cap, " B");
        return;
    }
    uint64_t tenths = (bytes * 10u) / unit;
    append_u64(dst, cap, tenths / 10u);
    append(dst, cap, ".");
    append_u64(dst, cap, tenths % 10u);
    append(dst, cap, " ");
    append(dst, cap, units[u]);
}

/* キーをシェル側へ渡す。終了を促されたら終わる。 */
static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DISKMGMT_KEY;
    vio.code = code;
    if (gui_diskmgmt(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

/* 同期の実行をシェル側へ依頼する。 */
static void send_sync(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DISKMGMT_SYNC;
    gui_diskmgmt(&vio);
}

static void draw_button(int x, int y, const char *label,
                        uint32_t face, uint32_t fg, int *out_w) {
    int ch = cell_h();
    int bw = (int)gui_text_aa_w(label, g_theme.aa_body_px) + 20;
    if (gui_hover(x, y, bw, ch + 6)) {
        face = col_hover();
    }
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)bw,
             (uint32_t)(ch + 6), face);
    gui_text_small((uint32_t)(x + 10), (uint32_t)(y + 3),
                   label, fg, (int32_t)face);
    *out_w = bw;
}

static void draw(void) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため全面を塗り直す
     * (第 13 バッチの教訓)。 */
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DISKMGMT_GET_VIEW;
    if (gui_diskmgmt(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    uint32_t dev_count = vio.dev_count;
    int sel = vio.sel;
    uint32_t part_count = vio.part_count;
    uint32_t disk_present = vio.disk_present;
    uint32_t installed = vio.installed;
    uint32_t fde_state = vio.fde_state;
    uint32_t data_part = vio.data_part;
    uint32_t file_count = vio.file_count;
    uint32_t snap_count = vio.snap_count;
    uint64_t disk_sectors = vio.disk_sectors;
    uint64_t files_bytes = vio.files_bytes;
    char status[128];
    {
        size_t i = 0;
        while (vio.status[i] != '\0' &&
               i + 1 < sizeof(status)) {
            status[i] = vio.status[i];
            i++;
        }
        status[i] = '\0';
    }

    line(0, L("Disk Management", "ディスク管理"), acc, bg);

    /* サマリ (台数と容量はシェル側の実測)。 */
    {
        char buf[128];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Disks: ", "ディスク: "));
        append_u32(buf, sizeof(buf), dev_count);
        append(buf, sizeof(buf), "    ");
        if (disk_present) {
            append(buf, sizeof(buf),
                   L("System disk: ", "システムディスク: "));
            append_size(buf, sizeof(buf), disk_sectors * 512u);
            append(buf, sizeof(buf),
                       installed ? L(" (installed)",
                                     " (インストール済み)")
                                 : L(" (not installed)",
                                     " (未インストール)"));
        } else {
            append(buf, sizeof(buf),
                   L("No system disk", "システムディスクなし"));
        }
        line(1, buf, fg, bg);
    }

    /* ディスク一覧の見出しと現在位置。 */
    {
        char buf[96];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Connected disks", "接続ディスク"));
        if (dev_count > 0) {
            append(buf, sizeof(buf), "  ");
            append_u32(buf, sizeof(buf), (uint32_t)(sel + 1));
            append(buf, sizeof(buf), " / ");
            append_u32(buf, sizeof(buf), dev_count);
        }
        line(2, buf, acc, bg);
    }
    for (int vi = 0; vi < DM_VISIBLE; vi++) {
        row_idx[vi] = -1;
    }
    /* 選択中ディスクの詳細 (控え)。 */
    char sel_head[128];
    sel_head[0] = '\0';
    for (uint32_t i = 0; i < dev_count && i < DM_VISIBLE;
         i++) {
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_DISKMGMT_GET_DEV;
        vio.index = i;
        if (gui_diskmgmt(&vio) != 0) {
            break;
        }
        int r = 3 + (int)i;
        int y = 8 + r * ch;
        row_y[i] = y;
        row_idx[i] = (int)i;
        int is_sel = (int)i == sel;
        if (is_sel) {
            gui_fill(8 - 4, (uint32_t)(y - 2),
                     g_theme.surf_w - 24, (uint32_t)(ch + 4),
                     col_title());
        }
        uint32_t rowfg = is_sel ? acc : fg;
        int32_t rowbg = (int32_t)(is_sel ? col_title() : bg);
        char left[128];
        left[0] = '\0';
        append(left, sizeof(left), vio.is_system ? "* " : "  ");
        append(left, sizeof(left), L("Disk ", "ディスク "));
        append_u32(left, sizeof(left), vio.dev_index);
        append(left, sizeof(left), "  ");
        append(left, sizeof(left), vio.kind);
        if (vio.model[0] != '\0') {
            append(left, sizeof(left), "  ");
            append(left, sizeof(left), vio.model);
        }
        gui_text_small(8, (uint32_t)y, left, rowfg, rowbg);
        /* 右側: 容量。 */
        char right[48];
        right[0] = '\0';
        append_size(right, sizeof(right), vio.sectors * 512u);
        uint32_t rw = gui_text_aa_w(right, g_theme.aa_body_px);
        uint32_t rx = g_theme.surf_w - 8 - rw;
        gui_text_small(rx, (uint32_t)y, right, dim, rowbg);
        if (is_sel) {
            append(sel_head, sizeof(sel_head), left);
            append(sel_head, sizeof(sel_head), "  ");
            append_u64(sel_head, sizeof(sel_head),
                       vio.sectors);
            append(sel_head, sizeof(sel_head),
                       L(" sectors", " セクタ"));
        }
    }
    if (dev_count == 0) {
        line(3, L("No disks connected.",
                  "接続されたディスクがありません"),
             dim, bg);
    }

    /* 選択中ディスクの詳細とパーティション。 */
    line(9, L("Selected disk", "選択中のディスク"), acc, bg);
    line(10, sel_head, fg, bg);
    {
        char buf[96];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Partitions", "パーティション"));
        append(buf, sizeof(buf), ": ");
        append_u32(buf, sizeof(buf), part_count);
        line(11, buf, acc, bg);
    }
    if (part_count == 0) {
        line(12, L("No partition table (or unreadable).",
                   "パーティション表がありません (読めない場合を含む)"),
             dim, bg);
    }
    for (uint32_t i = 0; i < part_count && i < DM_PARTS; i++) {
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_DISKMGMT_GET_PART;
        vio.index = i;
        if (gui_diskmgmt(&vio) != 0) {
            break;
        }
        char buf[128];
        buf[0] = '\0';
        append(buf, sizeof(buf), "  #");
        append_u32(buf, sizeof(buf), i + 1u);
        append(buf, sizeof(buf), "  type 0x");
        {
            static const char hexd[] = "0123456789ABCDEF";
            char t[3];
            t[0] = hexd[(vio.part_type >> 4) & 0xFu];
            t[1] = hexd[vio.part_type & 0xFu];
            t[2] = '\0';
            append(buf, sizeof(buf), t);
        }
        if (vio.part_bootable) {
            append(buf, sizeof(buf),
                   L("  bootable", "  起動可能"));
        }
        append(buf, sizeof(buf), "  ");
        append_size(buf, sizeof(buf),
                    (uint64_t)vio.part_sectors * 512u);
        append(buf, sizeof(buf), "  @");
        append_u32(buf, sizeof(buf), vio.part_start);
        line(12 + (int)i, buf, fg, bg);
    }

    /* システムボリュームの状態と使用量。 */
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Volume: ", "ボリューム: "));
        if (!disk_present) {
            append(buf, sizeof(buf),
                   L("no disk", "ディスクなし"));
        } else if (!installed) {
            append(buf, sizeof(buf),
                   L("not installed", "未インストール"));
        } else {
            append(buf, sizeof(buf),
                   fde_state == 1
                       ? L("encrypted (unlocked)",
                           "暗号化オン (解除済み)")
                       : fde_state == 2
                             ? L("encrypted (locked)",
                                 "暗号化オン (ロック中)")
                             : L("not encrypted",
                                 "暗号化オフ"));
            if (data_part) {
                append(buf, sizeof(buf),
                       L(", data partition",
                         "、データ領域あり"));
            }
        }
        line(16, buf, fg, bg);
    }
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Files: ", "ファイル: "));
        append_u32(buf, sizeof(buf), file_count);
        append(buf, sizeof(buf), "  ");
        append_size(buf, sizeof(buf), files_bytes);
        if (disk_sectors > 0) {
            uint64_t cap = disk_sectors * 512u;
            uint64_t pct = cap > 0
                               ? (files_bytes * 100u) / cap
                               : 0;
            if (pct > 100u) {
                pct = 100u;
            }
            append(buf, sizeof(buf), "  (");
            append_u64(buf, sizeof(buf), pct);
            append(buf, sizeof(buf),
                   L("% of disk)", "% / ディスク容量)"));
            /* 使用量バー (実測の割合そのまま)。 */
            int bw = (int)g_theme.surf_w - 16;
            int by = 8 + 18 * ch;
            gui_fill(8, (uint32_t)by, (uint32_t)bw,
                     (uint32_t)(ch - 6), col_title());
            int fw = (int)(((uint64_t)bw * pct) / 100u);
            if (fw > 0) {
                gui_fill(8, (uint32_t)by, (uint32_t)fw,
                         (uint32_t)(ch - 6), acc);
            }
        }
        line(17, buf, fg, bg);
    }
    /* 復元ポイント (名前と時刻は実データ)。 */
    {
        char buf[192];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Restore points: ", "復元ポイント: "));
        append_u32(buf, sizeof(buf), snap_count);
        for (uint32_t i = 0; i < snap_count && i < DM_PARTS;
             i++) {
            g_memset(&vio, 0, sizeof(vio));
            vio.op = GUI_DISKMGMT_GET_SNAP;
            vio.index = i;
            if (gui_diskmgmt(&vio) != 0) {
                break;
            }
            append(buf, sizeof(buf), "  [");
            append(buf, sizeof(buf), vio.snap_name);
            append(buf, sizeof(buf), "]");
        }
        line(19, buf, fg, bg);
    }

    /* 状態行。 */
    line(20, status, dim, bg);

    /* ボタン: 同期・再読み込み・戻る。 */
    {
        int by = 8 + 21 * ch;
        btn_y = by;
        int bx = 8;
        const char *sy = L("Sync now", "今すぐ同期");
        sync_x = bx;
        draw_button(bx, by, sy, col_acc(), 0xFFFFFFu, &sync_w);
        bx += sync_w + 10;
        const char *rf = L("Refresh", "再読み込み");
        refresh_x = bx;
        draw_button(bx, by, rf, col_title(), fg, &refresh_w);
        bx += refresh_w + 10;
        const char *bk = L("Back", "戻る");
        back_x = bx;
        draw_button(bx, by, bk, col_title(), fg, &back_w);
    }
    line(23,
         L("Up/Down = select disk, S = sync, R = refresh, "
           "Esc = exit",
           "上下 = ディスク選択、S = 同期、R = 再読み込み、"
           "Esc = 閉じる"),
         dim, bg);
}

/* クリックの分類。行のクリックは選択へ移動する。
 * ボタンは同期・再読み込み・戻る。座標は内容相対。 */
static void handle_click(int x, int y) {
    int ch = cell_h();
    if (y >= btn_y && y < btn_y + ch + 6) {
        if (x >= sync_x && x < sync_x + sync_w) {
            send_sync();
            return;
        }
        if (x >= refresh_x && x < refresh_x + refresh_w) {
            return; /* 再描画で取り直す */
        }
        if (x >= back_x && x < back_x + back_w) {
            gui_exit(0);
            return;
        }
    }
    /* 現在の選択はシェル側が持つので、GET_VIEW で
     * 取り直してから差分だけキーを送る。 */
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DISKMGMT_GET_VIEW;
    if (gui_diskmgmt(&vio) != 0) {
        return;
    }
    int cur = vio.sel;
    for (int vi = 0; vi < DM_VISIBLE; vi++) {
        if (row_idx[vi] < 0) {
            continue;
        }
        if (y >= row_y[vi] - 2 && y < row_y[vi] + ch + 2) {
            int steps = row_idx[vi] - cur;
            uint32_t key = steps < 0 ? KEY_UP : KEY_DOWN;
            if (steps < 0) {
                steps = -steps;
            }
            for (int k = 0; k < steps; k++) {
                send_key(key);
            }
            return;
        }
    }
}

void app_main(void) {
    gui_log("diskmgmt: isolated app started");
    for (int i = 0; i < DM_VISIBLE; i++) {
        row_idx[i] = -1;
    }
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが
             * 封じ込めて端末へ戻ることを確認する。 */
            gui_log("diskmgmt: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("diskmgmt: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            /* S は同期、R は再読み込み (シェル側の
             * キー処理では扱わない)。 */
            if (ev.code == 's' || ev.code == 'S') {
                send_sync();
            } else if (ev.code == 'r' || ev.code == 'R') {
                /* 再描画で取り直す */
            } else {
                send_key(ev.code);
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            handle_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
