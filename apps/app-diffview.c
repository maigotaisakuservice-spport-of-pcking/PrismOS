/* PrismOS — 差分ビューアー (分離ゲスト)
 *
 * 110 本プログラム第 25 弾。純ロジック型の分離
 * ゲストで、新規 GUI syscall は使わない。差分計算は
 * kernel/diffcore.c (自前実装、Hirschberg 法) を
 * 取り込んで使い、ファイル読み取りはファイル
 * syscall、IME は F9 橋渡し、コピー / 貼り付けは
 * クリップボード syscall を使う。
 *
 * できること:
 *   左右 2 つのテキストを直接編集 / 貼り付けし、
 *   または VFS のファイル一覧から左右へ開いて、
 *   行単位の差分を色分け表示する。追加は緑、削除は
 *   赤、変更 (削除と追加の組) は黄で、変更行では
 *   変わった部分を濃く示す。表示は左右 2 ペイン
 *   (行がそろい、スクロールは同期する) と統合表示
 *   (Alt+V) の切替。差分の件数と塊の数を出し、
 *   Alt+N / Alt+P で次の / 前の差分へ跳ぶ。
 *   Alt+I で行頭・行末の空白を無視して比べる。
 *   Ctrl+C は統合差分 (差分ペイン) か左右テキスト
 *   をコピーする。左右の入れ替えは Alt+W、サンプル
 *   に戻すのは Alt+S、編集中の側を消すのは Alt+C。
 *   開くとサンプルの差分が表示されている。
 *
 * 上限 (画面にも表示し、超過時は理由を出して拒否
 * する。黙って切り捨てない): 1 側 32767 バイト、
 * 2048 行。ファイル一覧は 256 件まで。保護ファイル
 * は一覧に明示して開けない (ゲストのファイル
 * syscall 側でも拒否される)。NUL バイトを含む
 * ファイルはテキストでないとして開けない。文字
 * コード変換はしない (UTF-8 のテキストを想定し、
 * バイト列のまま比べる。改行コードの違いだけでは
 * 差分にしない)。
 */
#include "guilib.h"

#include "../kernel/diffcore.h"
#include "../kernel/diffcore.c"

#define TEXT_CAP 32768 /* 使えるのは 32767 バイト */
#define MAX_ENT 256
#define NAME_CAP 64
#define FILTER_CAP 96
#define GUTTER_W 40
#define DIFF_GUTTER_W 46

#define K_CTRL_C 0xB2
#define K_CTRL_F 0xB5
#define K_CTRL_G 0xB6
#define K_CTRL_V 0xA2
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
/* Alt+英字は 0xD2 + (英字 - 'a')。 */
#define K_ALT_C (0xD2 + ('c' - 'a'))
#define K_ALT_D (0xD2 + ('d' - 'a'))
#define K_ALT_I (0xD2 + ('i' - 'a'))
#define K_ALT_L (0xD2 + ('l' - 'a'))
#define K_ALT_N (0xD2 + ('n' - 'a'))
#define K_ALT_P (0xD2 + ('p' - 'a'))
#define K_ALT_R (0xD2 + ('r' - 'a'))
#define K_ALT_S (0xD2 + ('s' - 'a'))
#define K_ALT_V (0xD2 + ('v' - 'a'))
#define K_ALT_W (0xD2 + ('w' - 'a'))

enum { FOCUS_LEFT = 0, FOCUS_RIGHT, FOCUS_DIFF };
enum { VIEW_SIDE = 0, VIEW_UNIFIED };
/* 表示行の種類 (変更は削除と追加の組)。 */
enum {
    ROW_EQUAL = 0,
    ROW_DELETE,
    ROW_INSERT,
    ROW_CHANGE
};

typedef struct {
    char buf[TEXT_CAP];
    int len;
    int cursor;
    int scroll;  /* 表示先頭行 */
    int hscroll; /* 横スクロール (px) */
    char name[NAME_CAP];
} side_t;

static side_t sides[2];
static char read_buf[TEXT_CAP];
static char clip_buf[GUI_TEXTCLIP_MAX + 1];
static diff_doc doc;
static int diff_error;

typedef struct {
    int16_t a;
    int16_t b;
    int16_t op; /* 先頭の操作番号 (表示切替の対応付け) */
    uint8_t kind;
    uint8_t pad;
} row_t;
static row_t rows[DIFF_MAX_OPS];
static int row_count;
static int changed_pairs;
/* 差分の塊の先頭 (左右表示の行 / 統合表示の行)。 */
static int16_t side_hunks[DIFF_MAX_LINES];
static int16_t uni_hunks[DIFF_MAX_LINES];

static int focus_pane = FOCUS_DIFF;
static int view_mode = VIEW_SIDE;
static int ignore_ws;
static int diff_sel;    /* 現在の表示での選択行 */
static int diff_scroll; /* 現在の表示での先頭行 */
static int diff_hscroll;
static char status[224];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* ログの重複防止 (件数が変わったときだけ出す)。 */
static int logged_added = -1;
static int logged_deleted = -1;
static int logged_changed = -1;
static int logged_hunks = -1;

/* ファイル選択。 */
static int picker_open;
static int picker_side;
static char ent_name[MAX_ENT][NAME_CAP];
static uint32_t ent_size[MAX_ENT];
static int ent_count;
static int pick_sel;
static int pick_scroll;
static char pick_filter[FILTER_CAP];
static int filter_editing;

/* 描画時に記録する配置 (クリック判定用)。 */
#define BTN_COUNT 7
static int geo_btn_x[BTN_COUNT];
static int geo_btn_w[BTN_COUNT];
static int geo_btn_y;
static int geo_btn_h;
static int geo_pane_x[2];
static int geo_pane_y;
static int geo_pane_w;
static int geo_pane_h;
static int geo_edit_vis;
static int geo_diff_x;
static int geo_diff_y;
static int geo_diff_w;
static int geo_diff_h;
static int geo_diff_vis;
static int geo_pick_x;
static int geo_pick_y;
static int geo_pick_w;
static int geo_pick_h;
static int geo_pick_row_y;
static int geo_pick_vis;

#define COL_ADD_BG 0xCDEAC0u
#define COL_ADD_HL 0x8FD694u
#define COL_ADD_FG 0x1E7A34u
#define COL_DEL_BG 0xF6CFCFu
#define COL_DEL_HL 0xEE9A9Au
#define COL_DEL_FG 0xB03030u
#define COL_CHG_BG 0xF7E3B0u
#define COL_CHG_HL 0xF2C14Eu
#define COL_CHG_FG 0x8A5A00u
#define COL_ON_TINT 0x1A1A1Au

/* ---- 小物 ---- */

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void append_str(char *dst, size_t cap,
                       const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_num(char *dst, size_t cap, int v) {
    char rev[16];
    int n = 0;
    if (v < 0) {
        append_str(dst, cap, "-");
        v = -v;
    }
    if (v == 0) {
        append_str(dst, cap, "0");
        return;
    }
    while (v > 0 && n < 15) {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    char out[16];
    int i = 0;
    while (n > 0) {
        out[i++] = rev[--n];
    }
    out[i] = '\0';
    append_str(dst, cap, out);
}

static int str_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return a[i] == b[i];
}

static int contains_ci(const char *hay, const char *needle) {
    size_t hn = g_strlen(hay);
    size_t nn = g_strlen(needle);
    if (nn == 0) {
        return 1;
    }
    if (nn > hn) {
        return 0;
    }
    for (size_t i = 0; i + nn <= hn; i++) {
        size_t j = 0;
        while (j < nn) {
            char x = hay[i + j];
            char y = needle[j];
            if (x >= 'A' && x <= 'Z') {
                x = (char)(x - 'A' + 'a');
            }
            if (y >= 'A' && y <= 'Z') {
                y = (char)(y - 'A' + 'a');
            }
            if (x != y) {
                break;
            }
            j++;
        }
        if (j == nn) {
            return 1;
        }
    }
    return 0;
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

static int u8_step(const char *s, int len) {
    if (len <= 0) {
        return 0;
    }
    uint8_t c = (uint8_t)s[0];
    int need = c < 0x80 ? 1
               : (c & 0xE0) == 0xC0 ? 2
               : (c & 0xF0) == 0xE0 ? 3
               : (c & 0xF8) == 0xF0 ? 4
                                    : 1;
    if (need > len) {
        return 1;
    }
    for (int i = 1; i < need; i++) {
        if (((uint8_t)s[i] & 0xC0) != 0x80) {
            return 1;
        }
    }
    return need;
}

static int u8_prev(const char *s, int pos) {
    if (pos <= 0) {
        return 0;
    }
    int p = pos - 1;
    while (p > 0 && ((uint8_t)s[p] & 0xC0) == 0x80) {
        p--;
    }
    return p;
}

/* UI 表示用の保護判定。最終判定はシェル側の
 * ファイル syscall が行う (同じ一覧)。 */
static int name_protected(const char *name) {
    static const char *const names[] = {
        ".account", "settings.txt", "allowlist.txt",
        "audit.log", "remote.conf", "remote.lock",
        "mail.conf", "bio.db", "pqkem.key", "pqsign.key",
        "security.baseline", "fw.txt",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]);
         i++) {
        if (str_eq(name, names[i])) {
            return 1;
        }
    }
    size_t n = g_strlen(name);
    if (n >= 4 && str_eq(name + n - 4, ".key")) {
        return 1;
    }
    return 0;
}

/* diffcore と同じ数え方の行数。 */
static int count_lines(const char *s, int len) {
    if (len <= 0) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < len; i++) {
        if (s[i] == '\n') {
            n++;
        }
    }
    if (s[len - 1] != '\n') {
        n++;
    }
    return n;
}

