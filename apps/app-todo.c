/* PrismOS — タスク管理 (ToDo、分離版)
 *
 * 110 本プログラムの第 12 弾。純ロジック型の分離
 * ゲストで、データは todo.txt (1 行 1 件、
 * "完了|優先度|期限|名前") へ GUI_FILE_READ /
 * GUI_FILE_WRITE で読み書きする。書き込みはシェル側で
 * ディスクへ同期されるため、再起動後も残る。
 *
 * 壊れた行・上限を超えた行は捨てずに生のまま保持し、
 * 保存時に末尾へ書き戻す (黙って落とさない)。保持
 * バッファにも入らない場合は保存を止めて画面に正直に
 * 出す。タスク名は IME (F9) 経由の日本語入力に対応。
 * 「今日」「期限切れ」は RTC の実日付で判定する。
 */
#include "guilib.h"

#define MAX_TASKS 128
#define NAME_CAP 96 /* バイト数 (NUL 含む) */
#define READ_CAP 32768
#define PRESERVE_CAP 16384
#define SAVE_CAP (MAX_TASKS * (NAME_CAP + 24) + PRESERVE_CAP)

typedef struct {
    uint8_t done;
    uint8_t prio; /* 0 低 1 中 2 高 */
    uint32_t due; /* YYYYMMDD、0 = 期限なし */
    char name[NAME_CAP];
} todo_task;

static todo_task tasks[MAX_TASKS];
static int task_n;
static int loaded;
static int skipped_n;  /* 読めなかった行の数 */
static int overflow_n; /* 上限超過で保持した行の数 */
static char preserve[PRESERVE_CAP];
static size_t preserve_len;
static int preserve_full; /* 保持しきれず保存不可 */

static int sel;    /* tasks 上の選択 (-1 = なし) */
static int filter; /* 0 すべて 1 今日 2 期限切れ 3 完了 */
static int scroll; /* 表示先頭の可視行番号 */
static int confirm_delete;

static int editing;   /* 0 一覧 1 編集中 */
static int edit_idx;  /* 編集対象 (-1 = 新規) */
static int edit_field; /* 0 名前 1 期限 2 優先度 */
static char edit_name[NAME_CAP];
static char edit_due[16]; /* "YYYY-MM-DD" か空 */
static int edit_prio;

static char status[160];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* クリック判定用に描画時に記録する配置。 */
static int list_y0;
static int list_rows;
static int tab_x[4];
static int tab_w[4];
static int add_btn_x;
static int add_btn_w;
static int save_btn_x;
static int cancel_btn_x;
static int edit_btn_y;
static int edit_btn_w;

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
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

