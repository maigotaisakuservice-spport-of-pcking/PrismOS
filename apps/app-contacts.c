/* PrismOS — 連絡先アプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_contacts /
 * contacts_handle_key とクリック処理) と同じ表示と操作を、
 * 自分のアドレス空間で動くゲストとして実装し直したもの。
 * 実データは内蔵版と同じ contacts.txt (1 行 1 件、
 * "名前<TAB>詳細") で、読み取りは GUI_FILE_READ、
 * 書き直しは GUI_FILE_WRITE で行う。入力は内蔵版と
 * 同じく ASCII のみ (IME は通らない)。
 *
 * 読み取り上限は 16KB。連絡先アプリ自身の書き直しは
 * 内蔵版と同じ 8KB で頭打ちになるため、それより大きな
 * contacts.txt は他の手段で作られた場合に先頭だけを
 * 扱う (内蔵版の書き直しも 8KB を超える分は落とす)。
 */
#include "guilib.h"

#define FILE_CAP 16384
#define REWRITE_CAP 8192

static int sel;
static int stage; /* 0 移動, 1 名前入力, 2 詳細入力 */
static char in_name[32];
static char in_detail[80];
static char status[80];
static int editing; /* 既存行の編集なら行番号 */

static char file_buf[FILE_CAP + 1];
static long file_len;
static int btn_x;
static int btn_w;

static void load(void) {
    long n = gui_file_read("contacts.txt", file_buf, FILE_CAP);
    if (n < 0) {
        file_len = 0;
        file_buf[0] = '\0';
    } else {
        file_len = n;
        file_buf[n] = '\0';
    }
}

static int count(void) {
    int n = 0;
    for (long i = 0; i < file_len; i++) {
        if (file_buf[i] == '\n') {
            n++;
        }
    }
    return n;
}

/* idx 行を name/detail に取り出す。成功したら 0。 */
static int get(int idx, char *name, size_t ncap, char *detail,
               size_t dcap) {
    int cur = 0;
    long off = 0;
    while (off < file_len) {
        long eol = off;
        while (eol < file_len && file_buf[eol] != '\n') {
            eol++;
        }
        if (cur == idx) {
            long tab = off;
            while (tab < eol && file_buf[tab] != '\t') {
                tab++;
            }
            size_t nl = (size_t)(tab - off);
            if (nl + 1 > ncap) {
                nl = ncap - 1;
            }
            g_memcpy(name, file_buf + off, nl);
            name[nl] = '\0';
            size_t dl = 0;
            if (tab < eol) {
                dl = (size_t)(eol - tab - 1);
                if (dl + 1 > dcap) {
                    dl = dcap - 1;
                }
                g_memcpy(detail, file_buf + tab + 1, dl);
            }
            detail[dl] = '\0';
            return 0;
        }
        cur++;
        off = eol + 1;
    }
    return -1;
}

/* 全行を書き直す (skip 行を除く、extra 行を末尾に追加)。 */
static void rewrite(int skip, const char *extra) {
    static char buf[REWRITE_CAP];
    size_t p = 0;
    int cur = 0;
    long off = 0;
    while (off < file_len) {
        long eol = off;
        while (eol < file_len && file_buf[eol] != '\n') {
            eol++;
        }
        if (cur != skip) {
            size_t ll = (size_t)(eol - off);
            if (p + ll + 1 < sizeof(buf)) {
                g_memcpy(buf + p, file_buf + off, ll);
                p += ll;
                buf[p++] = '\n';
            }
        }
        cur++;
        off = eol + 1;
    }
    if (extra != NULL) {
        size_t el = 0;
        while (extra[el] != '\0' && p + 1 < sizeof(buf)) {
            buf[p++] = extra[el++];
        }
    }
    buf[p] = '\0';
    gui_file_write("contacts.txt", buf, p);
}