static int line_start_of(const side_t *sd, int pos) {
    while (pos > 0 && sd->buf[pos - 1] != '\n') {
        pos--;
    }
    return pos;
}

static int line_end_of(const side_t *sd, int pos) {
    while (pos < sd->len && sd->buf[pos] != '\n') {
        pos++;
    }
    return pos;
}

/* ---- 差分の再計算と表示行の構築 ---- */

static int diff_total_units(void) {
    return view_mode == VIEW_SIDE ? row_count
                                  : doc.op_count;
}

static void clamp_diff_pos(void) {
    int total = diff_total_units();
    if (diff_sel >= total) {
        diff_sel = total > 0 ? total - 1 : 0;
    }
    if (diff_sel < 0) {
        diff_sel = 0;
    }
    if (diff_scroll > diff_sel) {
        diff_scroll = diff_sel;
    }
    if (diff_scroll < 0) {
        diff_scroll = 0;
    }
}

static void build_rows(void) {
    row_count = 0;
    changed_pairs = 0;
    int i = 0;
    while (i < doc.op_count) {
        if (doc.ops[i].kind == DIFF_OP_EQUAL) {
            rows[row_count].a = doc.ops[i].a;
            rows[row_count].b = doc.ops[i].b;
            rows[row_count].op = (int16_t)i;
            rows[row_count].kind = ROW_EQUAL;
            row_count++;
            i++;
            continue;
        }
        /* 差分の塊: 削除と追加を集め、組になる分を
         * 変更行にし、余りを削除・追加の行にする。 */
        int start = i;
        /* スタックは 16KB しかないため静的領域に置く。 */
        static int16_t dels[DIFF_MAX_LINES];
        static int16_t inss[DIFF_MAX_LINES];
        int nd = 0;
        int ni = 0;
        while (i < doc.op_count &&
               doc.ops[i].kind != DIFF_OP_EQUAL) {
            if (doc.ops[i].kind == DIFF_OP_DELETE) {
                dels[nd++] = doc.ops[i].a;
            } else {
                inss[ni++] = doc.ops[i].b;
            }
            i++;
        }
        int pairs = nd < ni ? nd : ni;
        for (int k = 0; k < pairs; k++) {
            rows[row_count].a = (int16_t)dels[k];
            rows[row_count].b = (int16_t)inss[k];
            rows[row_count].op = (int16_t)start;
            rows[row_count].kind = ROW_CHANGE;
            row_count++;
            changed_pairs++;
        }
        for (int k = pairs; k < nd; k++) {
            rows[row_count].a = (int16_t)dels[k];
            rows[row_count].b = -1;
            rows[row_count].op = (int16_t)start;
            rows[row_count].kind = ROW_DELETE;
            row_count++;
        }
        for (int k = pairs; k < ni; k++) {
            rows[row_count].a = -1;
            rows[row_count].b = (int16_t)inss[k];
            rows[row_count].op = (int16_t)start;
            rows[row_count].kind = ROW_INSERT;
            row_count++;
        }
    }
    /* 塊の先頭位置 (ジャンプ用)。 */
    int h = 0;
    for (int r = 0; r < row_count; r++) {
        if (rows[r].kind != ROW_EQUAL &&
            (r == 0 || rows[r - 1].kind == ROW_EQUAL)) {
            if (h < DIFF_MAX_LINES) {
                side_hunks[h] = (int16_t)r;
            }
            h++;
        }
    }
    h = 0;
    for (int r = 0; r < doc.op_count; r++) {
        if (doc.ops[r].kind != DIFF_OP_EQUAL &&
            (r == 0 ||
             doc.ops[r - 1].kind == DIFF_OP_EQUAL)) {
            if (h < DIFF_MAX_LINES) {
                uni_hunks[h] = (int16_t)r;
            }
            h++;
        }
    }
}

static void recompute(void) {
    int rc = diff_compute(
        &doc, sides[0].buf, (size_t)sides[0].len,
        sides[1].buf, (size_t)sides[1].len,
        ignore_ws ? DIFF_OPT_IGNORE_WS : 0);
    diff_error = rc != DIFF_OK;
    if (diff_error) {
        row_count = 0;
        changed_pairs = 0;
        set_status("Too many lines (max 2048 per side)",
                   "行数が上限を超えています "
                   "(1 側 2048 行まで)");
        gui_log("diffview: diff refused (too many lines)");
        return;
    }
    build_rows();
    clamp_diff_pos();
    if (doc.added_count != logged_added ||
        doc.deleted_count != logged_deleted ||
        changed_pairs != logged_changed ||
        doc.hunk_count != logged_hunks) {
        logged_added = doc.added_count;
        logged_deleted = doc.deleted_count;
        logged_changed = changed_pairs;
        logged_hunks = doc.hunk_count;
        char line[128];
        line[0] = '\0';
        append_str(line, sizeof(line), "diffview: diff added=");
        append_num(line, sizeof(line), doc.added_count);
        append_str(line, sizeof(line), " deleted=");
        append_num(line, sizeof(line), doc.deleted_count);
        append_str(line, sizeof(line), " changed=");
        append_num(line, sizeof(line), changed_pairs);
        append_str(line, sizeof(line), " hunks=");
        append_num(line, sizeof(line), doc.hunk_count);
        gui_log(line);
    }
}

static void set_side_text(int side, const char *name,
                          const char *text, int len) {
    side_t *sd = &sides[side];
    if (len > TEXT_CAP - 1) {
        len = TEXT_CAP - 1;
    }
    for (int i = 0; i < len; i++) {
        sd->buf[i] = text[i];
    }
    sd->len = len;
    sd->buf[len] = '\0';
    sd->cursor = 0;
    sd->scroll = 0;
    sd->hscroll = 0;
    copy_str(sd->name, NAME_CAP, name);
}

static void load_sample(void) {
    static const char left[] =
        "PrismOS release notes\n"
        "Version 27H1\n"
        "Features:\n"
        "- Desktop\n"
        "- Files\n"
        "- Old editor\n"
        "End of notes\n";
    static const char right[] =
        "PrismOS release notes\n"
        "Version 27H2\n"
        "Features:\n"
        "- Desktop\n"
        "- Files\n"
        "- Diff viewer\n"
        "- Hex editor\n"
        "End of notes\n";
    set_side_text(0, "sample-left", left,
                  (int)g_strlen(left));
    set_side_text(1, "sample-right", right,
                  (int)g_strlen(right));
    diff_sel = 0;
    diff_scroll = 0;
    diff_hscroll = 0;
    recompute();
    gui_log("diffview: sample");
    set_status("Sample shown (Tab = edit left/right, "
               "Alt+L/R = open files)",
               "サンプル表示中 (Tab = 左右を編集、"
               "Alt+L/R = ファイルを開く)");
}

/* ---- 編集 ---- */

/* 挿入後の行数 (上限判定用)。 */
static int lines_after_insert(const side_t *sd,
                              const char *s, int n) {
    int newlines = 0;
    for (int i = 0; i < sd->len; i++) {
        if (sd->buf[i] == '\n') {
            newlines++;
        }
    }
    for (int i = 0; i < n; i++) {
        if (s[i] == '\n') {
            newlines++;
        }
    }
    int new_len = sd->len + n;
    if (new_len <= 0) {
        return 0;
    }
    char last;
    if (sd->cursor + n < new_len) {
        last = sd->buf[sd->len - 1];
    } else if (n > 0) {
        last = s[n - 1];
    } else {
        last = sd->buf[sd->len - 1];
    }
    return newlines + (last != '\n' ? 1 : 0);
}

/* カーソル位置へ挿入する。入らない分は理由を出して
 * 拒否する (貼り付け等では入る分だけ入れる)。 */
static void insert_bytes(int side, const char *s, int n,
                         int partial_ok) {
    side_t *sd = &sides[side];
    if (sd->cursor > sd->len) {
        sd->cursor = sd->len;
    }
    int cut_note = 0;
    if (sd->len + n > TEXT_CAP - 1) {
        if (!partial_ok) {
            set_status("Text is full (max 32767 bytes "
                       "per side)",
                       "入力が上限です "
                       "(1 側 32767 バイトまで)");
            gui_log("diffview: insert refused (too large)");
            return;
        }
        int room = TEXT_CAP - 1 - sd->len;
        if (room <= 0) {
            set_status("Text is full (max 32767 bytes "
                       "per side)",
                       "入力が上限です "
                       "(1 側 32767 バイトまで)");
            return;
        }
        int cut = 0;
        while (cut < room && cut < n) {
            int step = u8_step(s + cut, n - cut);
            if (cut + step > room) {
                break;
            }
            cut += step;
        }
        n = cut;
        cut_note = 1;
        if (n == 0) {
            set_status("Text is full (max 32767 bytes "
                       "per side)",
                       "入力が上限です "
                       "(1 側 32767 バイトまで)");
            return;
        }
    }
    while (lines_after_insert(sd, s, n) > DIFF_MAX_LINES) {
        if (!partial_ok) {
            set_status("Too many lines (max 2048 per side)",
                       "行数が上限です "
                       "(1 側 2048 行まで)");
            gui_log("diffview: insert refused "
                    "(too many lines)");
            return;
        }
        /* 挿入分の最後の行を落として収める。 */
        int cut = n;
        while (cut > 0 && s[cut - 1] != '\n') {
            cut--;
        }
        if (cut == 0) {
            set_status("Too many lines (max 2048 per side)",
                       "行数が上限です "
                       "(1 側 2048 行まで)");
            return;
        }
        n = cut - 1;
        cut_note = 1;
        if (n == 0) {
            set_status("Too many lines (max 2048 per side)",
                       "行数が上限です "
                       "(1 側 2048 行まで)");
            return;
        }
    }
    for (int i = sd->len; i >= sd->cursor; i--) {
        sd->buf[i + n] = sd->buf[i];
    }
    for (int i = 0; i < n; i++) {
        sd->buf[sd->cursor + i] = s[i];
    }
    sd->len += n;
    sd->cursor += n;
    sd->buf[sd->len] = '\0';
    if (cut_note) {
        set_status("Pasted text was cut at the limit",
                   "貼り付けが上限で切れました");
        gui_log("diffview: paste cut at limit");
    }
    recompute();
}