static void append_num(char *dst, size_t cap, uint32_t v) {
    char num[12];
    num[0] = '\0';
    (void)g_append_u32(num, v);
    append_str(dst, cap, num);
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

static uint32_t today_ymd(void) {
    gui_time t;
    gui_now(&t);
    if (t.year == 0 || t.month < 1 || t.month > 12 ||
        t.day < 1 || t.day > 31) {
        return 0;
    }
    return t.year * 10000u + t.month * 100u + t.day;
}

static int valid_ymd(uint32_t ymd) {
    uint32_t y = ymd / 10000u;
    uint32_t m = (ymd / 100u) % 100u;
    uint32_t d = ymd % 100u;
    if (y < 1970 || y > 9999 || m < 1 || m > 12 || d < 1) {
        return 0;
    }
    return d <= (uint32_t)g_days_in_month((int)y, (int)m);
}

static int is_overdue(const todo_task *t, uint32_t today) {
    return !t->done && t->due != 0 && today != 0 &&
           t->due < today;
}

static int is_today(const todo_task *t, uint32_t today) {
    return t->due != 0 && today != 0 && t->due == today;
}

static int visible(const todo_task *t, uint32_t today) {
    switch (filter) {
    case 1:
        return is_today(t, today);
    case 2:
        return is_overdue(t, today);
    case 3:
        return t->done != 0;
    default:
        return 1;
    }
}

static int visible_count(uint32_t today) {
    int n = 0;
    for (int i = 0; i < task_n; i++) {
        if (visible(&tasks[i], today)) {
            n++;
        }
    }
    return n;
}

/* 可視行番号 -> tasks の番号。無ければ -1。 */
static int visible_at(int row, uint32_t today) {
    int seen = 0;
    for (int i = 0; i < task_n; i++) {
        if (!visible(&tasks[i], today)) {
            continue;
        }
        if (seen == row) {
            return i;
        }
        seen++;
    }
    return -1;
}

static int sel_row(uint32_t today) {
    int seen = 0;
    for (int i = 0; i < task_n; i++) {
        if (!visible(&tasks[i], today)) {
            continue;
        }
        if (i == sel) {
            return seen;
        }
        seen++;
    }
    return -1;
}

static void fix_selection(uint32_t today) {
    if (sel >= 0 && sel < task_n &&
        visible(&tasks[sel], today)) {
        return;
    }
    sel = visible_at(0, today);
}

/* ---- 保存形式 ---- */

/* 1 行を解釈する。成功したら 1。形式は
 * "完了(0/1)|優先度(0-2)|期限(YYYYMMDD か 0)|名前"。
 * 名前に '|' は入れられない (入力時に除く)。 */
static int parse_line(const char *s, size_t len, todo_task *out) {
    size_t p = 0;
    uint32_t fields[3];
    for (int f = 0; f < 3; f++) {
        uint32_t v = 0;
        int digits = 0;
        while (p < len && s[p] >= '0' && s[p] <= '9') {
            v = v * 10u + (uint32_t)(s[p] - '0');
            if (v > 99999999u) {
                return 0;
            }
            p++;
            digits++;
        }
        if (digits == 0 || p >= len || s[p] != '|') {
            return 0;
        }
        p++;
        fields[f] = v;
    }
    if (fields[0] > 1 || fields[1] > 2) {
        return 0;
    }
    if (fields[2] != 0 && !valid_ymd(fields[2])) {
        return 0;
    }
    size_t nl = len - p;
    if (nl == 0 || nl >= NAME_CAP) {
        return 0;
    }
    for (size_t i = 0; i < nl; i++) {
        unsigned char c = (unsigned char)s[p + i];
        if (c < 0x20 || c == 0x7F) {
            return 0;
        }
    }
    out->done = (uint8_t)fields[0];
    out->prio = (uint8_t)fields[1];
    out->due = fields[2];
    g_memcpy(out->name, s + p, nl);
    out->name[nl] = '\0';
    return 1;
}

static void preserve_line(const char *s, size_t len) {
    if (preserve_len + len + 1 > PRESERVE_CAP) {
        preserve_full = 1;
        return;
    }
    g_memcpy(preserve + preserve_len, s, len);
    preserve_len += len;
    preserve[preserve_len++] = '\n';
}

static void load_tasks(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    task_n = 0;
    skipped_n = 0;
    overflow_n = 0;
    preserve_len = 0;
    preserve_full = 0;
    static char buf[READ_CAP + 1];
    long n = gui_file_read("todo.txt", buf, READ_CAP);
    if (n < 0) {
        n = 0;
    }
    if (n > READ_CAP) {
        n = READ_CAP;
    }
    buf[n] = '\0';
    int truncated = (n == READ_CAP);
    long off = 0;
    while (off < n) {
        long eol = off;
        while (eol < n && buf[eol] != '\n') {
            eol++;
        }
        size_t len = (size_t)(eol - off);
        if (len > 0 && buf[off + (long)len - 1] == '\r') {
            len--;
        }
        if (len > 0 && buf[off] != '#') {
            todo_task t;
            if (parse_line(buf + off, len, &t)) {
                if (task_n < MAX_TASKS) {
                    tasks[task_n++] = t;
                } else {
                    overflow_n++;
                    preserve_line(buf + off, len);
                }
            } else {
                skipped_n++;
                preserve_line(buf + off, len);
            }
        }
        off = eol + 1;
    }
    if (truncated) {
        /* 読み切れなかった分がある。保存すると消える
         * ため、保存を止めて正直に出す。 */
        preserve_full = 1;
    }
    sel = task_n > 0 ? 0 : -1;
    char log[64];
    copy_str(log, sizeof(log), "todo: loaded ");
    append_num(log, sizeof(log), (uint32_t)task_n);
    append_str(log, sizeof(log), " tasks");
    gui_log(log);
    if (skipped_n > 0 || overflow_n > 0 || preserve_full) {
        set_status("Some lines could not be loaded; they "
                   "are kept as-is on save",
                   "読めない行があります。保存時もそのまま"
                   "保持します");
    }
}

static int save_tasks(void) {
    if (preserve_full) {
        set_status("todo.txt is too large to rewrite "
                   "safely; not saved",
                   "todo.txt が大きすぎて安全に書き直せ"
                   "ません。保存していません");
        gui_log("todo: save refused (file too large)");
        return -1;
    }
    static char buf[SAVE_CAP];
    size_t p = 0;
    const char *head = "# prism todo v1\n";
    while (*head != '\0') {
        buf[p++] = *head++;
    }
    for (int i = 0; i < task_n; i++) {
        char line[NAME_CAP + 24];
        line[0] = '\0';
        append_num(line, sizeof(line), tasks[i].done);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), tasks[i].prio);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), tasks[i].due);
        append_str(line, sizeof(line), "|");
        append_str(line, sizeof(line), tasks[i].name);
        append_str(line, sizeof(line), "\n");
        size_t ll = g_strlen(line);
        g_memcpy(buf + p, line, ll);
        p += ll;
    }
    if (preserve_len > 0) {
        g_memcpy(buf + p, preserve, preserve_len);
        p += preserve_len;
    }
    if (gui_file_write("todo.txt", buf, p) != 0) {
        set_status("Save failed", "保存に失敗しました");
        gui_log("todo: save failed");
        return -1;
    }
    char log[64];
    copy_str(log, sizeof(log), "todo: saved ");
    append_num(log, sizeof(log), (uint32_t)task_n);
    append_str(log, sizeof(log), " tasks");
    gui_log(log);
    return 0;
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

