/* PrismOS — データベースブラウザー (分離ゲスト)
 *
 * 110 本プログラム第 28 弾。純ロジック型の分離
 * ゲストで、新規 GUI syscall は使わない。SQLite
 * ファイル形式の解析は kernel/dbcore.c を取り込んで
 * 使い、ファイル読み取りはファイル syscall、IME は
 * F9 橋渡し、コピー / 貼り付けはクリップボード
 * syscall を使う。開くと組み込みの sample.db を
 * 表示する (無ければ空の状態)。
 *
 * できること:
 *   テーブル / ビュー一覧、スキーマ表示 (CREATE 文・
 *   列名・型名・主キー・索引・トリガー)、行データの
 *   表形式表示、列の表示 / 非表示 (SELECT の列選択
 *   相当)、WHERE 相当の絞り込み (列・演算子・値。
 *   = != < <= > >=、含む、NULL である / でない)、
 *   列での並び替え (昇順 / 降順 / なし)、表示件数
 *   の制限、選択行のタブ区切りコピー。
 *
 * 読み取り専用である理由 (画面にも表示):
 *   INSERT / UPDATE / DELETE は B-tree の分割・併合、
 *   索引の維持、空きページ管理、ジャーナルまで
 *   揃わないとファイルを壊す。中途半端な書き込みで
 *   データベースを破損させるより、読み取りに徹する。
 *   WAL ファイル (-wal) の併合もしないため、WAL
 *   モードの本体だけでは最新でない場合がある
 *   (画面に警告を出す)。式の評価 (生成列 VIRTUAL・
 *   ビューの中身・既定値) はしない。照合は BINARY
 *   のみ。数値列の絞り込みは数値として、テキスト列
 *   は文字列として比べる (列の型親和性までは再現
 *   しない)。
 *
 * 上限 (画面にも表示し、超過時は理由を出して
 * 拒否する。黙って切り捨てない): ファイル
 * 262144 バイト、スキーマ 48 件、列 24 列、表示行
 * 1024 行 (一致行がそれを超えたら件数だけ数えて
 * その旨を表示)、ファイル一覧 256 件、クリップ
 * ボード 1023 バイト。保護ファイルは一覧に明示
 * して開けない (ファイル syscall 側でも拒否)。
 */
#include "guilib.h"

#include "../kernel/dbcore.h"
#include "../kernel/dbcore.c"

#define DB_FILE_CAP 262144
#define ARENA_CAP 196608
#define MAX_ROWS 1024
#define MAX_ENT 256
#define NAME_CAP 64
#define FILTER_CAP 128
#define TABLE_LIST_W 216

#define K_CTRL_C 0xB2
#define K_CTRL_F 0xB5
#define K_CTRL_G 0xB6
#define K_CTRL_V 0xA2
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
/* Alt+英字は 0xD2 + (英字 - 'a')。 */
#define K_ALT_A (0xD2 + ('a' - 'a'))
#define K_ALT_C (0xD2 + ('c' - 'a'))
#define K_ALT_F (0xD2 + ('f' - 'a'))
#define K_ALT_K (0xD2 + ('k' - 'a'))
#define K_ALT_L (0xD2 + ('l' - 'a'))
#define K_ALT_O (0xD2 + ('o' - 'a'))
#define K_ALT_R (0xD2 + ('r' - 'a'))
#define K_ALT_S (0xD2 + ('s' - 'a'))
#define K_ALT_T (0xD2 + ('t' - 'a'))

enum { FOCUS_TABLES = 0, FOCUS_ROWS, FOCUS_FILTER };
enum { VIEW_ROWS = 0, VIEW_SCHEMA };

static uint8_t db_buf[DB_FILE_CAP];
static int db_len;
static int db_loaded;
static char db_name[NAME_CAP];
static db_info info;
static db_object objects[DB_MAX_OBJECTS];
static int nobjects;
/* 一覧に出す対象 (table と view) の objects 内位置。 */
static int list_idx[DB_MAX_OBJECTS];
static int list_count;
static int table_sel;

static db_column cols[DB_MAX_COLS];
static int ncols;
static int cols_truncated;
static int table_without_rowid;
static int table_virtual;
static int col_visible[DB_MAX_COLS];
static int col_sel;

static uint8_t arena[ARENA_CAP];
static size_t arena_used;
static struct {
    int64_t rowid;
    int has_rowid;
    uint32_t off;
    uint32_t len;
} rows[MAX_ROWS];
static int row_order[MAX_ROWS];
static int nrows;       /* 保持している行数 */
static int matched;     /* 絞り込み一致の総数 */
static int rows_truncated;
static int row_sel;
static int row_scroll;
static uint8_t scan_scratch[65536];

static int view_mode = VIEW_ROWS;
static int focus_pane = FOCUS_TABLES;
static int schema_scroll;

static char filter_text[FILTER_CAP];
static int filter_op = DB_OP_CONTAINS;
static int filter_active;
static int sort_col = -1;
static int sort_dir; /* 1=昇順 -1=降順 0=なし */
static int limit_rows; /* 0=制限なし */

static char status[256];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* ファイル選択。 */
static int picker_open;
static char ent_name[MAX_ENT][NAME_CAP];
static uint32_t ent_size[MAX_ENT];
static int ent_count;
static int ent_total;
static int pick_sel;
static int pick_scroll;
static char pick_filter[FILTER_CAP];
static int filter_editing;

/* 描画時に記録する配置 (クリック判定用)。 */
#define BTN_COUNT 6
static int geo_btn_x[BTN_COUNT];
static int geo_btn_w[BTN_COUNT];
static int geo_btn_y;
static int geo_btn_h;
static int geo_list_x, geo_list_y, geo_list_w, geo_list_h;
static int geo_list_row_y, geo_list_vis;
static int geo_main_x, geo_main_y, geo_main_w, geo_main_h;
static int geo_head_y, geo_rows_y, geo_row_vis;
static int geo_filter_x, geo_filter_y, geo_filter_w;
static int geo_filter_h;
static int geo_col_x[DB_MAX_COLS];
static int geo_col_w[DB_MAX_COLS];
static int geo_pick_x, geo_pick_y, geo_pick_w, geo_pick_h;
static int geo_pick_row_y, geo_pick_vis;

#define COL_ERR_FG 0xB03030u
#define COL_WARN_FG 0xC05030u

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

static const db_object *current_object(void) {
    if (!db_loaded || table_sel < 0 ||
        table_sel >= list_count) {
        return NULL;
    }
    return &objects[list_idx[table_sel]];
}

static int current_is_view(void) {
    const db_object *o = current_object();
    return o != NULL && str_eq(o->type, "view");
}

static const char *op_label(int op) {
    static const char *const en[] = {
        "=", "!=", "<", "<=", ">", ">=",
        "contains", "is NULL", "is not NULL"};
    static const char *const ja[] = {
        "=", "!=", "<", "<=", ">", ">=",
        "含む", "NULLである", "NULLでない"};
    if (op < 0 || op > DB_OP_NOT_NULL) {
        return "=";
    }
    return LANG_JA ? ja[op] : en[op];
}

static const char *op_log_name(int op) {
    static const char *const names[] = {
        "eq", "ne", "lt", "le", "gt", "ge",
        "contains", "isnull", "notnull"};
    if (op < 0 || op > DB_OP_NOT_NULL) {
        return "eq";
    }
    return names[op];
}