static void insert_str(int side, const char *s,
                       int partial_ok) {
    insert_bytes(side, s, (int)g_strlen(s), partial_ok);
}

static void backspace_side(int side) {
    side_t *sd = &sides[side];
    if (sd->cursor <= 0) {
        return;
    }
    int prev = u8_prev(sd->buf, sd->cursor);
    int n = sd->cursor - prev;
    for (int i = prev; i + n <= sd->len; i++) {
        sd->buf[i] = sd->buf[i + n];
    }
    sd->len -= n;
    sd->cursor = prev;
    sd->buf[sd->len] = '\0';
    recompute();
}

static void delete_forward_side(int side) {
    side_t *sd = &sides[side];
    if (sd->cursor >= sd->len) {
        return;
    }
    int n = u8_step(sd->buf + sd->cursor,
                    sd->len - sd->cursor);
    for (int i = sd->cursor; i + n <= sd->len; i++) {
        sd->buf[i] = sd->buf[i + n];
    }
    sd->len -= n;
    sd->buf[sd->len] = '\0';
    recompute();
}

static void move_vertical(int side, int dir) {
    side_t *sd = &sides[side];
    int ls = line_start_of(sd, sd->cursor);
    int col = sd->cursor - ls;
    if (dir < 0) {
        if (ls == 0) {
            return;
        }
        int prev_end = ls - 1;
        int prev_start = line_start_of(sd, prev_end);
        int target = prev_start + col;
        if (target > prev_end) {
            target = prev_end;
        }
        sd->cursor = target;
    } else {
        int le = line_end_of(sd, sd->cursor);
        if (le >= sd->len) {
            return;
        }
        int next_start = le + 1;
        int next_end = line_end_of(sd, next_start);
        int target = next_start + col;
        if (target > next_end) {
            target = next_end;
        }
        sd->cursor = target;
    }
    while (sd->cursor > 0 && sd->cursor < sd->len &&
           ((uint8_t)sd->buf[sd->cursor] & 0xC0) == 0x80) {
        sd->cursor--;
    }
}

/* ---- コピー / 貼り付け ---- */

static void copy_text_truncated(const char *s, int n,
                                const char *what) {
    int truncated = 0;
    if (n > GUI_TEXTCLIP_MAX) {
        n = GUI_TEXTCLIP_MAX;
        truncated = 1;
    }
    if (gui_textclip_set(s, (size_t)n, 0) != 0) {
        set_status("Copy failed", "コピーに失敗しました");
        return;
    }
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "diffview: copied ");
    append_str(line, sizeof(line), what);
    append_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), n);
    gui_log(line);
    if (truncated) {
        set_status("Copied (cut at clipboard limit)",
                   "コピーしました "
                   "(クリップボード上限で切断)");
    } else {
        set_status("Copied", "コピーしました");
    }
}

static void copy_unified_diff(void) {
    static char out[GUI_TEXTCLIP_MAX + 64];
    int p = 0;
    int truncated = 0;
    /* 見出し + 各行。入る分だけ積む。 */
    const char *heads[2];
    heads[0] = sides[0].name;
    heads[1] = sides[1].name;
    for (int h = 0; h < 2; h++) {
        const char *mark = h == 0 ? "--- " : "+++ ";
        for (int i = 0; mark[i] != '\0'; i++) {
            if (p < GUI_TEXTCLIP_MAX) {
                out[p++] = mark[i];
            }
        }
        for (int i = 0; heads[h][i] != '\0'; i++) {
            if (p < GUI_TEXTCLIP_MAX) {
                out[p++] = heads[h][i];
            }
        }
        if (p < GUI_TEXTCLIP_MAX) {
            out[p++] = '\n';
        }
    }
    for (int i = 0; i < doc.op_count; i++) {
        diff_op op = doc.ops[i];
        char sign = op.kind == DIFF_OP_EQUAL
                        ? ' '
                        : op.kind == DIFF_OP_DELETE ? '-'
                                                    : '+';
        uint32_t llen = 0;
        const char *text = op.kind == DIFF_OP_INSERT
                               ? diff_line_text(&doc, 1,
                                                op.b, &llen)
                               : diff_line_text(&doc, 0,
                                                op.a, &llen);
        int need = 2 + (int)llen + 1;
        if (p + need > GUI_TEXTCLIP_MAX) {
            truncated = 1;
            break;
        }
        out[p++] = sign;
        out[p++] = ' ';
        for (uint32_t k = 0; k < llen; k++) {
            out[p++] = text[k];
        }
        out[p++] = '\n';
    }
    out[p] = '\0';
    if (gui_textclip_set(out, (size_t)p, 0) != 0) {
        set_status("Copy failed", "コピーに失敗しました");
        return;
    }
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line),
               "diffview: copied diff bytes=");
    append_num(line, sizeof(line), p);
    gui_log(line);
    if (truncated) {
        set_status("Copied diff (cut at clipboard limit)",
                   "差分をコピーしました "
                   "(クリップボード上限で切断)");
    } else {
        set_status("Copied diff as text",
                   "差分をテキストとしてコピーしました");
    }
}

static void paste_into_side(int side) {
    long n = gui_textclip_get(clip_buf, sizeof(clip_buf));
    if (n <= 0) {
        set_status("Clipboard is empty",
                   "クリップボードが空です");
        return;
    }
    clip_buf[n] = '\0';
    /* 改行コードをそろえる (\r\n と \r を \n へ)。 */
    static char clean[GUI_TEXTCLIP_MAX + 1];
    int w = 0;
    for (long i = 0; i < n; i++) {
        if (clip_buf[i] == '\r') {
            clean[w++] = '\n';
            if (i + 1 < n && clip_buf[i + 1] == '\n') {
                i++;
            }
        } else if (clip_buf[i] != '\0') {
            clean[w++] = clip_buf[i];
        }
    }
    clean[w] = '\0';
    insert_bytes(side, clean, w, 1);
    gui_log(side == 0 ? "diffview: pasted left"
                      : "diffview: pasted right");
}

/* ---- ファイル選択 ---- */

static void refresh_files(void) {
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_GET_STATE;
    int count = 0;
    if (gui_files(&io) == 0) {
        count = (int)io.count;
    }
    if (count > MAX_ENT) {
        count = MAX_ENT;
    }
    ent_count = 0;
    for (int i = 0; i < count; i++) {
        gui_files_io e;
        g_memset(&e, 0, sizeof(e));
        e.op = GUI_FILES_GET_ENTRY;
        e.index = (uint32_t)i;
        if (gui_files(&e) != 0 || e.result != 0) {
            continue;
        }
        e.name[sizeof(e.name) - 1] = '\0';
        copy_str(ent_name[ent_count], NAME_CAP, e.name);
        ent_size[ent_count] =
            e.size > 0xFFFFFFFFu ? 0xFFFFFFFFu
                                 : (uint32_t)e.size;
        ent_count++;
    }
    for (int i = 1; i < ent_count; i++) {
        char nm[NAME_CAP];
        copy_str(nm, sizeof(nm), ent_name[i]);
        uint32_t sz = ent_size[i];
        int j = i - 1;
        while (j >= 0) {
            int k = 0;
            while (ent_name[j][k] != '\0' &&
                   ent_name[j][k] == nm[k]) {
                k++;
            }
            if ((uint8_t)ent_name[j][k] <= (uint8_t)nm[k]) {
                break;
            }
            copy_str(ent_name[j + 1], NAME_CAP, ent_name[j]);
            ent_size[j + 1] = ent_size[j];
            j--;
        }
        copy_str(ent_name[j + 1], NAME_CAP, nm);
        ent_size[j + 1] = sz;
    }
    if (pick_sel >= ent_count) {
        pick_sel = ent_count > 0 ? ent_count - 1 : 0;
    }
    char line[64];
    line[0] = '\0';
    append_str(line, sizeof(line), "diffview: listed ");
    append_num(line, sizeof(line), ent_count);
    gui_log(line);
}

static int pick_visible_count(void) {
    int n = 0;
    for (int i = 0; i < ent_count; i++) {
        if (contains_ci(ent_name[i], pick_filter)) {
            n++;
        }
    }
    return n;
}

static int pick_ent_at(int k) {
    int seen = 0;
    for (int i = 0; i < ent_count; i++) {
        if (!contains_ci(ent_name[i], pick_filter)) {
            continue;
        }
        if (seen == k) {
            return i;
        }
        seen++;
    }
    return -1;
}

static void open_picker(int side) {
    picker_side = side;
    picker_open = 1;
    filter_editing = 0;
    pick_filter[0] = '\0';
    pick_sel = 0;
    pick_scroll = 0;
    refresh_files();
    set_status(side == 0 ? "Choose a file for the left side"
                         : "Choose a file for the right side",
               side == 0 ? "左側へ開くファイルを選んで"
                           "ください"
                         : "右側へ開くファイルを選んで"
                           "ください");
}

