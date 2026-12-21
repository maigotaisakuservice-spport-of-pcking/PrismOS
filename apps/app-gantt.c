/* PrismOS — ガントチャート (分離版)
 *
 * 110 本プログラムの第 14 弾。純ロジック型の分離
 * ゲストで、データは gantt.txt (1 行 1 件、
 * "開始|終了|進捗|名前") へ GUI_FILE_READ /
 * GUI_FILE_WRITE で読み書きする。書き込みはシェル側で
 * ディスクへ同期されるため、再起動後も残る。
 *
 * 横棒チャートは日付軸つきで描き、「今日」の線は RTC
 * の実日付で引く。期間は左右キーでスクロールし、
 * +/- で日幅 (2〜32 px/日) をズームする。進捗は
 * バーの塗りと % 表示で示す。壊れた行・上限を超えた
 * 行は捨てずに生のまま保持し、保存時に末尾へ書き戻す
 * (黙って落とさない)。保持バッファにも入らない場合
 * は保存を止めて画面に正直に出す。タスク名は IME
 * (F9) 経由の日本語入力に対応。
 */
#include "guilib.h"

#define MAX_TASKS 64
#define NAME_CAP 96 /* バイト数 (NUL 含む) */
#define READ_CAP 32768
#define PRESERVE_CAP 16384
#define SAVE_CAP (MAX_TASKS * (NAME_CAP + 32) + PRESERVE_CAP)
#define NAME_W 200 /* 名前列の幅 (px) */

typedef struct {
    uint32_t start; /* YYYYMMDD */
    uint32_t end;   /* YYYYMMDD、start 以上 */
    uint8_t prog;   /* 0〜100 */
    char name[NAME_CAP];
} gantt_task;

static gantt_task tasks[MAX_TASKS];
static int task_n;
static int loaded;
static int skipped_n;  /* 読めなかった行の数 */
static int overflow_n; /* 上限超過で保持した行の数 */
static char preserve[PRESERVE_CAP];
static size_t preserve_len;
static int preserve_full; /* 保持しきれず保存不可 */

static int sel;    /* tasks 上の選択 (-1 = なし) */
static int scroll; /* 表示先頭の行番号 */
static int confirm_delete;

/* 表示期間: view_start は epoch 日数 (1970-01-01 = 0)。 */
static int32_t view_start;
static int view_init;
static int zoom_idx; /* ZOOM_PX の添字 */
static const int ZOOM_PX[5] = {2, 4, 8, 16, 32};

static int editing;    /* 0 一覧 1 編集中 */
static int edit_idx;   /* 編集対象 (-1 = 新規) */
static int edit_field; /* 0 名前 1 開始 2 終了 3 進捗 */
static char edit_name[NAME_CAP];
static char edit_start[16]; /* "YYYY-MM-DD" */
static char edit_end[16];
static char edit_prog[8]; /* "0"〜"100" */

static char status[160];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* クリック判定用に描画時に記録する配置。 */
static int chart_x;
static int chart_w;
static int rows_y0;
static int rows_n;
static int row_h;
static int btn_y;
static int btn_h;
static int new_btn_x;
static int new_btn_w;
static int today_btn_x;
static int today_btn_w;
static int zout_btn_x;
static int zin_btn_x;
static int zoom_btn_w;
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

