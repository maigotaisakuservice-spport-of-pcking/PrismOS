/* PrismOS - FTP クライアント (分離版、第41弾 52/110)
 * 委譲型ゲスト (GUI_FTP = 83)。平文 FTP (RFC 959、
 * パッシブモード) の接続・認証・転送とファイル保存は
 * すべてシェル側。パスワードはシェルが入力を横取り
 * して保持し、このゲストには長さだけが渡る (保存も
 * しない)。SFTP は SSH 基盤が無いため未対応で、
 * 画面に明記する。転送上限 256KB、一覧は最大 128 件。 */
#include "guilib.h"

#define KEY_UP 0x90
#define KEY_DOWN 0x91
#define KEY_CTRL_Q 0xC0
#define FTP_ROWS 128

static gui_ftp_io fio;
static char target[96];
static char user[64];
static int focus; /* 0=接続先 1=ユーザー 2=パスワード */
static int connected;
static int local_mode;
static int row_count;
static char row_names[FTP_ROWS][64];
static uint32_t row_sizes[FTP_ROWS];
static int row_dirs[FTP_ROWS];
static int selected;
static int scroll;
static int confirm; /* 0=なし 1=上書き 2=削除 */
static char confirm_name[64];
static int logged_connected;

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
static void copy_str(char *d, size_t cap, const char *s) {
    d[0] = '\0';
    append(d, cap, s);
}

static void fetch_rows(void) {
    row_count = (int)fio.rows;
    if (row_count > FTP_ROWS) row_count = FTP_ROWS;
    char saved_status[160];
    copy_str(saved_status, sizeof(saved_status), fio.status);
    char saved_cwd[96];
    copy_str(saved_cwd, sizeof(saved_cwd), fio.cwd);
    uint32_t saved_state = fio.state;
    uint32_t saved_pw = fio.pw_len;
    for (int i = 0; i < row_count; i++) {
        gui_ftp_io g;
        g_memset(&g, 0, sizeof(g));
        g.op = GUI_FTP_GET_ROW;
        g.index = (uint32_t)i;
        if (gui_ftp(&g) != 0 || g.result != 0) {
            row_count = i;
            break;
        }
        copy_str(row_names[i], sizeof(row_names[i]), g.name);
        row_sizes[i] = g.size;
        row_dirs[i] = g.is_dir ? 1 : 0;
    }
    copy_str(fio.status, sizeof(fio.status), saved_status);
    copy_str(fio.cwd, sizeof(fio.cwd), saved_cwd);
    fio.state = saved_state;
    fio.pw_len = saved_pw;
    if (selected >= row_count) {
        selected = row_count > 0 ? row_count - 1 : 0;
    }
    if (scroll > selected) scroll = selected;
}

static void do_op(uint32_t op, const char *name, uint32_t flag,
                  int fetch) {
    g_memset(&fio, 0, sizeof(fio));
    fio.op = op;
    fio.flag = flag;
    if (name != NULL) {
        copy_str(fio.name, sizeof(fio.name), name);
    }
    if (op == GUI_FTP_CONNECT) {
        copy_str(fio.target, sizeof(fio.target), target);
        copy_str(fio.user, sizeof(fio.user), user);
    }
    if (gui_ftp(&fio) != 0) {
        copy_str(fio.status, sizeof(fio.status),
                 L("Delegation failed.", "委譲に失敗しました"));
        return;
    }
    connected = fio.state ? 1 : 0;
    if (fetch && fio.result == 0) fetch_rows();
    if (op == GUI_FTP_RETR && fio.result == 2) {
        confirm = 1;
        copy_str(confirm_name, sizeof(confirm_name), name);
    }
    if (op == GUI_FTP_CONNECT && fio.result == 0 &&
        !logged_connected) {
        logged_connected = 1;
        gui_log("ftp: guest connected");
    }
    if (op == GUI_FTP_RETR && fio.result == 0) {
        gui_log("ftp: guest downloaded");
    }
    if (op == GUI_FTP_STOR && fio.result == 0) {
        gui_log("ftp: guest uploaded");
    }
    if (op == GUI_FTP_DELE && fio.result == 0) {
        gui_log("ftp: guest deleted");
    }
}

static void set_pwfocus(void) {
    gui_ftp_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = GUI_FTP_SET_PWFOCUS;
    g.flag = (!connected && focus == 2) ? 1u : 0u;
    if (gui_ftp(&g) == 0) fio.pw_len = g.pw_len;
}