/* 名前欄へ文字列を足す。UTF-8 の途中では切らない。
 * 入り切らなければ 0 を返す。 */
static int name_append(const char *s) {
    size_t cur = g_strlen(edit_name);
    size_t i = 0;
    int all = 1;
    while (s[i] != '\0') {
        unsigned char c = (unsigned char)s[i];
        size_t step = c < 0x80 ? 1
                      : (c & 0xE0) == 0xC0 ? 2
                      : (c & 0xF0) == 0xE0 ? 3
                      : (c & 0xF8) == 0xF0 ? 4
                                           : 1;
        if (s[i] == '|' || c < 0x20 || c == 0x7F) {
            i++;
            continue;
        }
        if (cur + step >= NAME_CAP) {
            all = 0;
            break;
        }
        for (size_t k = 0; k < step && s[i + k] != '\0'; k++) {
            edit_name[cur++] = s[i + k];
        }
        i += step;
    }
    edit_name[cur] = '\0';
    if (!all) {
        set_status("Name is at the 95-byte limit",
                   "名前が上限 (95 バイト) に達しています");
    }
    return all;
}

static void name_backspace(void) {
    size_t n = g_strlen(edit_name);
    if (n == 0) {
        return;
    }
    n--;
    while (n > 0 &&
           ((unsigned char)edit_name[n] & 0xC0) == 0x80) {
        n--;
    }
    edit_name[n] = '\0';
}

/* キーを IME へ渡す。消費したら 1。 */
static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        (void)name_append(ime.commit);
    }
    return ime.consumed != 0;
}

/* ---- 操作 ---- */

static const char *filter_name(int f) {
    switch (f) {
    case 1:
        return L("Today", "今日");
    case 2:
        return L("Overdue", "期限切れ");
    case 3:
        return L("Done", "完了");
    default:
        return L("All", "すべて");
    }
}

static void set_filter(int f) {
    filter = f;
    scroll = 0;
    confirm_delete = 0;
    fix_selection(today_ymd());
    char log[80];
    copy_str(log, sizeof(log), "todo: filter ");
    append_str(log, sizeof(log),
               f == 1 ? "today"
               : f == 2 ? "overdue"
               : f == 3 ? "done"
                        : "all");
    append_str(log, sizeof(log), " (");
    append_num(log, sizeof(log),
               (uint32_t)visible_count(today_ymd()));
    append_str(log, sizeof(log), " shown)");
    gui_log(log);
}

static void start_new(void) {
    if (task_n >= MAX_TASKS) {
        set_status("Task limit reached (128); delete "
                   "some first",
                   "タスク上限 (128 件) です。先に削除して"
                   "ください");
        gui_log("todo: add refused (limit)");
        return;
    }
    editing = 1;
    edit_idx = -1;
    edit_field = 0;
    edit_name[0] = '\0';
    edit_due[0] = '\0';
    edit_prio = 1;
    confirm_delete = 0;
    set_status("Type a name, Tab = due/priority, "
               "Enter = save, Ctrl+G = cancel",
               "名前を入力、Tab = 期限/優先度、"
               "Enter = 保存、Ctrl+G = 取消");
}

