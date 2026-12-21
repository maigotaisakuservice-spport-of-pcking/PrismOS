/* PrismOS — タイムトラッカー (分離版)
 *
 * 110 本プログラムの第 13 弾。純ロジック型の分離
 * ゲストで、データは timetracker.txt へ GUI_FILE_READ /
 * GUI_FILE_WRITE で読み書きする。1 行 1 件で、完了した
 * 計測は "S|開始epoch|終了epoch|プロジェクト名"、
 * 計測中は "R|開始epoch|プロジェクト名" の 1 行で
 * 保存する。計測中状態も保存されるため、アプリを閉じ
 * ても・再起動しても、開始時刻から経過を再計算して
 * 「計測中」として復元できる。経過表示は 1 秒ごとの
 * TICK で更新し、時刻はすべて RTC の実時刻 (epoch)。
 *
 * 壊れた行・上限を超えた行・2 件目以降の計測中行は
 * 捨てずに生のまま保持し、保存時に末尾へ書き戻す
 * (黙って落とさない)。保持バッファにも入らない場合は
 * 保存を止めて画面に正直に出す。プロジェクト名は
 * IME (F9) 経由の日本語入力に対応。
 */
#include "guilib.h"

#define MAX_ENTRIES 128
#define NAME_CAP 96 /* バイト数 (NUL 含む) */
#define READ_CAP 32768
#define PRESERVE_CAP 16384
#define SAVE_CAP (MAX_ENTRIES * (NAME_CAP + 32) + PRESERVE_CAP + 128)

typedef struct {
    uint32_t start; /* epoch 秒 */
    uint32_t end;   /* epoch 秒 (start 以上) */
    char name[NAME_CAP];
} tt_entry;

static tt_entry entries[MAX_ENTRIES];
static int entry_n;
static int loaded;
static int skipped_n;  /* 読めなかった行の数 */
static int overflow_n; /* 上限超過で保持した行の数 */
static char preserve[PRESERVE_CAP];
static size_t preserve_len;
static int preserve_full; /* 保持しきれず保存不可 */

/* 計測中状態 (ファイルにも保存する)。 */
static int running;
static uint32_t run_start;
static char run_name[NAME_CAP];
static char last_name[NAME_CAP]; /* 直近のプロジェクト名 */

static int sel; /* 表示順 (新しい順) の選択行、-1 = なし */
static int scroll;
static int confirm_delete;

static int editing; /* プロジェクト名入力中 */
static char edit_name[NAME_CAP];

static char status[160];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* クリック判定用に描画時に記録する配置。 */
static int list_y0;
static int list_rows;
static int list_w;
static int main_btn_x;
static int main_btn_w;
static int main_btn_y;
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

static void append_2digit(char *dst, size_t cap, uint32_t v) {
    char two[4];
    two[0] = '\0';
    (void)g_append_2digit(two, v);
    append_str(dst, cap, two);
}

static int str_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

static uint32_t now_epoch(void) {
    gui_time t;
    gui_now(&t);
    return (uint32_t)t.epoch;
}

/* epoch 秒 -> 日付・時刻 (RTC の壁時計そのまま)。
 * epoch は RTC の年月日時分秒をそのまま数えた値
 * なので、逆変換で同じ壁時計に戻る。 */
static void epoch_parts(uint32_t epoch, uint32_t *y, uint32_t *mo,
                        uint32_t *d, uint32_t *h, uint32_t *mi,
                        uint32_t *s) {
    int64_t days = (int64_t)(epoch / 86400u);
    uint32_t secs = epoch % 86400u;
    *h = secs / 3600u;
    *mi = (secs % 3600u) / 60u;
    *s = secs % 60u;
    /* civil-from-days (整数演算のみ)。 */
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 -
                    doe / 146096) / 365;
    int64_t yy = (int64_t)yoe + era * 400;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint32_t mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *mo = mp < 10 ? mp + 3 : mp - 9;
    yy += (*mo <= 2) ? 1 : 0;
    *y = yy > 0 ? (uint32_t)yy : 0;
}