static int visible_rows(int sh, int ch) {
    int rows = (sh - 8 * ch) / ch;
    if (rows < 4) rows = 4;
    if (rows > 24) rows = 24;
    return rows;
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
    gui_text_small(8, 8,
                   L("FTP Client", "FTPクライアント"),
                   fg, (int32_t)bg);
    gui_text_small(8, (uint32_t)(8 + ch),
                   L("Plain FTP (passive). SFTP is not "
                     "supported (no SSH base).",
                     "平文FTP (パッシブ)。SFTPは未対応"
                     " (SSH基盤がありません)"),
                   dim, (int32_t)bg);
    if (!connected) {
        char line[256];
        line[0] = '\0';
        append(line, sizeof(line), focus == 0 ? "> " : "  ");
        append(line, sizeof(line),
               L("Target: ", "接続先: "));
        append(line, sizeof(line), target);
        if (focus == 0) append(line, sizeof(line), "_");
        append(line, sizeof(line), "   (host[:port])");
        gui_text_small(8, (uint32_t)(8 + 3 * ch), line,
                       focus == 0 ? accent : fg, (int32_t)bg);
        line[0] = '\0';
        append(line, sizeof(line), focus == 1 ? "> " : "  ");
        append(line, sizeof(line), L("User: ", "ユーザー: "));
        append(line, sizeof(line), user);
        if (focus == 1) append(line, sizeof(line), "_");
        append(line, sizeof(line),
               L("   (empty = anonymous)",
                 "   (空欄 = anonymous)"));
        gui_text_small(8, (uint32_t)(8 + 4 * ch), line,
                       focus == 1 ? accent : fg, (int32_t)bg);
        line[0] = '\0';
        append(line, sizeof(line), focus == 2 ? "> " : "  ");
        append(line, sizeof(line),
               L("Password: ", "パスワード: "));
        for (uint32_t i = 0; i < fio.pw_len && i < 32; i++) {
            append(line, sizeof(line), "*");
        }
        if (focus == 2) append(line, sizeof(line), "_");
        append(line, sizeof(line),
               L("   (kept shell-side, never saved)",
                 "   (シェル側で保持、保存しません)"));
        gui_text_small(8, (uint32_t)(8 + 5 * ch), line,
                       focus == 2 ? accent : fg, (int32_t)bg);
        gui_text_small(8, (uint32_t)(8 + 7 * ch),
                       L("Tab = switch field, Enter = connect, "
                         "Esc = back to Terminal.",
                         "Tab = 欄の切替、Enter = 接続、"
                         "Esc = ターミナルへ戻る"),
                       dim, (int32_t)bg);
    } else {
        char line[256];
        line[0] = '\0';
        append(line, sizeof(line),
               local_mode ? L("[Local files] ",
                              "[ローカルファイル] ")
                          : L("[Remote] ", "[リモート] "));
        if (!local_mode) {
            append(line, sizeof(line),
                   fio.cwd[0] != '\0' ? fio.cwd : "/");
        }
        append(line, sizeof(line),
               L("   Tab = switch side",
                 "   Tab = ローカル/リモート切替"));
        gui_text_small(8, (uint32_t)(8 + 3 * ch), line,
                       accent, (int32_t)bg);
        int vis = visible_rows(sh, ch);
        if (selected < scroll) scroll = selected;
        if (selected >= scroll + vis) {
            scroll = selected - vis + 1;
        }
        for (int i = 0; i < vis; i++) {
            int idx = scroll + i;
            if (idx >= row_count) break;
            int y = 8 + (4 + i) * ch;
            if (idx == selected) {
                gui_fill(8, (uint32_t)y, (uint32_t)(sw - 16),
                         (uint32_t)ch, accent);
            }
            uint32_t row_fg = idx == selected ? 0xFFFFFFu : fg;
            int32_t row_bg =
                idx == selected ? (int32_t)accent : (int32_t)bg;
            char name[80];
            name[0] = '\0';
            append(name, sizeof(name), row_names[idx]);
            if (row_dirs[idx]) append(name, sizeof(name), "/");
            gui_text_small(12, (uint32_t)y, name, row_fg,
                           row_bg);
            if (!row_dirs[idx]) {
                char sz[24];
                sz[0] = '\0';
                append_u32(sz, sizeof(sz), row_sizes[idx]);
                gui_text_small((uint32_t)(sw - 110),
                               (uint32_t)y, sz, row_fg, row_bg);
            }
        }
        if (row_count == 0) {
            gui_text_small(12, (uint32_t)(8 + 4 * ch),
                           L("(empty)", "(空です)"),
                           dim, (int32_t)bg);
        }
        gui_text_small(8, (uint32_t)(sh - 3 * ch),
                       L("Enter = download/open, U = upload, "
                         "D = delete, R = refresh, "
                         "Ctrl+Q = disconnect",
                         "Enter = 取得/移動、U = 送信、"
                         "D = 削除、R = 更新、"
                         "Ctrl+Q = 切断"),
                       dim, (int32_t)bg);
        gui_text_small(8, (uint32_t)(sh - 2 * ch),
                       L("Limit: 256KB per file, 128 entries.",
                         "上限: 1ファイル256KB、一覧128件"),
                       dim, (int32_t)bg);
    }
    if (confirm != 0) {
        int y = sh - 6 * ch;
        gui_fill(8, (uint32_t)y, (uint32_t)(sw - 16),
                 (uint32_t)(2 * ch), accent);
        char line[160];
        line[0] = '\0';
        append(line, sizeof(line),
               confirm == 1
                   ? L("Overwrite? Y/N  ", "上書きしますか? Y/N  ")
                   : L("Delete? Y/N  ", "削除しますか? Y/N  "));
        append(line, sizeof(line), confirm_name);
        gui_text_small(12, (uint32_t)(y + ch / 2), line,
                       0xFFFFFFu, (int32_t)accent);
    }
    gui_text_small(8, (uint32_t)(sh - ch), fio.status,
                   accent, (int32_t)bg);
}