/* ---- 行の読み込み ---- */

static int decl_is_real(const char *decl) {
    return contains_ci(decl, "REAL") ||
           contains_ci(decl, "FLOA") ||
           contains_ci(decl, "DOUB");
}

/* セルの表示文字列。生成列 VIRTUAL は値が無い旨、
 * REAL 列に整数で保存された値は小数表示にする
 * (本来の表示に合わせる)。 */
static void format_cell(int row, int col, char *out,
                        size_t cap, int *out_type) {
    out[0] = '\0';
    if (out_type != NULL) {
        *out_type = DB_VAL_NULL;
    }
    if (col < 0 || col >= ncols || row < 0 || row >= nrows) {
        return;
    }
    if (cols[col].generated == 1) {
        copy_str(out, cap,
                 L("(generated)", "(生成列)"));
        return;
    }
    int idx = db_record_index(cols, ncols, col,
                              table_without_rowid);
    int type = DB_VAL_NULL;
    int trunc = 0;
    int rc = db_format_value(
        info.encoding, arena + rows[row].off, rows[row].len,
        idx, rows[row].rowid, cols[col].rowid_alias, out,
        cap, &type, &trunc);
    if (rc < 0) {
        copy_str(out, cap, L("(unreadable)", "(読めません)"));
        return;
    }
    if (out_type != NULL) {
        *out_type = type;
    }
    if (type == DB_VAL_INT && decl_is_real(cols[col].decl)) {
        append_str(out, cap, ".0");
    }
    if (trunc) {
        append_str(out, cap, "...");
    }
}

static int row_matches(int64_t rowid,
                       const uint8_t *payload, size_t len) {
    if (!filter_active) {
        return 1;
    }
    if (col_sel < 0 || col_sel >= ncols) {
        return 1;
    }
    if (cols[col_sel].generated == 1) {
        return 0;
    }
    int idx = db_record_index(cols, ncols, col_sel,
                              table_without_rowid);
    return db_value_matches(info.encoding, payload, len, idx,
                            rowid,
                            cols[col_sel].rowid_alias,
                            filter_op, filter_text);
}

static int collect_cb(void *ctx, int64_t rowid,
                      int has_rowid,
                      const uint8_t *payload, size_t len) {
    (void)ctx;
    if (!row_matches(rowid, payload, len)) {
        return 1;
    }
    matched++;
    if (nrows >= MAX_ROWS ||
        arena_used + len > ARENA_CAP) {
        rows_truncated = 1;
        return 1; /* 数えるだけ続ける */
    }
    for (size_t i = 0; i < len; i++) {
        arena[arena_used + i] = payload[i];
    }
    rows[nrows].rowid = rowid;
    rows[nrows].has_rowid = has_rowid;
    rows[nrows].off = (uint32_t)arena_used;
    rows[nrows].len = (uint32_t)len;
    nrows++;
    arena_used += len;
    return 1;
}

static int shown_rows(void) {
    int n = nrows;
    if (limit_rows > 0 && n > limit_rows) {
        n = limit_rows;
    }
    return n;
}

static void sort_rows(void) {
    for (int i = 0; i < nrows; i++) {
        row_order[i] = i;
    }
    if (sort_dir == 0 || sort_col < 0 || sort_col >= ncols ||
        cols[sort_col].generated == 1) {
        return;
    }
    int idx = db_record_index(cols, ncols, sort_col,
                              table_without_rowid);
    /* 挿入ソート (最大 1024 行)。同値は元の順序を保つ。 */
    for (int i = 1; i < nrows; i++) {
        int cur = row_order[i];
        int j = i - 1;
        while (j >= 0) {
            int other = row_order[j];
            int cmp = db_compare_values(
                info.encoding, arena + rows[other].off,
                rows[other].len, idx, rows[other].rowid,
                cols[sort_col].rowid_alias,
                arena + rows[cur].off, rows[cur].len, idx,
                rows[cur].rowid,
                cols[sort_col].rowid_alias);
            if (sort_dir < 0) {
                cmp = -cmp;
            }
            if (cmp <= 0) {
                break;
            }
            row_order[j + 1] = other;
            j--;
        }
        row_order[j + 1] = cur;
    }
}

/* 選択中の表の列と行を取り直す。log_reason があれば
 * 結果をログへ出す (テストが件数で検証する)。 */
static void reload_table(const char *log_reason) {
    nrows = 0;
    matched = 0;
    rows_truncated = 0;
    arena_used = 0;
    row_sel = 0;
    row_scroll = 0;
    schema_scroll = 0;
    const db_object *o = current_object();
    if (o == NULL) {
        ncols = 0;
        return;
    }
    int virt = 0;
    int trunc = 0;
    int wr = 0;
    (void)db_parse_columns(o->sql, cols, DB_MAX_COLS,
                           &ncols, &wr, &virt, &trunc);
    table_without_rowid = wr;
    table_virtual = virt;
    cols_truncated = trunc;
    if (col_sel >= ncols) {
        col_sel = ncols > 0 ? ncols - 1 : 0;
    }
    if (sort_col >= ncols) {
        sort_col = -1;
        sort_dir = 0;
    }
    if (current_is_view() || virt || o->rootpage == 0) {
        if (log_reason != NULL) {
            char line[192];
            line[0] = '\0';
            append_str(line, sizeof(line), "dbbrowser: ");
            append_str(line, sizeof(line), log_reason);
            append_str(line, sizeof(line), " ");
            append_str(line, sizeof(line), o->name);
            append_str(line, sizeof(line), " rows=0 cols=");
            append_num(line, sizeof(line), ncols);
            gui_log(line);
        }
        return;
    }
    uint32_t got = 0;
    int rc = db_scan(db_buf, (size_t)db_len, &info,
                     o->rootpage, wr, scan_scratch,
                     sizeof(scan_scratch), collect_cb, NULL,
                     &got);
    if (rc != DB_OK) {
        set_status("Table data is damaged or too large; "
                   "rows shown may be incomplete",
                   "表データが壊れているか大きすぎます。"
                   "表示行は不完全な場合があります");
        char line[192];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   "dbbrowser: scan failed table=");
        append_str(line, sizeof(line), o->name);
        append_str(line, sizeof(line), " rc=");
        append_num(line, sizeof(line), rc);
        append_str(line, sizeof(line), " rows=");
        append_num(line, sizeof(line), nrows);
        gui_log(line);
    }
    sort_rows();
    if (log_reason != NULL) {
        char line[256];
        line[0] = '\0';
        append_str(line, sizeof(line), "dbbrowser: ");
        append_str(line, sizeof(line), log_reason);
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), o->name);
        append_str(line, sizeof(line), " rows=");
        append_num(line, sizeof(line), shown_rows());
        append_str(line, sizeof(line), " matched=");
        append_num(line, sizeof(line), matched);
        append_str(line, sizeof(line), " cols=");
        append_num(line, sizeof(line), ncols);
        if (filter_active && col_sel >= 0 &&
            col_sel < ncols) {
            append_str(line, sizeof(line), " filter=");
            append_str(line, sizeof(line),
                       cols[col_sel].name);
            append_str(line, sizeof(line), ":");
            append_str(line, sizeof(line),
                       op_log_name(filter_op));
        }
        if (sort_dir != 0 && sort_col >= 0 &&
            sort_col < ncols) {
            append_str(line, sizeof(line), " sort=");
            append_str(line, sizeof(line),
                       cols[sort_col].name);
            append_str(line, sizeof(line),
                       sort_dir > 0 ? ":asc" : ":desc");
        }
        if (limit_rows > 0) {
            append_str(line, sizeof(line), " limit=");
            append_num(line, sizeof(line), limit_rows);
        }
        if (rows_truncated) {
            append_str(line, sizeof(line), " truncated=1");
        }
        gui_log(line);
    }
}