static void start_edit(void) {
    if (sel < 0 || sel >= task_n) {
        return;
    }
    editing = 1;
    edit_idx = sel;
    edit_field = 0;
    copy_str(edit_name, sizeof(edit_name), tasks[sel].name);
    edit_prio = tasks[sel].prio;
    if (tasks[sel].due != 0) {
        uint32_t d = tasks[sel].due;
        edit_due[0] = '\0';
        append_num(edit_due, sizeof(edit_due), d / 10000u);
        append_str(edit_due, sizeof(edit_due), "-");
        char two[4];
        two[0] = '\0';
        (void)g_append_2digit(two, (d / 100u) % 100u);
        append_str(edit_due, sizeof(edit_due), two);
        append_str(edit_due, sizeof(edit_due), "-");
        two[0] = '\0';
        (void)g_append_2digit(two, d % 100u);
        append_str(edit_due, sizeof(edit_due), two);
    } else {
        edit_due[0] = '\0';
    }
    confirm_delete = 0;
    set_status("Tab = due/priority, Enter = save, "
               "Ctrl+G = cancel",
               "Tab = 期限/優先度、Enter = 保存、"
               "Ctrl+G = 取消");
}

/* "YYYY-MM-DD" / "YYYYMMDD" / 空を解釈する。
 * 成功したら 1 (out は 0 = 期限なし)。 */
static int parse_due_text(const char *s, uint32_t *out) {
    if (s[0] == '\0') {
        *out = 0;
        return 1;
    }
    uint32_t v = 0;
    int digits = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (s[i] == '-') {
            continue;
        }
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        v = v * 10u + (uint32_t)(s[i] - '0');
        digits++;
    }
    if (digits != 8 || !valid_ymd(v)) {
        return 0;
    }
    *out = v;
    return 1;
}

static void commit_edit(void) {
    if (edit_name[0] == '\0') {
        set_status("Name is empty", "名前が空です");
        return;
    }
    uint32_t due = 0;
    if (!parse_due_text(edit_due, &due)) {
        set_status("Due date must be YYYY-MM-DD "
                   "(empty = none)",
                   "期限は YYYY-MM-DD 形式です "
                   "(空 = 期限なし)");
        edit_field = 1;
        return;
    }
    int is_new = edit_idx < 0;
    if (is_new) {
        if (task_n >= MAX_TASKS) {
            set_status("Task limit reached (128)",
                       "タスク上限 (128 件) です");
            return;
        }
        edit_idx = task_n++;
        tasks[edit_idx].done = 0;
    }
    copy_str(tasks[edit_idx].name, NAME_CAP, edit_name);
    tasks[edit_idx].due = due;
    tasks[edit_idx].prio = (uint8_t)edit_prio;
    sel = edit_idx;
    editing = 0;
    if (save_tasks() == 0) {
        set_status(is_new ? "Task added" : "Task updated",
                   is_new ? "タスクを追加しました"
                          : "タスクを更新しました");
    }
    char log[NAME_CAP + 32];
    copy_str(log, sizeof(log),
             is_new ? "todo: added " : "todo: edited ");
    append_str(log, sizeof(log), tasks[sel].name);
    gui_log(log);
    fix_selection(today_ymd());
}

static void cancel_edit(void) {
    editing = 0;
    set_status("Edit cancelled", "編集を取り消しました");
    gui_log("todo: edit cancelled");
}

static void toggle_done(void) {
    if (sel < 0 || sel >= task_n) {
        return;
    }
    tasks[sel].done = tasks[sel].done ? 0 : 1;
    if (save_tasks() == 0) {
        set_status(tasks[sel].done ? "Marked done"
                                   : "Reopened",
                   tasks[sel].done ? "完了にしました"
                                   : "未完了に戻しました");
    }
    char log[NAME_CAP + 32];
    copy_str(log, sizeof(log),
             tasks[sel].done ? "todo: done " : "todo: reopened ");
    append_str(log, sizeof(log), tasks[sel].name);
    gui_log(log);
    fix_selection(today_ymd());
}

static void cycle_prio(void) {
    if (sel < 0 || sel >= task_n) {
        return;
    }
    tasks[sel].prio = (uint8_t)((tasks[sel].prio + 1) % 3);
    (void)save_tasks();
    char log[NAME_CAP + 32];
    copy_str(log, sizeof(log), "todo: priority ");
    append_num(log, sizeof(log), tasks[sel].prio);
    append_str(log, sizeof(log), " ");
    append_str(log, sizeof(log), tasks[sel].name);
    gui_log(log);
}

static void delete_selected(void) {
    if (sel < 0 || sel >= task_n) {
        return;
    }
    if (!confirm_delete) {
        confirm_delete = 1;
        set_status("Press d again to delete this task",
                   "もう一度 d でこのタスクを削除します");
        return;
    }
    confirm_delete = 0;
    char log[NAME_CAP + 32];
    copy_str(log, sizeof(log), "todo: deleted ");
    append_str(log, sizeof(log), tasks[sel].name);
    for (int i = sel + 1; i < task_n; i++) {
        tasks[i - 1] = tasks[i];
    }
    task_n--;
    if (sel >= task_n) {
        sel = task_n - 1;
    }
    if (save_tasks() == 0) {
        set_status("Task deleted", "タスクを削除しました");
    }
    gui_log(log);
    fix_selection(today_ymd());
}

