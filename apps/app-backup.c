/* PrismOS — バックアップ (分離版)
 *
 * 110 本プログラムの第 9 弾で、最初から分離ゲスト
 * として作る。Prism Security (第 7 弾) と同じ
 * 委譲型 (GUI_BACKUP = 58):
 *
 * - 作成・復元・削除の実行と管理者判定はすべて
 *   シェル側に残る。ゲストは一覧のスナップショット
 *   を描画し、キーとクリックを渡すだけ。
 * - 対象はユーザーファイルだけ。組み込みファイル、
 *   保護ファイル (アカウント・設定・鍵など) と
 *   バックアップ自身は含めない。鍵を平文で複製
 *   しないための意図的な除外で、システム状態の
 *   巻き戻しは復元ポイント (設定の管理ページ) の
 *   担当という住み分け。
 * - 形式は ZIP (backup-YYYYMMDD-HHMMSS.zip) で
 *   VFS に置き、作成・復元・削除のたびにディスク
 *   へ同期する (未インストール環境では同期でき
 *   ない旨を状態行に出す)。
 * - 復元と削除は確認を挟む (Enter で実行)。
 *   復元は上書きで、バックアップに無いファイルは
 *   消さない。
 * - 管理者限定 (全ユーザーのデータを含むため)。
 */
#include "guilib.h"

#define BK_MAX_ROWS 12

static gui_backup_io vio;
static int scroll;
static int confirm_op; /* 0 なし 1 復元 2 削除 */

static int btn_x[4];
static int btn_w[4];
static int btn_y;
static int list_y;
static int row_h;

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

static void append_size(char *dst, size_t cap, uint64_t bytes) {
    if (bytes >= 1024u * 1024u) {
        append_u64(dst, cap, bytes / (1024u * 1024u));
        append(dst, cap, " MB");
    } else if (bytes >= 1024u) {
        append_u64(dst, cap, bytes / 1024u);
        append(dst, cap, " KB");
    } else {
        append_u64(dst, cap, bytes);
        append(dst, cap, " B");
    }
}

static void do_op(uint32_t op) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = op;
    gui_backup(&vio);
}

static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_BACKUP_KEY;
    vio.code = code;
    if (gui_backup(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

static void draw_button(int idx, int x, int y,
                        const char *label, int primary) {
    int ch = cell_h();
    int bw = (int)gui_text_aa_w(label, g_theme.aa_body_px) + 20;
    uint32_t face = primary ? col_acc() : col_title();
    uint32_t fg = primary ? 0xFFFFFF : col_text();
    if (!primary && gui_hover(x, y, bw, ch + 6)) {
        face = col_hover();
    }
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)bw,
             (uint32_t)(ch + 6), face);
    gui_text_small((uint32_t)(x + 10), (uint32_t)(y + 3),
                   label, fg, (int32_t)face);
    btn_x[idx] = x;
    btn_w[idx] = bw;
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_BACKUP_GET_VIEW;
    if (gui_backup(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    int count = (int)vio.count;
    int sel = vio.sel;
    if (sel < scroll) {
        scroll = sel;
    }
    if (sel >= scroll + BK_MAX_ROWS) {
        scroll = sel - BK_MAX_ROWS + 1;
    }
    if (scroll < 0) {
        scroll = 0;
    }

    line(0, L("Backup", "バックアップ"), acc, bg);
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("User files: ", "ユーザーファイル: "));
        append_u64(buf, sizeof(buf), vio.user_files);
        append(buf, sizeof(buf), L(" files, ", " 件、"));
        append_size(buf, sizeof(buf), vio.user_bytes);
        append(buf, sizeof(buf), "    ");
        append(buf, sizeof(buf), L("Backups: ", "バックアップ: "));
        append_u64(buf, sizeof(buf), vio.count);
        line(1, buf, fg, bg);
    }
    line(2,
         L("Protected files and keys are not included.",
           "保護ファイルと鍵は含まれません"),
         dim, bg);

    list_y = 8 + 3 * ch;
    row_h = ch + 4;
    if (count == 0) {
        gui_text_small(8, (uint32_t)list_y,
                       L("No backups yet. Press C to create one.",
                         "まだありません。C で作成できます"),
                       dim, (int32_t)bg);
    }
    for (int r = 0; r < BK_MAX_ROWS; r++) {
        int i = scroll + r;
        if (i >= count) {
            break;
        }
        gui_backup_io e;
        g_memset(&e, 0, sizeof(e));
        e.op = GUI_BACKUP_GET_ENTRY;
        e.index = (uint32_t)i;
        if (gui_backup(&e) != 0) {
            continue;
        }
        int y = list_y + r * row_h;
        uint32_t face = i == sel ? acc : bg;
        uint32_t rfg = i == sel ? 0xFFFFFF : fg;
        if (i == sel) {
            gui_fill(8, (uint32_t)y,
                     (uint32_t)((int)g_theme.surf_w - 16),
                     (uint32_t)row_h, face);
        }
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf), e.name);
        append(buf, sizeof(buf), "   ");
        append_u64(buf, sizeof(buf), e.files);
        append(buf, sizeof(buf), L(" files, ", " 件、"));
        append_size(buf, sizeof(buf), e.content_bytes);
        gui_text_small(14, (uint32_t)(y + 2), buf, rfg,
                       (int32_t)face);
    }

    int status_row = 3 + BK_MAX_ROWS + 1;
    if (confirm_op != 0) {
        line(status_row,
             confirm_op == 1
                 ? L("Restore overwrites current files. "
                     "Enter = restore, other key = cancel",
                     "復元は現在のファイルを上書きします。"
                     "Enter = 復元、他のキー = 中止")
                 : L("Delete this backup? "
                     "Enter = delete, other key = cancel",
                     "このバックアップを削除しますか。"
                     "Enter = 削除、他のキー = 中止"),
             acc, bg);
    } else {
        char status[128];
        size_t i = 0;
        while (vio.status[i] != '\0' &&
               i + 1 < sizeof(status)) {
            status[i] = vio.status[i];
            i++;
        }
        status[i] = '\0';
        line(status_row, status, dim, bg);
    }

    btn_y = 8 + (status_row + 1) * ch + 4;
    int bx = 8;
    const char *labels[4] = {
        L("Create", "作成"), L("Restore", "復元"),
        L("Delete", "削除"), L("Back", "戻る")};
    for (int i = 0; i < 4; i++) {
        draw_button(i, bx, btn_y, labels[i],
                    confirm_op != 0 &&
                        ((confirm_op == 1 && i == 1) ||
                         (confirm_op == 2 && i == 2)));
        bx += btn_w[i] + 10;
    }
    line(status_row + 3,
         L("C = create, R = restore, D = delete, "
           "Up/Down = select, Esc = exit",
           "C = 作成、R = 復元、D = 削除、"
           "上下 = 選択、Esc = 閉じる"),
         dim, bg);
}