static void open_selected_file(void) {
    int ei = pick_ent_at(pick_sel);
    if (ei < 0) {
        return;
    }
    const char *name = ent_name[ei];
    if (name_protected(name)) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("diffview: protected file refused");
        return;
    }
    if (ent_size[ei] > (uint32_t)(TEXT_CAP - 1)) {
        set_status("File is over the 32767-byte limit; "
                   "not opened",
                   "上限 32767 バイトを超えるため"
                   "開きませんでした");
        gui_log("diffview: open refused (too large)");
        return;
    }
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)read_buf;
    io.cap = TEXT_CAP - 1;
    copy_str(io.name, sizeof(io.name), name);
    int rc = gui_files(&io);
    if (rc == -13) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("diffview: protected file refused");
        return;
    }
    if (rc != 0 || io.result != 0) {
        set_status("Could not read the file",
                   "ファイルを読み取れませんでした");
        gui_log("diffview: read failed");
        return;
    }
    if (io.total > (uint64_t)(TEXT_CAP - 1)) {
        set_status("File is over the 32767-byte limit; "
                   "not opened",
                   "上限 32767 バイトを超えるため"
                   "開きませんでした");
        gui_log("diffview: open refused (too large)");
        return;
    }
    int len = (int)io.len;
    for (int i = 0; i < len; i++) {
        if (read_buf[i] == '\0') {
            set_status("File contains NUL bytes; "
                       "not text, not opened",
                       "NUL バイトを含むためテキスト"
                       "として開けません");
            gui_log("diffview: open refused (binary)");
            return;
        }
    }
    if (count_lines(read_buf, len) > DIFF_MAX_LINES) {
        set_status("File has over 2048 lines; not opened",
                   "2048 行を超えるため"
                   "開きませんでした");
        gui_log("diffview: open refused (too many lines)");
        return;
    }
    set_side_text(picker_side, name, read_buf, len);
    picker_open = 0;
    focus_pane = picker_side;
    diff_sel = 0;
    diff_scroll = 0;
    recompute();
    char line[192];
    line[0] = '\0';
    append_str(line, sizeof(line),
               picker_side == 0 ? "diffview: opened left "
                                : "diffview: opened right ");
    append_str(line, sizeof(line), name);
    append_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), len);
    append_str(line, sizeof(line), " lines=");
    append_num(line, sizeof(line),
               count_lines(read_buf, len));
    gui_log(line);
    status[0] = '\0';
    append_str(status, sizeof(status),
               picker_side == 0
                   ? L("Opened into the left side: ",
                       "左側へ開きました: ")
                   : L("Opened into the right side: ",
                       "右側へ開きました: "));
    append_str(status, sizeof(status), name);
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

static int ime_wanted(void) {
    if (picker_open) {
        return filter_editing;
    }
    return focus_pane == FOCUS_LEFT ||
           focus_pane == FOCUS_RIGHT;
}

static void ime_commit_text(const char *s) {
    if (picker_open) {
        append_str(pick_filter, sizeof(pick_filter), s);
        pick_sel = 0;
        pick_scroll = 0;
    } else if (focus_pane == FOCUS_LEFT ||
               focus_pane == FOCUS_RIGHT) {
        insert_str(focus_pane, s, 1);
    }
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0' && ime_wanted()) {
        ime_commit_text(ime.commit);
    }
    return ime.consumed != 0;
}

static int ime_try_feed(int c) {
    if (!ime.on || !ime_wanted()) {
        return 0;
    }
    if (ime.active || (c >= 32 && c <= 126) || c == '\b' ||
        c == 0x7F) {
        return ime_feed_key(c);
    }
    return 0;
}

/* ---- 表示切替・ジャンプ・入れ替え ---- */

static void set_view(int v) {
    if (view_mode == v) {
        return;
    }
    /* 選択位置を操作番号で対応付けて保つ。 */
    int op = 0;
    if (view_mode == VIEW_SIDE) {
        if (diff_sel >= 0 && diff_sel < row_count) {
            op = rows[diff_sel].op;
        }
    } else {
        op = diff_sel;
    }
    view_mode = v;
    if (v == VIEW_UNIFIED) {
        diff_sel = op;
    } else {
        diff_sel = 0;
        for (int r = 0; r < row_count; r++) {
            if (rows[r].op <= op) {
                diff_sel = r;
            }
        }
    }
    diff_scroll = diff_sel;
    clamp_diff_pos();
    gui_log(v == VIEW_UNIFIED ? "diffview: view unified"
                              : "diffview: view side");
    set_status(v == VIEW_UNIFIED
                   ? "Unified view (Alt+V = side by side)"
                   : "Side-by-side view (Alt+V = unified)",
               v == VIEW_UNIFIED
                   ? "統合表示 (Alt+V = 左右表示)"
                   : "左右表示 (Alt+V = 統合表示)");
}

static void jump_diff(int dir) {
    int hunks = doc.hunk_count;
    if (hunks <= 0) {
        set_status("No differences to jump to",
                   "差分がありません");
        gui_log("diffview: jump none");
        return;
    }
    const int16_t *starts =
        view_mode == VIEW_SIDE ? side_hunks : uni_hunks;
    int chosen = -1;
    if (dir > 0) {
        for (int h = 0; h < hunks; h++) {
            if (starts[h] > diff_sel) {
                chosen = h;
                break;
            }
        }
        if (chosen < 0) {
            chosen = 0;
        }
    } else {
        for (int h = hunks - 1; h >= 0; h--) {
            if (starts[h] < diff_sel) {
                chosen = h;
                break;
            }
        }
        if (chosen < 0) {
            chosen = hunks - 1;
        }
    }
    diff_sel = starts[chosen];
    diff_scroll = diff_sel > 2 ? diff_sel - 2 : 0;
    focus_pane = FOCUS_DIFF;
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "diffview: jump hunk ");
    append_num(line, sizeof(line), chosen + 1);
    append_str(line, sizeof(line), "/");
    append_num(line, sizeof(line), hunks);
    append_str(line, sizeof(line), " row ");
    append_num(line, sizeof(line), diff_sel);
    gui_log(line);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Difference ", "差分 "));
    append_num(status, sizeof(status), chosen + 1);
    append_str(status, sizeof(status), " / ");
    append_num(status, sizeof(status), hunks);
}

static void swap_sides(void) {
    /* read_buf を退避に使う (左右の本文を入れ替え)。 */
    int len0 = sides[0].len;
    for (int i = 0; i < len0; i++) {
        read_buf[i] = sides[0].buf[i];
    }
    char name0[NAME_CAP];
    copy_str(name0, NAME_CAP, sides[0].name);
    int cursor0 = sides[0].cursor;
    int scroll0 = sides[0].scroll;
    int hscroll0 = sides[0].hscroll;
    set_side_text(0, sides[1].name, sides[1].buf,
                  sides[1].len);
    sides[0].cursor = sides[1].cursor;
    sides[0].scroll = sides[1].scroll;
    sides[0].hscroll = sides[1].hscroll;
    set_side_text(1, name0, read_buf, len0);
    sides[1].cursor = cursor0;
    sides[1].scroll = scroll0;
    sides[1].hscroll = hscroll0;
    recompute();
    gui_log("diffview: swapped");
    set_status("Left and right swapped",
               "左右を入れ替えました");
}

/* ---- 描画 ---- */

static int char_width(const char *s, int step, int px) {
    if (step == 1 && s[0] == '\t') {
        return (int)gui_text_aa_w("    ", (uint32_t)px);
    }
    char tmp[8];
    int n = step < 7 ? step : 7;
    for (int i = 0; i < n; i++) {
        tmp[i] = s[i];
    }
    tmp[n] = '\0';
    if (step == 1 && (uint8_t)s[0] < 0x20) {
        return (int)gui_text_aa_w(".", (uint32_t)px);
    }
    int w = (int)gui_text_aa_w(tmp, (uint32_t)px);
    return w > 0 ? w : px / 2;
}

static int width_until(const char *buf, int start, int end,
                       int px) {
    int x = 0;
    int p = start;
    while (p < end) {
        int step = u8_step(buf + p, end - p);
        x += char_width(buf + p, step, px);
        p += step;
    }
    return x;
}

static void draw_box(int x, int y, int w, int h,
                     int focused) {
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                   (uint32_t)h, 4, g_theme.card);
    gui_stroke_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                     (uint32_t)h, 4,
                     focused ? g_theme.accent
                             : g_theme.border);
}

static void draw_button(int idx, int x, int y,
                        const char *label, int on) {
    int ch = (int)g_theme.cell_h;
    uint32_t bw = gui_text_aa_w(label, g_theme.aa_body_px) +
                  18;
    geo_btn_x[idx] = x;
    geo_btn_w[idx] = (int)bw;
    uint32_t face = on ? g_theme.accent : g_theme.card;
    if (!on && !picker_open && gui_hover(x, y, (int)bw,
                                         ch + 4)) {
        face = g_theme.hover;
    }
    gui_fill_round((uint32_t)x, (uint32_t)y, bw,
                   (uint32_t)(ch + 4), 6, face);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2),
                   label, on ? 0xFFFFFF : g_theme.text,
                   (int32_t)face);
}

/* 1 行分のテキスト。hl 範囲 [hl0, hl1) は濃い背景で
 * 示す (変更行の変わった部分)。cursor_at の位置の
 * x を返す (無ければ -1)。 */