static void append_2dig(char *dst, size_t cap, uint32_t v) {
    char two[4];
    two[0] = '\0';
    (void)g_append_2digit(two, v);
    append_str(dst, cap, two);
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

/* ---- 日付 ---- */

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

/* 年月日 -> epoch 日数 (整数のみ)。 */
static int32_t days_from_ymd(uint32_t ymd) {
    int32_t y = (int32_t)(ymd / 10000u);
    int32_t m = (int32_t)((ymd / 100u) % 100u);
    int32_t d = (int32_t)(ymd % 100u);
    y -= m <= 2;
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* epoch 日数 -> 年月日。 */
static uint32_t ymd_from_days(int32_t z) {
    z += 719468;
    int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    int32_t doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 -
                   doe / 146096) / 365;
    int32_t y = yoe + era * 400;
    int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int32_t mp = (5 * doy + 2) / 153;
    int32_t d = doy - (153 * mp + 2) / 5 + 1;
    int32_t m = mp + (mp < 10 ? 3 : -9);
    y += m <= 2;
    return (uint32_t)y * 10000u + (uint32_t)m * 100u +
           (uint32_t)d;
}

/* 曜日 (0 = 日曜)。epoch 0 日目は木曜。 */
static int weekday_of(int32_t day) {
    int32_t w = (day + 4) % 7;
    return (int)(w < 0 ? w + 7 : w);
}

static void format_ymd(uint32_t ymd, char *dst, size_t cap) {
    dst[0] = '\0';
    append_num(dst, cap, ymd / 10000u);
    append_str(dst, cap, "/");
    append_2dig(dst, cap, (ymd / 100u) % 100u);
    append_str(dst, cap, "/");
    append_2dig(dst, cap, ymd % 100u);
}

static void format_ymd_dash(uint32_t ymd, char *dst, size_t cap) {
    dst[0] = '\0';
    append_num(dst, cap, ymd / 10000u);
    append_str(dst, cap, "-");
    append_2dig(dst, cap, (ymd / 100u) % 100u);
    append_str(dst, cap, "-");
    append_2dig(dst, cap, ymd % 100u);
}

/* "YYYY-MM-DD" / "YYYYMMDD" を解釈する。成功したら 1。 */
static int parse_date_text(const char *s, uint32_t *out) {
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

static int is_overdue(const gantt_task *t, uint32_t today) {
    return today != 0 && t->end < today && t->prog < 100;
}

/* ---- 保存形式 ---- */

/* 1 行を解釈する。成功したら 1。形式は
 * "開始(YYYYMMDD)|終了(YYYYMMDD)|進捗(0-100)|名前"。
 * 名前に '|' は入れられない (入力時に除く)。 */
static int parse_line(const char *s, size_t len,
                      gantt_task *out) {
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
    if (!valid_ymd(fields[0]) || !valid_ymd(fields[1]) ||
        fields[1] < fields[0] || fields[2] > 100) {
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
    out->start = fields[0];
    out->end = fields[1];
    out->prog = (uint8_t)fields[2];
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
    long n = gui_file_read("gantt.txt", buf, READ_CAP);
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
            gantt_task t;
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
    copy_str(log, sizeof(log), "gantt: loaded ");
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
        set_status("gantt.txt is too large to rewrite "
                   "safely; not saved",
                   "gantt.txt が大きすぎて安全に書き直せ"
                   "ません。保存していません");
        gui_log("gantt: save refused (file too large)");
        return -1;
    }
    static char buf[SAVE_CAP];
    size_t p = 0;
    const char *head = "# prism gantt v1\n";
    while (*head != '\0') {
        buf[p++] = *head++;
    }
    for (int i = 0; i < task_n; i++) {
        char line[NAME_CAP + 32];
        line[0] = '\0';
        append_num(line, sizeof(line), tasks[i].start);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), tasks[i].end);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), tasks[i].prog);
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
    if (gui_file_write("gantt.txt", buf, p) != 0) {
        set_status("Save failed", "保存に失敗しました");
        gui_log("gantt: save failed");
        return -1;
    }
    char log[64];
    copy_str(log, sizeof(log), "gantt: saved ");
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

/* ---- 表示期間 ---- */

static int px_per_day(void) {
    return ZOOM_PX[zoom_idx];
}

static int visible_days(void) {
    int ppd = px_per_day();
    int cw = chart_w > 0 ? chart_w : 640;
    int d = cw / ppd;
    return d < 1 ? 1 : d;
}

static void log_view(void) {
    char log[64];
    copy_str(log, sizeof(log), "gantt: view ");
    append_num(log, sizeof(log), ymd_from_days(view_start));
    append_str(log, sizeof(log), " zoom ");
    append_num(log, sizeof(log), (uint32_t)px_per_day());
    gui_log(log);
}

static void center_on(int32_t day) {
    view_start = day - visible_days() / 3;
}

static void scroll_view(int32_t delta_days) {
    view_start += delta_days;
    log_view();
}

