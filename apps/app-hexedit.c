/* PrismOS — 16進エディター (分離ゲスト)
 *
 * 110 本プログラム第 24 弾。純ロジック型の分離ゲストで、
 * 新規 GUI syscall は使わず、既存のファイル読み書き
 * (GUI_FILES の READ_RAW / GUI_FILE_WRITE)、IME
 * (GUI_IME、F9)、クリップボード (GUI_TEXTCLIP) だけを
 * 使う。保存はシェル側でディスクへ同期されるため、
 * 再起動後も内容が残る。
 *
 * VFS の全ファイルを一覧から選んで開き、オフセット・
 * 16進バイト列・ASCII 欄の 3 列で表示する。16進欄では
 * 0-9 / a-f の 2 打で 1 バイトを書き換え (末尾では
 * 追加)、Tab で切り替える ASCII 欄では印字文字で
 * 書き換える。Alt+I で 00 バイト挿入、Alt+D で削除、
 * Backspace で直前を削除、Ctrl+Z で取り消し (単一
 * バイト操作の履歴)、Shift+矢印で選択して Ctrl+C で
 * 16進文字列としてコピー、Ctrl+V でクリップボードの
 * 16進文字列を貼り付ける。検索は 16進バイト列
 * (Ctrl+F) と文字列 (Alt+T、日本語入力可) の 2 種、
 * オフセットジャンプ (Alt+G) は 0x 付き 16進・末尾 h
 * の 16進・10進を受ける。保存 (F6) は既存ファイルの
 * 上書き前に確認を取る。未保存のまま一覧へ戻る
 * (Ctrl+G) ときも破棄の確認を取る。Esc で端末へ
 * 戻ってもセッションは残るため、未保存の編集は
 * 開き直せばそのまま残っている。
 *
 * 上限 (画面にも表示し、超過時は理由を出して拒否する。
 * 黙って切り捨てない): 1 ファイル 256KB (ファイル
 * 書き込み syscall の上限と同じ)、新規ファイル名
 * 31 文字まで、検索パターン 32 バイトまで。保護
 * ファイル (アカウント・設定・許可リスト・監査ログ・
 * 鍵など) は一覧に「保護」と明示して開けず、保存先
 * にもできない (ゲストのファイル syscall 側でも
 * 拒否される。ここでの判定は UI 表示用で、最終判定は
 * シェル側)。名前が 31 文字を超える既存ファイルは
 * 開いて見られるが、その名前では保存できない旨を
 * 一覧と保存時に示す。
 */
#include "guilib.h"

#define FILE_CAP (256 * 1024)
#define MAX_ENT 256
#define NAME_CAP 64
#define INPUT_CAP 96
#define FIND_MAX 32
#define UNDO_MAX 1024
#define BYTES_PER_ROW 16

/* デスクトップの特殊コード (desktop.c / keyboard.h と
 * 同じ値)。起動キーに割り当て済みの Ctrl+英字は
 * デスクトップ側で先に取られて届かないため、保存は
 * 既存エディタと同じ F6、貼り付け Ctrl+V は
 * デスクトップ側で本アプリ宛てに転送してもらう。
 * Alt+英字は 0xD2 + (英字 - 'a')。 */
#define K_CTRL_C 0xB2
#define K_CTRL_F 0xB5
#define K_CTRL_G 0xB6
#define K_CTRL_V 0xA2
#define K_CTRL_Z 0xC9
#define K_HOME 0x97
#define K_END 0x98
#define K_SHIFT_UP 0x99
#define K_SHIFT_DOWN 0x9A
#define K_SHIFT_RIGHT 0x9B
#define K_SHIFT_LEFT 0x9C
#define K_SHIFT_HOME 0x9D
#define K_SHIFT_END 0x9E
#define K_ALT_D 0xD5
#define K_ALT_G 0xD8
#define K_ALT_I 0xDA
#define K_ALT_T 0xE5

enum {
    MODE_PICK = 0,
    MODE_EDIT,
};

enum {
    INPUT_NONE = 0,
    INPUT_FIND_HEX,
    INPUT_FIND_TEXT,
    INPUT_GOTO,
    INPUT_FILTER,
    INPUT_NEW_NAME,
    INPUT_CONFIRM_SAVE,
    INPUT_CONFIRM_DISCARD,
};

/* 開いているファイル (1 つだけ)。 */
static uint8_t buf[FILE_CAP];
static int file_len;
static char file_name[NAME_CAP];
static int file_exists; /* VFS に既にあるか */
static int dirty;
static int cursor; /* 0..file_len (末尾 = 追加位置) */
static int anchor; /* 選択の起点 (cursor と同じなら選択なし) */
static int pane_ascii; /* 0 = 16進欄、1 = ASCII 欄 */
static int pending_nibble; /* -1 = なし、0..15 = 上位入力済み */
static int scroll_row;

static int mode = MODE_PICK;

static char ent_name[MAX_ENT][NAME_CAP];
static uint32_t ent_size[MAX_ENT];
static int ent_count;
static int pick_sel;
static int pick_scroll;
static char pick_filter[INPUT_CAP];

static int input_kind = INPUT_NONE;
static char input_buf[INPUT_CAP];
static char find_hex_text[INPUT_CAP];
static char find_text_text[INPUT_CAP];
static char goto_text[INPUT_CAP];

static char status[224];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* 取り消し: 単一バイト操作の逆操作を積む。満杯なら
 * 最古を捨てる (履歴が尽きたら取り消せない旨を出す)。 */
enum {
    UNDO_OVERWRITE = 0, /* pos の旧値 old へ戻す */
    UNDO_INSERT,        /* pos に挿入したので消す */
    UNDO_DELETE,        /* pos から消した old を戻す */
};
typedef struct {
    uint8_t kind;
    uint8_t old;
    int pos;
} undo_t;
static undo_t undo_stack[UNDO_MAX];
static int undo_count;

/* 描画時に記録する配置 (クリック判定用)。 */
#define BTN_N 5
static int btn_x[BTN_N];
static int btn_w[BTN_N];
static int btn_n;
static int btn_y;
static int pick_y0;
static int pick_row_h;
static int pick_vis;
static int grid_top;
static int grid_bottom;
static int grid_row_h;
static int grid_vis_rows;
static int grid_unit;   /* 1 文字分の幅 (px) */
static int grid_hex_x;  /* 16進欄の左端 */
static int grid_ascii_x; /* ASCII 欄の左端 */
static int grid_off_x;  /* オフセット欄の左端 */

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