static int draw_text_span(int x0, int y, int width,
                          const char *buf, int start,
                          int end, int hscroll,
                          uint32_t fg, int hl0, int hl1,
                          uint32_t hl_bg, int cursor_at) {
    int px = (int)g_theme.aa_body_px;
    int ch = (int)g_theme.cell_h;
    int x = x0 - hscroll;
    int cursor_x = -1;
    int p = start;
    while (p < end) {
        int step = u8_step(buf + p, end - p);
        int w = char_width(buf + p, step, px);
        if (p == cursor_at) {
            cursor_x = x;
        }
        if (x + w > x0 && x < x0 + width) {
            int in_hl = hl0 >= 0 && p >= hl0 && p < hl1;
            int32_t bg = -1;
            if (in_hl) {
                int hx = x < x0 ? x0 : x;
                int hw = x + w - hx;
                if (hx + hw > x0 + width) {
                    hw = x0 + width - hx;
                }
                if (hw > 0) {
                    gui_fill((uint32_t)hx, (uint32_t)y,
                             (uint32_t)hw, (uint32_t)ch,
                             hl_bg);
                }
                bg = (int32_t)hl_bg;
            }
            char tmp[8];
            int n = step < 7 ? step : 7;
            for (int i = 0; i < n; i++) {
                tmp[i] = buf[p + i];
            }
            tmp[n] = '\0';
            if (step == 1 && buf[p] == '\t') {
                /* 空白として描かない。 */
            } else if (step == 1 &&
                       (uint8_t)buf[p] < 0x20) {
                gui_text_small((uint32_t)x, (uint32_t)y,
                               ".", g_theme.dim, bg);
            } else {
                gui_text_small((uint32_t)x, (uint32_t)y,
                               tmp, fg, bg);
            }
        }
        x += w;
        p += step;
    }
    if (cursor_at == end) {
        cursor_x = x;
    }
    return cursor_x;
}

static void draw_edit_pane(int side, int x, int y, int w,
                           int h) {
    side_t *sd = &sides[side];
    int ch = (int)g_theme.cell_h;
    int px = (int)g_theme.aa_body_px;
    int focused = focus_pane == side && !picker_open;
    draw_box(x, y, w, h, focused);
    int lines_vis = (h - 8) / ch;
    if (lines_vis < 1) {
        lines_vis = 1;
    }
    geo_edit_vis = lines_vis;
    int cursor_line = 0;
    for (int p = 0; p < sd->cursor && p < sd->len; p++) {
        if (sd->buf[p] == '\n') {
            cursor_line++;
        }
    }
    if (focused) {
        if (cursor_line < sd->scroll) {
            sd->scroll = cursor_line;
        }
        if (cursor_line >= sd->scroll + lines_vis) {
            sd->scroll = cursor_line - lines_vis + 1;
        }
        int ls = line_start_of(sd, sd->cursor);
        int cur_w = width_until(sd->buf, ls, sd->cursor, px);
        int inner_w = w - GUTTER_W - 12;
        if (cur_w - sd->hscroll > inner_w - 4) {
            sd->hscroll = cur_w - inner_w + 4;
        }
        if (cur_w - sd->hscroll < 0) {
            sd->hscroll = cur_w;
        }
        if (sd->hscroll < 0) {
            sd->hscroll = 0;
        }
    }
    int pos = 0;
    int line = 0;
    while (line < sd->scroll && pos < sd->len) {
        if (sd->buf[pos] == '\n') {
            line++;
        }
        pos++;
    }
    for (int row = 0; row < lines_vis; row++) {
        int le = pos;
        while (le < sd->len && sd->buf[le] != '\n') {
            le++;
        }
        int ty = y + 4 + row * ch;
        char num[12];
        num[0] = '\0';
        append_num(num, sizeof(num), line + 1);
        uint32_t nw =
            gui_text_aa_w(num, g_theme.aa_body_px);
        gui_text_small(
            (uint32_t)(x + GUTTER_W - 6 - (int)nw),
            (uint32_t)ty, num, g_theme.dim, -1);
        int cursor_x = draw_text_span(
            x + GUTTER_W, ty, w - GUTTER_W - 8, sd->buf,
            pos, le, sd->hscroll, g_theme.text, -1, -1, 0,
            focused && sd->cursor >= pos &&
                    sd->cursor <= le
                ? sd->cursor
                : -1);
        if (focused && cursor_x >= x + GUTTER_W &&
            cursor_x < x + w - 4 && sd->cursor >= pos &&
            sd->cursor <= le) {
            gui_fill((uint32_t)cursor_x, (uint32_t)ty, 2,
                     (uint32_t)ch, g_theme.accent);
        }
        if (le >= sd->len) {
            break;
        }
        pos = le + 1;
        line++;
    }
}

/* 変更行の組で、変わった部分の範囲を求める (共通の
 * 接頭辞・接尾辞を除く)。UTF-8 の途中では切らない。 */
static void change_hl_range(const char *a, int alen,
                            const char *b, int blen,
                            int *a0, int *a1, int *b0,
                            int *b1) {
    int pre = 0;
    int max_pre = alen < blen ? alen : blen;
    while (pre < max_pre && a[pre] == b[pre]) {
        pre++;
    }
    while (pre > 0 &&
           (((uint8_t)a[pre] & 0xC0) == 0x80 ||
            ((uint8_t)b[pre] & 0xC0) == 0x80)) {
        pre--;
    }
    int suf = 0;
    while (suf < alen - pre && suf < blen - pre &&
           a[alen - 1 - suf] == b[blen - 1 - suf]) {
        suf++;
    }
    while (suf > 0 &&
           (((uint8_t)a[alen - suf] & 0xC0) == 0x80 ||
            ((uint8_t)b[blen - suf] & 0xC0) == 0x80)) {
        suf--;
    }
    *a0 = pre;
    *a1 = alen - suf;
    *b0 = pre;
    *b1 = blen - suf;
}

/* 差分 1 行の片側 (符号 + 行番号 + 本文)。 */
static void draw_diff_cell(int x, int y, int w, int side,
                           int index, char sign,
                           uint32_t sign_fg, uint32_t fg,
                           int hl0, int hl1,
                           uint32_t hl_bg) {
    if (index < 0) {
        return;
    }
    uint32_t llen = 0;
    const char *text =
        diff_line_text(&doc, side, index, &llen);
    if (text == NULL) {
        return;
    }
    char gutter[16];
    gutter[0] = sign;
    gutter[1] = '\0';
    append_str(gutter, sizeof(gutter), " ");
    append_num(gutter, sizeof(gutter), index + 1);
    gui_text_small((uint32_t)(x + 4), (uint32_t)y, gutter,
                   sign_fg, -1);
    draw_text_span(x + DIFF_GUTTER_W, y,
                   w - DIFF_GUTTER_W - 6, text, 0,
                   (int)llen, diff_hscroll, fg,
                   hl0 >= 0 ? hl0 : -1, hl1, hl_bg, -1);
}