static void edit_field(char *buf, size_t cap, int c) {
    size_t n = g_strlen(buf);
    if (c == 0x08 || c == 0x7F) {
        if (n > 0) buf[n - 1] = '\0';
    } else if (c >= 0x20 && c < 0x7F && n + 1 < cap) {
        buf[n] = (char)c;
        buf[n + 1] = '\0';
    }
}

static void on_key(int c) {
    if (confirm != 0) {
        if (c == 'y' || c == 'Y') {
            if (confirm == 1) {
                do_op(GUI_FTP_RETR, confirm_name, 1, 0);
            } else {
                do_op(GUI_FTP_DELE, confirm_name, 0, 1);
            }
        }
        confirm = 0;
        return;
    }
    if (!connected) {
        if (c == '\t') {
            focus = (focus + 1) % 3;
            set_pwfocus();
        } else if (c == '\n' || c == '\r') {
            do_op(GUI_FTP_CONNECT, NULL, 0, 1);
            if (connected) {
                local_mode = 0;
                selected = 0;
                scroll = 0;
            }
            set_pwfocus();
        } else if (focus == 0) {
            edit_field(target, sizeof(target), c);
        } else if (focus == 1) {
            edit_field(user, sizeof(user), c);
        }
        /* パスワード欄の文字はシェルが横取りする。 */
        return;
    }
    if (c == KEY_CTRL_Q) {
        do_op(GUI_FTP_DISCONNECT, NULL, 0, 0);
        logged_connected = 0;
        row_count = 0;
        gui_log("ftp: guest disconnected");
        set_pwfocus();
    } else if (c == '\t') {
        local_mode = !local_mode;
        selected = 0;
        scroll = 0;
        do_op(local_mode ? GUI_FTP_LIST_LOCAL
                         : GUI_FTP_LIST_REMOTE,
              NULL, 0, 1);
    } else if (c == KEY_UP) {
        if (selected > 0) selected--;
    } else if (c == KEY_DOWN) {
        if (selected + 1 < row_count) selected++;
    } else if (c == 'r' || c == 'R') {
        do_op(local_mode ? GUI_FTP_LIST_LOCAL
                         : GUI_FTP_LIST_REMOTE,
              NULL, 0, 1);
    } else if ((c == '\n' || c == '\r') && row_count > 0) {
        if (local_mode) {
            do_op(GUI_FTP_STOR, row_names[selected], 0, 0);
        } else if (row_dirs[selected]) {
            do_op(GUI_FTP_CWD, row_names[selected], 0, 1);
            selected = 0;
            scroll = 0;
        } else {
            do_op(GUI_FTP_RETR, row_names[selected], 0, 0);
        }
    } else if ((c == 'u' || c == 'U') && local_mode &&
               row_count > 0) {
        do_op(GUI_FTP_STOR, row_names[selected], 0, 0);
    } else if ((c == 'd' || c == 'D') && !local_mode &&
               row_count > 0 && !row_dirs[selected]) {
        confirm = 2;
        copy_str(confirm_name, sizeof(confirm_name),
                 row_names[selected]);
    }
}

void app_main(void) {
    gui_log("ftp: isolated app started");
    target[0] = '\0';
    user[0] = '\0';
    focus = 0;
    connected = 0;
    local_mode = 0;
    row_count = 0;
    selected = 0;
    scroll = 0;
    confirm = 0;
    logged_connected = 0;
    do_op(GUI_FTP_STATUS, NULL, 0, 0);
    if (connected) fetch_rows();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("ftp: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK && !connected) {
            int ch = (int)g_theme.cell_h;
            int row = (ev.y - 8) / ch;
            if (row == 3) focus = 0;
            else if (row == 4) focus = 1;
            else if (row == 5) focus = 2;
            else continue;
            set_pwfocus();
        }
        if (ev.type == GUI_EV_CLICK && connected) {
            int ch = (int)g_theme.cell_h;
            int idx = scroll + (ev.y - 8) / ch - 4;
            if (idx >= 0 && idx < row_count) {
                if (idx == selected) {
                    on_key('\n');
                } else {
                    selected = idx;
                }
            }
        }
        draw();
    }
}