static void move_sel(int delta) {
    uint32_t today = today_ymd();
    int row = sel_row(today);
    int n = visible_count(today);
    if (n == 0) {
        sel = -1;
        return;
    }
    row += delta;
    if (row < 0) {
        row = 0;
    }
    if (row >= n) {
        row = n - 1;
    }
    sel = visible_at(row, today);
}

/* ---- 描画 ---- */

static const char *prio_label(int prio) {
    return prio == 2 ? L("High", "高")
           : prio == 0 ? L("Low", "低")
                       : L("Mid", "中");
}

static void format_due(uint32_t due, char *dst, size_t cap) {
    dst[0] = '\0';
    if (due == 0) {
        append_str(dst, cap, "----/--/--");
        return;
    }
    append_num(dst, cap, due / 10000u);
    append_str(dst, cap, "/");
    char two[4];
    two[0] = '\0';
    (void)g_append_2digit(two, (due / 100u) % 100u);
    append_str(dst, cap, two);
    append_str(dst, cap, "/");
    two[0] = '\0';
    (void)g_append_2digit(two, due % 100u);
    append_str(dst, cap, two);
}

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    int px_body = (int)g_theme.aa_body_px;
    uint32_t w = gui_text_aa_w(ime.display, (uint32_t)px_body) +
                 96;
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        uint32_t cw =
            gui_text_aa_w(ime.cand[i], (uint32_t)px_body) + 96;
        if (cw > w) {
            w = cw;
        }
    }
    uint32_t maxw = g_theme.surf_w > 24 ? g_theme.surf_w - 24 : w;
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
    gui_fill((uint32_t)px, (uint32_t)(py + (int)h - 2), w, 2,
             acc);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime.display, 0xFFFFFF, (int32_t)panel);
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        int ry = py + 4 + (int)(i + 1) * ch;
        int chosen = (int)i == (int)ime.cand_index;
        if (chosen) {
            gui_fill((uint32_t)(px + 2), (uint32_t)ry, w - 4,
                     (uint32_t)ch, acc);
        }
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry,
                       ime.cand[i],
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
    load_tasks();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = (int)g_theme.cell_h;
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    uint32_t today = today_ymd();
    fix_selection(today);
    gui_clear(bg);

    int y = 8;
    gui_text_small(8, (uint32_t)y, L("ToDo", "タスク管理"),
                   acc, (int32_t)bg);
    /* 追加ボタン (右上)。 */
    {
        const char *ab = L("+ New (n)", "+ 新規 (n)");
        uint32_t aw =
            gui_text_aa_w(ab, g_theme.aa_body_px) + 18;
        add_btn_w = (int)aw;
        add_btn_x = w - 8 - (int)aw;
        gui_fill_round((uint32_t)add_btn_x, (uint32_t)y, aw,
                       (uint32_t)(ch + 4), 6, acc);
        gui_text_small((uint32_t)(add_btn_x + 9),
                       (uint32_t)(y + 2), ab, 0xFFFFFF,
                       (int32_t)acc);
    }
    y += ch + 8;

    /* フィルタタブ。 */
    {
        int x = 8;
        for (int f = 0; f < 4; f++) {
            const char *label = filter_name(f);
            uint32_t tw =
                gui_text_aa_w(label, g_theme.aa_body_px) + 20;
            tab_x[f] = x;
            tab_w[f] = (int)tw;
            uint32_t face = f == filter ? acc : g_theme.title_bg;
            gui_fill_round((uint32_t)x, (uint32_t)y, tw,
                           (uint32_t)(ch + 4), 6, face);
            gui_text_small((uint32_t)(x + 10),
                           (uint32_t)(y + 2), label,
                           f == filter ? 0xFFFFFF : fg,
                           (int32_t)face);
            x += (int)tw + 6;
        }
    }
    y += ch + 8;

    /* 件数。 */
    {
        int done_n = 0;
        int over_n = 0;
        int today_n = 0;
        for (int i = 0; i < task_n; i++) {
            if (tasks[i].done) {
                done_n++;
            }
            if (is_overdue(&tasks[i], today)) {
                over_n++;
            }
            if (is_today(&tasks[i], today) && !tasks[i].done) {
                today_n++;
            }
        }
        char line[192];
        line[0] = '\0';
        append_str(line, sizeof(line), L("All ", "全 "));
        append_num(line, sizeof(line), (uint32_t)task_n);
        append_str(line, sizeof(line),
                   L(" / open ", " 件 / 未完了 "));
        append_num(line, sizeof(line),
                   (uint32_t)(task_n - done_n));
        append_str(line, sizeof(line), L(" / done ", " / 完了 "));
        append_num(line, sizeof(line), (uint32_t)done_n);
        append_str(line, sizeof(line),
                   L(" / overdue ", " / 期限切れ "));
        append_num(line, sizeof(line), (uint32_t)over_n);
        append_str(line, sizeof(line),
                   L(" / today ", " / 今日 "));
        append_num(line, sizeof(line), (uint32_t)today_n);
        append_str(line, sizeof(line), L(" / shown ", " / 表示 "));
        append_num(line, sizeof(line),
                   (uint32_t)visible_count(today));
        if (skipped_n > 0 || overflow_n > 0) {
            append_str(line, sizeof(line),
                       L(" / kept lines ", " / 保持行 "));
            append_num(line, sizeof(line),
                       (uint32_t)(skipped_n + overflow_n));
        }
        gui_text_small(8, (uint32_t)y, line, dim, (int32_t)bg);
    }
    y += ch + 4;

    /* 下部: 編集パネルか案内+状態+上限。 */
    int bottom_h = editing ? (ch * 3 + 16) : (ch * 3 + 8);
    int list_bottom = h - bottom_h - 8;
    list_y0 = y;
    list_rows = (list_bottom - y) / (ch + 4);
    if (list_rows < 1) {
        list_rows = 1;
    }
    int row = sel_row(today);
    if (row >= 0) {
        if (row < scroll) {
            scroll = row;
        }
        if (row >= scroll + list_rows) {
            scroll = row - list_rows + 1;
        }
    }
    if (scroll < 0) {
        scroll = 0;
    }

    int shown = 0;
    for (int i = 0; i < task_n; i++) {
        if (!visible(&tasks[i], today)) {
            continue;
        }
        int r = shown++;
        if (r < scroll || r >= scroll + list_rows) {
            continue;
        }
        int ry = list_y0 + (r - scroll) * (ch + 4);
        const todo_task *t = &tasks[i];
        int over = is_overdue(t, today);
        int tod = is_today(t, today) && !t->done;
        uint32_t row_bg = i == sel ? g_theme.hover : bg;
        if (over) {
            row_bg = 0x5A2020;
        } else if (tod) {
            row_bg = 0x5A4A14;
        }
        if (i == sel && (over || tod)) {
            gui_fill(8, (uint32_t)ry, (uint32_t)(w - 16),
                     (uint32_t)(ch + 2), row_bg);
            gui_stroke_round(8, (uint32_t)ry,
                             (uint32_t)(w - 16),
                             (uint32_t)(ch + 2), 4, acc);
        } else if (row_bg != bg) {
            gui_fill(8, (uint32_t)ry, (uint32_t)(w - 16),
                     (uint32_t)(ch + 2), row_bg);
        }
        uint32_t tfg = t->done ? dim : fg;
        if (over || tod) {
            tfg = 0xFFFFFF;
        }
        char line[NAME_CAP + 64];
        line[0] = '\0';
        append_str(line, sizeof(line), t->done ? "[x] " : "[ ] ");
        append_str(line, sizeof(line),
                   t->prio == 2 ? "!! " : t->prio == 0 ? ".  "
                                                       : "!  ");
        char due[16];
        format_due(t->due, due, sizeof(due));
        append_str(line, sizeof(line), due);
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), prio_label(t->prio));
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), t->name);
        if (over) {
            append_str(line, sizeof(line),
                       L("  (overdue)", "  (期限切れ)"));
        } else if (tod) {
            append_str(line, sizeof(line),
                       L("  (today)", "  (今日)"));
        }
        gui_text_small(12, (uint32_t)(ry + 1), line, tfg,
                       (int32_t)row_bg);
        if (t->done) {
            /* 打ち消し線。 */
            uint32_t tw =
                gui_text_aa_w(line, g_theme.aa_body_px);
            gui_line(12, ry + ch / 2, 12 + (int)tw,
                     ry + ch / 2, dim);
        }
    }
    if (shown == 0) {
        gui_text_small(12, (uint32_t)list_y0,
                       L("No tasks here. Press n to add one.",
                         "タスクはありません。n で追加します"),
                       dim, (int32_t)bg);
    }

    int by = h - bottom_h;
    if (editing) {
        gui_fill(8, (uint32_t)by, (uint32_t)(w - 16),
                 (uint32_t)(bottom_h - 4), g_theme.title_bg);
        char line[NAME_CAP + 64];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   edit_field == 0 ? "> " : "  ");
        append_str(line, sizeof(line), L("Name: ", "名前: "));
        append_str(line, sizeof(line), edit_name);
        if (edit_field == 0) {
            append_str(line, sizeof(line), "_");
        }
        gui_text_small(12, (uint32_t)(by + 4), line, fg,
                       (int32_t)g_theme.title_bg);
        line[0] = '\0';
        append_str(line, sizeof(line),
                   edit_field == 1 ? "> " : "  ");
        append_str(line, sizeof(line),
                   L("Due (YYYY-MM-DD, t=today, c=clear): ",
                     "期限 (YYYY-MM-DD、t=今日、c=消去): "));
        append_str(line, sizeof(line),
                   edit_due[0] != '\0' ? edit_due
                                       : L("(none)", "(なし)"));
        if (edit_field == 1) {
            append_str(line, sizeof(line), "_");
        }
        append_str(line, sizeof(line), "   ");
        append_str(line, sizeof(line),
                   edit_field == 2 ? "> " : "  ");
        append_str(line, sizeof(line),
                   L("Priority: ", "優先度: "));
        append_str(line, sizeof(line), prio_label(edit_prio));
        gui_text_small(12, (uint32_t)(by + 4 + ch), line, fg,
                       (int32_t)g_theme.title_bg);
        /* 保存 / 取消ボタン。 */
        edit_btn_y = by + 4 + ch * 2;
        const char *sv = L("Save (Enter)", "保存 (Enter)");
        const char *cn = L("Cancel (Ctrl+G)", "取消 (Ctrl+G)");
        uint32_t sw =
            gui_text_aa_w(sv, g_theme.aa_body_px) + 18;
        uint32_t cw =
            gui_text_aa_w(cn, g_theme.aa_body_px) + 18;
        edit_btn_w = (int)(sw > cw ? sw : cw);
        save_btn_x = 12;
        cancel_btn_x = 12 + edit_btn_w + 8;
        gui_fill_round((uint32_t)save_btn_x,
                       (uint32_t)edit_btn_y, sw,
                       (uint32_t)(ch + 2), 6, acc);
        gui_text_small((uint32_t)(save_btn_x + 9),
                       (uint32_t)(edit_btn_y + 1), sv, 0xFFFFFF,
                       (int32_t)acc);
        gui_fill_round((uint32_t)cancel_btn_x,
                       (uint32_t)edit_btn_y, cw,
                       (uint32_t)(ch + 2), 6, g_theme.card);
        gui_text_small((uint32_t)(cancel_btn_x + 9),
                       (uint32_t)(edit_btn_y + 1), cn, fg,
                       (int32_t)g_theme.card);
        if (status[0] != '\0') {
            gui_text_small(
                (uint32_t)(cancel_btn_x + (int)cw + 12),
                (uint32_t)(edit_btn_y + 1), status, dim,
                (int32_t)bg);
        }
    } else {
        gui_text_small(
            8, (uint32_t)by,
            L("n new, Enter edit, Space done, d delete, "
              "p priority, f filter, F9 IME",
              "n 新規、Enter 編集、Space 完了、d 削除、"
              "p 優先度、f フィルタ、F9 日本語入力"),
            dim, (int32_t)bg);
        gui_text_small(8, (uint32_t)(by + ch),
                       status[0] != '\0' ? status : "",
                       acc, (int32_t)bg);
        char line[160];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Limit: 128 tasks, name 95 bytes. "
                     "Saved to todo.txt. ",
                     "上限: 128 件、名前 95 バイト。"
                     "todo.txt に保存します。"));
        if (ime.on) {
            append_str(line, sizeof(line), "[IME F9] ");
        }
        gui_text_small(8, (uint32_t)(by + ch * 2), line, dim,
                       (int32_t)bg);
    }
    draw_ime_panel(by);
}