static void draw_diff_pane(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    int focused = focus_pane == FOCUS_DIFF && !picker_open;
    draw_box(x, y, w, h, focused);
    int lines_vis = (h - 8) / ch;
    if (lines_vis < 1) {
        lines_vis = 1;
    }
    geo_diff_vis = lines_vis;
    int total = diff_total_units();
    if (diff_error) {
        gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 6),
                       L("Too many lines to compare "
                         "(max 2048 per side)",
                         "行数が多すぎて比べられません "
                         "(1 側 2048 行まで)"),
                       COL_DEL_FG, -1);
        return;
    }
    if (total == 0) {
        gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 6),
                       L("Both sides are empty",
                         "左右とも空です"),
                       g_theme.dim, -1);
        return;
    }
    if (diff_sel < diff_scroll) {
        diff_scroll = diff_sel;
    }
    if (diff_sel >= diff_scroll + lines_vis) {
        diff_scroll = diff_sel - lines_vis + 1;
    }
    if (diff_scroll > total - lines_vis) {
        diff_scroll = total - lines_vis;
    }
    if (diff_scroll < 0) {
        diff_scroll = 0;
    }
    int col_w = (w - 8) / 2;
    if (view_mode == VIEW_SIDE) {
        /* 中央の区切り (左右の行がそろう)。 */
        gui_fill((uint32_t)(x + 4 + col_w), (uint32_t)(y + 4),
                 1, (uint32_t)(h - 8), g_theme.border);
    }
    for (int row = 0; row < lines_vis; row++) {
        int idx = diff_scroll + row;
        if (idx >= total) {
            break;
        }
        int ry = y + 4 + row * ch;
        if (view_mode == VIEW_SIDE) {
            row_t *r = &rows[idx];
            uint32_t bg = 0;
            int has_bg = 1;
            if (r->kind == ROW_INSERT) {
                bg = COL_ADD_BG;
            } else if (r->kind == ROW_DELETE) {
                bg = COL_DEL_BG;
            } else if (r->kind == ROW_CHANGE) {
                bg = COL_CHG_BG;
            } else {
                has_bg = 0;
            }
            if (has_bg) {
                gui_fill((uint32_t)(x + 4), (uint32_t)ry,
                         (uint32_t)(w - 8), (uint32_t)ch,
                         bg);
            }
            if (idx == diff_sel) {
                gui_fill((uint32_t)(x + 4), (uint32_t)ry, 3,
                         (uint32_t)ch, g_theme.accent);
                if (!has_bg) {
                    gui_fill((uint32_t)(x + 7),
                             (uint32_t)ry,
                             (uint32_t)(w - 11),
                             (uint32_t)ch, g_theme.hover);
                }
            }
            uint32_t fg = has_bg ? COL_ON_TINT
                                 : g_theme.text;
            int a_hl0 = -1;
            int a_hl1 = -1;
            int b_hl0 = -1;
            int b_hl1 = -1;
            if (r->kind == ROW_CHANGE) {
                uint32_t alen = 0;
                uint32_t blen = 0;
                const char *at = diff_line_text(
                    &doc, 0, r->a, &alen);
                const char *bt = diff_line_text(
                    &doc, 1, r->b, &blen);
                if (at != NULL && bt != NULL) {
                    change_hl_range(at, (int)alen, bt,
                                    (int)blen, &a_hl0,
                                    &a_hl1, &b_hl0,
                                    &b_hl1);
                }
            }
            char lsign = r->kind == ROW_DELETE ||
                                 r->kind == ROW_CHANGE
                             ? '-'
                             : ' ';
            char rsign = r->kind == ROW_INSERT ||
                                 r->kind == ROW_CHANGE
                             ? '+'
                             : ' ';
            uint32_t lfg = r->kind == ROW_CHANGE
                               ? COL_CHG_FG
                               : r->kind == ROW_DELETE
                                     ? COL_DEL_FG
                                     : g_theme.dim;
            uint32_t rfg = r->kind == ROW_CHANGE
                               ? COL_CHG_FG
                               : r->kind == ROW_INSERT
                                     ? COL_ADD_FG
                                     : g_theme.dim;
            draw_diff_cell(x + 4, ry, col_w, 0, r->a,
                           lsign, lfg, fg, a_hl0, a_hl1,
                           COL_CHG_HL);
            draw_diff_cell(x + 4 + col_w, ry, col_w, 1,
                           r->b, rsign, rfg, fg, b_hl0,
                           b_hl1, COL_CHG_HL);
        } else {
            diff_op *op = &doc.ops[idx];
            uint32_t bg = 0;
            int has_bg = 1;
            char sign = ' ';
            uint32_t sign_fg = g_theme.dim;
            int side = 0;
            int index = op->a;
            if (op->kind == DIFF_OP_INSERT) {
                bg = COL_ADD_BG;
                sign = '+';
                sign_fg = COL_ADD_FG;
                side = 1;
                index = op->b;
            } else if (op->kind == DIFF_OP_DELETE) {
                bg = COL_DEL_BG;
                sign = '-';
                sign_fg = COL_DEL_FG;
            } else {
                has_bg = 0;
            }
            if (has_bg) {
                gui_fill((uint32_t)(x + 4), (uint32_t)ry,
                         (uint32_t)(w - 8), (uint32_t)ch,
                         bg);
            }
            if (idx == diff_sel) {
                gui_fill((uint32_t)(x + 4), (uint32_t)ry, 3,
                         (uint32_t)ch, g_theme.accent);
                if (!has_bg) {
                    gui_fill((uint32_t)(x + 7),
                             (uint32_t)ry,
                             (uint32_t)(w - 11),
                             (uint32_t)ch, g_theme.hover);
                }
            }
            draw_diff_cell(x + 4, ry, w - 8, side, index,
                           sign, sign_fg,
                           has_bg ? COL_ON_TINT
                                  : g_theme.text,
                           -1, -1, 0);
        }
    }
}