static void zoom_view(int delta) {
    int nz = zoom_idx + delta;
    if (nz < 0 || nz > 4) {
        return;
    }
    int32_t center = view_start + visible_days() / 2;
    zoom_idx = nz;
    view_start = center - visible_days() / 2;
    log_view();
}

static void goto_today(void) {
    uint32_t today = today_ymd();
    if (today == 0) {
        return;
    }
    center_on(days_from_ymd(today));
    log_view();
}

/* ---- 操作 ---- */

static void start_new(void) {
    if (task_n >= MAX_TASKS) {
        set_status("Task limit reached (64); delete "
                   "some first",
                   "タスク上限 (64 件) です。先に削除して"
                   "ください");
        gui_log("gantt: add refused (limit)");
        return;
    }
    editing = 1;
    edit_idx = -1;
    edit_field = 0;
    edit_name[0] = '\0';
    uint32_t today = today_ymd();
    if (today == 0) {
        today = 20260101u;
    }
    format_ymd_dash(today, edit_start, sizeof(edit_start));
    format_ymd_dash(ymd_from_days(days_from_ymd(today) + 6),
                    edit_end, sizeof(edit_end));
    copy_str(edit_prog, sizeof(edit_prog), "0");
    confirm_delete = 0;
    set_status("Type a name, Tab = start/end/progress, "
               "Enter = save, Ctrl+G = cancel",
               "名前を入力、Tab = 開始/終了/進捗、"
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
    format_ymd_dash(tasks[sel].start, edit_start,
                    sizeof(edit_start));
    format_ymd_dash(tasks[sel].end, edit_end, sizeof(edit_end));
    edit_prog[0] = '\0';
    append_num(edit_prog, sizeof(edit_prog), tasks[sel].prog);
    confirm_delete = 0;
    set_status("Tab = start/end/progress, Enter = save, "
               "Ctrl+G = cancel",
               "Tab = 開始/終了/進捗、Enter = 保存、"
               "Ctrl+G = 取消");
}

static void commit_edit(void) {
    if (edit_name[0] == '\0') {
        set_status("Name is empty", "名前が空です");
        edit_field = 0;
        return;
    }
    uint32_t start = 0;
    uint32_t end = 0;
    if (!parse_date_text(edit_start, &start)) {
        set_status("Start date must be YYYY-MM-DD",
                   "開始日は YYYY-MM-DD 形式です");
        edit_field = 1;
        return;
    }
    if (!parse_date_text(edit_end, &end)) {
        set_status("End date must be YYYY-MM-DD",
                   "終了日は YYYY-MM-DD 形式です");
        edit_field = 2;
        return;
    }
    if (end < start) {
        set_status("End date is before the start date",
                   "終了日が開始日より前です");
        edit_field = 2;
        return;
    }
    int prog = 0;
    for (size_t i = 0; edit_prog[i] != '\0'; i++) {
        if (edit_prog[i] < '0' || edit_prog[i] > '9') {
            prog = -1;
            break;
        }
        prog = prog * 10 + (edit_prog[i] - '0');
    }
    if (prog < 0 || prog > 100) {
        set_status("Progress must be 0-100",
                   "進捗は 0〜100 です");
        edit_field = 3;
        return;
    }
    int is_new = edit_idx < 0;
    if (is_new) {
        if (task_n >= MAX_TASKS) {
            set_status("Task limit reached (64)",
                       "タスク上限 (64 件) です");
            return;
        }
        edit_idx = task_n++;
    }
    copy_str(tasks[edit_idx].name, NAME_CAP, edit_name);
    tasks[edit_idx].start = start;
    tasks[edit_idx].end = end;
    tasks[edit_idx].prog = (uint8_t)prog;
    sel = edit_idx;
    editing = 0;
    if (save_tasks() == 0) {
        set_status(is_new ? "Task added" : "Task updated",
                   is_new ? "タスクを追加しました"
                          : "タスクを更新しました");
    }
    char log[NAME_CAP + 32];
    copy_str(log, sizeof(log),
             is_new ? "gantt: added " : "gantt: edited ");
    append_str(log, sizeof(log), tasks[sel].name);
    gui_log(log);
}

static void cancel_edit(void) {
    editing = 0;
    set_status("Edit cancelled", "編集を取り消しました");
    gui_log("gantt: edit cancelled");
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
    copy_str(log, sizeof(log), "gantt: deleted ");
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
}

/* , . で選択タスクの進捗を 10 ずつ増減する。 */
static void adjust_progress(int delta) {
    if (sel < 0 || sel >= task_n) {
        return;
    }
    int p = (int)tasks[sel].prog + delta;
    if (p < 0) {
        p = 0;
    }
    if (p > 100) {
        p = 100;
    }
    if (p == (int)tasks[sel].prog) {
        return;
    }
    tasks[sel].prog = (uint8_t)p;
    (void)save_tasks();
    char log[NAME_CAP + 32];
    copy_str(log, sizeof(log), "gantt: progress ");
    append_num(log, sizeof(log), (uint32_t)p);
    append_str(log, sizeof(log), " ");
    append_str(log, sizeof(log), tasks[sel].name);
    gui_log(log);
}

static void move_sel(int delta) {
    if (task_n == 0) {
        sel = -1;
        return;
    }
    sel += delta;
    if (sel < 0) {
        sel = 0;
    }
    if (sel >= task_n) {
        sel = task_n - 1;
    }
}

/* ---- 描画 ---- */

/* 幅 max_px に収まるよう UTF-8 の切れ目で切り詰める。 */
static void fit_text(char *dst, size_t cap, const char *src,
                     int max_px) {
    copy_str(dst, cap, src);
    if ((int)gui_text_aa_w(dst, g_theme.aa_body_px) <= max_px) {
        return;
    }
    size_t n = g_strlen(dst);
    while (n > 0) {
        n--;
        while (n > 0 &&
               ((unsigned char)dst[n] & 0xC0) == 0x80) {
            n--;
        }
        dst[n] = '\0';
        char tmp[NAME_CAP + 4];
        copy_str(tmp, sizeof(tmp), dst);
        append_str(tmp, sizeof(tmp), "..");
        if ((int)gui_text_aa_w(tmp, g_theme.aa_body_px) <=
            max_px) {
            copy_str(dst, cap, tmp);
            return;
        }
    }
    copy_str(dst, cap, "..");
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

/* 右上ボタン群を描き、クリック判定用に位置を記録する。 */
static void draw_buttons(int w, int y, int ch) {
    uint32_t acc = g_theme.accent;
    uint32_t fg = g_theme.text;
    btn_y = y;
    btn_h = ch + 4;
    const char *nb = L("+ New (n)", "+ 新規 (n)");
    const char *tb = L("Today (t)", "今日 (t)");
    uint32_t nw = gui_text_aa_w(nb, g_theme.aa_body_px) + 18;
    uint32_t tw = gui_text_aa_w(tb, g_theme.aa_body_px) + 18;
    zoom_btn_w = 34;
    int x = w - 8;
    x -= (int)nw;
    new_btn_x = x;
    new_btn_w = (int)nw;
    gui_fill_round((uint32_t)x, (uint32_t)y, nw,
                   (uint32_t)btn_h, 6, acc);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2), nb,
                   0xFFFFFF, (int32_t)acc);
    x -= 6 + zoom_btn_w;
    zin_btn_x = x;
    gui_fill_round((uint32_t)x, (uint32_t)y,
                   (uint32_t)zoom_btn_w, (uint32_t)btn_h, 6,
                   g_theme.card);
    gui_text_small((uint32_t)(x + 12), (uint32_t)(y + 2), "+",
                   fg, (int32_t)g_theme.card);
    x -= 6 + zoom_btn_w;
    zout_btn_x = x;
    gui_fill_round((uint32_t)x, (uint32_t)y,
                   (uint32_t)zoom_btn_w, (uint32_t)btn_h, 6,
                   g_theme.card);
    gui_text_small((uint32_t)(x + 12), (uint32_t)(y + 2), "-",
                   fg, (int32_t)g_theme.card);
    x -= 6 + (int)tw;
    today_btn_x = x;
    today_btn_w = (int)tw;
    gui_fill_round((uint32_t)x, (uint32_t)y, tw,
                   (uint32_t)btn_h, 6, g_theme.card);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2), tb, fg,
                   (int32_t)g_theme.card);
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
    int32_t today_day = today != 0 ? days_from_ymd(today) : 0;
    chart_x = 8 + NAME_W + 8;
    chart_w = w - chart_x - 8;
    if (chart_w < 80) {
        chart_w = 80;
    }
    if (!view_init) {
        view_init = 1;
        zoom_idx = 2; /* 8 px/日 */
        if (today != 0) {
            center_on(today_day);
        } else if (task_n > 0) {
            view_start = days_from_ymd(tasks[0].start) - 7;
        } else {
            view_start = days_from_ymd(20260101u);
        }
    }
    if (sel >= task_n) {
        sel = task_n - 1;
    }
    gui_clear(bg);

    int y = 8;
    gui_text_small(8, (uint32_t)y,
                   L("Gantt Chart", "ガントチャート"), acc,
                   (int32_t)bg);
    draw_buttons(w, y, ch);
    y += ch + 8;

    /* 期間と件数。 */
    {
        int done_n = 0;
        int over_n = 0;
        for (int i = 0; i < task_n; i++) {
            if (tasks[i].prog >= 100) {
                done_n++;
            }
            if (is_overdue(&tasks[i], today)) {
                over_n++;
            }
        }
        char a[16];
        char b[16];
        format_ymd(ymd_from_days(view_start), a, sizeof(a));
        format_ymd(ymd_from_days(view_start + visible_days() - 1),
                   b, sizeof(b));
        char line[224];
        line[0] = '\0';
        append_str(line, sizeof(line), a);
        append_str(line, sizeof(line), " - ");
        append_str(line, sizeof(line), b);
        append_str(line, sizeof(line), L("  Tasks ", "  全 "));
        append_num(line, sizeof(line), (uint32_t)task_n);
        append_str(line, sizeof(line), L(" / done ", " 件 / 完了 "));
        append_num(line, sizeof(line), (uint32_t)done_n);
        append_str(line, sizeof(line),
                   L(" / overdue ", " / 期限切れ "));
        append_num(line, sizeof(line), (uint32_t)over_n);
        append_str(line, sizeof(line), "  ");
        append_num(line, sizeof(line), (uint32_t)px_per_day());
        append_str(line, sizeof(line),
                   L(" px/day", " px/日"));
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
    int chart_bottom = h - bottom_h - 8;
    int axis_y = y;
    rows_y0 = axis_y + ch + 6;
    row_h = ch + 6;
    rows_n = (chart_bottom - rows_y0) / row_h;
    if (rows_n < 1) {
        rows_n = 1;
    }
    if (sel >= 0) {
        if (sel < scroll) {
            scroll = sel;
        }
        if (sel >= scroll + rows_n) {
            scroll = sel - rows_n + 1;
        }
    }
    if (scroll < 0) {
        scroll = 0;
    }
    int chart_h = chart_bottom - axis_y;
    int ppd = px_per_day();
    int ndays = visible_days();

    /* 週末の帯と格子線。 */
    for (int i = 0; i < ndays; i++) {
        int32_t day = view_start + i;
        int x = chart_x + i * ppd;
        uint32_t ymd = ymd_from_days(day);
        int wd = weekday_of(day);
        if (ppd >= 4 && (wd == 0 || wd == 6)) {
            gui_fill((uint32_t)x, (uint32_t)rows_y0,
                     (uint32_t)ppd,
                     (uint32_t)(chart_bottom - rows_y0),
                     g_theme.title_bg);
        }
        if (ymd % 100u == 1u) {
            gui_line(x, axis_y, x, chart_bottom,
                     g_theme.border);
        } else if (wd == 1) {
            gui_line(x, rows_y0, x, chart_bottom,
                     g_theme.card);
        } else if (ppd >= 16) {
            gui_line(x, rows_y0, x, chart_bottom,
                     g_theme.title_bg);
        }
    }
    /* 名前列とチャートの境目、軸の下線。 */
    gui_line(chart_x - 4, axis_y, chart_x - 4, chart_bottom,
             g_theme.border);
    gui_line(8, rows_y0 - 3, w - 8, rows_y0 - 3,
             g_theme.border);

    /* 日付軸ラベル。 */
    for (int i = 0; i < ndays; i++) {
        int32_t day = view_start + i;
        int x = chart_x + i * ppd;
        uint32_t ymd = ymd_from_days(day);
        uint32_t dom = ymd % 100u;
        int wd = weekday_of(day);
        char lab[16];
        lab[0] = '\0';
        uint32_t lfg = dim;
        if (ppd >= 16) {
            if (dom == 1u) {
                append_num(lab, sizeof(lab),
                           (ymd / 100u) % 100u);
                append_str(lab, sizeof(lab), "/1");
                lfg = acc;
            } else {
                append_num(lab, sizeof(lab), dom);
            }
        } else if (ppd >= 4) {
            /* 月初のラベルと重なる月曜ラベルは省く。 */
            int dim_m = g_days_in_month((int)(ymd / 10000u),
                                        (int)((ymd / 100u) % 100u));
            if (dom == 1u ||
                (wd == 1 && dom > 4u &&
                 (int)dom < dim_m - 3)) {
                append_num(lab, sizeof(lab),
                           (ymd / 100u) % 100u);
                append_str(lab, sizeof(lab), "/");
                append_num(lab, sizeof(lab), dom);
                if (dom == 1u) {
                    lfg = acc;
                }
            }
        } else {
            if (dom == 1u) {
                append_num(lab, sizeof(lab), ymd / 10000u);
                append_str(lab, sizeof(lab), "/");
                append_num(lab, sizeof(lab),
                           (ymd / 100u) % 100u);
                lfg = acc;
            }
        }
        if (lab[0] != '\0' && x + 4 < w - 8) {
            gui_text_small((uint32_t)(x + 2), (uint32_t)axis_y,
                           lab, lfg, (int32_t)bg);
        }
    }
    (void)chart_h;

    /* タスク行と横棒。 */
    for (int r = 0; r < rows_n; r++) {
        int i = scroll + r;
        if (i >= task_n) {
            break;
        }
        const gantt_task *t = &tasks[i];
        int ry = rows_y0 + r * row_h;
        int over = is_overdue(t, today);
        if (i == sel) {
            gui_fill(8, (uint32_t)ry, (uint32_t)(w - 16),
                     (uint32_t)(row_h - 2), g_theme.hover);
        }
        char nm[NAME_CAP + 4];
        fit_text(nm, sizeof(nm), t->name, NAME_W - 8);
        gui_text_small(12, (uint32_t)(ry + 3), nm,
                       t->prog >= 100 ? dim : fg,
                       (int32_t)(i == sel ? g_theme.hover : bg));
        int32_t sday = days_from_ymd(t->start);
        int32_t eday = days_from_ymd(t->end);
        int bx = chart_x + (int)(sday - view_start) * ppd;
        int bw = (int)(eday - sday + 1) * ppd;
        int by = ry + 3;
        int bh = ch - 2;
        if (bh < 6) {
            bh = 6;
        }
        int cx0 = bx < chart_x ? chart_x : bx;
        int cx1 = bx + bw > chart_x + chart_w
                      ? chart_x + chart_w
                      : bx + bw;
        if (cx1 > cx0) {
            uint32_t track = over ? 0x5A2020u : g_theme.card;
            uint32_t fill = t->prog >= 100 ? 0x46A758u
                            : over         ? 0xE5484Du
                                           : acc;
            gui_fill_round((uint32_t)cx0, (uint32_t)by,
                           (uint32_t)(cx1 - cx0), (uint32_t)bh,
                           4, track);
            int fw = bw * (int)t->prog / 100;
            int fx1 = bx + fw > cx1 ? cx1 : bx + fw;
            if (fx1 > cx0 && t->prog > 0) {
                gui_fill_round((uint32_t)cx0, (uint32_t)by,
                               (uint32_t)(fx1 - cx0),
                               (uint32_t)bh, 4, fill);
            }
            if (i == sel) {
                gui_stroke_round((uint32_t)cx0, (uint32_t)by,
                                 (uint32_t)(cx1 - cx0),
                                 (uint32_t)bh, 4, fg);
            }
        }
        /* 進捗 % は棒の右 (画面内に収まる位置) へ。 */
        char pc[16];
        pc[0] = '\0';
        append_num(pc, sizeof(pc), t->prog);
        append_str(pc, sizeof(pc), "%");
        int px = cx1 + 6;
        uint32_t pw = gui_text_aa_w(pc, g_theme.aa_body_px);
        if (px + (int)pw > w - 8) {
            px = w - 8 - (int)pw;
        }
        if (cx1 > chart_x && px > chart_x) {
            gui_text_small((uint32_t)px, (uint32_t)(ry + 3), pc,
                           over ? 0xE5484Du : dim,
                           (int32_t)(i == sel ? g_theme.hover
                                              : bg));
        }
    }
    if (task_n == 0) {
        gui_text_small(12, (uint32_t)rows_y0,
                       L("No tasks here. Press n to add one.",
                         "タスクはありません。n で追加します"),
                       dim, (int32_t)bg);
    }

    /* 今日の線 (RTC 実日付)。棒の上に引く。 */
    if (today != 0 && today_day >= view_start &&
        today_day < view_start + ndays) {
        int tx = chart_x + (int)(today_day - view_start) * ppd +
                 ppd / 2;
        gui_fill((uint32_t)tx, (uint32_t)axis_y, 2,
                 (uint32_t)(chart_bottom - axis_y), 0xE5484Du);
        const char *tl = L("Today", "今日");
        uint32_t tw = gui_text_aa_w(tl, g_theme.aa_body_px);
        int lx = tx + 4;
        if (lx + (int)tw > w - 8) {
            lx = tx - 4 - (int)tw;
        }
        gui_text_small((uint32_t)lx, (uint32_t)axis_y, tl,
                       0xE5484Du, (int32_t)bg);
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
                   L("Start (YYYY-MM-DD, t=today, "
                     "Left/Right=+-1 day): ",
                     "開始 (YYYY-MM-DD、t=今日、"
                     "左右=±1日): "));
        append_str(line, sizeof(line), edit_start);
        if (edit_field == 1) {
            append_str(line, sizeof(line), "_");
        }
        append_str(line, sizeof(line), "   ");
        append_str(line, sizeof(line),
                   edit_field == 2 ? "> " : "  ");
        append_str(line, sizeof(line), L("End: ", "終了: "));
        append_str(line, sizeof(line), edit_end);
        if (edit_field == 2) {
            append_str(line, sizeof(line), "_");
        }
        append_str(line, sizeof(line), "   ");
        append_str(line, sizeof(line),
                   edit_field == 3 ? "> " : "  ");
        append_str(line, sizeof(line),
                   L("Progress %: ", "進捗 %: "));
        append_str(line, sizeof(line), edit_prog);
        if (edit_field == 3) {
            append_str(line, sizeof(line), "_");
        }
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
            L("n new, Enter edit, d delete, , . progress, "
              "Left/Right scroll, +/- zoom, t today, F9 IME",
              "n 新規、Enter 編集、d 削除、, . 進捗、"
              "左右 スクロール、+/- ズーム、t 今日、"
              "F9 日本語入力"),
            dim, (int32_t)bg);
        gui_text_small(8, (uint32_t)(by + ch),
                       status[0] != '\0' ? status : "",
                       acc, (int32_t)bg);
        char line[192];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Limit: 64 tasks, name 95 bytes. "
                     "Saved to gantt.txt. ",
                     "上限: 64 件、名前 95 バイト。"
                     "gantt.txt に保存します。"));
        if (sel >= 0 && sel < task_n) {
            char a[16];
            char b[16];
            format_ymd(tasks[sel].start, a, sizeof(a));
            format_ymd(tasks[sel].end, b, sizeof(b));
            append_str(line, sizeof(line), a);
            append_str(line, sizeof(line), " - ");
            append_str(line, sizeof(line), b);
            append_str(line, sizeof(line), " ");
            append_num(line, sizeof(line), tasks[sel].prog);
            append_str(line, sizeof(line), "% ");
        }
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