static void reset_view_state(void) {
    for (int i = 0; i < DB_MAX_COLS; i++) {
        col_visible[i] = 1;
    }
    col_sel = 0;
    filter_text[0] = '\0';
    filter_op = DB_OP_CONTAINS;
    filter_active = 0;
    sort_col = -1;
    sort_dir = 0;
    limit_rows = 0;
    view_mode = VIEW_ROWS;
}

/* db_buf の中身を解析して一覧を作る。失敗したら
 * db_loaded は前のままにせず 0 にする。 */
static int parse_loaded(const char *name) {
    int rc = db_parse(db_buf, (size_t)db_len, &info, objects,
                      DB_MAX_OBJECTS, &nobjects);
    if (rc != DB_OK) {
        db_loaded = 0;
        list_count = 0;
        nrows = 0;
        matched = 0;
        return rc;
    }
    copy_str(db_name, sizeof(db_name), name);
    db_loaded = 1;
    list_count = 0;
    for (int i = 0; i < nobjects; i++) {
        if (str_eq(objects[i].type, "table") ||
            str_eq(objects[i].type, "view")) {
            list_idx[list_count++] = i;
        }
    }
    table_sel = 0;
    reset_view_state();
    char line[256];
    line[0] = '\0';
    append_str(line, sizeof(line), "dbbrowser: opened ");
    append_str(line, sizeof(line), db_name);
    append_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), db_len);
    append_str(line, sizeof(line), " tables=");
    append_num(line, sizeof(line), (int)info.table_count);
    append_str(line, sizeof(line), " indexes=");
    append_num(line, sizeof(line), (int)info.index_count);
    append_str(line, sizeof(line), " views=");
    append_num(line, sizeof(line), (int)info.view_count);
    append_str(line, sizeof(line), " pages=");
    append_num(line, sizeof(line), (int)info.page_count);
    append_str(line, sizeof(line), " page_size=");
    append_num(line, sizeof(line), (int)info.page_size);
    if (info.write_version == 2) {
        append_str(line, sizeof(line), " wal=1");
    }
    gui_log(line);
    reload_table("table");
    return DB_OK;
}

static void open_named_file(const char *name, int quiet) {
    if (name_protected(name)) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("dbbrowser: protected file refused");
        return;
    }
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    /* 直接 db_buf へ読む (開けなければ前の内容は
     * 失われるが、別バッファを持つより BSS を抑える)。 */
    io.buf = (uint64_t)(uintptr_t)db_buf;
    io.cap = DB_FILE_CAP;
    copy_str(io.name, sizeof(io.name), name);
    int rc = gui_files(&io);
    if (rc == -13) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("dbbrowser: protected file refused");
        return;
    }
    if (rc != 0 || io.result != 0 || io.total == 0) {
        if (!quiet) {
            set_status("Could not read the file",
                       "ファイルを読み取れませんでした");
            gui_log("dbbrowser: read failed");
        }
        return;
    }
    if (io.total > DB_FILE_CAP) {
        set_status("File is over the 262144-byte limit; "
                   "not opened",
                   "上限 262144 バイトを超えるため"
                   "開きませんでした");
        gui_log("dbbrowser: open refused (too large)");
        return;
    }
    db_len = (int)io.len;
    if (parse_loaded(name) != DB_OK) {
        set_status("Not a readable database file "
                   "(damaged or unsupported format)",
                   "読めるデータベースファイルでは"
                   "ありません (破損か未対応形式)");
        char line[128];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   "dbbrowser: open refused (format) ");
        append_str(line, sizeof(line), name);
        gui_log(line);
        return;
    }
    picker_open = 0;
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Opened (read-only): ",
                 "開きました (読み取り専用): "));
    append_str(status, sizeof(status), db_name);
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
    ent_total = count;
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
    append_str(line, sizeof(line), "dbbrowser: listed ");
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

static void open_picker(void) {
    picker_open = 1;
    filter_editing = 0;
    pick_filter[0] = '\0';
    pick_sel = 0;
    pick_scroll = 0;
    refresh_files();
    set_status("Choose a database file to open",
               "開くデータベースファイルを選んでください");
}

static void open_selected_file(void) {
    int ei = pick_ent_at(pick_sel);
    if (ei < 0) {
        return;
    }
    if (name_protected(ent_name[ei])) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("dbbrowser: protected file refused");
        return;
    }
    if (ent_size[ei] > DB_FILE_CAP) {
        set_status("File is over the 262144-byte limit; "
                   "not opened",
                   "上限 262144 バイトを超えるため"
                   "開きませんでした");
        gui_log("dbbrowser: open refused (too large)");
        return;
    }
    open_named_file(ent_name[ei], 0);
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
    return focus_pane == FOCUS_FILTER;
}

static void apply_filter(void) {
    filter_active = filter_text[0] != '\0' ||
                    filter_op == DB_OP_IS_NULL ||
                    filter_op == DB_OP_NOT_NULL;
    reload_table("filter");
}

static void ime_commit_text(const char *s) {
    if (picker_open) {
        append_str(pick_filter, sizeof(pick_filter), s);
        pick_sel = 0;
        pick_scroll = 0;
    } else if (focus_pane == FOCUS_FILTER) {
        append_str(filter_text, sizeof(filter_text), s);
        apply_filter();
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

/* ---- 描画 ---- */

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
    if (!on && !picker_open &&
        gui_hover(x, y, (int)bw, ch + 4)) {
        face = g_theme.hover;
    }
    gui_fill_round((uint32_t)x, (uint32_t)y, bw,
                   (uint32_t)(ch + 4), 6, face);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2),
                   label, on ? 0xFFFFFF : g_theme.text,
                   (int32_t)face);
}

/* 幅に収まるよう末尾を切って描く (切れたら ...)。 */
static void draw_clipped(int x, int y, int w, const char *s,
                         uint32_t fg) {
    if (w <= 8) {
        return;
    }
    /* 長いセルは先に短く切ってから測る (幅測定と描画に
     * 長大な文字列を渡さない)。 */
    char buf[512];
    copy_str(buf, sizeof(buf), s);
    if (g_strlen(buf) > 160) {
        int cut = 160;
        while (cut > 0 &&
               ((uint8_t)buf[cut] & 0xC0) == 0x80) {
            cut--;
        }
        buf[cut] = '\0';
        append_str(buf, sizeof(buf), "...");
    }
    if ((int)gui_text_aa_w(buf, g_theme.aa_body_px) <= w) {
        gui_text_small((uint32_t)x, (uint32_t)y, buf, fg,
                       -1);
        return;
    }
    int n = (int)g_strlen(buf);
    while (n > 0) {
        n = u8_prev(buf, n);
        buf[n] = '\0';
        char tmp[520];
        copy_str(tmp, sizeof(tmp), buf);
        append_str(tmp, sizeof(tmp), "...");
        if ((int)gui_text_aa_w(tmp, g_theme.aa_body_px) <=
            w) {
            gui_text_small((uint32_t)x, (uint32_t)y, tmp,
                           fg, -1);
            return;
        }
    }
}