static void format_date(uint32_t epoch, char *dst, size_t cap) {
    uint32_t y, mo, d, h, mi, s;
    epoch_parts(epoch, &y, &mo, &d, &h, &mi, &s);
    dst[0] = '\0';
    append_num(dst, cap, y);
    append_str(dst, cap, "/");
    append_2digit(dst, cap, mo);
    append_str(dst, cap, "/");
    append_2digit(dst, cap, d);
}

static void format_hms(uint32_t epoch, char *dst, size_t cap) {
    uint32_t y, mo, d, h, mi, s;
    epoch_parts(epoch, &y, &mo, &d, &h, &mi, &s);
    dst[0] = '\0';
    append_2digit(dst, cap, h);
    append_str(dst, cap, ":");
    append_2digit(dst, cap, mi);
    append_str(dst, cap, ":");
    append_2digit(dst, cap, s);
}

static void format_datetime(uint32_t epoch, char *dst, size_t cap) {
    char date[16];
    char hms[16];
    format_date(epoch, date, sizeof(date));
    format_hms(epoch, hms, sizeof(hms));
    dst[0] = '\0';
    append_str(dst, cap, date);
    append_str(dst, cap, " ");
    append_str(dst, cap, hms);
}

/* 所要時間を h:mm:ss で出す (時間は上限なし)。 */
static void format_dur(uint64_t secs, char *dst, size_t cap) {
    dst[0] = '\0';
    append_num(dst, cap, (uint32_t)(secs / 3600u));
    append_str(dst, cap, ":");
    append_2digit(dst, cap, (uint32_t)((secs % 3600u) / 60u));
    append_str(dst, cap, ":");
    append_2digit(dst, cap, (uint32_t)(secs % 60u));
}

static uint32_t run_elapsed(void) {
    if (!running) {
        return 0;
    }
    uint32_t now = now_epoch();
    return now > run_start ? now - run_start : 0;
}

/* ---- 保存形式 ---- */

/* 数値欄を 1 つ読む。成功したら位置を進めて 1。 */
static int parse_num(const char *s, size_t len, size_t *p,
                     uint32_t *out) {
    uint64_t v = 0;
    int digits = 0;
    while (*p < len && s[*p] >= '0' && s[*p] <= '9') {
        v = v * 10u + (uint64_t)(s[*p] - '0');
        if (v > 4102444800ULL) { /* 2100 年まで */
            return 0;
        }
        (*p)++;
        digits++;
    }
    if (digits == 0) {
        return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

static int valid_name(const char *s, size_t len) {
    if (len == 0 || len >= NAME_CAP) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F) {
            return 0;
        }
    }
    return 1;
}

/* 1 行を解釈する。戻り値: 1 = 履歴、2 = 計測中、
 * 0 = 読めない。"S|開始|終了|名前" / "R|開始|名前"。 */