static void append_str(char *dst, size_t cap, const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_num(char *dst, size_t cap, int v) {
    char rev[16];
    int r = 0;
    if (v < 0) {
        append_str(dst, cap, "-");
        v = -v;
    }
    if (v == 0) {
        rev[r++] = '0';
    }
    while (v > 0 && r < (int)sizeof(rev)) {
        rev[r++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (r > 0) {
        char s[2] = {rev[--r], '\0'};
        append_str(dst, cap, s);
    }
}

/* 16進で digits 桁 (ゼロ埋め、大文字) を追加する。 */
static void append_hex(char *dst, size_t cap, uint32_t v,
                       int digits) {
    static const char hexd[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; i--) {
        char s[2] = {hexd[(v >> (i * 4)) & 0xF], '\0'};
        append_str(dst, cap, s);
    }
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

static void refuse(const char *en, const char *ja,
                   const char *log_line) {
    set_status(en, ja);
    gui_log(log_line);
}

/* UTF-8 の 1 文字のバイト数 (不正なら 1)。 */
static int u8_step(const char *s, int avail) {
    if (avail <= 0) {
        return 0;
    }
    uint8_t c = (uint8_t)s[0];
    int n = c < 0x80 ? 1
            : (c & 0xE0) == 0xC0 ? 2
            : (c & 0xF0) == 0xE0 ? 3
            : (c & 0xF8) == 0xF0 ? 4
                                 : 1;
    if (n > avail) {
        return 1;
    }
    for (int i = 1; i < n; i++) {
        if (((uint8_t)s[i] & 0xC0) != 0x80) {
            return 1;
        }
    }
    return n;
}

static int hex_val(int c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* ---- ファイル名・保護判定 ---- */

/* UI 表示用の保護判定。最終判定はシェル側の
 * ファイル syscall が行う (compat_path_protected と
 * 同じ一覧)。 */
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

static int name_valid_new(const char *name) {
    size_t n = g_strlen(name);
    if (n == 0 || n > 31) {
        return 0;
    }
    if (name[0] == '.' || name[0] == '/' ||
        name[n - 1] == '/') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        int ok = (c >= 'A' && c <= 'Z') ||
                 (c >= 'a' && c <= 'z') ||
                 (c >= '0' && c <= '9') || c == '.' ||
                 c == '-' || c == '_' || c == '/';
        if (!ok) {
            return 0;
        }
        if (c == '.' && i + 1 < n && name[i + 1] == '.') {
            return 0;
        }
        if (c == '/' && i + 1 < n &&
            (name[i + 1] == '/' || name[i + 1] == '.')) {
            return 0;
        }
    }
    return 1;
}

/* ---- 編集の基本操作 ---- */

static int sel_lo(void) {
    return anchor < cursor ? anchor : cursor;
}

static int sel_hi(void) {
    return anchor < cursor ? cursor : anchor;
}

static void undo_push(int kind, int pos, uint8_t old) {
    if (undo_count >= UNDO_MAX) {
        for (int i = 1; i < undo_count; i++) {
            undo_stack[i - 1] = undo_stack[i];
        }
        undo_count--;
    }
    undo_stack[undo_count].kind = (uint8_t)kind;
    undo_stack[undo_count].pos = pos;
    undo_stack[undo_count].old = old;
    undo_count++;
}

/* pos のバイトを消す (取り消し記録つき)。 */
static void delete_byte_at(int pos) {
    if (pos < 0 || pos >= file_len) {
        return;
    }
    undo_push(UNDO_DELETE, pos, buf[pos]);
    for (int i = pos; i + 1 < file_len; i++) {
        buf[i] = buf[i + 1];
    }
    file_len--;
    dirty = 1;
}

/* pos へ 1 バイト挿入する。上限超過は 0 を返す。 */
static int insert_byte_at(int pos, uint8_t v) {
    if (file_len >= FILE_CAP) {
        return 0;
    }
    if (pos < 0) {
        pos = 0;
    }
    if (pos > file_len) {
        pos = file_len;
    }
    undo_push(UNDO_INSERT, pos, 0);
    for (int i = file_len; i > pos; i--) {
        buf[i] = buf[i - 1];
    }
    buf[pos] = v;
    file_len++;
    dirty = 1;
    return 1;
}

/* pos のバイトを書き換える (末尾なら追加)。 */
static int write_byte_at(int pos, uint8_t v) {
    if (pos == file_len) {
        return insert_byte_at(pos, v);
    }
    if (pos < 0 || pos > file_len) {
        return 0;
    }
    undo_push(UNDO_OVERWRITE, pos, buf[pos]);
    buf[pos] = v;
    dirty = 1;
    return 1;
}

static void log_edit(int pos, uint8_t v) {
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "hexedit: edit offset 0x");
    append_hex(line, sizeof(line), (uint32_t)pos, 8);
    append_str(line, sizeof(line), " byte 0x");
    append_hex(line, sizeof(line), v, 2);
    gui_log(line);
}

static void move_cursor(int pos, int extend) {
    if (pos < 0) {
        pos = 0;
    }
    if (pos > file_len) {
        pos = file_len;
    }
    cursor = pos;
    if (!extend) {
        anchor = pos;
    }
    pending_nibble = -1;
}

static void undo_apply(void) {
    if (undo_count == 0) {
        set_status("Nothing to undo",
                   "取り消せる操作がありません");
        gui_log("hexedit: undo empty");
        return;
    }
    undo_t u = undo_stack[--undo_count];
    if (u.kind == UNDO_OVERWRITE) {
        if (u.pos >= 0 && u.pos < file_len) {
            buf[u.pos] = u.old;
        }
    } else if (u.kind == UNDO_INSERT) {
        if (u.pos >= 0 && u.pos < file_len) {
            for (int i = u.pos; i + 1 < file_len; i++) {
                buf[i] = buf[i + 1];
            }
            file_len--;
        }
    } else { /* UNDO_DELETE */
        if (file_len < FILE_CAP) {
            int pos = u.pos;
            if (pos > file_len) {
                pos = file_len;
            }
            for (int i = file_len; i > pos; i--) {
                buf[i] = buf[i - 1];
            }
            buf[pos] = u.old;
            file_len++;
        }
    }
    dirty = 1;
    move_cursor(u.pos, 0);
    gui_log("hexedit: undo");
    set_status("Undone (still unsaved)",
               "取り消しました (未保存のままです)");
}

/* ---- ファイル一覧・開く・保存 ---- */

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
    /* 名前順に並べる (挿入ソート)。 */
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
    append_str(line, sizeof(line), "hexedit: listed ");
    append_num(line, sizeof(line), ent_count);
    gui_log(line);
}

static void reset_edit_state(void) {
    cursor = 0;
    anchor = 0;
    pane_ascii = 0;
    pending_nibble = -1;
    scroll_row = 0;
    undo_count = 0;
}

static void open_file(const char *name, uint32_t size) {
    if (name_protected(name)) {
        refuse("Protected file: cannot open it here",
               "保護ファイルは開けません",
               "hexedit: protected file refused");
        return;
    }
    if (size > (uint32_t)FILE_CAP) {
        char line[224];
        line[0] = '\0';
        append_str(line, sizeof(line), name);
        append_str(line, sizeof(line),
                   L(" is over the 256KB limit (",
                     " は上限 256KB を超えています ("));
        append_num(line, sizeof(line),
                   (int)(size / 1024));
        append_str(line, sizeof(line),
                   L("KB); not opened",
                     "KB)。開きませんでした"));
        copy_str(status, sizeof(status), line);
        gui_log("hexedit: open refused (too large)");
        return;
    }
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)buf;
    io.cap = FILE_CAP;
    copy_str(io.name, sizeof(io.name), name);
    int rc = gui_files(&io);
    if (rc == -13) {
        refuse("Protected file: cannot open it here",
               "保護ファイルは開けません",
               "hexedit: protected file refused");
        return;
    }
    if (rc != 0 || io.result != 0) {
        set_status("Could not read the file",
                   "ファイルを読み取れませんでした");
        gui_log("hexedit: read failed");
        return;
    }
    if (io.total > (uint64_t)FILE_CAP) {
        set_status("File is over the 256KB limit; "
                   "not opened",
                   "上限 256KB を超えるため"
                   "開きませんでした");
        gui_log("hexedit: open refused (too large)");
        return;
    }
    file_len = (int)io.len;
    copy_str(file_name, sizeof(file_name), name);
    file_exists = 1;
    dirty = 0;
    reset_edit_state();
    mode = MODE_EDIT;
    char line[192];
    line[0] = '\0';
    append_str(line, sizeof(line), "hexedit: opened ");
    append_str(line, sizeof(line), name);
    append_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), file_len);
    gui_log(line);
    set_status("Opened", "開きました");
}

static void new_file(const char *name) {
    if (name_protected(name)) {
        refuse("Protected file name: cannot use it",
               "保護ファイル名は使えません",
               "hexedit: protected file refused");
        return;
    }
    if (!name_valid_new(name)) {
        set_status("Invalid name (letters, digits, . - _ / "
                   "up to 31 chars)",
                   "使えない名前です (英数字と . - _ /、"
                   "31 文字まで)");
        gui_log("hexedit: invalid name refused");
        return;
    }
    /* 既にあるファイルなら開く (上書きで消さない)。 */
    for (int i = 0; i < ent_count; i++) {
        if (str_eq(ent_name[i], name)) {
            open_file(name, ent_size[i]);
            return;
        }
    }
    file_len = 0;
    copy_str(file_name, sizeof(file_name), name);
    file_exists = 0;
    dirty = 1; /* 未保存の新規 */
    reset_edit_state();
    mode = MODE_EDIT;
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line), "hexedit: new ");
    append_str(line, sizeof(line), name);
    gui_log(line);
    set_status("New file (type hex digits, F6 saves it)",
               "新規ファイル (16進数字を入力、F6 で保存)");
}