static void draw_table_list(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_list_x = x;
    geo_list_y = y;
    geo_list_w = w;
    geo_list_h = h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_TABLES && !picker_open);
    gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 4),
                   L("Tables / views", "テーブル / ビュー"),
                   g_theme.accent, -1);
    int row_y = y + 4 + ch + 4;
    geo_list_row_y = row_y;
    int row_h = ch + 6;
    int vis = (y + h - 6 - row_y) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_list_vis = vis;
    static int list_scroll;
    if (table_sel < list_scroll) {
        list_scroll = table_sel;
    }
    if (table_sel >= list_scroll + vis) {
        list_scroll = table_sel - vis + 1;
    }
    if (!db_loaded || list_count == 0) {
        gui_text_small(
            (uint32_t)(x + 8), (uint32_t)row_y,
            db_loaded ? L("(no tables)", "(テーブルなし)")
                      : L("(no file open)",
                          "(ファイル未選択)"),
            g_theme.dim, -1);
        return;
    }
    for (int k = list_scroll;
         k < list_count && k < list_scroll + vis; k++) {
        const db_object *o = &objects[list_idx[k]];
        int ry = row_y + (k - list_scroll) * row_h;
        if (k == table_sel) {
            gui_fill_round((uint32_t)(x + 4),
                           (uint32_t)(ry - 2),
                           (uint32_t)(w - 8),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        char label[128];
        label[0] = '\0';
        append_str(label, sizeof(label), o->name);
        if (str_eq(o->type, "view")) {
            append_str(label, sizeof(label),
                       L(" (view)", " (ビュー)"));
        }
        draw_clipped(x + 10, ry, w - 20, label,
                     k == table_sel ? g_theme.text
                                    : g_theme.dim);
    }
}

static int visible_col_count(void) {
    int n = 0;
    for (int i = 0; i < ncols; i++) {
        if (col_visible[i]) {
            n++;
        }
    }
    return n;
}

static void draw_rows(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_main_x = x;
    geo_main_y = y;
    geo_main_w = w;
    geo_main_h = h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_ROWS && !picker_open);
    const db_object *o = current_object();
    if (o == NULL) {
        gui_text_small(
            (uint32_t)(x + 10), (uint32_t)(y + 8),
            L("Open a database file with Alt+O "
              "(sample.db is built in).",
              "Alt+O でデータベースファイルを開いて"
              "ください (sample.db が組み込み)。"),
            g_theme.dim, -1);
        geo_row_vis = 1;
        return;
    }
    if (current_is_view()) {
        gui_text_small(
            (uint32_t)(x + 10), (uint32_t)(y + 8),
            L("Views are not evaluated; see the schema "
              "(Alt+T).",
              "ビューは評価しません。スキーマ "
              "(Alt+T) を見てください。"),
            g_theme.dim, -1);
        geo_row_vis = 1;
        return;
    }
    if (table_virtual) {
        gui_text_small(
            (uint32_t)(x + 10), (uint32_t)(y + 8),
            L("Virtual table: module data is not read. "
              "Shadow tables are listed separately.",
              "仮想テーブル: モジュールのデータは"
              "読みません。影テーブルは別に並びます。"),
            g_theme.dim, -1);
        geo_row_vis = 1;
        return;
    }
    int vis_cols = visible_col_count();
    if (vis_cols == 0) {
        vis_cols = 1;
    }
    /* 列幅: 均等割り、下限 72px。上限を超えた分は
     * 右側が切れる (列選択で対象は分かる)。 */
    int col_w = (w - 16) / vis_cols;
    if (col_w < 72) {
        col_w = 72;
    }
    if (col_w > 280) {
        col_w = 280;
    }
    int head_y = y + 6;
    geo_head_y = head_y;
    int cx = x + 8;
    for (int c = 0; c < ncols; c++) {
        geo_col_x[c] = -1;
        geo_col_w[c] = 0;
        if (!col_visible[c]) {
            continue;
        }
        geo_col_x[c] = cx;
        geo_col_w[c] = col_w;
        if (cx < x + w - 8) {
            if (c == col_sel) {
                gui_fill_round((uint32_t)cx,
                               (uint32_t)(head_y - 2),
                               (uint32_t)(col_w - 4),
                               (uint32_t)(ch + 4), 4,
                               g_theme.hover);
            }
            char label[128];
            label[0] = '\0';
            append_str(label, sizeof(label), cols[c].name);
            if (sort_dir != 0 && sort_col == c) {
                append_str(label, sizeof(label),
                           sort_dir > 0 ? " ^" : " v");
            }
            draw_clipped(cx + 4, head_y, col_w - 10, label,
                         c == col_sel ? g_theme.accent
                                      : g_theme.text);
            char sub[96];
            sub[0] = '\0';
            append_str(sub, sizeof(sub),
                       cols[c].decl[0] != '\0'
                           ? cols[c].decl
                           : L("(no type)", "(型なし)"));
            if (cols[c].pk > 0) {
                append_str(sub, sizeof(sub), " PK");
            }
            if (cols[c].generated == 1) {
                append_str(sub, sizeof(sub),
                           L(" generated", " 生成列"));
            }
            draw_clipped(cx + 4, head_y + ch, col_w - 10,
                         sub, g_theme.dim);
        }
        cx += col_w;
    }
    int rows_y = head_y + 2 * ch + 8;
    geo_rows_y = rows_y;
    gui_fill((uint32_t)(x + 6), (uint32_t)(rows_y - 4),
             (uint32_t)(w - 12), 1, g_theme.border);
    int row_h = ch + 4;
    int vis = (y + h - 6 - rows_y) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_row_vis = vis;
    int shown = shown_rows();
    if (row_sel >= shown) {
        row_sel = shown > 0 ? shown - 1 : 0;
    }
    if (row_sel < row_scroll) {
        row_scroll = row_sel;
    }
    if (row_sel >= row_scroll + vis) {
        row_scroll = row_sel - vis + 1;
    }
    if (shown == 0) {
        gui_text_small((uint32_t)(x + 10),
                       (uint32_t)rows_y,
                       L("(no matching rows)",
                         "(一致する行がありません)"),
                       g_theme.dim, -1);
        return;
    }
    for (int k = row_scroll;
         k < shown && k < row_scroll + vis; k++) {
        int row = row_order[k];
        int ry = rows_y + (k - row_scroll) * row_h;
        if (k == row_sel) {
            gui_fill_round((uint32_t)(x + 4),
                           (uint32_t)(ry - 2),
                           (uint32_t)(w - 8),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        cx = x + 8;
        for (int c = 0; c < ncols; c++) {
            if (!col_visible[c]) {
                continue;
            }
            if (cx < x + w - 8) {
                char cell[512];
                int type = DB_VAL_NULL;
                format_cell(row, c, cell, sizeof(cell),
                            &type);
                uint32_t fg = g_theme.text;
                if (type == DB_VAL_NULL ||
                    type == DB_VAL_MISSING ||
                    cols[c].generated == 1) {
                    fg = g_theme.dim;
                } else if (type == DB_VAL_BLOB) {
                    fg = g_theme.accent;
                }
                /* 改行は空白に置き換えて 1 行で出す。 */
                for (int i = 0; cell[i] != '\0'; i++) {
                    if (cell[i] == '\n' || cell[i] == '\t' ||
                        cell[i] == '\r') {
                        cell[i] = ' ';
                    }
                }
                draw_clipped(cx + 4, ry, col_w - 10, cell,
                             fg);
            }
            cx += col_w;
        }
    }
}

/* スキーマ表示用の行を作る (静的バッファ)。 */
static char schema_buf[8192];

static void build_schema_buf(void) {
    schema_buf[0] = '\0';
    const db_object *o = current_object();
    if (o == NULL) {
        append_str(schema_buf, sizeof(schema_buf),
                   L("(no table selected)\n",
                     "(テーブル未選択)\n"));
        return;
    }
    append_str(schema_buf, sizeof(schema_buf), o->type);
    append_str(schema_buf, sizeof(schema_buf), ": ");
    append_str(schema_buf, sizeof(schema_buf), o->name);
    append_str(schema_buf, sizeof(schema_buf), "\n");
    if (o->sql[0] != '\0') {
        /* 長い CREATE 文は単語境界で折り返す。 */
        const char *p = o->sql;
        int col = 0;
        while (*p != '\0') {
            if (col > 76 && *p == ' ') {
                append_str(schema_buf, sizeof(schema_buf),
                           "\n");
                col = 0;
                p++;
                continue;
            }
            char one[2] = {*p, '\0'};
            append_str(schema_buf, sizeof(schema_buf), one);
            col++;
            p++;
        }
        if (o->sql_truncated) {
            append_str(schema_buf, sizeof(schema_buf),
                       L(" ... (truncated)",
                         " ... (途中まで)"));
        }
        append_str(schema_buf, sizeof(schema_buf), "\n\n");
    }
    if (ncols > 0) {
        append_str(schema_buf, sizeof(schema_buf),
                   L("Columns:\n", "列:\n"));
        for (int i = 0; i < ncols; i++) {
            append_str(schema_buf, sizeof(schema_buf),
                       "  ");
            append_num(schema_buf, sizeof(schema_buf),
                       i + 1);
            append_str(schema_buf, sizeof(schema_buf),
                       ". ");
            append_str(schema_buf, sizeof(schema_buf),
                       cols[i].name);
            append_str(schema_buf, sizeof(schema_buf),
                       " ");
            append_str(schema_buf, sizeof(schema_buf),
                       cols[i].decl[0] != '\0'
                           ? cols[i].decl
                           : L("(no type)", "(型なし)"));
            if (cols[i].pk > 0) {
                append_str(schema_buf,
                           sizeof(schema_buf),
                           L(" PRIMARY KEY",
                             " 主キー"));
                if (cols[i].rowid_alias) {
                    append_str(schema_buf,
                               sizeof(schema_buf),
                               " (rowid)");
                }
            }
            if (cols[i].notnull) {
                append_str(schema_buf,
                           sizeof(schema_buf),
                           " NOT NULL");
            }
            if (cols[i].generated == 1) {
                append_str(
                    schema_buf, sizeof(schema_buf),
                    L(" generated (not evaluated)",
                      " 生成列 (評価しません)"));
            } else if (cols[i].generated == 2) {
                append_str(schema_buf,
                           sizeof(schema_buf),
                           L(" generated (stored)",
                             " 生成列 (保存)"));
            }
            if (!col_visible[i]) {
                append_str(schema_buf,
                           sizeof(schema_buf),
                           L(" [hidden]", " [非表示]"));
            }
            append_str(schema_buf, sizeof(schema_buf),
                       "\n");
        }
        if (cols_truncated) {
            append_str(
                schema_buf, sizeof(schema_buf),
                L("  ... (more columns than the 24-column "
                  "limit)\n",
                  "  ... (列上限 24 を超えています)\n"));
        }
        append_str(schema_buf, sizeof(schema_buf), "\n");
    }
    if (table_without_rowid) {
        append_str(schema_buf, sizeof(schema_buf),
                   "WITHOUT ROWID\n\n");
    }
    int any = 0;
    for (int i = 0; i < nobjects; i++) {
        if ((str_eq(objects[i].type, "index") ||
             str_eq(objects[i].type, "trigger")) &&
            str_eq(objects[i].tbl_name, o->name)) {
            if (!any) {
                append_str(schema_buf,
                           sizeof(schema_buf),
                           L("Indexes / triggers:\n",
                             "索引 / トリガー:\n"));
                any = 1;
            }
            append_str(schema_buf, sizeof(schema_buf),
                       "  ");
            append_str(schema_buf, sizeof(schema_buf),
                       objects[i].type);
            append_str(schema_buf, sizeof(schema_buf),
                       " ");
            append_str(schema_buf, sizeof(schema_buf),
                       objects[i].name);
            append_str(schema_buf, sizeof(schema_buf),
                       "\n");
            if (objects[i].sql[0] != '\0') {
                append_str(schema_buf,
                           sizeof(schema_buf), "  ");
                const char *p = objects[i].sql;
                int col = 2;
                while (*p != '\0') {
                    if (col > 76 && *p == ' ') {
                        append_str(schema_buf,
                                   sizeof(schema_buf),
                                   "\n  ");
                        col = 2;
                        p++;
                        continue;
                    }
                    char one[2] = {*p, '\0'};
                    append_str(schema_buf,
                               sizeof(schema_buf), one);
                    col++;
                    p++;
                }
                append_str(schema_buf,
                           sizeof(schema_buf), "\n");
            }
        }
    }
    if (!any) {
        append_str(schema_buf, sizeof(schema_buf),
                   L("Indexes / triggers: none\n",
                     "索引 / トリガー: なし\n"));
    }
}

static void draw_schema(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_main_x = x;
    geo_main_y = y;
    geo_main_w = w;
    geo_main_h = h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_ROWS && !picker_open);
    build_schema_buf();
    int vis = (h - 12) / ch;
    if (vis < 1) {
        vis = 1;
    }
    geo_row_vis = vis;
    /* 行数でスクロールを止める。 */
    int total = 0;
    for (int i = 0; schema_buf[i] != '\0'; i++) {
        if (schema_buf[i] == '\n') {
            total++;
        }
    }
    if (schema_scroll > total - vis) {
        schema_scroll = total - vis;
    }
    if (schema_scroll < 0) {
        schema_scroll = 0;
    }
    int pos = 0;
    int line = 0;
    while (line < schema_scroll && schema_buf[pos] != '\0') {
        if (schema_buf[pos] == '\n') {
            line++;
        }
        pos++;
    }
    for (int row = 0; row < vis; row++) {
        int le = pos;
        while (schema_buf[le] != '\0' &&
               schema_buf[le] != '\n') {
            le++;
        }
        char buf[512];
        int n = le - pos;
        if (n > 500) {
            n = 500;
        }
        for (int i = 0; i < n; i++) {
            buf[i] = schema_buf[pos + i];
        }
        buf[n] = '\0';
        draw_clipped(x + 10, y + 6 + row * ch, w - 20, buf,
                     g_theme.text);
        if (schema_buf[le] == '\0') {
            break;
        }
        pos = le + 1;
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
                   L("Open a database file",
                     "データベースファイルを開く"),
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
        char info_line[160];
        info_line[0] = '\0';
        append_num(info_line, sizeof(info_line),
                   (int)ent_size[ei]);
        append_str(info_line, sizeof(info_line), " B");
        if (prot) {
            append_str(info_line, sizeof(info_line),
                       L("  (protected: cannot open)",
                         "  (保護ファイル: 開けません)"));
        } else if (ent_size[ei] > DB_FILE_CAP) {
            append_str(info_line, sizeof(info_line),
                       L("  (over 262144 B: cannot open)",
                         "  (262144 B 超: 開けません)"));
        }
        gui_text_small((uint32_t)(px + pw / 2),
                       (uint32_t)ry, info_line,
                       prot ? COL_ERR_FG : g_theme.dim, -1);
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
    gui_text_small(8, 10,
                   L("Database Browser",
                     "データベースブラウザー"),
                   g_theme.accent, -1);
    const char *labels[BTN_COUNT] = {
        L("Open", "開く"),
        view_mode == VIEW_SCHEMA ? L("Rows", "行")
                                 : L("Schema", "スキーマ"),
        L("Filter", "絞り込み"),
        L("Sort", "並び替え"),
        L("Limit", "件数"),
        L("Copy row", "行コピー")};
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
                    i == 1 && view_mode == VIEW_SCHEMA);
        bx += widths[i] + 6;
    }
    int y = 6 + ch + 10;
    /* 要約行: ファイルと上限と読み取り専用の明示。 */
    char summary[512];
    summary[0] = '\0';
    if (db_loaded) {
        append_str(summary, sizeof(summary), db_name);
        append_str(summary, sizeof(summary), "  ");
        append_num(summary, sizeof(summary), db_len);
        append_str(summary, sizeof(summary), " B");
        append_str(summary, sizeof(summary),
                   L("  |  tables ", "  |  テーブル "));
        append_num(summary, sizeof(summary),
                   (int)info.table_count);
        append_str(summary, sizeof(summary),
                   L("  indexes ", "  索引 "));
        append_num(summary, sizeof(summary),
                   (int)info.index_count);
        append_str(summary, sizeof(summary),
                   L("  views ", "  ビュー "));
        append_num(summary, sizeof(summary),
                   (int)info.view_count);
        append_str(summary, sizeof(summary),
                   L("  |  page ", "  |  ページ "));
        append_num(summary, sizeof(summary),
                   (int)info.page_size);
        append_str(summary, sizeof(summary), " B x ");
        append_num(summary, sizeof(summary),
                   (int)info.page_count);
        append_str(summary, sizeof(summary), "  |  ");
        append_str(summary, sizeof(summary),
                   info.encoding == 1   ? "UTF-8"
                   : info.encoding == 2 ? "UTF-16le"
                                        : "UTF-16be");
        if (info.objects_truncated) {
            append_str(summary, sizeof(summary),
                       L("  |  schema over 48: first 48",
                         "  |  スキーマ 48 件超: 先頭のみ"));
        }
    } else {
        append_str(summary, sizeof(summary),
                   L("No database open",
                     "データベース未選択"));
    }
    append_str(summary, sizeof(summary),
               L("  |  read-only, limit 262144 B",
                 "  |  読み取り専用、上限 262144 B"));
    draw_clipped(8, y, w - 16, summary, g_theme.text);
    y += ch + 4;
    if (db_loaded && info.write_version == 2) {
        gui_text_small(
            8, (uint32_t)y,
            L("WAL mode: the -wal file is not merged, so "
              "this may not be the latest data.",
              "WAL モード: -wal ファイルは併合しない"
              "ため、最新でない場合があります。"),
            COL_WARN_FG, -1);
        y += ch + 2;
    }
    /* 絞り込み行。 */
    int filter_h = ch + 10;
    geo_filter_x = 8;
    geo_filter_y = y;
    geo_filter_w = w - 16;
    geo_filter_h = filter_h;
    draw_box(8, y, w - 16, filter_h,
             focus_pane == FOCUS_FILTER && !picker_open);
    char fline[384];
    fline[0] = '\0';
    append_str(fline, sizeof(fline),
               L("WHERE: ", "絞り込み: "));
    if (col_sel >= 0 && col_sel < ncols) {
        append_str(fline, sizeof(fline), cols[col_sel].name);
    } else {
        append_str(fline, sizeof(fline), "-");
    }
    append_str(fline, sizeof(fline), " ");
    append_str(fline, sizeof(fline), op_label(filter_op));
    append_str(fline, sizeof(fline), " ");
    append_str(fline, sizeof(fline), filter_text);
    if (focus_pane == FOCUS_FILTER) {
        append_str(fline, sizeof(fline), "_");
    }
    append_str(fline, sizeof(fline),
               L("   (Alt+F edit, Alt+K operator, "
                 "Alt+C clear, Left/Right column)",
                 "   (Alt+F 編集、Alt+K 演算子、"
                 "Alt+C 解除、左右で列)"));
    draw_clipped(16, y + 5, w - 32, fline,
                 filter_active ? g_theme.text
                               : g_theme.dim);
    y += filter_h + 8;
    int status_h = 2 * ch + 14;
    int main_h = h - status_h - y - 6;
    if (main_h < 4 * ch) {
        main_h = 4 * ch;
    }
    int list_w = TABLE_LIST_W;
    if (list_w > w / 3) {
        list_w = w / 3;
    }
    draw_table_list(8, y, list_w, main_h);
    int main_x = 8 + list_w + 8;
    int main_w = w - main_x - 8;
    if (view_mode == VIEW_SCHEMA) {
        draw_schema(main_x, y, main_w, main_h);
    } else {
        draw_rows(main_x, y, main_w, main_h);
    }
    /* 状態行。 */
    int sy = h - status_h;
    gui_fill(0, (uint32_t)sy, (uint32_t)w,
             (uint32_t)status_h, g_theme.card);
    char line1[512];
    line1[0] = '\0';
    if (status[0] != '\0') {
        append_str(line1, sizeof(line1), status);
        append_str(line1, sizeof(line1), "   ");
    }
    const db_object *o = current_object();
    if (o != NULL) {
        append_str(line1, sizeof(line1), o->name);
        append_str(line1, sizeof(line1),
                   L(": shown ", ": 表示 "));
        append_num(line1, sizeof(line1), shown_rows());
        append_str(line1, sizeof(line1),
                   L(" / matched ", " / 一致 "));
        append_num(line1, sizeof(line1), matched);
        if (rows_truncated) {
            append_str(
                line1, sizeof(line1),
                L(" (over 1024 rows kept; count only)",
                  " (保持上限 1024 行超・件数のみ)"));
        }
        if (limit_rows > 0) {
            append_str(line1, sizeof(line1),
                       L("  limit ", "  上限 "));
            append_num(line1, sizeof(line1), limit_rows);
        }
        if (sort_dir != 0 && sort_col >= 0 &&
            sort_col < ncols) {
            append_str(line1, sizeof(line1),
                       L("  sort ", "  並び替え "));
            append_str(line1, sizeof(line1),
                       cols[sort_col].name);
            append_str(line1, sizeof(line1),
                       sort_dir > 0 ? L(" asc", " 昇順")
                                    : L(" desc", " 降順"));
        }
    }
    append_str(line1, sizeof(line1), "   ");
    append_str(line1, sizeof(line1),
               focus_pane == FOCUS_TABLES
                   ? L("[Tables]", "[テーブル]")
               : focus_pane == FOCUS_ROWS
                   ? L("[Rows]", "[行]")
                   : L("[Filter]", "[絞り込み]"));
    if (ime.on) {
        append_str(line1, sizeof(line1), "  [IME]");
    }
    draw_clipped(12, sy + 5, w - 24, line1, g_theme.text);
    draw_clipped(
        12, sy + 7 + ch, w - 24,
        L("Alt+O open, Alt+T schema, Alt+F filter, "
          "Alt+K operator, Alt+R sort, Alt+L limit, "
          "Alt+A show/hide column, Alt+S sample, "
          "Tab, Ctrl+C copy row, F9 IME, Esc",
          "Alt+O 開く、Alt+T スキーマ、Alt+F 絞り込み、"
          "Alt+K 演算子、Alt+R 並び替え、Alt+L 件数、"
          "Alt+A 列の表示切替、Alt+S サンプル、"
          "Tab、Ctrl+C 行コピー、F9 日本語、Esc"),
        COL_WARN_FG);
    if (picker_open) {
        draw_picker(w, h);
    }
    draw_ime_panel(sy);
}