/* 日付欄の左右キー: ±1 日ずらす。 */
static void shift_date_field(char *field, size_t cap, int delta) {
    uint32_t ymd = 0;
    if (!parse_date_text(field, &ymd)) {
        return;
    }
    format_ymd_dash(ymd_from_days(days_from_ymd(ymd) + delta),
                    field, cap);
}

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
        edit_field = (edit_field + 1) % 4;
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
    if (edit_field == 1 || edit_field == 2) {
        char *field = edit_field == 1 ? edit_start : edit_end;
        size_t cap = edit_field == 1 ? sizeof(edit_start)
                                     : sizeof(edit_end);
        if (c == 't' || c == 'T') {
            uint32_t today = today_ymd();
            if (today != 0) {
                format_ymd_dash(today, field, cap);
            }
            return;
        }
        if (c == KEY_LEFT) {
            shift_date_field(field, cap, -1);
            return;
        }
        if (c == KEY_RIGHT) {
            shift_date_field(field, cap, 1);
            return;
        }
        if (c == '\b' || c == 0x7F) {
            size_t n = g_strlen(field);
            if (n > 0) {
                field[n - 1] = '\0';
            }
            return;
        }
        if ((c >= '0' && c <= '9') || c == '-') {
            size_t n = g_strlen(field);
            if (n + 1 < cap) {
                field[n] = (char)c;
                field[n + 1] = '\0';
            }
        }
        return;
    }
    /* 進捗欄。 */
    if (c == KEY_LEFT || c == KEY_RIGHT) {
        int p = 0;
        for (size_t i = 0; edit_prog[i] != '\0'; i++) {
            if (edit_prog[i] >= '0' && edit_prog[i] <= '9') {
                p = p * 10 + (edit_prog[i] - '0');
            }
        }
        p += c == KEY_RIGHT ? 5 : -5;
        if (p < 0) {
            p = 0;
        }
        if (p > 100) {
            p = 100;
        }
        edit_prog[0] = '\0';
        append_num(edit_prog, sizeof(edit_prog), (uint32_t)p);
        return;
    }
    if (c == '\b' || c == 0x7F) {
        size_t n = g_strlen(edit_prog);
        if (n > 0) {
            edit_prog[n - 1] = '\0';
        }
        return;
    }
    if (c >= '0' && c <= '9') {
        size_t n = g_strlen(edit_prog);
        if (n + 1 < sizeof(edit_prog)) {
            edit_prog[n] = (char)c;
            edit_prog[n + 1] = '\0';
        }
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
    case 'd':
    case 'D':
        delete_selected();
        break;
    case ',':
    case '<':
        adjust_progress(-10);
        break;
    case '.':
    case '>':
        adjust_progress(10);
        break;
    case 't':
    case 'T':
        goto_today();
        break;
    case '+':
    case '=':
        zoom_view(1);
        break;
    case '-':
    case '_':
        zoom_view(-1);
        break;
    case KEY_UP:
        move_sel(-1);
        break;
    case KEY_DOWN:
        move_sel(1);
        break;
    case KEY_LEFT:
        scroll_view(px_per_day() >= 16 ? -1 : -7);
        break;
    case KEY_RIGHT:
        scroll_view(px_per_day() >= 16 ? 1 : 7);
        break;
    case KEY_PGUP:
        scroll_view(-visible_days());
        break;
    case KEY_PGDN:
        scroll_view(visible_days());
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
    if (y >= btn_y && y < btn_y + btn_h) {
        if (x >= new_btn_x && x < new_btn_x + new_btn_w) {
            start_new();
        } else if (x >= today_btn_x &&
                   x < today_btn_x + today_btn_w) {
            goto_today();
        } else if (x >= zin_btn_x &&
                   x < zin_btn_x + zoom_btn_w) {
            zoom_view(1);
        } else if (x >= zout_btn_x &&
                   x < zout_btn_x + zoom_btn_w) {
            zoom_view(-1);
        }
        return;
    }
    if (y >= rows_y0) {
        int r = (y - rows_y0) / row_h;
        if (r >= 0 && r < rows_n && scroll + r < task_n) {
            sel = scroll + r;
            confirm_delete = 0;
        }
    }
}

void app_main(void) {
    gui_log("gantt: isolated app started");
    load_tasks();
    ime_query();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("gantt: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("gantt: fault did NOT happen (unexpected)");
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