static void draw_picker(int w, int h) {
    int ch = (int)g_theme.cell_h;
    int pw = w - 80;
    if (pw > 660) {
        pw = 660;
    }
    int ph = h - 80;
    if (ph > 440) {
        ph = 440;
    }
    int px = (w - pw) / 2;
    int py = (h - ph) / 2;
    geo_pick_x = px;
    geo_pick_y = py;
    geo_pick_w = pw;
    geo_pick_h = ph;
    gui_fill_round((uint32_t)px, (uint32_t)py,
                   (uint32_t)pw, (uint32_t)ph, 8,
                   g_theme.window_bg);
    gui_stroke_round((uint32_t)px, (uint32_t)py,
                     (uint32_t)pw, (uint32_t)ph, 8,
                     g_theme.accent);
    gui_text_small((uint32_t)(px + 12), (uint32_t)(py + 8),
                   picker_side == 0
                       ? L("Open a file into the left side",
                           "左側へファイルを開く")
                       : L("Open a file into the right side",
                           "右側へファイルを開く"),
                   g_theme.accent, -1);
    int fy = py + 8 + ch + 4;
    char fline[FILTER_CAP + 96];
    fline[0] = '\0';
    append_str(fline, sizeof(fline),
               filter_editing
                   ? L("Filter (Enter = apply, "
                       "Ctrl+G = clear): ",
                       "絞り込み (Enter = 適用、"
                       "Ctrl+G = 解除): ")
                   : L("Filter (Ctrl+F): ",
                       "絞り込み (Ctrl+F): "));
    append_str(fline, sizeof(fline), pick_filter);
    if (filter_editing) {
        append_str(fline, sizeof(fline), "_");
    }
    gui_text_small((uint32_t)(px + 12), (uint32_t)fy, fline,
                   filter_editing ? g_theme.text
                                  : g_theme.dim,
                   -1);
    int row_y = fy + ch + 6;
    geo_pick_row_y = row_y;
    int row_h = ch + 6;
    int vis = (py + ph - 8 - (ch + 6) - row_y) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_pick_vis = vis;
    int total = pick_visible_count();
    if (pick_sel >= total) {
        pick_sel = total > 0 ? total - 1 : 0;
    }
    if (pick_sel < pick_scroll) {
        pick_scroll = pick_sel;
    }
    if (pick_sel >= pick_scroll + vis) {
        pick_scroll = pick_sel - vis + 1;
    }
    if (total == 0) {
        gui_text_small((uint32_t)(px + 12),
                       (uint32_t)row_y,
                       L("No matching files",
                         "該当ファイルがありません"),
                       g_theme.dim, -1);
    }
    for (int k = pick_scroll;
         k < total && k < pick_scroll + vis; k++) {
        int ei = pick_ent_at(k);
        if (ei < 0) {
            break;
        }
        int ry = row_y + (k - pick_scroll) * row_h;
        if (k == pick_sel) {
            gui_fill_round((uint32_t)(px + 8),
                           (uint32_t)(ry - 2),
                           (uint32_t)(pw - 16),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        int prot = name_protected(ent_name[ei]);
        gui_text_small((uint32_t)(px + 16), (uint32_t)ry,
                       ent_name[ei],
                       prot ? g_theme.dim : g_theme.text,
                       -1);
        char info[160];
        info[0] = '\0';
        append_num(info, sizeof(info), (int)ent_size[ei]);
        append_str(info, sizeof(info), " B");
        if (prot) {
            append_str(info, sizeof(info),
                       L("  (protected: cannot open)",
                         "  (保護ファイル: 開けません)"));
        } else if (ent_size[ei] >
                   (uint32_t)(TEXT_CAP - 1)) {
            append_str(info, sizeof(info),
                       L("  (over 32767 B: cannot open)",
                         "  (32767 B 超: 開けません)"));
        }
        gui_text_small((uint32_t)(px + pw / 2),
                       (uint32_t)ry, info,
                       prot ? COL_DEL_FG : g_theme.dim, -1);
    }
    gui_text_small(
        (uint32_t)(px + 12),
        (uint32_t)(py + ph - ch - 8),
        L("Enter = open, Ctrl+F = filter, r = refresh, "
          "Ctrl+G = cancel",
          "Enter = 開く、Ctrl+F = 絞り込み、"
          "r = 更新、Ctrl+G = 取消"),
        g_theme.dim, -1);
}

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active || !ime_wanted()) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    int px_body = (int)g_theme.aa_body_px;
    uint32_t w = gui_text_aa_w(ime.display,
                               (uint32_t)px_body) +
                 96;
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        uint32_t cw = gui_text_aa_w(ime.cand[i],
                                    (uint32_t)px_body) +
                      96;
        if (cw > w) {
            w = cw;
        }
    }
    uint32_t maxw = g_theme.surf_w > 24
                        ? g_theme.surf_w - 24
                        : w;
    if (w > maxw) {
        w = maxw;
    }
    int rows = 1 + (int)ime.cand_count;
    uint32_t h = (uint32_t)(rows * ch) + 8;
    int px = 8;
    int py = bottom_y - (int)h - 2;
    if (py < 0) {
        py = 0;
    }
    uint32_t panel = g_theme.title_bg;
    uint32_t acc = g_theme.accent;
    gui_fill((uint32_t)px, (uint32_t)py, w, h, panel);
    gui_fill((uint32_t)px, (uint32_t)py, w, 2, acc);
    gui_fill((uint32_t)px, (uint32_t)(py + (int)h - 2), w,
             2, acc);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime.display, 0xFFFFFF, (int32_t)panel);
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        int ry = py + 4 + (int)(i + 1) * ch;
        int chosen = (int)i == (int)ime.cand_index;
        if (chosen) {
            gui_fill((uint32_t)(px + 2), (uint32_t)ry,
                     w - 4, (uint32_t)ch, acc);
        }
        char line[96];
        line[0] = '\0';
        append_num(line, sizeof(line), (int)i + 1);
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), ime.cand[i]);
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry,
                       line,
                       chosen ? 0xFFFFFF : g_theme.text,
                       (int32_t)(chosen ? acc : panel));
    }
    ime_panel_x = px;
    ime_panel_y = py;
    ime_panel_w = (int)w;
    ime_panel_rows = rows;
}

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    int ch = (int)g_theme.cell_h;
    gui_clear(g_theme.window_bg);
    gui_text_small(8, 10, L("Diff Viewer", "差分ビューアー"),
                   g_theme.accent, -1);
    const char *labels[BTN_COUNT] = {
        L("Open left", "左を開く"),
        L("Open right", "右を開く"),
        L("Swap sides", "左右入替"),
        view_mode == VIEW_SIDE ? L("Side view", "左右表示")
                               : L("Unified", "統合表示"),
        L("Prev diff", "前の差分"),
        L("Next diff", "次の差分"),
        L("Sample", "サンプル")};
    int widths[BTN_COUNT];
    int total_w = 0;
    for (int i = 0; i < BTN_COUNT; i++) {
        widths[i] =
            (int)gui_text_aa_w(labels[i],
                               g_theme.aa_body_px) +
            18;
        total_w += widths[i] + 6;
    }
    int bx = w - 8 - total_w + 6;
    geo_btn_y = 6;
    geo_btn_h = ch + 4;
    for (int i = 0; i < BTN_COUNT; i++) {
        draw_button(i, bx, 6, labels[i],
                    i == 3 && view_mode == VIEW_UNIFIED);
        bx += widths[i] + 6;
    }
    int y = 6 + ch + 12;
    /* 件数の要約。 */
    char summary[320];
    summary[0] = '\0';
    if (diff_error) {
        append_str(summary, sizeof(summary),
                   L("Cannot compare: too many lines",
                     "比べられません: 行数が多すぎます"));
    } else if (doc.hunk_count == 0) {
        append_str(summary, sizeof(summary),
                   L("No differences", "差分はありません"));
    } else {
        append_str(summary, sizeof(summary), "+");
        append_num(summary, sizeof(summary),
                   doc.added_count);
        append_str(summary, sizeof(summary),
                   L(" added  -", " 追加  -"));
        append_num(summary, sizeof(summary),
                   doc.deleted_count);
        append_str(summary, sizeof(summary),
                   L(" deleted  ~", " 削除  ~"));
        append_num(summary, sizeof(summary), changed_pairs);
        append_str(summary, sizeof(summary),
                   L(" changed  ", " 変更  "));
        append_num(summary, sizeof(summary),
                   doc.hunk_count);
        append_str(summary, sizeof(summary),
                   L(" hunks", " 塊"));
    }
    append_str(summary, sizeof(summary), "   |   ");
    append_str(summary, sizeof(summary), L("L ", "左 "));
    append_num(summary, sizeof(summary),
               count_lines(sides[0].buf, sides[0].len));
    append_str(summary, sizeof(summary),
               L(" lines, R ", " 行、右 "));
    append_num(summary, sizeof(summary),
               count_lines(sides[1].buf, sides[1].len));
    append_str(summary, sizeof(summary),
               L(" lines", " 行"));
    append_str(summary, sizeof(summary),
               ignore_ws ? L("   |   ws-ignore on",
                             "   |   空白無視オン")
                         : L("   |   ws-ignore off",
                             "   |   空白無視オフ"));
    append_str(summary, sizeof(summary),
               L("   |   limit 32767 B, 2048 lines/side",
                 "   |   上限 32767 B・2048 行/側"));
    gui_text_small(8, (uint32_t)y, summary,
                   doc.hunk_count == 0 && !diff_error
                       ? COL_ADD_FG
                       : g_theme.text,
                   -1);
    y += ch + 6;
    int status_h = 2 * ch + 14;
    int avail = h - status_h - y;
    int label_h = ch + 4;
    int edit_h = (avail - 2 * label_h) * 44 / 100;
    if (edit_h < 3 * ch) {
        edit_h = 3 * ch;
    }
    int diff_h = avail - 2 * label_h - edit_h;
    if (diff_h < 3 * ch) {
        diff_h = 3 * ch;
    }
    int pane_w = (w - 24) / 2;
    geo_pane_x[0] = 8;
    geo_pane_x[1] = 16 + pane_w;
    geo_pane_w = pane_w;
    geo_pane_y = y + label_h;
    geo_pane_h = edit_h;
    for (int side = 0; side < 2; side++) {
        char label[192];
        label[0] = '\0';
        append_str(label, sizeof(label),
                   side == 0 ? L("Left: ", "左: ")
                             : L("Right: ", "右: "));
        append_str(label, sizeof(label), sides[side].name);
        append_str(label, sizeof(label), "  (");
        append_num(label, sizeof(label), sides[side].len);
        append_str(label, sizeof(label), " B)");
        if (focus_pane == side) {
            append_str(label, sizeof(label),
                       L("  [editing]", "  [編集中]"));
        }
        gui_text_small((uint32_t)geo_pane_x[side],
                       (uint32_t)y, label,
                       focus_pane == side
                           ? g_theme.accent
                           : g_theme.dim,
                       -1);
        draw_edit_pane(side, geo_pane_x[side], y + label_h,
                       pane_w, edit_h);
    }
    int dy = y + label_h + edit_h;
    char dlabel[192];
    dlabel[0] = '\0';
    append_str(dlabel, sizeof(dlabel),
               view_mode == VIEW_SIDE
                   ? L("Diff - side by side "
                       "(rows aligned, scroll synced)",
                       "差分 - 左右表示 "
                       "(行がそろい、スクロール同期)")
                   : L("Diff - unified",
                       "差分 - 統合表示"));
    if (focus_pane == FOCUS_DIFF) {
        append_str(dlabel, sizeof(dlabel),
                   L("  [selected]", "  [選択中]"));
    }
    gui_text_small(8, (uint32_t)dy, dlabel,
                   focus_pane == FOCUS_DIFF
                       ? g_theme.accent
                       : g_theme.dim,
                   -1);
    geo_diff_x = 8;
    geo_diff_y = dy + label_h;
    geo_diff_w = w - 16;
    geo_diff_h = diff_h;
    draw_diff_pane(geo_diff_x, geo_diff_y, geo_diff_w,
                   geo_diff_h);
    int sy = h - status_h;
    gui_fill(0, (uint32_t)sy, (uint32_t)w,
             (uint32_t)status_h, g_theme.card);
    char line1[384];
    line1[0] = '\0';
    if (status[0] != '\0') {
        append_str(line1, sizeof(line1), status);
        append_str(line1, sizeof(line1), "   ");
    }
    append_str(line1, sizeof(line1),
               focus_pane == FOCUS_LEFT
                   ? L("[Left]", "[左]")
                   : focus_pane == FOCUS_RIGHT
                         ? L("[Right]", "[右]")
                         : L("[Diff]", "[差分]"));
    if (ime.on) {
        append_str(line1, sizeof(line1), "  [IME]");
    }
    gui_text_small(12, (uint32_t)(sy + 5), line1,
                   g_theme.text, -1);
    gui_text_small(
        12, (uint32_t)(sy + 7 + ch),
        L("Tab focus, Alt+L/R open, Alt+V view, "
          "Alt+N/P next/prev, Alt+W swap, Alt+I ws, "
          "Alt+C clear, Ctrl+C/V copy/paste, F9 IME, "
          "Esc terminal",
          "Tab 対象、Alt+L/R 開く、Alt+V 表示、"
          "Alt+N/P 次/前、Alt+W 入替、Alt+I 空白、"
          "Alt+C 消去、Ctrl+C/V、F9 日本語、Esc 終了"),
        0xC05030, -1);
    if (picker_open) {
        draw_picker(w, h);
    }
    draw_ime_panel(sy);
}

/* ---- キー ---- */

static void on_key_picker(int c) {
    if (filter_editing) {
        if (c == K_CTRL_G) {
            if (ime.active) {
                g_memset(&ime, 0, sizeof(ime));
                ime.op = GUI_IME_CANCEL;
                (void)gui_ime(&ime);
                return;
            }
            pick_filter[0] = '\0';
            pick_sel = 0;
            pick_scroll = 0;
            filter_editing = 0;
            set_status("Filter cleared",
                       "絞り込みを解除しました");
            return;
        }
        if ((c == '\n' || c == '\r') && !ime.active) {
            filter_editing = 0;
            pick_sel = 0;
            pick_scroll = 0;
            char line[64];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "diffview: filter matches ");
            append_num(line, sizeof(line),
                       pick_visible_count());
            gui_log(line);
            set_status("Filter applied (Enter opens)",
                       "絞り込みました (Enter で開く)");
            return;
        }
        if (ime_try_feed(c)) {
            return;
        }
        if (c == '\b' || c == 0x7F) {
            int n = (int)g_strlen(pick_filter);
            if (n > 0) {
                pick_filter[u8_prev(pick_filter, n)] =
                    '\0';
                pick_sel = 0;
                pick_scroll = 0;
            }
            return;
        }
        if (c >= 32 && c <= 126) {
            char s[2] = {(char)c, '\0'};
            append_str(pick_filter, sizeof(pick_filter), s);
            pick_sel = 0;
            pick_scroll = 0;
        }
        return;
    }
    int total = pick_visible_count();
    switch (c) {
    case KEY_DOWN:
        if (pick_sel + 1 < total) {
            pick_sel++;
        }
        return;
    case KEY_UP:
        if (pick_sel > 0) {
            pick_sel--;
        }
        return;
    case KEY_PGDN:
        pick_sel += geo_pick_vis > 1 ? geo_pick_vis - 1 : 1;
        if (pick_sel >= total) {
            pick_sel = total > 0 ? total - 1 : 0;
        }
        return;
    case KEY_PGUP:
        pick_sel -= geo_pick_vis > 1 ? geo_pick_vis - 1 : 1;
        if (pick_sel < 0) {
            pick_sel = 0;
        }
        return;
    case K_HOME:
        pick_sel = 0;
        return;
    case K_END:
        pick_sel = total > 0 ? total - 1 : 0;
        return;
    case '\n':
    case '\r':
        open_selected_file();
        return;
    case K_CTRL_F:
        filter_editing = 1;
        return;
    case K_CTRL_G:
        picker_open = 0;
        set_status("Open cancelled",
                   "開くのを取り消しました");
        gui_log("diffview: open cancelled");
        return;
    case 'r':
    case 'R':
        refresh_files();
        set_status("List refreshed", "一覧を更新しました");
        return;
    default:
        return;
    }
}