/* ---- 操作 ---- */

static void select_table(int sel, const char *reason) {
    if (sel < 0 || sel >= list_count) {
        return;
    }
    table_sel = sel;
    for (int i = 0; i < DB_MAX_COLS; i++) {
        col_visible[i] = 1;
    }
    col_sel = 0;
    filter_text[0] = '\0';
    filter_active = 0;
    sort_col = -1;
    sort_dir = 0;
    limit_rows = 0;
    reload_table(reason);
    const db_object *o = current_object();
    if (o != NULL) {
        status[0] = '\0';
        append_str(status, sizeof(status), o->name);
    }
}

static void cycle_operator(void) {
    filter_op = (filter_op + 1) % (DB_OP_NOT_NULL + 1);
    apply_filter();
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line),
               "dbbrowser: operator ");
    append_str(line, sizeof(line), op_log_name(filter_op));
    gui_log(line);
}

static void cycle_sort(void) {
    if (col_sel < 0 || col_sel >= ncols) {
        return;
    }
    if (sort_col != col_sel || sort_dir == 0) {
        sort_col = col_sel;
        sort_dir = 1;
    } else if (sort_dir > 0) {
        sort_dir = -1;
    } else {
        sort_dir = 0;
        sort_col = -1;
    }
    reload_table("sort");
}