static void start_confirm(int op) {
    /* 一覧が空なら確認に入らない (シェル側でも弾く)。 */
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_BACKUP_GET_VIEW;
    if (gui_backup(&vio) == 0 && vio.count > 0) {
        confirm_op = op;
    }
}

static void on_key(uint32_t c) {
    if (confirm_op != 0) {
        int op = confirm_op;
        confirm_op = 0;
        if (c == '\n' || c == '\r') {
            do_op(op == 1 ? GUI_BACKUP_RESTORE
                          : GUI_BACKUP_DELETE);
        }
        return;
    }
    if (c == 'c' || c == 'C') {
        do_op(GUI_BACKUP_CREATE);
    } else if (c == 'r' || c == 'R') {
        start_confirm(1);
    } else if (c == 'd' || c == 'D') {
        start_confirm(2);
    } else {
        send_key(c);
    }
}

static void on_click(int x, int y) {
    int ch = cell_h();
    if (y >= btn_y && y < btn_y + ch + 6) {
        for (int i = 0; i < 4; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i == 0) {
                    confirm_op = 0;
                    do_op(GUI_BACKUP_CREATE);
                } else if (i == 1) {
                    if (confirm_op == 1) {
                        confirm_op = 0;
                        do_op(GUI_BACKUP_RESTORE);
                    } else {
                        start_confirm(1);
                    }
                } else if (i == 2) {
                    if (confirm_op == 2) {
                        confirm_op = 0;
                        do_op(GUI_BACKUP_DELETE);
                    } else {
                        start_confirm(2);
                    }
                } else {
                    gui_exit(0);
                }
                return;
            }
        }
        return;
    }
    if (y >= list_y && y < list_y + BK_MAX_ROWS * row_h &&
        x >= 8) {
        int r = (y - list_y) / row_h;
        int target = scroll + r;
        /* 選択位置はシェル側が持つため、上下キーで
         * 目標まで寄せる。 */
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_BACKUP_GET_VIEW;
        if (gui_backup(&vio) != 0) {
            return;
        }
        int sel = vio.sel;
        int count = (int)vio.count;
        if (target < 0 || target >= count) {
            return;
        }
        while (sel < target) {
            send_key(KEY_DOWN);
            sel++;
        }
        while (sel > target) {
            send_key(KEY_UP);
            sel--;
        }
    }
}

void app_main(void) {
    gui_log("backup: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("backup: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("backup: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key(ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