static void set_status(const char *s) {
    size_t p = 0;
    while (s[p] != '\0' && p + 1 < sizeof(status)) {
        status[p] = s[p];
        p++;
    }
    status[p] = '\0';
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    load();
    gui_clear(bg);
    gui_text_small((uint32_t)x0, (uint32_t)y0,
                   L("Contacts - n: new, Enter: edit, d: delete, "
                     "arrows move",
                     "連絡先 - n: 新規、Enter: 編集、d: 削除、"
                     "矢印で移動"),
                   acc, (int32_t)bg);
    /* 追加ボタン。 */
    {
        const char *ab = L("+ Add", "+ 追加");
        uint32_t aw = gui_text_aa_w(ab, th->aa_body_px) + 18;
        uint32_t ax = (uint32_t)(x0 + (int)th->surf_w - 16 -
                                 (int)aw);
        btn_x = (int)ax;
        btn_w = (int)aw;
        gui_fill(ax, (uint32_t)y0, aw, (uint32_t)(cell_h - 2),
                 acc);
        gui_text_small(ax + 9, (uint32_t)(y0 - 1), ab, 0xFFFFFF,
                       (int32_t)acc);
    }
    int n = count();
    int rows = 20;
    /* 表形式: 名前列と詳細列。 */
    gui_fill((uint32_t)(x0 + 216),
             (uint32_t)(y0 + 2 * cell_h - 4), 1,
             (uint32_t)((rows + 1) * cell_h), th->dim);
    for (int i = 0; i < n && i < rows; i++) {
        char name[32], detail[80];
        if (get(i, name, sizeof(name), detail, sizeof(detail)) !=
            0) {
            continue;
        }
        uint32_t py = (uint32_t)(y0 + (i + 2) * cell_h);
        int is_sel = i == sel;
        uint32_t row_face = bg;
        if (is_sel) {
            gui_fill((uint32_t)x0, py, th->surf_w - 16,
                     (uint32_t)cell_h, acc);
            row_face = acc;
        } else if (gui_hover(x0, (int)py, (int)th->surf_w - 16,
                             cell_h)) {
            gui_fill((uint32_t)x0, py, th->surf_w - 16,
                     (uint32_t)cell_h, th->hover);
            row_face = th->hover;
        }
        gui_text_small((uint32_t)(x0 + 6), py, name,
                       is_sel ? 0xFFFFFFu : fg, (int32_t)row_face);
        gui_text_small((uint32_t)(x0 + 224), py, detail,
                       is_sel ? 0xFFFFFFu : fg, (int32_t)row_face);
    }
    if (n == 0 && stage == 0) {
        /* 空状態は中央に。 */
        const char *em = L("No contacts yet",
                           "連絡先はまだありません");
        uint32_t ew = gui_text_aa_w(em, th->aa_body_px);
        gui_text_small(
            (uint32_t)(x0 + ((int)th->surf_w - 16 - (int)ew) / 2),
            (uint32_t)(y0 + 8 * cell_h), em, fg, (int32_t)bg);
        const char *em2 = L("Use the + Add button to create one",
                            "「+ 追加」ボタンで作成できます");
        uint32_t ew2 = gui_text_aa_w(em2, th->aa_body_px);
        gui_text_small(
            (uint32_t)(x0 + ((int)th->surf_w - 16 - (int)ew2) / 2),
            (uint32_t)(y0 + 9 * cell_h), em2, th->dim,
            (int32_t)bg);
    }
    /* 一番下の行: 状態か入力プロンプト。 */
    {
        char bottom[160];
        size_t p = 0;
        const char *src = status;
        if (stage == 1) {
            src = L("Name: ", "名前: ");
            while (*src != '\0' && p + 1 < sizeof(bottom)) {
                bottom[p++] = *src++;
            }
            src = in_name;
        } else if (stage == 2) {
            src = L("Detail: ", "詳細: ");
            while (*src != '\0' && p + 1 < sizeof(bottom)) {
                bottom[p++] = *src++;
            }
            src = in_detail;
        }
        if (stage != 0) {
            while (*src != '\0' && p + 1 < sizeof(bottom)) {
                bottom[p++] = *src++;
            }
            if (p + 1 < sizeof(bottom)) {
                bottom[p++] = '_';
            }
        }
        bottom[p] = '\0';
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (rows + 2) * cell_h), bottom,
                       acc, (int32_t)bg);
    }
}