static void cycle_limit(void) {
    static const int limits[] = {0, 10, 50, 100, 500};
    int i = 0;
    while (i < 5 && limits[i] != limit_rows) {
        i++;
    }
    limit_rows = limits[(i + 1) % 5];
    reload_table("limit");
}

static void toggle_column_visible(void) {
    if (col_sel < 0 || col_sel >= ncols) {
        return;
    }
    if (col_visible[col_sel] &&
        visible_col_count() <= 1) {
        set_status("At least one column stays visible",
                   "列は最低 1 つ表示します");
        return;
    }
    col_visible[col_sel] = !col_visible[col_sel];
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line), "dbbrowser: column ");
    append_str(line, sizeof(line), cols[col_sel].name);
    append_str(line, sizeof(line),
               col_visible[col_sel] ? " shown" : " hidden");
    gui_log(line);
}

static void toggle_schema(void) {
    view_mode = view_mode == VIEW_SCHEMA ? VIEW_ROWS
                                         : VIEW_SCHEMA;
    schema_scroll = 0;
    const db_object *o = current_object();
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line), "dbbrowser: ");
    append_str(line, sizeof(line),
               view_mode == VIEW_SCHEMA ? "schema "
                                        : "rows ");
    if (o != NULL) {
        append_str(line, sizeof(line), o->name);
    }
    gui_log(line);
}