static void save_file(void) {
    if (name_protected(file_name)) {
        refuse("Protected file: cannot save to it",
               "保護ファイルへは保存できません",
               "hexedit: protected save refused");
        return;
    }
    if (g_strlen(file_name) > 31) {
        set_status("Name is over 31 chars; cannot save "
                   "under this name",
                   "名前が 31 文字を超えるため"
                   "この名前では保存できません");
        gui_log("hexedit: save refused (name)");
        return;
    }
    if (gui_file_write(file_name, buf, (size_t)file_len) !=
        0) {
        set_status("Save failed (name or size problem)",
                   "保存に失敗しました (名前か大きさ)");
        gui_log("hexedit: save failed");
        return;
    }
    dirty = 0;
    file_exists = 1;
    char line[192];
    line[0] = '\0';
    append_str(line, sizeof(line), "hexedit: saved ");
    append_str(line, sizeof(line), file_name);
    append_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), file_len);
    gui_log(line);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Saved ", "保存しました: "));
    append_str(status, sizeof(status), file_name);
}

/* F6: 既存ファイルの上書きは確認を取ってから書く。 */
static void request_save(void) {
    if (!dirty && file_exists) {
        set_status("No changes to save",
                   "保存する変更がありません");
        gui_log("hexedit: save skipped (no changes)");
        return;
    }
    if (name_protected(file_name)) {
        refuse("Protected file: cannot save to it",
               "保護ファイルへは保存できません",
               "hexedit: protected save refused");
        return;
    }
    if (g_strlen(file_name) > 31) {
        set_status("Name is over 31 chars; cannot save "
                   "under this name",
                   "名前が 31 文字を超えるため"
                   "この名前では保存できません");
        gui_log("hexedit: save refused (name)");
        return;
    }
    input_kind = INPUT_CONFIRM_SAVE;
    input_buf[0] = '\0';
    status[0] = '\0';
    if (file_exists) {
        append_str(status, sizeof(status),
                   L("Overwrite ", "上書きしますか: "));
    } else {
        append_str(status, sizeof(status),
                   L("Create ", "新規作成しますか: "));
    }
    append_str(status, sizeof(status), file_name);
    append_str(status, sizeof(status),
               L("? (y = save, n = cancel)",
                 " (y = 保存、n = 取消)"));
    gui_log("hexedit: save confirm asked");
}

static void goto_picker(void) {
    mode = MODE_PICK;
    refresh_files();
    set_status("Choose a file (Enter opens, n = new)",
               "ファイルを選んでください "
               "(Enter = 開く、n = 新規)");
}

/* ---- 検索・ジャンプ ---- */

/* パターンの出現数 (重なりも数える)。 */
static int count_matches(const uint8_t *pat, int plen) {
    if (plen <= 0 || plen > file_len) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i + plen <= file_len; i++) {
        int j = 0;
        while (j < plen && buf[i + j] == pat[j]) {
            j++;
        }
        if (j == plen) {
            n++;
        }
    }
    return n;
}

/* cursor の次から探し、無ければ先頭へ回る。 */
static void find_pattern(const uint8_t *pat, int plen,
                         const char *kind) {
    int total = count_matches(pat, plen);
    if (total == 0) {
        set_status("Not found", "見つかりませんでした");
        char line[64];
        line[0] = '\0';
        append_str(line, sizeof(line), "hexedit: not found ");
        append_str(line, sizeof(line), kind);
        gui_log(line);
        return;
    }
    int found = -1;
    for (int pass = 0; pass < 2 && found < 0; pass++) {
        int from = pass == 0 ? cursor + 1 : 0;
        int to = pass == 0 ? file_len - plen : cursor;
        if (to > file_len - plen) {
            to = file_len - plen;
        }
        for (int i = from; i <= to; i++) {
            int j = 0;
            while (j < plen && buf[i + j] == pat[j]) {
                j++;
            }
            if (j == plen) {
                found = i;
                break;
            }
        }
    }
    if (found < 0) {
        found = 0;
    }
    cursor = found;
    anchor = found + plen; /* 一致範囲を選択表示する */
    pending_nibble = -1;
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line), "hexedit: found ");
    append_str(line, sizeof(line), kind);
    append_str(line, sizeof(line), " at 0x");
    append_hex(line, sizeof(line), (uint32_t)found, 8);
    append_str(line, sizeof(line), " count ");
    append_num(line, sizeof(line), total);
    gui_log(line);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Found at 0x", "見つかりました: 0x"));
    append_hex(status, sizeof(status), (uint32_t)found, 8);
    append_str(status, sizeof(status), " (");
    append_num(status, sizeof(status), total);
    append_str(status, sizeof(status),
               L(" matches, Enter = next)",
                 " 件、Enter = 次へ)"));
}

/* "DE AD be ef" / "DEADbeef" 形式を解釈する。
 * 戻り値: バイト数、負 = 理由コード。 */
static int parse_hex_bytes(const char *s, uint8_t *out,
                           int cap) {
    int digits = 0;
    int hi = -1;
    int n = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (c == ' ' || c == '\t' || c == ',' || c == '-') {
            continue;
        }
        int v = hex_val(c);
        if (v < 0) {
            return -1; /* 16進でない文字 */
        }
        digits++;
        if (hi < 0) {
            hi = v;
        } else {
            if (n >= cap) {
                return -3; /* 上限超過 */
            }
            out[n++] = (uint8_t)((hi << 4) | v);
            hi = -1;
        }
    }
    if (digits == 0) {
        return -4; /* 空 */
    }
    if (hi >= 0) {
        return -2; /* 奇数桁 */
    }
    return n;
}

static void find_hex_submit(void) {
    static uint8_t pat[FIND_MAX];
    int n = parse_hex_bytes(input_buf, pat, FIND_MAX);
    if (n == -2) {
        refuse("Hex search needs an even number of digits",
               "16進検索は偶数桁で入力してください",
               "hexedit: search refused (odd digits)");
        return;
    }
    if (n == -3) {
        refuse("Search pattern is over 32 bytes",
               "検索パターンは 32 バイトまでです",
               "hexedit: search refused (too long)");
        return;
    }
    if (n < 0) {
        refuse("Enter hex bytes like DE AD BE EF",
               "DE AD BE EF のように16進で"
               "入力してください",
               "hexedit: search refused (invalid)");
        return;
    }
    copy_str(find_hex_text, sizeof(find_hex_text), input_buf);
    find_pattern(pat, n, "hex");
}

static void find_text_submit(void) {
    size_t n = g_strlen(input_buf);
    if (n == 0) {
        refuse("Enter text to search for",
               "検索する文字列を入力してください",
               "hexedit: search refused (empty)");
        return;
    }
    if (n > FIND_MAX) {
        refuse("Search text is over 32 bytes",
               "検索文字列は 32 バイトまでです",
               "hexedit: search refused (too long)");
        return;
    }
    copy_str(find_text_text, sizeof(find_text_text),
             input_buf);
    find_pattern((const uint8_t *)input_buf, (int)n, "text");
}

/* オフセット文字列: 0x.. / $.. / ..h は16進、それ以外
 * は10進。戻り値 0 = 成功。 */
static int parse_offset(const char *s, int *out) {
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    int hex = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        hex = 1;
        s += 2;
    } else if (s[0] == '$') {
        hex = 1;
        s++;
    }
    size_t n = g_strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
        n--;
    }
    if (!hex && n > 1 &&
        (s[n - 1] == 'h' || s[n - 1] == 'H')) {
        hex = 1;
        n--;
    }
    if (n == 0) {
        return -1;
    }
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        int d;
        if (hex) {
            d = hex_val(s[i]);
            if (d < 0) {
                return -1;
            }
            if (v > 0x0FFFFFFFu) {
                return -2;
            }
            v = (v << 4) | (uint32_t)d;
        } else {
            if (s[i] < '0' || s[i] > '9') {
                return -1;
            }
            d = s[i] - '0';
            if (v > 100000000u) {
                return -2;
            }
            v = v * 10u + (uint32_t)d;
        }
    }
    *out = (int)v;
    return 0;
}