static void start_new(void) {
    in_name[0] = '\0';
    in_detail[0] = '\0';
    editing = -1;
    stage = 1;
}

static void start_edit(void) {
    load();
    if (count() > 0 &&
        get(sel, in_name, sizeof(in_name), in_detail,
            sizeof(in_detail)) == 0) {
        editing = sel;
        stage = 2;
    }
}

static void do_delete(void) {
    load();
    int n = count();
    if (n == 0) {
        return;
    }
    rewrite(sel, NULL);
    if (sel > 0 && sel >= n - 1) {
        sel--;
    }
    set_status(L("Deleted.", "削除しました"));
    gui_log("contacts: deleted");
}

static void on_key(int c) {
    if (stage != 0) {
        char *buf = stage == 1 ? in_name : in_detail;
        size_t cap = stage == 1 ? sizeof(in_name)
                                : sizeof(in_detail);
        if (c == '\n' || c == '\r') {
            if (stage == 1) {
                if (in_name[0] == '\0') {
                    set_status(L("Name must not be empty.",
                                 "名前は空にできません"));
                } else {
                    stage = 2;
                }
            } else {
                char line[128];
                size_t p = 0;
                const char *nm = in_name;
                while (*nm != '\0' && p + 1 < sizeof(line)) {
                    line[p++] = *nm++;
                }
                if (p + 1 < sizeof(line)) {
                    line[p++] = '\t';
                }
                const char *dt = in_detail;
                while (*dt != '\0' && p + 1 < sizeof(line)) {
                    line[p++] = *dt++;
                }
                if (p + 1 < sizeof(line)) {
                    line[p++] = '\n';
                }
                line[p] = '\0';
                load();
                rewrite(editing, line);
                stage = 0;
                set_status(L("Saved.", "保存しました"));
                gui_log("contacts: saved");
            }
            return;
        }
        if (c == '\b' || c == 0x7F) {
            size_t n = g_strlen(buf);
            if (n > 0) {
                buf[n - 1] = '\0';
            }
            return;
        }
        if (c >= ' ' && c < 0x7F) {
            size_t n = g_strlen(buf);
            if (n + 1 < cap) {
                buf[n] = (char)c;
                buf[n + 1] = '\0';
            }
        }
        return;
    }
    load();
    int n = count();
    if (c == KEY_UP) {
        if (sel > 0) {
            sel--;
        }
    } else if (c == KEY_DOWN) {
        if (sel + 1 < n) {
            sel++;
        }
    } else if (c == 'n') {
        start_new();
    } else if (c == '\n' || c == '\r') {
        start_edit();
    } else if (c == 'd') {
        do_delete();
    }
}

static void on_click(int x, int y) {
    if (stage != 0) {
        return; /* 内蔵版も入力中はクリックを受けない */
    }
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    int y0 = 8;
    if (y >= y0 && y < y0 + cell_h && x >= btn_x &&
        x < btn_x + btn_w) {
        start_new();
        return;
    }
    int row = (y - y0) / cell_h - 2;
    load();
    if (row >= 0 && row < count()) {
        if (row == sel) {
            start_edit();
        } else {
            sel = row;
        }
    }
}

void app_main(void) {
    gui_log("contacts: isolated app started");
    editing = -1;
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        switch (ev.type) {
        case GUI_EV_KEY:
            on_key((int)ev.code);
            break;
        case GUI_EV_CLICK:
            on_click(ev.x, ev.y);
            break;
        default:
            break;
        }
        draw();
    }
}