/* ---- キー ---- */

#define K_CTRL_G 0xB6

static void on_key_edit(int c) {
    if (c == K_CTRL_G) {
        if (ime.active) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_CANCEL;
            (void)gui_ime(&ime);
            return;
        }
        cancel_edit();
        return;
    }
    if (c == '\t') {
        edit_field = (edit_field + 1) % 3;
        return;
    }
    if (edit_field == 0) {
        /* IME: 変換中は Enter/Space も変換に使う。
         * 変換中でなければ通常キーとして扱う。 */
        if (ime.on &&
            (ime.active || (c >= 32 && c <= 126) ||
             c == '\b' || c == 0x7F)) {
            if (ime_feed_key(c)) {
                return;
            }
        }
        if (c == '\n' || c == '\r') {
            commit_edit();
            return;
        }
        if (c == '\b' || c == 0x7F) {
            name_backspace();
            return;
        }
        if (c >= 32 && c <= 126 && c != '|') {
            char s[2] = {(char)c, '\0'};
            (void)name_append(s);
        }
        return;
    }
    if (c == '\n' || c == '\r') {
        commit_edit();
        return;
    }
    if (edit_field == 1) {
        if (c == 't' || c == 'T') {
            uint32_t today = today_ymd();
            if (today != 0) {
                edit_due[0] = '\0';
                append_num(edit_due, sizeof(edit_due),
                           today / 10000u);
                append_str(edit_due, sizeof(edit_due), "-");
                char two[4];
                two[0] = '\0';
                (void)g_append_2digit(two,
                                      (today / 100u) % 100u);
                append_str(edit_due, sizeof(edit_due), two);
                append_str(edit_due, sizeof(edit_due), "-");
                two[0] = '\0';
                (void)g_append_2digit(two, today % 100u);
                append_str(edit_due, sizeof(edit_due), two);
            }
            return;
        }
        if (c == 'c' || c == 'C') {
            edit_due[0] = '\0';
            return;
        }
        if (c == '\b' || c == 0x7F) {
            size_t n = g_strlen(edit_due);
            if (n > 0) {
                edit_due[n - 1] = '\0';
            }
            return;
        }
        if ((c >= '0' && c <= '9') || c == '-') {
            size_t n = g_strlen(edit_due);
            if (n + 1 < sizeof(edit_due)) {
                edit_due[n] = (char)c;
                edit_due[n + 1] = '\0';
            }
        }
        return;
    }
    /* 優先度欄。 */
    if (c == KEY_LEFT) {
        edit_prio = (edit_prio + 2) % 3;
    } else if (c == KEY_RIGHT || c == ' ' || c == 'p') {
        edit_prio = (edit_prio + 1) % 3;
    }
}