/* 戻り値 0 = 移動した、負 = 拒否 (入力欄は開いたまま)。 */
static int goto_submit(void) {
    int pos = 0;
    if (parse_offset(input_buf, &pos) != 0) {
        refuse("Enter an offset like 0x1F0, 1F0h or 496",
               "0x1F0、1F0h、496 のように"
               "入力してください",
               "hexedit: goto refused (invalid)");
        return -1;
    }
    if (pos > file_len) {
        char line[224];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Offset 0x", "オフセット 0x"));
        append_hex(line, sizeof(line), (uint32_t)pos, 8);
        append_str(line, sizeof(line),
                   L(" is past the end (size ",
                     " は末尾を超えています (大きさ "));
        append_num(line, sizeof(line), file_len);
        append_str(line, sizeof(line), ")");
        copy_str(status, sizeof(status), line);
        gui_log("hexedit: goto refused (out of range)");
        return -1;
    }
    copy_str(goto_text, sizeof(goto_text), input_buf);
    move_cursor(pos, 0);
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "hexedit: goto 0x");
    append_hex(line, sizeof(line), (uint32_t)pos, 8);
    gui_log(line);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Jumped to 0x", "移動しました: 0x"));
    append_hex(status, sizeof(status), (uint32_t)pos, 8);
    return 0;
}

/* ---- クリップボード ---- */

static void copy_selection_hex(void) {
    int lo = sel_lo();
    int hi = sel_hi();
    if (lo == hi) {
        if (cursor >= file_len) {
            set_status("Nothing to copy at the end",
                       "末尾ではコピーするものが"
                       "ありません");
            return;
        }
        lo = cursor;
        hi = cursor + 1;
    }
    int n = hi - lo;
    if (n * 3 - 1 > GUI_TEXTCLIP_MAX) {
        set_status("Selection is too large for the "
                   "clipboard (341 bytes max)",
                   "選択が大きすぎます "
                   "(クリップボード上限 341 バイト)");
        gui_log("hexedit: copy refused (size)");
        return;
    }
    static char clip[GUI_TEXTCLIP_MAX + 1];
    clip[0] = '\0';
    for (int i = lo; i < hi; i++) {
        if (i > lo) {
            append_str(clip, sizeof(clip), " ");
        }
        append_hex(clip, sizeof(clip), buf[i], 2);
    }
    if (gui_textclip_set(clip, g_strlen(clip), 0) != 0) {
        set_status("Copy failed", "コピーに失敗しました");
        return;
    }
    char line[64];
    line[0] = '\0';
    append_str(line, sizeof(line), "hexedit: copied ");
    append_num(line, sizeof(line), n);
    gui_log(line);
    set_status("Copied as hex text",
               "16進文字列としてコピーしました");
}

static void paste_hex(void) {
    static char clip[GUI_TEXTCLIP_MAX + 1];
    long n = gui_textclip_get(clip, sizeof(clip));
    if (n <= 0) {
        set_status("Clipboard is empty",
                   "クリップボードが空です");
        return;
    }
    clip[n] = '\0';
    static uint8_t bytes[512];
    int bn = parse_hex_bytes(clip, bytes, 512);
    if (bn < 0) {
        set_status("Clipboard is not hex bytes "
                   "(like DE AD BE EF)",
                   "クリップボードが16進バイト列では"
                   "ありません (例: DE AD BE EF)");
        gui_log("hexedit: paste refused (invalid)");
        return;
    }
    int end = cursor + bn;
    if (end > FILE_CAP) {
        set_status("Paste would pass the 256KB limit; "
                   "not pasted",
                   "貼り付けると上限 256KB を超えるため"
                   "貼り付けませんでした");
        gui_log("hexedit: paste refused (too large)");
        return;
    }
    int pos = cursor;
    for (int i = 0; i < bn; i++) {
        (void)write_byte_at(pos + i, bytes[i]);
    }
    move_cursor(pos + bn, 0);
    char line[64];
    line[0] = '\0';
    append_str(line, sizeof(line), "hexedit: pasted ");
    append_num(line, sizeof(line), bn);
    gui_log(line);
    set_status("Pasted hex bytes",
               "16進バイト列を貼り付けました");
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

static void input_append_text(const char *s) {
    size_t cur = g_strlen(input_buf);
    size_t i = 0;
    while (s[i] != '\0') {
        int step = u8_step(s + i, (int)g_strlen(s + i));
        if (cur + (size_t)step >= sizeof(input_buf)) {
            set_status("Input is full", "入力欄が上限です");
            break;
        }
        for (int k = 0; k < step; k++) {
            input_buf[cur++] = s[i + k];
        }
        i += (size_t)step;
    }
    input_buf[cur] = '\0';
}

/* 日本語入力は文字列検索・絞り込み・新規名の入力欄
 * だけで使う。16進入力欄では a-f がそのまま届くよう
 * IME へ渡さない。 */
static int ime_wanted(void) {
    return input_kind == INPUT_FIND_TEXT ||
           input_kind == INPUT_FILTER ||
           input_kind == INPUT_NEW_NAME;
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0' && ime_wanted()) {
        input_append_text(ime.commit);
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

/* ---- 描画 ---- */

static void draw_button(int idx, int x, int y,
                        const char *label, int primary) {
    int ch = (int)g_theme.cell_h;
    uint32_t bw = gui_text_aa_w(label, g_theme.aa_body_px) + 18;
    btn_x[idx] = x;
    btn_w[idx] = (int)bw;
    uint32_t face = primary ? g_theme.accent : g_theme.card;
    gui_fill_round((uint32_t)x, (uint32_t)y, bw,
                   (uint32_t)(ch + 4), 6, face);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2), label,
                   primary ? 0xFFFFFF : g_theme.text,
                   (int32_t)face);
}