static int parse_line(const char *s, size_t len, tt_entry *out) {
    if (len < 4 || s[1] != '|' ||
        (s[0] != 'S' && s[0] != 'R')) {
        return 0;
    }
    size_t p = 2;
    uint32_t start = 0;
    uint32_t end = 0;
    if (!parse_num(s, len, &p, &start) || p >= len ||
        s[p] != '|') {
        return 0;
    }
    p++;
    if (s[0] == 'S') {
        if (!parse_num(s, len, &p, &end) || p >= len ||
            s[p] != '|' || end < start) {
            return 0;
        }
        p++;
    }
    if (!valid_name(s + p, len - p)) {
        return 0;
    }
    out->start = start;
    out->end = end;
    g_memcpy(out->name, s + p, len - p);
    out->name[len - p] = '\0';
    return s[0] == 'S' ? 1 : 2;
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

static void load_data(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    entry_n = 0;
    skipped_n = 0;
    overflow_n = 0;
    preserve_len = 0;
    preserve_full = 0;
    running = 0;
    run_start = 0;
    run_name[0] = '\0';
    last_name[0] = '\0';
    static char buf[READ_CAP + 1];
    long n = gui_file_read("timetracker.txt", buf, READ_CAP);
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
            tt_entry t;
            int kind = parse_line(buf + off, len, &t);
            if (kind == 1) {
                if (entry_n < MAX_ENTRIES) {
                    entries[entry_n++] = t;
                } else {
                    overflow_n++;
                    preserve_line(buf + off, len);
                }
            } else if (kind == 2 && !running) {
                running = 1;
                run_start = t.start;
                copy_str(run_name, sizeof(run_name), t.name);
            } else {
                /* 読めない行と 2 件目以降の計測中行は
                 * 捨てずに保持する。 */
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
    if (entry_n > 0) {
        copy_str(last_name, sizeof(last_name),
                 entries[entry_n - 1].name);
    }
    if (running) {
        copy_str(last_name, sizeof(last_name), run_name);
    }
    sel = entry_n > 0 ? 0 : -1;
    char log[96];
    copy_str(log, sizeof(log), "timetracker: loaded ");
    append_num(log, sizeof(log), (uint32_t)entry_n);
    append_str(log, sizeof(log), " entries");
    gui_log(log);
    if (running) {
        copy_str(log, sizeof(log),
                 "timetracker: restored running ");
        append_str(log, sizeof(log), run_name);
        append_str(log, sizeof(log), " elapsed=");
        append_num(log, sizeof(log), run_elapsed());
        gui_log(log);
        set_status("Recording was restored; elapsed "
                   "counts from the saved start time",
                   "計測中を復元しました。経過は保存した"
                   "開始時刻から数えます");
    }
    if (skipped_n > 0 || overflow_n > 0 || preserve_full) {
        set_status("Some lines could not be loaded; they "
                   "are kept as-is on save",
                   "読めない行があります。保存時もそのまま"
                   "保持します");
    }
}

static int save_data(void) {
    if (preserve_full) {
        set_status("timetracker.txt is too large to "
                   "rewrite safely; not saved",
                   "timetracker.txt が大きすぎて安全に"
                   "書き直せません。保存していません");
        gui_log("timetracker: save refused (file too large)");
        return -1;
    }
    static char buf[SAVE_CAP];
    size_t p = 0;
    const char *head = "# prism timetracker v1\n";
    while (*head != '\0') {
        buf[p++] = *head++;
    }
    for (int i = 0; i < entry_n; i++) {
        char line[NAME_CAP + 32];
        line[0] = '\0';
        append_str(line, sizeof(line), "S|");
        append_num(line, sizeof(line), entries[i].start);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), entries[i].end);
        append_str(line, sizeof(line), "|");
        append_str(line, sizeof(line), entries[i].name);
        append_str(line, sizeof(line), "\n");
        size_t ll = g_strlen(line);
        g_memcpy(buf + p, line, ll);
        p += ll;
    }
    if (running) {
        char line[NAME_CAP + 32];
        line[0] = '\0';
        append_str(line, sizeof(line), "R|");
        append_num(line, sizeof(line), run_start);
        append_str(line, sizeof(line), "|");
        append_str(line, sizeof(line), run_name);
        append_str(line, sizeof(line), "\n");
        size_t ll = g_strlen(line);
        g_memcpy(buf + p, line, ll);
        p += ll;
    }
    if (preserve_len > 0) {
        g_memcpy(buf + p, preserve, preserve_len);
        p += preserve_len;
    }
    if (gui_file_write("timetracker.txt", buf, p) != 0) {
        set_status("Save failed", "保存に失敗しました");
        gui_log("timetracker: save failed");
        return -1;
    }
    char log[96];
    copy_str(log, sizeof(log), "timetracker: saved ");
    append_num(log, sizeof(log), (uint32_t)entry_n);
    append_str(log, sizeof(log), " entries");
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

/* 表示行 (新しい順) -> entries の番号。 */
static int entry_at_row(int row) {
    if (row < 0 || row >= entry_n) {
        return -1;
    }
    return entry_n - 1 - row;
}

static void start_recording(const char *name) {
    if (running) {
        set_status("Already recording; stop it first",
                   "計測中です。先に停止してください");
        return;
    }
    if (name[0] == '\0') {
        set_status("Project name is empty",
                   "プロジェクト名が空です");
        return;
    }
    if (entry_n >= MAX_ENTRIES) {
        set_status("History is full (128 entries); "
                   "delete some first",
                   "履歴が上限 (128 件) です。先に削除"
                   "してください");
        gui_log("timetracker: start refused (history full)");
        return;
    }
    uint32_t now = now_epoch();
    if (now == 0) {
        set_status("Clock is not available",
                   "時刻を取得できません");
        gui_log("timetracker: start refused (no clock)");
        return;
    }
    running = 1;
    run_start = now;
    copy_str(run_name, sizeof(run_name), name);
    copy_str(last_name, sizeof(last_name), name);
    editing = 0;
    confirm_delete = 0;
    if (save_data() == 0) {
        set_status("Recording started",
                   "計測を開始しました");
    }
    char log[NAME_CAP + 48];
    copy_str(log, sizeof(log), "timetracker: started ");
    append_str(log, sizeof(log), run_name);
    append_str(log, sizeof(log), " at=");
    append_num(log, sizeof(log), run_start);
    gui_log(log);
}

static void stop_recording(void) {
    if (!running) {
        return;
    }
    if (entry_n >= MAX_ENTRIES) {
        set_status("History is full (128 entries); "
                   "delete some, then stop",
                   "履歴が上限 (128 件) です。削除して"
                   "から停止してください");
        gui_log("timetracker: stop refused (history full)");
        return;
    }
    uint32_t now = now_epoch();
    int clamped = 0;
    if (now < run_start) {
        /* RTC が戻された場合。所要 0 として記録し、
         * その旨を画面に出す。 */
        now = run_start;
        clamped = 1;
    }
    entries[entry_n].start = run_start;
    entries[entry_n].end = now;
    copy_str(entries[entry_n].name, NAME_CAP, run_name);
    entry_n++;
    uint32_t dur = now - run_start;
    char log[NAME_CAP + 64];
    copy_str(log, sizeof(log), "timetracker: stopped ");
    append_str(log, sizeof(log), run_name);
    append_str(log, sizeof(log), " dur=");
    append_num(log, sizeof(log), dur);
    running = 0;
    run_name[0] = '\0';
    sel = 0;
    scroll = 0;
    confirm_delete = 0;
    if (save_data() == 0) {
        if (clamped) {
            set_status("Clock went backwards; recorded "
                       "as 0:00:00",
                       "時計が戻っていたため 0:00:00 で"
                       "記録しました");
        } else {
            char dur_s[24];
            format_dur(dur, dur_s, sizeof(dur_s));
            copy_str(status, sizeof(status),
                     L("Recorded ", "記録しました "));
            append_str(status, sizeof(status), dur_s);
        }
    }
    gui_log(log);
}

static void start_input(void) {
    if (running) {
        set_status("Already recording; stop it first",
                   "計測中です。先に停止してください");
        return;
    }
    if (entry_n >= MAX_ENTRIES) {
        set_status("History is full (128 entries); "
                   "delete some first",
                   "履歴が上限 (128 件) です。先に削除"
                   "してください");
        gui_log("timetracker: start refused (history full)");
        return;
    }
    editing = 1;
    copy_str(edit_name, sizeof(edit_name), last_name);
    confirm_delete = 0;
    set_status("Type a project name, Enter = start, "
               "Ctrl+G = cancel",
               "プロジェクト名を入力、Enter = 開始、"
               "Ctrl+G = 取消");
}

static void cancel_input(void) {
    editing = 0;
    set_status("Start cancelled", "開始を取り消しました");
    gui_log("timetracker: start cancelled");
}

static void delete_selected(void) {
    int idx = entry_at_row(sel);
    if (idx < 0) {
        return;
    }
    if (!confirm_delete) {
        confirm_delete = 1;
        set_status("Press d again to delete this entry",
                   "もう一度 d でこの履歴を削除します");
        return;
    }
    confirm_delete = 0;
    char log[NAME_CAP + 48];
    copy_str(log, sizeof(log), "timetracker: deleted ");
    append_str(log, sizeof(log), entries[idx].name);
    append_str(log, sizeof(log), " dur=");
    append_num(log, sizeof(log),
               entries[idx].end - entries[idx].start);
    for (int i = idx + 1; i < entry_n; i++) {
        entries[i - 1] = entries[i];
    }
    entry_n--;
    if (sel >= entry_n) {
        sel = entry_n - 1;
    }
    if (save_data() == 0) {
        set_status("Entry deleted", "履歴を削除しました");
    }
    gui_log(log);
}

static void move_sel(int delta) {
    if (entry_n == 0) {
        sel = -1;
        return;
    }
    sel += delta;
    if (sel < 0) {
        sel = 0;
    }
    if (sel >= entry_n) {
        sel = entry_n - 1;
    }
}

/* ---- 集計 ---- */

typedef struct {
    char name[NAME_CAP];
    uint64_t total;
    int count;
} tt_project;

static tt_project projects[MAX_ENTRIES + 1];
static int project_n;

/* プロジェクト別合計 (計測中分も含む) を作り直す。
 * 合計の大きい順に並べる。 */
static void rebuild_projects(void) {
    project_n = 0;
    for (int i = 0; i < entry_n; i++) {
        int j;
        for (j = 0; j < project_n; j++) {
            if (str_eq(projects[j].name, entries[i].name)) {
                break;
            }
        }
        if (j == project_n) {
            copy_str(projects[j].name, NAME_CAP,
                     entries[i].name);
            projects[j].total = 0;
            projects[j].count = 0;
            project_n++;
        }
        projects[j].total +=
            (uint64_t)(entries[i].end - entries[i].start);
        projects[j].count++;
    }
    if (running) {
        int j;
        for (j = 0; j < project_n; j++) {
            if (str_eq(projects[j].name, run_name)) {
                break;
            }
        }
        if (j == project_n && project_n <= MAX_ENTRIES) {
            copy_str(projects[j].name, NAME_CAP, run_name);
            projects[j].total = 0;
            projects[j].count = 0;
            project_n++;
        }
        if (j < project_n) {
            projects[j].total += run_elapsed();
        }
    }
    for (int i = 1; i < project_n; i++) {
        tt_project tmp = projects[i];
        int j = i - 1;
        while (j >= 0 && projects[j].total < tmp.total) {
            projects[j + 1] = projects[j];
            j--;
        }
        projects[j + 1] = tmp;
    }
}

static uint64_t total_all(void) {
    uint64_t t = 0;
    for (int i = 0; i < entry_n; i++) {
        t += (uint64_t)(entries[i].end - entries[i].start);
    }
    if (running) {
        t += run_elapsed();
    }
    return t;
}

/* 今日開始した分 (計測中含む) の合計。 */
static uint64_t total_today(void) {
    char today[16];
    format_date(now_epoch(), today, sizeof(today));
    uint64_t t = 0;
    for (int i = 0; i < entry_n; i++) {
        char d[16];
        format_date(entries[i].start, d, sizeof(d));
        if (str_eq(d, today)) {
            t += (uint64_t)(entries[i].end -
                            entries[i].start);
        }
    }
    if (running) {
        char d[16];
        format_date(run_start, d, sizeof(d));
        if (str_eq(d, today)) {
            t += run_elapsed();
        }
    }
    return t;
}

/* ---- 描画 ---- */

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
    load_data();
    rebuild_projects();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = (int)g_theme.cell_h;
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    gui_clear(bg);

    int y = 8;
    gui_text_small(8, (uint32_t)y,
                   L("Time Tracker", "タイムトラッカー"), acc,
                   (int32_t)bg);
    /* 開始 / 停止ボタン (右上)。 */
    {
        const char *ab = running
                             ? L("Stop (s)", "停止 (s)")
                             : L("Start (n)", "開始 (n)");
        uint32_t aw =
            gui_text_aa_w(ab, g_theme.aa_body_px) + 18;
        main_btn_w = (int)aw;
        main_btn_x = w - 8 - (int)aw;
        main_btn_y = y;
        uint32_t face = running ? 0xB03030 : acc;
        gui_fill_round((uint32_t)main_btn_x, (uint32_t)y, aw,
                       (uint32_t)(ch + 4), 6, face);
        gui_text_small((uint32_t)(main_btn_x + 9),
                       (uint32_t)(y + 2), ab, 0xFFFFFF,
                       (int32_t)face);
    }
    y += ch + 8;

    /* 計測中パネル。経過は TICK ごとに描き直される。 */
    {
        int ph = ch * 2 + 10;
        uint32_t face = running ? 0x14401E : g_theme.title_bg;
        gui_fill(8, (uint32_t)y, (uint32_t)(w - 16),
                 (uint32_t)ph, face);
        if (running) {
            char line[NAME_CAP + 64];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       L("Recording: ", "計測中: "));
            append_str(line, sizeof(line), run_name);
            gui_text_small(12, (uint32_t)(y + 4), line,
                           0xFFFFFF, (int32_t)face);
            char dur[24];
            format_dur(run_elapsed(), dur, sizeof(dur));
            char started[32];
            format_datetime(run_start, started,
                            sizeof(started));
            line[0] = '\0';
            append_str(line, sizeof(line),
                       L("Elapsed ", "経過 "));
            append_str(line, sizeof(line), dur);
            append_str(line, sizeof(line),
                       L("  (started ", "  (開始 "));
            append_str(line, sizeof(line), started);
            append_str(line, sizeof(line), ")");
            gui_text_small(12, (uint32_t)(y + 4 + ch), line,
                           0xFFFFFF, (int32_t)face);
        } else {
            gui_text_small(12, (uint32_t)(y + 4),
                           L("Not recording",
                             "計測していません"),
                           dim, (int32_t)face);
            char line[NAME_CAP + 64];
            line[0] = '\0';
            if (last_name[0] != '\0') {
                append_str(line, sizeof(line),
                           L("s = restart ", "s = 再開 "));
                append_str(line, sizeof(line), last_name);
                append_str(line, sizeof(line),
                           L(", n = new project",
                             "、n = 新しいプロジェクト"));
            } else {
                append_str(line, sizeof(line),
                           L("n = start a project",
                             "n = プロジェクトを開始"));
            }
            gui_text_small(12, (uint32_t)(y + 4 + ch), line,
                           dim, (int32_t)face);
        }
        y += ph + 6;
    }

    /* 合計行。 */
    {
        char all_s[24];
        char today_s[24];
        format_dur(total_all(), all_s, sizeof(all_s));
        format_dur(total_today(), today_s, sizeof(today_s));
        char line[224];
        line[0] = '\0';
        append_str(line, sizeof(line), L("Total ", "全体合計 "));
        append_str(line, sizeof(line), all_s);
        append_str(line, sizeof(line),
                   L(" / today ", " / 今日 "));
        append_str(line, sizeof(line), today_s);
        append_str(line, sizeof(line), L(" / ", " / "));
        append_num(line, sizeof(line), (uint32_t)entry_n);
        append_str(line, sizeof(line),
                   L(" entries", " 件"));
        if (running) {
            append_str(line, sizeof(line),
                       L(" (incl. recording)",
                         " (計測中分を含む)"));
        }
        if (skipped_n > 0 || overflow_n > 0) {
            append_str(line, sizeof(line),
                       L(" / kept lines ", " / 保持行 "));
            append_num(line, sizeof(line),
                       (uint32_t)(skipped_n + overflow_n));
        }
        gui_text_small(8, (uint32_t)y, line, dim, (int32_t)bg);
        y += ch + 4;
    }

    /* 下部: 入力パネルか案内+状態+上限。 */
    int bottom_h = editing ? (ch * 3 + 16) : (ch * 3 + 8);
    int list_bottom = h - bottom_h - 8;
    list_y0 = y;
    list_rows = (list_bottom - y) / (ch + 4);
    if (list_rows < 1) {
        list_rows = 1;
    }
    /* 左 = 履歴、右 = プロジェクト別合計。 */
    int right_w = w * 34 / 100;
    int right_x = w - 8 - right_w;
    list_w = right_x - 16;
    if (sel >= 0) {
        if (sel < scroll) {
            scroll = sel;
        }
        if (sel >= scroll + list_rows) {
            scroll = sel - list_rows + 1;
        }
    }
    if (scroll < 0) {
        scroll = 0;
    }

    gui_text_small(8, (uint32_t)y, L("History", "履歴"), acc,
                   (int32_t)bg);
    gui_text_small((uint32_t)right_x, (uint32_t)y,
                   L("By project", "プロジェクト別合計"), acc,
                   (int32_t)bg);
    int rows_y = y + ch + 2;
    int rows_n = list_rows - 1;
    if (rows_n < 1) {
        rows_n = 1;
    }

    if (entry_n == 0) {
        gui_text_small(12, (uint32_t)rows_y,
                       L("No entries yet. Press n to start.",
                         "履歴はまだありません。n で開始"
                         "します"),
                       dim, (int32_t)bg);
    }
    for (int r = 0; r < rows_n; r++) {
        int row = scroll + r;
        int idx = entry_at_row(row);
        if (idx < 0) {
            break;
        }
        int ry = rows_y + r * (ch + 4);
        uint32_t row_bg = row == sel ? g_theme.hover : bg;
        if (row_bg != bg) {
            gui_fill(8, (uint32_t)ry, (uint32_t)list_w,
                     (uint32_t)(ch + 2), row_bg);
        }
        const tt_entry *e = &entries[idx];
        char date[16];
        char from[16];
        char to[16];
        char dur[24];
        format_date(e->start, date, sizeof(date));
        format_hms(e->start, from, sizeof(from));
        format_hms(e->end, to, sizeof(to));
        format_dur(e->end - e->start, dur, sizeof(dur));
        char line[NAME_CAP + 80];
        line[0] = '\0';
        append_str(line, sizeof(line), date);
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), from);
        append_str(line, sizeof(line), "-");
        append_str(line, sizeof(line), to);
        append_str(line, sizeof(line), "  ");
        append_str(line, sizeof(line), dur);
        append_str(line, sizeof(line), "  ");
        append_str(line, sizeof(line), e->name);
        gui_text_small(12, (uint32_t)(ry + 1), line, fg,
                       (int32_t)row_bg);
    }

    /* プロジェクト別合計 (大きい順)。 */
    if (project_n == 0) {
        gui_text_small((uint32_t)(right_x + 4),
                       (uint32_t)rows_y,
                       L("(none)", "(なし)"), dim,
                       (int32_t)bg);
    }
    for (int i = 0; i < project_n && i < rows_n; i++) {
        int ry = rows_y + i * (ch + 4);
        char dur[24];
        format_dur(projects[i].total, dur, sizeof(dur));
        char line[NAME_CAP + 48];
        line[0] = '\0';
        append_str(line, sizeof(line), dur);
        append_str(line, sizeof(line), "  ");
        append_str(line, sizeof(line), projects[i].name);
        append_str(line, sizeof(line), " (");
        append_num(line, sizeof(line),
                   (uint32_t)projects[i].count);
        append_str(line, sizeof(line), ")");
        int is_run = running &&
                     str_eq(projects[i].name, run_name);
        gui_text_small((uint32_t)(right_x + 4),
                       (uint32_t)(ry + 1), line,
                       is_run ? acc : fg, (int32_t)bg);
    }
    if (project_n > rows_n) {
        char line[64];
        line[0] = '\0';
        append_str(line, sizeof(line), "+");
        append_num(line, sizeof(line),
                   (uint32_t)(project_n - rows_n));
        append_str(line, sizeof(line),
                   L(" more projects",
                     " 件のプロジェクト"));
        gui_text_small((uint32_t)(right_x + 4),
                       (uint32_t)(rows_y +
                                  rows_n * (ch + 4) - ch),
                       line, dim, (int32_t)bg);
    }

    int by = h - bottom_h;
    if (editing) {
        gui_fill(8, (uint32_t)by, (uint32_t)(w - 16),
                 (uint32_t)(bottom_h - 4), g_theme.title_bg);
        char line[NAME_CAP + 64];
        line[0] = '\0';
        append_str(line, sizeof(line), "> ");
        append_str(line, sizeof(line),
                   L("Project: ", "プロジェクト: "));
        append_str(line, sizeof(line), edit_name);
        append_str(line, sizeof(line), "_");
        gui_text_small(12, (uint32_t)(by + 4), line, fg,
                       (int32_t)g_theme.title_bg);
        gui_text_small(12, (uint32_t)(by + 4 + ch),
                       L("Enter = start, Ctrl+G = cancel, "
                         "F9 = Japanese input",
                         "Enter = 開始、Ctrl+G = 取消、"
                         "F9 = 日本語入力"),
                       dim, (int32_t)g_theme.title_bg);
        edit_btn_y = by + 4 + ch * 2;
        const char *sv = L("Start (Enter)", "開始 (Enter)");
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
            running
                ? L("s / Space stop, d delete entry, "
                    "Up/Down select",
                    "s / Space 停止、d 履歴削除、"
                    "上下キー 選択")
                : L("n new project, s restart last, "
                    "d delete entry, Up/Down select, "
                    "F9 IME",
                    "n 新規、s 直近を再開、d 履歴削除、"
                    "上下キー 選択、F9 日本語入力"),
            dim, (int32_t)bg);
        gui_text_small(8, (uint32_t)(by + ch),
                       status[0] != '\0' ? status : "",
                       acc, (int32_t)bg);
        char line[192];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Limit: 128 entries, name 95 bytes. "
                     "Saved to timetracker.txt. ",
                     "上限: 128 件、名前 95 バイト。"
                     "timetracker.txt に保存します。"));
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
        cancel_input();
        return;
    }
    /* IME: 変換中は Enter/Space も変換に使う。
     * 変換中でなければ通常キーとして扱う。 */
    if (ime.on &&
        (ime.active || (c >= 32 && c <= 126) || c == '\b' ||
         c == 0x7F)) {
        if (ime_feed_key(c)) {
            return;
        }
    }
    if (c == '\n' || c == '\r') {
        start_recording(edit_name);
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
}