static void on_key(int c) {
    load_tasks();
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (editing) {
        on_key_edit(c);
        return;
    }
    if (c != 'd' && c != 'D') {
        confirm_delete = 0;
    }
    switch (c) {
    case 'n':
    case 'N':
        start_new();
        break;
    case '\n':
    case '\r':
    case 'e':
    case 'E':
        start_edit();
        break;
    case ' ':
        toggle_done();
        break;
    case 'd':
    case 'D':
        delete_selected();
        break;
    case 'p':
    case 'P':
        cycle_prio();
        break;
    case 'f':
    case 'F':
        set_filter((filter + 1) % 4);
        break;
    case '1':
        set_filter(0);
        break;
    case '2':
        set_filter(1);
        break;
    case '3':
        set_filter(2);
        break;
    case '4':
        set_filter(3);
        break;
    case KEY_UP:
        move_sel(-1);
        break;
    case KEY_DOWN:
        move_sel(1);
        break;
    case KEY_PGUP:
        move_sel(-10);
        break;
    case KEY_PGDN:
        move_sel(10);
        break;
    default:
        break;
    }
}

static void on_click(int x, int y) {
    load_tasks();
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && editing &&
                edit_field == 0) {
                (void)name_append(ime.commit);
            }
        }
        return;
    }
    if (editing) {
        if (y >= edit_btn_y && y < edit_btn_y + ch + 2) {
            if (x >= save_btn_x &&
                x < save_btn_x + edit_btn_w) {
                commit_edit();
            } else if (x >= cancel_btn_x &&
                       x < cancel_btn_x + edit_btn_w) {
                cancel_edit();
            }
        }
        return;
    }
    if (y >= 8 && y < 8 + ch + 4 && x >= add_btn_x &&
        x < add_btn_x + add_btn_w) {
        start_new();
        return;
    }
    int tab_y = 8 + ch + 8;
    if (y >= tab_y && y < tab_y + ch + 4) {
        for (int f = 0; f < 4; f++) {
            if (x >= tab_x[f] && x < tab_x[f] + tab_w[f]) {
                set_filter(f);
                return;
            }
        }
        return;
    }
    if (y >= list_y0) {
        int r = (y - list_y0) / (ch + 4);
        if (r >= 0 && r < list_rows) {
            int idx = visible_at(scroll + r, today_ymd());
            if (idx >= 0) {
                sel = idx;
                confirm_delete = 0;
                if (x < 44) {
                    toggle_done();
                }
            }
        }
    }
}

void app_main(void) {
    gui_log("todo: isolated app started");
    load_tasks();
    ime_query();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("todo: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("todo: fault did NOT happen (unexpected)");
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