static void draw_buttons(int w, int y,
                         const char *const *labels, int n) {
    int widths[BTN_N];
    int total = 0;
    for (int i = 0; i < n; i++) {
        widths[i] =
            (int)gui_text_aa_w(labels[i], g_theme.aa_body_px) +
            18;
        total += widths[i] + 6;
    }
    int x = w - 8 - total + 6;
    btn_y = y;
    for (int i = 0; i < n; i++) {
        draw_button(i, x, y, labels[i], i == 0);
        x += widths[i] + 6;
    }
    btn_n = n;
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

static void draw_picker(int w, int y, int bottom) {
    int ch = (int)g_theme.cell_h;
    pick_row_h = ch + 8;
    pick_y0 = y;
    pick_vis = (bottom - y) / pick_row_h;
    if (pick_vis < 1) {
        pick_vis = 1;
    }
    int total = pick_visible_count();
    if (pick_sel >= total) {
        pick_sel = total > 0 ? total - 1 : 0;
    }
    if (pick_sel < pick_scroll) {
        pick_scroll = pick_sel;
    }
    if (pick_sel >= pick_scroll + pick_vis) {
        pick_scroll = pick_sel - pick_vis + 1;
    }
    if (total == 0) {
        gui_text_small(16, (uint32_t)y,
                       L("No matching files. Press n to "
                         "create one.",
                         "該当ファイルがありません。"
                         "n で新規作成できます。"),
                       g_theme.dim, -1);
        return;
    }
    for (int k = pick_scroll;
         k < total && k < pick_scroll + pick_vis; k++) {
        int ei = pick_ent_at(k);
        if (ei < 0) {
            break;
        }
        int ry = y + (k - pick_scroll) * pick_row_h;
        if (k == pick_sel) {
            gui_fill_round(12, (uint32_t)(ry - 3),
                           (uint32_t)(w - 24),
                           (uint32_t)(pick_row_h - 2), 6,
                           g_theme.hover);
        }
        int prot = name_protected(ent_name[ei]);
        gui_text_small(24, (uint32_t)ry, ent_name[ei],
                       prot ? g_theme.dim : g_theme.text, -1);
        char info[160];
        info[0] = '\0';
        append_num(info, sizeof(info), (int)ent_size[ei]);
        append_str(info, sizeof(info), " B");
        if (prot) {
            append_str(info, sizeof(info),
                       L("  (protected: cannot open)",
                         "  (保護ファイル: 開けません)"));
        } else if (ent_size[ei] > (uint32_t)FILE_CAP) {
            append_str(info, sizeof(info),
                       L("  (over 256KB: cannot open)",
                         "  (256KB 超: 開けません)"));
        } else if (g_strlen(ent_name[ei]) > 31) {
            append_str(info, sizeof(info),
                       L("  (name over 31 chars: "
                         "cannot save)",
                         "  (名前が31文字超: "
                         "保存できません)"));
        }
        gui_text_small(w / 2, (uint32_t)ry, info,
                       prot ? 0xC05030 : g_theme.dim, -1);
    }
}

/* 16進欄のバイト i の左端 x。8 バイト目と 9 バイト目
 * の間に 1 文字分の余白を入れる。 */
static int hex_cell_x(int col) {
    return grid_hex_x + col * 3 * grid_unit +
           (col >= 8 ? grid_unit : 0);
}

static void draw_grid(int w, int top, int bottom) {
    int ch = (int)g_theme.cell_h;
    int px = (int)g_theme.aa_body_px;
    /* 76 文字分 (オフセット 9 + 16進 50 + 余白 2 +
     * ASCII 16) が幅に収まるよう文字寸法を落とす。 */
    while (px > 10) {
        int u = (int)gui_text_aa_w("0", (uint32_t)px) + 2;
        if (16 + 77 * u <= w - 8) {
            break;
        }
        px -= 2;
    }
    grid_unit = (int)gui_text_aa_w("0", (uint32_t)px) + 2;
    if (grid_unit < 4) {
        grid_unit = 4;
    }
    grid_off_x = 16;
    grid_hex_x = grid_off_x + 10 * grid_unit;
    grid_ascii_x = hex_cell_x(15) + 3 * grid_unit +
                   2 * grid_unit;
    grid_row_h = ch + 2;
    grid_top = top + grid_row_h; /* 見出し行の下 */
    grid_bottom = bottom;
    grid_vis_rows = (bottom - grid_top) / grid_row_h;
    if (grid_vis_rows < 1) {
        grid_vis_rows = 1;
    }
    /* 見出し行。 */
    gui_text_aa((uint32_t)grid_off_x, (uint32_t)(top + 1),
                L("Offset", "オフセット"), g_theme.dim, -1,
                (uint32_t)px);
    for (int col = 0; col < BYTES_PER_ROW; col++) {
        char label[4];
        label[0] = '\0';
        append_hex(label, sizeof(label), (uint32_t)col, 2);
        gui_text_aa((uint32_t)hex_cell_x(col),
                    (uint32_t)(top + 1), label, g_theme.dim,
                    -1, (uint32_t)px);
    }
    gui_text_aa((uint32_t)grid_ascii_x, (uint32_t)(top + 1),
                "ASCII", g_theme.dim, -1, (uint32_t)px);
    /* カーソル行が見えるようスクロールを寄せる。 */
    int cur_row = cursor / BYTES_PER_ROW;
    if (cur_row < scroll_row) {
        scroll_row = cur_row;
    }
    if (cur_row >= scroll_row + grid_vis_rows) {
        scroll_row = cur_row - grid_vis_rows + 1;
    }
    if (scroll_row < 0) {
        scroll_row = 0;
    }
    int total_rows =
        (file_len + BYTES_PER_ROW) / BYTES_PER_ROW;
    int lo = sel_lo();
    int hi = sel_hi();
    for (int row = 0; row < grid_vis_rows; row++) {
        int r = scroll_row + row;
        if (r >= total_rows) {
            break;
        }
        int ry = grid_top + row * grid_row_h;
        int base = r * BYTES_PER_ROW;
        if (r == cur_row) {
            gui_fill(8, (uint32_t)ry, (uint32_t)(w - 16),
                     (uint32_t)grid_row_h, g_theme.card);
        }
        char off[12];
        off[0] = '\0';
        append_hex(off, sizeof(off), (uint32_t)base, 8);
        gui_text_aa((uint32_t)grid_off_x, (uint32_t)(ry + 1),
                    off,
                    r == cur_row ? g_theme.text : g_theme.dim,
                    -1, (uint32_t)px);
        for (int col = 0; col < BYTES_PER_ROW; col++) {
            int pos = base + col;
            int hx = hex_cell_x(col);
            int ax = grid_ascii_x + col * grid_unit;
            if (pos > file_len) {
                break;
            }
            int selected = pos >= lo && pos < hi;
            int is_cursor = pos == cursor;
            if (selected) {
                gui_fill((uint32_t)(hx - 1), (uint32_t)ry,
                         (uint32_t)(2 * grid_unit + 2),
                         (uint32_t)grid_row_h, g_theme.accent);
                gui_fill((uint32_t)(ax - 1), (uint32_t)ry,
                         (uint32_t)(grid_unit + 2),
                         (uint32_t)grid_row_h, g_theme.accent);
            }
            if (is_cursor) {
                uint32_t face = pane_ascii ? g_theme.hover
                                           : g_theme.accent;
                gui_fill((uint32_t)(hx - 1), (uint32_t)ry,
                         (uint32_t)(2 * grid_unit + 2),
                         (uint32_t)grid_row_h, face);
                face = pane_ascii ? g_theme.accent
                                  : g_theme.hover;
                gui_fill((uint32_t)(ax - 1), (uint32_t)ry,
                         (uint32_t)(grid_unit + 2),
                         (uint32_t)grid_row_h, face);
            }
            char cell[4];
            cell[0] = '\0';
            if (pos == file_len) {
                append_str(cell, sizeof(cell), "__");
            } else if (is_cursor && pending_nibble >= 0) {
                append_hex(cell, sizeof(cell),
                           (uint32_t)pending_nibble, 1);
                append_str(cell, sizeof(cell), "_");
            } else {
                append_hex(cell, sizeof(cell), buf[pos], 2);
            }
            uint32_t fg = (selected || (is_cursor &&
                                        !pane_ascii))
                              ? 0xFFFFFF
                              : g_theme.text;
            if (pos < file_len && buf[pos] == 0 &&
                !selected && !is_cursor) {
                fg = g_theme.dim;
            }
            gui_text_aa((uint32_t)hx, (uint32_t)(ry + 1), cell,
                        fg, -1, (uint32_t)px);
            char ach[2] = {'.', '\0'};
            if (pos < file_len && buf[pos] >= 32 &&
                buf[pos] <= 126) {
                ach[0] = (char)buf[pos];
            }
            if (pos == file_len) {
                ach[0] = '_';
            }
            uint32_t afg = (selected || (is_cursor &&
                                         pane_ascii))
                               ? 0xFFFFFF
                               : g_theme.text;
            if (pos < file_len &&
                (buf[pos] < 32 || buf[pos] > 126) &&
                !selected && !is_cursor) {
                afg = g_theme.dim;
            }
            gui_text_aa((uint32_t)ax, (uint32_t)(ry + 1), ach,
                        afg, -1, (uint32_t)px);
        }
    }
    /* スクロール位置の目安 (右端)。 */
    if (total_rows > grid_vis_rows) {
        int track_h = bottom - grid_top;
        int thumb_h = track_h * grid_vis_rows / total_rows;
        if (thumb_h < 12) {
            thumb_h = 12;
        }
        int thumb_y = grid_top +
                      (track_h - thumb_h) * scroll_row /
                          (total_rows - grid_vis_rows > 0
                               ? total_rows - grid_vis_rows
                               : 1);
        gui_fill((uint32_t)(w - 12), (uint32_t)thumb_y, 4,
                 (uint32_t)thumb_h, g_theme.dim);
    }
}

static void draw_input_bar(int w, int y) {
    if (input_kind == INPUT_NONE ||
        input_kind == INPUT_CONFIRM_SAVE ||
        input_kind == INPUT_CONFIRM_DISCARD) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    gui_fill(8, (uint32_t)y, (uint32_t)(w - 16),
             (uint32_t)(ch + 10), g_theme.title_bg);
    const char *label = "";
    if (input_kind == INPUT_FIND_HEX) {
        label = L("Find hex bytes (Enter = next, "
                  "Ctrl+G = done): ",
                  "16進検索 (Enter = 次、"
                  "Ctrl+G = 終了): ");
    } else if (input_kind == INPUT_FIND_TEXT) {
        label = L("Find text (Enter = next, "
                  "Ctrl+G = done): ",
                  "文字列検索 (Enter = 次、"
                  "Ctrl+G = 終了): ");
    } else if (input_kind == INPUT_GOTO) {
        label = L("Go to offset (0x1F0 / 1F0h / 496, "
                  "Enter = jump, Ctrl+G = cancel): ",
                  "オフセット移動 (0x1F0 / 1F0h / 496、"
                  "Enter = 移動、Ctrl+G = 取消): ");
    } else if (input_kind == INPUT_NEW_NAME) {
        label = L("New file name (Enter = create/open, "
                  "Ctrl+G = cancel): ",
                  "新規ファイル名 (Enter = 作成/開く、"
                  "Ctrl+G = 取消): ");
    } else if (input_kind == INPUT_FILTER) {
        label = L("Filter files (Enter = apply, "
                  "Ctrl+G = clear): ",
                  "ファイル絞り込み (Enter = 適用、"
                  "Ctrl+G = 解除): ");
    }
    char line[INPUT_CAP + 160];
    line[0] = '\0';
    append_str(line, sizeof(line), label);
    append_str(line, sizeof(line), input_buf);
    append_str(line, sizeof(line), "_");
    gui_text_small(16, (uint32_t)(y + 5), line, g_theme.text,
                   -1);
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
    gui_text_small(8, 10,
                   mode == MODE_PICK
                       ? L("Hex Editor - choose a file",
                           "16進エディター - ファイル選択")
                       : L("Hex Editor", "16進エディター"),
                   g_theme.accent, -1);
    if (mode == MODE_PICK) {
        const char *labels[3] = {
            L("New (n)", "新規 (n)"),
            L("Refresh (r)", "更新 (r)"),
            L("Filter (Ctrl+F)", "絞り込み (Ctrl+F)")};
        draw_buttons(w, 6, labels, 3);
    } else {
        const char *labels[5] = {
            L("Save (F6)", "保存 (F6)"),
            L("Files (Ctrl+G)", "一覧 (Ctrl+G)"),
            L("Hex find (Ctrl+F)", "16進検索 (Ctrl+F)"),
            L("Text find (Alt+T)", "文字列検索 (Alt+T)"),
            L("Go to (Alt+G)", "移動 (Alt+G)")};
        draw_buttons(w, 6, labels, 5);
    }
    int y = 6 + ch + 10;
    int status_h = 2 * ch + 14;
    int input_h = (input_kind != INPUT_NONE &&
                   input_kind != INPUT_CONFIRM_SAVE &&
                   input_kind != INPUT_CONFIRM_DISCARD)
                      ? ch + 16
                      : 0;
    int bottom = h - status_h - input_h;
    if (mode == MODE_PICK) {
        if (pick_filter[0] != '\0') {
            char line[160];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       L("Filter: ", "絞り込み: "));
            append_str(line, sizeof(line), pick_filter);
            append_str(line, sizeof(line),
                       L("  (Ctrl+F changes it)",
                         "  (Ctrl+F で変更)"));
            gui_text_small(16, (uint32_t)y, line,
                           g_theme.accent, -1);
            y += ch + 4;
        }
        draw_picker(w, y, bottom);
    } else {
        draw_grid(w, y, bottom);
    }
    if (input_h > 0) {
        draw_input_bar(w, bottom + 4);
    }
    int sy = h - status_h;
    gui_fill(0, (uint32_t)sy, (uint32_t)w,
             (uint32_t)status_h, g_theme.card);
    char line1[384];
    line1[0] = '\0';
    if (status[0] != '\0') {
        append_str(line1, sizeof(line1), status);
        append_str(line1, sizeof(line1), "   ");
    }
    if (mode == MODE_EDIT) {
        append_str(line1, sizeof(line1), file_name);
        append_str(line1, sizeof(line1), "  ");
        append_num(line1, sizeof(line1), file_len);
        append_str(line1, sizeof(line1), " B  0x");
        append_hex(line1, sizeof(line1), (uint32_t)cursor,
                   8);
        append_str(line1, sizeof(line1), " (");
        append_num(line1, sizeof(line1), cursor);
        append_str(line1, sizeof(line1), ")");
        if (cursor < file_len) {
            append_str(line1, sizeof(line1), "  = 0x");
            append_hex(line1, sizeof(line1), buf[cursor], 2);
            append_str(line1, sizeof(line1), " (");
            append_num(line1, sizeof(line1), buf[cursor]);
            append_str(line1, sizeof(line1), ")");
            if (buf[cursor] >= 32 && buf[cursor] <= 126) {
                append_str(line1, sizeof(line1), " '");
                char s[2] = {(char)buf[cursor], '\0'};
                append_str(line1, sizeof(line1), s);
                append_str(line1, sizeof(line1), "'");
            }
        } else {
            append_str(line1, sizeof(line1),
                       L("  (end)", "  (末尾)"));
        }
        if (sel_lo() != sel_hi()) {
            append_str(line1, sizeof(line1),
                       L("  sel ", "  選択 "));
            append_num(line1, sizeof(line1),
                       sel_hi() - sel_lo());
            append_str(line1, sizeof(line1), " B");
        }
        append_str(line1, sizeof(line1),
                   pane_ascii ? "  [ASCII]" : "  [HEX]");
        if (dirty) {
            append_str(line1, sizeof(line1),
                       L("  (unsaved)", "  (未保存)"));
        }
        if (ime.on) {
            append_str(line1, sizeof(line1), "  [IME]");
        }
    }
    gui_text_small(12, (uint32_t)(sy + 5), line1,
                   g_theme.text, -1);
    gui_text_small(
        12, (uint32_t)(sy + 7 + ch),
        mode == MODE_PICK
            ? L("Enter = open, n = new, Ctrl+F = filter, "
                "r = refresh, Esc = terminal. "
                "Limit: 256KB/file.",
                "Enter = 開く、n = 新規、Ctrl+F = 絞り込み、"
                "r = 更新、Esc = ターミナル。"
                "上限: 1ファイル256KB。")
            : L("Hex digits edit, Tab = ASCII pane, "
                "F6 save, Ctrl+F hex find, Alt+T text "
                "find, Alt+G go to, Alt+I insert, "
                "Alt+D delete, Ctrl+Z undo, Ctrl+C/V "
                "copy/paste, Ctrl+G files, F9 IME. "
                "Limit: 256KB.",
                "16進数字で編集、Tab = ASCII欄、"
                "F6 保存、Ctrl+F 16進検索、"
                "Alt+T 文字列検索、Alt+G 移動、"
                "Alt+I 挿入、Alt+D 削除、"
                "Ctrl+Z 取り消し、Ctrl+C/V コピー/貼付、"
                "Ctrl+G 一覧、F9 日本語入力。"
                "上限: 256KB。"),
        0xC05030, -1);
    draw_ime_panel(sy);
}