static void on_key(int c) {
    load_data();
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
        start_input();
        break;
    case 's':
    case 'S':
    case ' ':
        if (running) {
            stop_recording();
        } else if (c != ' ' && last_name[0] != '\0') {
            start_recording(last_name);
        } else if (c != ' ') {
            start_input();
        }
        break;
    case '\n':
    case '\r':
        if (running) {
            stop_recording();
        } else {
            start_input();
        }
        break;
    case 'd':
    case 'D':
        delete_selected();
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
    load_data();
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && editing) {
                (void)name_append(ime.commit);
            }
        }
        return;
    }
    if (editing) {
        if (y >= edit_btn_y && y < edit_btn_y + ch + 2) {
            if (x >= save_btn_x &&
                x < save_btn_x + edit_btn_w) {
                start_recording(edit_name);
            } else if (x >= cancel_btn_x &&
                       x < cancel_btn_x + edit_btn_w) {
                cancel_input();
            }
        }
        return;
    }
    if (y >= main_btn_y && y < main_btn_y + ch + 4 &&
        x >= main_btn_x && x < main_btn_x + main_btn_w) {
        if (running) {
            stop_recording();
        } else {
            start_input();
        }
        return;
    }
    int rows_y = list_y0 + ch + 2;
    if (y >= rows_y && x < 8 + list_w) {
        int r = (y - rows_y) / (ch + 4);
        if (r >= 0 && r < list_rows - 1 &&
            scroll + r < entry_n) {
            sel = scroll + r;
            confirm_delete = 0;
        }
    }
}

void app_main(void) {
    gui_log("timetracker: isolated app started");
    load_data();
    ime_query();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("timetracker: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("timetracker: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        /* GUI_EV_TICK (1 秒ごと) はここで描き直すだけ
         * で、計測中の経過表示が実時間で進む。 */
        draw();
    }
}