static void copy_row(void) {
    int shown = shown_rows();
    if (shown == 0 || row_sel >= shown) {
        set_status("No row to copy",
                   "コピーする行がありません");
        return;
    }
    int row = row_order[row_sel];
    static char buf[GUI_TEXTCLIP_MAX + 1];
    buf[0] = '\0';
    int first = 1;
    int truncated = 0;
    for (int c = 0; c < ncols; c++) {
        if (!col_visible[c]) {
            continue;
        }
        char cell[512];
        format_cell(row, c, cell, sizeof(cell), NULL);
        for (int i = 0; cell[i] != '\0'; i++) {
            if (cell[i] == '\n' || cell[i] == '\r') {
                cell[i] = ' ';
            }
        }
        size_t need = g_strlen(buf) + g_strlen(cell) + 2;
        if (need > GUI_TEXTCLIP_MAX) {
            truncated = 1;
            break;
        }
        if (!first) {
            append_str(buf, sizeof(buf), "\t");
        }
        append_str(buf, sizeof(buf), cell);
        first = 0;
    }
    if (gui_textclip_set(buf, g_strlen(buf), 0) != 0) {
        set_status("Copy failed", "コピーに失敗しました");
        return;
    }
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "dbbrowser: copied row ");
    append_num(line, sizeof(line), (int)g_strlen(buf));
    append_str(line, sizeof(line), " bytes");
    gui_log(line);
    set_status(truncated ? "Copied (cut at clipboard "
                           "limit 1023 bytes)"
                         : "Row copied",
               truncated ? "コピーしました (上限 1023 "
                           "バイトで切断)"
                         : "行をコピーしました");
}

static void paste_into_filter(void) {
    static char clip_buf[GUI_TEXTCLIP_MAX + 1];
    long n = gui_textclip_get(clip_buf, sizeof(clip_buf));
    if (n <= 0) {
        set_status("Clipboard is empty",
                   "クリップボードが空です");
        return;
    }
    clip_buf[n] = '\0';
    for (long i = 0; i < n; i++) {
        if (clip_buf[i] == '\n' || clip_buf[i] == '\r' ||
            clip_buf[i] == '\t') {
            clip_buf[i] = '\0';
            break;
        }
    }
    copy_str(filter_text, sizeof(filter_text), clip_buf);
    focus_pane = FOCUS_FILTER;
    apply_filter();
    gui_log("dbbrowser: pasted filter");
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
                       "dbbrowser: filter matches ");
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
        gui_log("dbbrowser: open cancelled");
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

static void move_row(int delta) {
    if (view_mode == VIEW_SCHEMA) {
        schema_scroll += delta;
        if (schema_scroll < 0) {
            schema_scroll = 0;
        }
        return;
    }
    int shown = shown_rows();
    row_sel += delta;
    if (row_sel < 0) {
        row_sel = 0;
    }
    if (row_sel >= shown) {
        row_sel = shown > 0 ? shown - 1 : 0;
    }
}