/* ---- キー ---- */

static void start_input(int kind, const char *initial) {
    input_kind = kind;
    copy_str(input_buf, sizeof(input_buf), initial);
}

static void on_key_input(int c) {
    if (input_kind == INPUT_CONFIRM_SAVE) {
        if (c == 'y' || c == 'Y') {
            input_kind = INPUT_NONE;
            save_file();
        } else if (c == 'n' || c == 'N') {
            input_kind = INPUT_NONE;
            set_status("Save cancelled",
                       "保存を取り消しました");
            gui_log("hexedit: save cancelled");
        }
        return;
    }
    if (input_kind == INPUT_CONFIRM_DISCARD) {
        if (c == 'y' || c == 'Y') {
            input_kind = INPUT_NONE;
            gui_log("hexedit: discarded unsaved changes");
            goto_picker();
        } else if (c == 'n' || c == 'N') {
            input_kind = INPUT_NONE;
            set_status("Staying in the editor",
                       "編集を続けます");
            gui_log("hexedit: discard cancelled");
        }
        return;
    }
    if (c == K_CTRL_G) {
        if (ime.active && ime_wanted()) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_CANCEL;
            (void)gui_ime(&ime);
            return;
        }
        if (input_kind == INPUT_FILTER) {
            pick_filter[0] = '\0';
            pick_sel = 0;
            pick_scroll = 0;
            set_status("Filter cleared",
                       "絞り込みを解除しました");
        } else {
            set_status("Cancelled", "取り消しました");
        }
        input_kind = INPUT_NONE;
        return;
    }
    if (c == K_CTRL_V) {
        static char clip[GUI_TEXTCLIP_MAX + 1];
        long n = gui_textclip_get(clip, sizeof(clip));
        if (n > 0) {
            clip[n] = '\0';
            /* 制御文字を落として入力欄へ足す。 */
            char clean[INPUT_CAP];
            int wpos = 0;
            for (long i = 0; i < n &&
                             wpos + 1 < (int)sizeof(clean);
                 i++) {
                if ((uint8_t)clip[i] >= 32) {
                    clean[wpos++] = clip[i];
                }
            }
            clean[wpos] = '\0';
            input_append_text(clean);
        }
        return;
    }
    if ((c == '\n' || c == '\r') && !ime.active) {
        int kind = input_kind;
        if (kind == INPUT_FIND_HEX) {
            find_hex_submit();
            return; /* 検索バーは開いたまま */
        }
        if (kind == INPUT_FIND_TEXT) {
            find_text_submit();
            return;
        }
        if (kind == INPUT_GOTO) {
            if (goto_submit() == 0) {
                input_kind = INPUT_NONE;
            }
            return;
        }
        input_kind = INPUT_NONE;
        if (kind == INPUT_NEW_NAME) {
            new_file(input_buf);
        } else if (kind == INPUT_FILTER) {
            copy_str(pick_filter, sizeof(pick_filter),
                     input_buf);
            pick_sel = 0;
            pick_scroll = 0;
            char line[64];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "hexedit: filter matches ");
            append_num(line, sizeof(line),
                       pick_visible_count());
            gui_log(line);
            set_status("Filter applied (Enter opens)",
                       "絞り込みました (Enter で開く)");
        }
        return;
    }
    if (ime_try_feed(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        size_t n = g_strlen(input_buf);
        if (n > 0) {
            n--;
            while (n > 0 &&
                   ((uint8_t)input_buf[n] & 0xC0) == 0x80) {
                n--;
            }
            input_buf[n] = '\0';
        }
        return;
    }
    if (c >= 32 && c <= 126) {
        if (input_kind == INPUT_NEW_NAME &&
            !(c == '.' || c == '-' || c == '_' || c == '/' ||
              (c >= 'A' && c <= 'Z') ||
              (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9'))) {
            return;
        }
        char s[2] = {(char)c, '\0'};
        input_append_text(s);
    }
}

static void edit_hex_digit(int v) {
    if (pending_nibble < 0) {
        /* 上位桁: まず仮の値で書き換え/追加する。 */
        if (!write_byte_at(cursor, (uint8_t)(v << 4))) {
            refuse("File is at the 256KB limit; "
                   "cannot add bytes",
                   "上限 256KB に達しているため"
                   "追加できません",
                   "hexedit: edit refused (too large)");
            return;
        }
        pending_nibble = v;
        anchor = cursor;
        set_status("Type the second hex digit",
                   "16進の2桁目を入力してください");
        return;
    }
    int pos = cursor;
    uint8_t byte = (uint8_t)((pending_nibble << 4) | v);
    /* 上位桁入力時の取り消し記録をそのまま使うため、
     * ここでは直接書く。 */
    buf[pos] = byte;
    dirty = 1;
    pending_nibble = -1;
    log_edit(pos, byte);
    move_cursor(pos + 1, 0);
    set_status("Edited", "編集しました");
}

static void edit_ascii_byte(uint8_t v) {
    int pos = cursor;
    if (!write_byte_at(pos, v)) {
        refuse("File is at the 256KB limit; "
               "cannot add bytes",
               "上限 256KB に達しているため"
               "追加できません",
               "hexedit: edit refused (too large)");
        return;
    }
    log_edit(pos, v);
    move_cursor(pos + 1, 0);
    set_status("Edited", "編集しました");
}

static void delete_selection_or_byte(void) {
    int lo = sel_lo();
    int hi = sel_hi();
    if (lo != hi) {
        /* 後ろから消すと取り消しが順に効く。 */
        for (int pos = hi - 1; pos >= lo; pos--) {
            delete_byte_at(pos);
        }
        move_cursor(lo, 0);
        gui_log("hexedit: deleted selection");
        set_status("Deleted selection", "選択を削除しました");
        return;
    }
    if (cursor >= file_len) {
        set_status("Nothing to delete at the end",
                   "末尾では削除するものがありません");
        return;
    }
    int pos = cursor;
    delete_byte_at(pos);
    move_cursor(pos, 0);
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line),
               "hexedit: deleted byte at 0x");
    append_hex(line, sizeof(line), (uint32_t)pos, 8);
    gui_log(line);
    set_status("Deleted byte", "1バイト削除しました");
}