static void on_key_diff(int c) {
    int total = diff_total_units();
    int vis = geo_diff_vis > 1 ? geo_diff_vis - 1 : 1;
    switch (c) {
    case KEY_DOWN:
        if (diff_sel + 1 < total) {
            diff_sel++;
        }
        return;
    case KEY_UP:
        if (diff_sel > 0) {
            diff_sel--;
        }
        return;
    case KEY_PGDN:
        diff_sel += vis;
        if (diff_sel >= total) {
            diff_sel = total > 0 ? total - 1 : 0;
        }
        return;
    case KEY_PGUP:
        diff_sel -= vis;
        if (diff_sel < 0) {
            diff_sel = 0;
        }
        return;
    case K_HOME:
        diff_sel = 0;
        diff_hscroll = 0;
        return;
    case K_END:
        diff_sel = total > 0 ? total - 1 : 0;
        return;
    case KEY_RIGHT:
        diff_hscroll += 40;
        return;
    case KEY_LEFT:
        diff_hscroll -= 40;
        if (diff_hscroll < 0) {
            diff_hscroll = 0;
        }
        return;
    case 'n':
    case '\n':
    case '\r':
        jump_diff(1);
        return;
    case 'p':
        jump_diff(-1);
        return;
    default:
        return;
    }
}

static void on_key_edit(int side, int c) {
    side_t *sd = &sides[side];
    switch (c) {
    case KEY_LEFT:
        sd->cursor = u8_prev(sd->buf, sd->cursor);
        return;
    case KEY_RIGHT:
        if (sd->cursor < sd->len) {
            sd->cursor += u8_step(sd->buf + sd->cursor,
                                  sd->len - sd->cursor);
        }
        return;
    case KEY_UP:
        move_vertical(side, -1);
        return;
    case KEY_DOWN:
        move_vertical(side, 1);
        return;
    case KEY_PGDN:
    case KEY_PGUP: {
        int dir = c == KEY_PGDN ? 1 : -1;
        int steps = geo_edit_vis > 0 ? geo_edit_vis : 10;
        for (int i = 0; i < steps; i++) {
            move_vertical(side, dir);
        }
        return;
    }
    case K_HOME:
        sd->cursor = line_start_of(sd, sd->cursor);
        return;
    case K_END:
        sd->cursor = line_end_of(sd, sd->cursor);
        return;
    default:
        break;
    }
    if (ime_try_feed(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        backspace_side(side);
        return;
    }
    if (c == '\n' || c == '\r') {
        if (ime.active) {
            return;
        }
        insert_str(side, "\n", 0);
        return;
    }
    if (c >= 32 && c <= 126) {
        char s[2] = {(char)c, '\0'};
        insert_str(side, s, 0);
    }
}

static void on_key(int c) {
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (picker_open) {
        on_key_picker(c);
        return;
    }
    switch (c) {
    case K_ALT_L:
        open_picker(0);
        return;
    case K_ALT_R:
        open_picker(1);
        return;
    case K_ALT_V:
        set_view(view_mode == VIEW_SIDE ? VIEW_UNIFIED
                                        : VIEW_SIDE);
        return;
    case K_ALT_N:
        jump_diff(1);
        return;
    case K_ALT_P:
        jump_diff(-1);
        return;
    case K_ALT_W:
        swap_sides();
        return;
    case K_ALT_S:
        load_sample();
        return;
    case K_ALT_I:
        ignore_ws = !ignore_ws;
        recompute();
        gui_log(ignore_ws
                    ? "diffview: ignore whitespace on"
                    : "diffview: ignore whitespace off");
        set_status(ignore_ws
                       ? "Ignoring leading/trailing "
                         "whitespace"
                       : "Whitespace counts again",
                   ignore_ws
                       ? "行頭・行末の空白を無視します"
                       : "空白も差分として数えます");
        return;
    case K_ALT_C:
        if (focus_pane == FOCUS_LEFT ||
            focus_pane == FOCUS_RIGHT) {
            set_side_text(focus_pane, "(empty)", "", 0);
            recompute();
            gui_log(focus_pane == FOCUS_LEFT
                        ? "diffview: cleared left"
                        : "diffview: cleared right");
            set_status("Side cleared", "側を消しました");
        } else {
            set_status("Focus the left or right text "
                       "first (Tab)",
                       "先に左か右のテキストを選んで"
                       "ください (Tab)");
        }
        return;
    case K_ALT_D:
        if (focus_pane == FOCUS_LEFT ||
            focus_pane == FOCUS_RIGHT) {
            delete_forward_side(focus_pane);
        }
        return;
    case K_CTRL_C:
        if (focus_pane == FOCUS_DIFF) {
            copy_unified_diff();
        } else {
            copy_text_truncated(
                sides[focus_pane].buf, sides[focus_pane].len,
                focus_pane == FOCUS_LEFT ? "left" : "right");
        }
        return;
    case K_CTRL_V:
        if (focus_pane == FOCUS_LEFT ||
            focus_pane == FOCUS_RIGHT) {
            paste_into_side(focus_pane);
        } else {
            set_status("Focus the left or right text to "
                       "paste (Tab)",
                       "貼り付け先の左か右を選んで"
                       "ください (Tab)");
        }
        return;
    case '\t':
        focus_pane = (focus_pane + 1) % 3;
        return;
    case K_SHIFT_TAB:
        focus_pane = (focus_pane + 2) % 3;
        return;
    default:
        break;
    }
    if (focus_pane == FOCUS_DIFF) {
        on_key_diff(c);
    } else {
        on_key_edit(focus_pane, c);
    }
}

/* ---- クリック ---- */

static void on_click(int x, int y) {
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && ime_wanted()) {
                ime_commit_text(ime.commit);
            }
        }
        return;
    }
    if (picker_open) {
        int row_h = ch + 6;
        if (x >= geo_pick_x && x < geo_pick_x + geo_pick_w &&
            y >= geo_pick_row_y) {
            int k = pick_scroll +
                    (y - geo_pick_row_y) / row_h;
            if (k >= 0 && k < pick_visible_count()) {
                if (k == pick_sel) {
                    open_selected_file();
                } else {
                    pick_sel = k;
                }
            }
        }
        return;
    }
    if (y >= geo_btn_y && y < geo_btn_y + geo_btn_h) {
        for (int i = 0; i < BTN_COUNT; i++) {
            if (x >= geo_btn_x[i] &&
                x < geo_btn_x[i] + geo_btn_w[i]) {
                switch (i) {
                case 0: open_picker(0); break;
                case 1: open_picker(1); break;
                case 2: swap_sides(); break;
                case 3:
                    set_view(view_mode == VIEW_SIDE
                                 ? VIEW_UNIFIED
                                 : VIEW_SIDE);
                    break;
                case 4: jump_diff(-1); break;
                case 5: jump_diff(1); break;
                default: load_sample(); break;
                }
                return;
            }
        }
    }
    for (int side = 0; side < 2; side++) {
        if (x >= geo_pane_x[side] &&
            x < geo_pane_x[side] + geo_pane_w &&
            y >= geo_pane_y &&
            y < geo_pane_y + geo_pane_h) {
            focus_pane = side;
            side_t *sd = &sides[side];
            int row = (y - geo_pane_y - 4) / ch;
            if (row < 0) {
                row = 0;
            }
            int target_line = sd->scroll + row;
            int pos = 0;
            int line = 0;
            while (line < target_line && pos < sd->len) {
                if (sd->buf[pos] == '\n') {
                    line++;
                }
                pos++;
            }
            int le = pos;
            while (le < sd->len && sd->buf[le] != '\n') {
                le++;
            }
            int px = (int)g_theme.aa_body_px;
            int target = x - (geo_pane_x[side] + GUTTER_W) +
                         sd->hscroll;
            int cx = 0;
            int p = pos;
            while (p < le) {
                int step = u8_step(sd->buf + p, le - p);
                int w = char_width(sd->buf + p, step, px);
                if (cx + w / 2 > target) {
                    break;
                }
                cx += w;
                p += step;
            }
            sd->cursor = p;
            char line2[64];
            line2[0] = '\0';
            append_str(line2, sizeof(line2),
                       side == 0 ? "diffview: focus left "
                                   "cursor "
                                 : "diffview: focus right "
                                   "cursor ");
            append_num(line2, sizeof(line2), sd->cursor);
            gui_log(line2);
            return;
        }
    }
    if (x >= geo_diff_x && x < geo_diff_x + geo_diff_w &&
        y >= geo_diff_y && y < geo_diff_y + geo_diff_h) {
        focus_pane = FOCUS_DIFF;
        int row = (y - geo_diff_y - 4) / ch;
        int idx = diff_scroll + row;
        if (idx >= 0 && idx < diff_total_units()) {
            diff_sel = idx;
            char line[64];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "diffview: selected row ");
            append_num(line, sizeof(line), diff_sel);
            gui_log(line);
        }
        return;
    }
}

void app_main(void) {
    gui_log("diffview: isolated app started");
    load_sample();
    ime_query();
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("diffview: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("diffview: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