static void on_key_main(int c) {
    /* IME 変換中は確定キー (Enter 等) を IME へ先に
     * 渡す (フォーカス移動より優先)。 */
    if (focus_pane == FOCUS_FILTER && ime.active &&
        ime_try_feed(c)) {
        return;
    }
    switch (c) {
    case KEY_DOWN:
        if (focus_pane == FOCUS_TABLES) {
            if (table_sel + 1 < list_count) {
                select_table(table_sel + 1, "table");
            }
        } else {
            move_row(1);
        }
        return;
    case KEY_UP:
        if (focus_pane == FOCUS_TABLES) {
            if (table_sel > 0) {
                select_table(table_sel - 1, "table");
            }
        } else {
            move_row(-1);
        }
        return;
    case KEY_PGDN:
        if (focus_pane == FOCUS_TABLES) {
            int sel = table_sel +
                      (geo_list_vis > 1 ? geo_list_vis - 1
                                        : 1);
            if (sel >= list_count) {
                sel = list_count - 1;
            }
            select_table(sel, "table");
        } else {
            move_row(geo_row_vis > 1 ? geo_row_vis - 1 : 1);
        }
        return;
    case KEY_PGUP:
        if (focus_pane == FOCUS_TABLES) {
            int sel = table_sel -
                      (geo_list_vis > 1 ? geo_list_vis - 1
                                        : 1);
            if (sel < 0) {
                sel = 0;
            }
            select_table(sel, "table");
        } else {
            move_row(-(geo_row_vis > 1 ? geo_row_vis - 1
                                       : 1));
        }
        return;
    case K_HOME:
        if (focus_pane == FOCUS_TABLES) {
            select_table(0, "table");
        } else if (view_mode == VIEW_SCHEMA) {
            schema_scroll = 0;
        } else {
            row_sel = 0;
        }
        return;
    case K_END:
        if (focus_pane == FOCUS_TABLES) {
            select_table(list_count - 1, "table");
        } else if (view_mode == VIEW_SCHEMA) {
            schema_scroll = 100000;
        } else {
            int shown = shown_rows();
            row_sel = shown > 0 ? shown - 1 : 0;
        }
        return;
    case KEY_LEFT:
        if (col_sel > 0) {
            col_sel--;
            if (filter_active) {
                reload_table("filter");
            }
        }
        return;
    case KEY_RIGHT:
        if (col_sel + 1 < ncols) {
            col_sel++;
            if (filter_active) {
                reload_table("filter");
            }
        }
        return;
    case '\n':
    case '\r':
        if (focus_pane == FOCUS_TABLES) {
            focus_pane = FOCUS_ROWS;
        } else if (focus_pane == FOCUS_FILTER) {
            focus_pane = FOCUS_ROWS;
            apply_filter();
        }
        return;
    default:
        break;
    }
    if (focus_pane == FOCUS_FILTER) {
        if (ime_try_feed(c)) {
            return;
        }
        if (c == '\b' || c == 0x7F) {
            int n = (int)g_strlen(filter_text);
            if (n > 0) {
                filter_text[u8_prev(filter_text, n)] =
                    '\0';
                apply_filter();
            }
            return;
        }
        if (c >= 32 && c <= 126) {
            char s[2] = {(char)c, '\0'};
            append_str(filter_text, sizeof(filter_text), s);
            apply_filter();
        }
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
    case K_ALT_O:
        open_picker();
        return;
    case K_ALT_T:
        toggle_schema();
        return;
    case K_ALT_F:
        focus_pane = FOCUS_FILTER;
        return;
    case K_ALT_K:
        cycle_operator();
        return;
    case K_ALT_R:
        cycle_sort();
        return;
    case K_ALT_L:
        cycle_limit();
        return;
    case K_ALT_A:
        toggle_column_visible();
        return;
    case K_ALT_C:
        filter_text[0] = '\0';
        filter_active = 0;
        reload_table("filter");
        set_status("Filter cleared",
                   "絞り込みを解除しました");
        return;
    case K_ALT_S:
        open_named_file("sample.db", 0);
        return;
    case K_CTRL_C:
        copy_row();
        return;
    case K_CTRL_V:
        paste_into_filter();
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
    on_key_main(c);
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
                case 0: open_picker(); break;
                case 1: toggle_schema(); break;
                case 2: focus_pane = FOCUS_FILTER; break;
                case 3: cycle_sort(); break;
                case 4: cycle_limit(); break;
                default: copy_row(); break;
                }
                return;
            }
        }
    }
    if (x >= geo_filter_x &&
        x < geo_filter_x + geo_filter_w &&
        y >= geo_filter_y &&
        y < geo_filter_y + geo_filter_h) {
        focus_pane = FOCUS_FILTER;
        gui_log("dbbrowser: focus filter");
        return;
    }
    if (x >= geo_list_x && x < geo_list_x + geo_list_w &&
        y >= geo_list_y && y < geo_list_y + geo_list_h) {
        focus_pane = FOCUS_TABLES;
        if (y >= geo_list_row_y) {
            int k = (y - geo_list_row_y) / (ch + 6);
            /* list_scroll は描画側の静的変数。ここでは
             * 先頭からの位置として扱い、表示範囲内
             * のクリックだけを受ける (一覧が 1 画面に
             * 収まる通常の件数では一致する)。 */
            if (k >= 0 && k < list_count &&
                k < geo_list_vis) {
                if (k != table_sel) {
                    select_table(k, "table");
                }
            }
        }
        gui_log("dbbrowser: focus tables");
        return;
    }
    if (x >= geo_main_x && x < geo_main_x + geo_main_w &&
        y >= geo_main_y && y < geo_main_y + geo_main_h) {
        focus_pane = FOCUS_ROWS;
        if (view_mode == VIEW_ROWS &&
            y >= geo_head_y && y < geo_rows_y) {
            for (int c = 0; c < ncols; c++) {
                if (geo_col_x[c] >= 0 && x >= geo_col_x[c] &&
                    x < geo_col_x[c] + geo_col_w[c]) {
                    if (c == col_sel) {
                        cycle_sort();
                    } else {
                        col_sel = c;
                        if (filter_active) {
                            reload_table("filter");
                        }
                        char line[96];
                        line[0] = '\0';
                        append_str(line, sizeof(line),
                                   "dbbrowser: column ");
                        append_str(line, sizeof(line),
                                   cols[c].name);
                        append_str(line, sizeof(line),
                                   " selected");
                        gui_log(line);
                    }
                    break;
                }
            }
        } else if (view_mode == VIEW_ROWS &&
                   y >= geo_rows_y) {
            int k = row_scroll +
                    (y - geo_rows_y) / (ch + 4);
            if (k >= 0 && k < shown_rows()) {
                row_sel = k;
                char line[64];
                line[0] = '\0';
                append_str(line, sizeof(line),
                           "dbbrowser: row ");
                append_num(line, sizeof(line), k);
                append_str(line, sizeof(line), " selected");
                gui_log(line);
            }
        }
        return;
    }
}

void app_main(void) {
    gui_log("dbbrowser: isolated app started");
    reset_view_state();
    open_named_file("sample.db", 1);
    if (!db_loaded) {
        set_status("Open a database file with Alt+O",
                   "Alt+O でデータベースファイルを開いて"
                   "ください");
    }
    ime_query();
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("dbbrowser: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("dbbrowser: fault did NOT happen "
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