static void on_key_edit(int c) {
    switch (c) {
    case KEY_F6:
        pending_nibble = -1;
        request_save();
        return;
    case K_CTRL_G:
        pending_nibble = -1;
        if (dirty) {
            input_kind = INPUT_CONFIRM_DISCARD;
            set_status("Unsaved changes. Discard them and "
                       "go to the file list? "
                       "(y = discard, n = stay)",
                       "未保存の変更があります。破棄して"
                       "一覧へ戻りますか "
                       "(y = 破棄、n = 戻らない)");
            gui_log("hexedit: discard confirm asked");
        } else {
            goto_picker();
        }
        return;
    case K_CTRL_F:
        start_input(INPUT_FIND_HEX, find_hex_text);
        return;
    case K_ALT_T:
        start_input(INPUT_FIND_TEXT, find_text_text);
        return;
    case K_ALT_G:
        start_input(INPUT_GOTO, goto_text);
        return;
    case K_CTRL_C:
        copy_selection_hex();
        return;
    case K_CTRL_V:
        paste_hex();
        return;
    case K_CTRL_Z:
        undo_apply();
        return;
    case K_ALT_I: {
        int pos = cursor;
        if (!insert_byte_at(pos, 0)) {
            refuse("File is at the 256KB limit; "
                   "cannot insert",
                   "上限 256KB に達しているため"
                   "挿入できません",
                   "hexedit: insert refused (too large)");
            return;
        }
        char line[96];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   "hexedit: inserted byte at 0x");
        append_hex(line, sizeof(line), (uint32_t)pos, 8);
        gui_log(line);
        move_cursor(pos, 0);
        set_status("Inserted 00 byte (type to edit it)",
                   "00 バイトを挿入しました "
                   "(入力で編集できます)");
        return;
    }
    case K_ALT_D:
        delete_selection_or_byte();
        return;
    case '\t':
        pane_ascii = !pane_ascii;
        pending_nibble = -1;
        set_status(pane_ascii ? "ASCII pane (type text, "
                                "Tab = back to hex)"
                              : "Hex pane (type hex "
                                "digits, Tab = ASCII)",
                   pane_ascii ? "ASCII欄 (文字入力、"
                                "Tab で16進欄へ)"
                              : "16進欄 (16進数字入力、"
                                "Tab で ASCII欄へ)");
        gui_log(pane_ascii ? "hexedit: pane ascii"
                           : "hexedit: pane hex");
        return;
    case KEY_LEFT:
        move_cursor(cursor - 1, 0);
        return;
    case KEY_RIGHT:
        move_cursor(cursor + 1, 0);
        return;
    case KEY_UP:
        move_cursor(cursor - BYTES_PER_ROW, 0);
        return;
    case KEY_DOWN:
        move_cursor(cursor + BYTES_PER_ROW, 0);
        return;
    case K_SHIFT_LEFT:
        move_cursor(cursor - 1, 1);
        return;
    case K_SHIFT_RIGHT:
        move_cursor(cursor + 1, 1);
        return;
    case K_SHIFT_UP:
        move_cursor(cursor - BYTES_PER_ROW, 1);
        return;
    case K_SHIFT_DOWN:
        move_cursor(cursor + BYTES_PER_ROW, 1);
        return;
    case KEY_PGUP:
        move_cursor(cursor - BYTES_PER_ROW *
                                 (grid_vis_rows > 1
                                      ? grid_vis_rows - 1
                                      : 1),
                    0);
        return;
    case KEY_PGDN:
        move_cursor(cursor + BYTES_PER_ROW *
                                 (grid_vis_rows > 1
                                      ? grid_vis_rows - 1
                                      : 1),
                    0);
        return;
    case K_HOME:
        move_cursor(cursor - cursor % BYTES_PER_ROW, 0);
        return;
    case K_SHIFT_HOME:
        move_cursor(cursor - cursor % BYTES_PER_ROW, 1);
        return;
    case K_END: {
        int row_end = cursor - cursor % BYTES_PER_ROW +
                      BYTES_PER_ROW - 1;
        move_cursor(row_end, 0);
        return;
    }
    case K_SHIFT_END: {
        int row_end = cursor - cursor % BYTES_PER_ROW +
                      BYTES_PER_ROW - 1;
        move_cursor(row_end, 1);
        return;
    }
    case '\b':
    case 0x7F:
        if (sel_lo() != sel_hi()) {
            delete_selection_or_byte();
            return;
        }
        if (cursor == 0) {
            set_status("Nothing before the cursor",
                       "カーソルの前に何もありません");
            return;
        }
        {
            int pos = cursor - 1;
            delete_byte_at(pos);
            move_cursor(pos, 0);
            char line[96];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "hexedit: deleted byte at 0x");
            append_hex(line, sizeof(line), (uint32_t)pos, 8);
            gui_log(line);
            set_status("Deleted byte",
                       "1バイト削除しました");
        }
        return;
    default:
        break;
    }
    if (pane_ascii) {
        if (c == '\n' || c == '\r') {
            edit_ascii_byte('\n');
            return;
        }
        if (c >= 32 && c <= 126) {
            edit_ascii_byte((uint8_t)c);
        }
        return;
    }
    int v = hex_val(c);
    if (v >= 0) {
        edit_hex_digit(v);
    }
}

static void on_key_pick(int c) {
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
        pick_sel += pick_vis > 1 ? pick_vis - 1 : 1;
        if (pick_sel >= total) {
            pick_sel = total > 0 ? total - 1 : 0;
        }
        return;
    case KEY_PGUP:
        pick_sel -= pick_vis > 1 ? pick_vis - 1 : 1;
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
    case '\r': {
        int ei = pick_ent_at(pick_sel);
        if (ei >= 0) {
            open_file(ent_name[ei], ent_size[ei]);
        }
        return;
    }
    case 'n':
    case 'N':
        start_input(INPUT_NEW_NAME, "");
        return;
    case 'r':
    case 'R':
        refresh_files();
        set_status("List refreshed", "一覧を更新しました");
        return;
    case K_CTRL_F:
        start_input(INPUT_FILTER, pick_filter);
        return;
    default:
        break;
    }
}

static void on_key(int c) {
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (input_kind != INPUT_NONE) {
        on_key_input(c);
        return;
    }
    if (mode == MODE_PICK) {
        on_key_pick(c);
    } else {
        on_key_edit(c);
    }
}

/* ---- クリック ---- */

/* クリック位置からバイト位置と欄を求める。範囲外は -1。 */
static int pos_at_point(int x, int y, int *ascii_out) {
    if (y < grid_top || y >= grid_bottom ||
        grid_row_h <= 0 || grid_unit <= 0) {
        return -1;
    }
    int row = scroll_row + (y - grid_top) / grid_row_h;
    int base = row * BYTES_PER_ROW;
    if (x >= grid_ascii_x) {
        int col = (x - grid_ascii_x) / grid_unit;
        if (col < 0 || col >= BYTES_PER_ROW) {
            return -1;
        }
        *ascii_out = 1;
        int pos = base + col;
        return pos <= file_len ? pos : file_len;
    }
    for (int col = 0; col < BYTES_PER_ROW; col++) {
        int hx = hex_cell_x(col);
        if (x >= hx - 1 && x < hx + 2 * grid_unit + 1) {
            *ascii_out = 0;
            int pos = base + col;
            return pos <= file_len ? pos : file_len;
        }
    }
    return -1;
}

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
                input_append_text(ime.commit);
            }
        }
        return;
    }
    if (y >= btn_y && y < btn_y + ch + 4) {
        for (int i = 0; i < btn_n; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (input_kind != INPUT_NONE) {
                    return;
                }
                if (mode == MODE_PICK) {
                    if (i == 0) {
                        on_key_pick('n');
                    } else if (i == 1) {
                        on_key_pick('r');
                    } else {
                        start_input(INPUT_FILTER,
                                    pick_filter);
                    }
                } else if (i == 0) {
                    on_key_edit(KEY_F6);
                } else if (i == 1) {
                    on_key_edit(K_CTRL_G);
                } else if (i == 2) {
                    start_input(INPUT_FIND_HEX,
                                find_hex_text);
                } else if (i == 3) {
                    start_input(INPUT_FIND_TEXT,
                                find_text_text);
                } else {
                    start_input(INPUT_GOTO, goto_text);
                }
                return;
            }
        }
    }
    if (input_kind != INPUT_NONE) {
        return;
    }
    if (mode == MODE_PICK) {
        int k = pick_scroll +
                (y - pick_y0) / (pick_row_h > 0
                                     ? pick_row_h
                                     : 1);
        if (y >= pick_y0 && k >= 0 &&
            k < pick_visible_count()) {
            if (k == pick_sel) {
                int ei = pick_ent_at(k);
                if (ei >= 0) {
                    open_file(ent_name[ei], ent_size[ei]);
                }
            } else {
                pick_sel = k;
            }
        }
        return;
    }
    int ascii = 0;
    int pos = pos_at_point(x, y, &ascii);
    if (pos >= 0) {
        pane_ascii = ascii;
        move_cursor(pos, 0);
        char line[96];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   "hexedit: cursor 0x");
        append_hex(line, sizeof(line), (uint32_t)pos, 8);
        gui_log(line);
    }
}

static void on_move(int x, int y, uint32_t buttons) {
    if (mode != MODE_EDIT || input_kind != INPUT_NONE) {
        return;
    }
    if ((buttons & 1u) == 0) {
        return;
    }
    int ascii = pane_ascii;
    int pos = pos_at_point(x, y, &ascii);
    if (pos >= 0) {
        /* ドラッグで選択を広げる (起点はクリック位置)。 */
        cursor = pos;
        pending_nibble = -1;
    }
}

void app_main(void) {
    gui_log("hexedit: isolated app started");
    refresh_files();
    ime_query();
    set_status("Choose a file (Enter opens, n = new)",
               "ファイルを選んでください "
               "(Enter = 開く、n = 新規)");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("hexedit: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("hexedit: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        if (ev.type == GUI_EV_MOVE) {
            on_move((int)ev.x, (int)ev.y, ev.code);
        }
        draw();
    }
}
