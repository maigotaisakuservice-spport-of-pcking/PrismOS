/* PrismOS — Gitクライアント (分離ゲスト)
 *
 * 110 本プログラム第 29 弾。純ロジック型の分離
 * ゲストで、新規 GUI syscall は使わない。Git の
 * 解析・作成は kernel/gitcore.c、差分表示は
 * kernel/diffcore.c を取り込んで使い、ファイル
 * 読み書きはファイル syscall、IME は F9 橋渡し、
 * コピー / 貼り付けはクリップボード syscall を使う。
 * 開くと組み込みの sample-repo.zip を表示する。
 *
 * リポジトリの置き方: VFS のファイル名が 31 文字まで
 * で通常の .git 配置を置けないため、「.git を ZIP に
 * 固めたファイル」をリポジトリとして開く。コミット
 * 等の変更は ZIP を書き直して保存する (保存前に確認
 * する)。作業ツリーは VFS のファイルで、チェック
 * アウトで書き出し、状態比較・ステージングはその
 * 内容と index / HEAD を比べる。
 *
 * できること:
 *   ブランチ / タグ一覧と履歴 (マージ含む)、コミット
 *   詳細と変更ファイル・差分表示、状態表示 (ステージ
 *   済み / 未ステージ / 未追跡の追加分)、ステージ /
 *   アンステージ、削除のステージ、チェックアウト
 *   (1 ファイル / 全体)、コミット作成、ブランチ作成 /
 *   切り替え / 削除、軽量タグ作成。
 *
 * できないこと (画面にも表示):
 *   リモート操作 (clone / fetch / push。認証情報を
 *   ゲストへ渡さないため)、マージの実行、リベース、
 *   SHA-256 形式リポジトリ、サブモジュールの中身、
 *   シンボリックリンクの展開 (一覧には出す)、
 *   実行ビットの作業ツリー反映 (記録は保持する)。
 *   未追跡ファイルは組み込みファイルと区別できない
 *   ため、ファイル選択で追加したものだけを表示する。
 *
 * 上限 (画面にも表示し、超過時は理由を出して拒否):
 *   リポジトリ ZIP 131072 バイト、展開後 98304
 *   バイト、単体オブジェクト 65536 バイト、履歴
 *   128 コミット、ファイル 256 件、作業ツリーの
 *   1 ファイル 32768 バイト、作業ツリーの
 *   パスは VFS 名上限 31 文字まで (超えるものは
 *   一覧と履歴には出るが作業ツリーに出せない)。
 *   保護ファイルは開けない・書けない。
 */
#include "guilib.h"

#include "../kernel/gitcore.h"
#include "../kernel/gitcore.c"
#include "../kernel/diffcore.h"
#include "../kernel/diffcore.c"
#include "../shell/inflate.c"
/* inflate.c と同名の静的表があるため改名して取り込む。 */
#define LENGTH_BASE deflate_length_base
#define LENGTH_EXTRA deflate_length_extra
#define DIST_BASE deflate_dist_base
#define DIST_EXTRA deflate_dist_extra
#include "../shell/deflate.c"
#undef LENGTH_BASE
#undef LENGTH_EXTRA
#undef DIST_BASE
#undef DIST_EXTRA
#include "../kernel/totp.c"

#define ZIP_CAP 131072
#define ARENA_CAP 98304
#define MAX_ENT 256
#define NAME_CAP 64
#define FILTER_CAP 128
#define HIST_MAX 128
#define REF_LIST_W 216

#define K_CTRL_C 0xB2
#define K_CTRL_V 0xA2
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
#define K_ALT_A (0xD2 + ('a' - 'a'))
#define K_ALT_B (0xD2 + ('b' - 'a'))
#define K_ALT_C (0xD2 + ('c' - 'a'))
#define K_ALT_H (0xD2 + ('h' - 'h'))
#define K_ALT_O (0xD2 + ('o' - 'o'))
#define K_ALT_S (0xD2 + ('s' - 's'))
#define K_ALT_T (0xD2 + ('t' - 't'))

enum {
    VIEW_HISTORY = 0,
    VIEW_COMMIT,
    VIEW_DIFF,
    VIEW_STATUS
};
enum { FOCUS_REFS = 0, FOCUS_MAIN };

/* 状態表示の変更種別。 */
enum {
    CH_NONE = 0,
    CH_ADDED,
    CH_MODIFIED,
    CH_DELETED,
    CH_UNTRACKED,
    CH_MISSING /* 作業ツリーに無い (未チェックアウト) */
};

static uint8_t zip_buf[ZIP_CAP];
static uint8_t arena[ARENA_CAP];
/* gitcore は loose オブジェクト読み取りに
 * GIT_OBJ_CAP + 64 以上を要求する。 */
static uint8_t scratch[GIT_OBJ_CAP + 4096];
static uint8_t scratch2[GIT_OBJ_CAP + 4096];
static uint8_t obj_buf[GIT_OBJ_CAP];
static uint8_t obj_buf2[32768];
static uint8_t wt_buf[32768]; /* 作業ツリー 1 ファイル上限 */
static git_repo repo;
static int repo_loaded;
static char repo_name[NAME_CAP];
static int repo_dirty; /* ZIP へ未保存の変更がある */

static git_commit_info history[HIST_MAX];
static int nhist;
static int hist_truncated;
static int hist_sel;
static int hist_scroll;
static char view_ref[GIT_REF_NAME]; /* 履歴を表示中の参照 */

static int view_mode = VIEW_HISTORY;
static int focus_pane = FOCUS_MAIN;
static int ref_sel;

/* コミット詳細。 */
static git_commit_detail detail;
static char detail_message[1024];
static char detail_author[256];
static char detail_committer[256];
static uint8_t detail_sha[20];
struct changed_file {
    char path[GIT_FLAT_PATH];
    uint8_t old_sha[20];
    uint8_t new_sha[20];
    uint32_t old_mode;
    uint32_t new_mode;
    int kind; /* CH_ADDED / CH_MODIFIED / CH_DELETED */
};
static struct changed_file changed[GIT_MAX_FLAT];
static int nchanged;
static int changed_sel;
static int changed_scroll;
static git_flat flat_a[GIT_MAX_FLAT];
static git_flat flat_b[GIT_MAX_FLAT];

/* 差分表示。 */
static diff_doc diff;
static int diff_scroll;
static char diff_title[128];
static int diff_binary;

/* 状態表示。 */
struct status_entry {
    char path[GIT_FLAT_PATH];
    uint32_t mode;
    uint8_t index_sha[20];
    int staged;   /* CH_* (HEAD と index の差) */
    int unstaged; /* CH_* (index と作業ツリーの差) */
    int in_index;
};
static struct status_entry status_list[GIT_MAX_FLAT];
static int nstatus;
static int status_sel;
static int status_scroll;
static char untracked[32][GIT_FLAT_PATH];
static int nuntracked;

/* 入力フォーム (コミット / ブランチ名 / タグ名)。 */
enum { INPUT_NONE = 0, INPUT_COMMIT, INPUT_BRANCH, INPUT_TAG };
static int input_mode = INPUT_NONE;
static int input_field; /* コミット時: 0=件名 1=名前 2=メール */
static char input_text[256];
static char identity_name[64];
static char identity_email[96];

/* 確認ダイアログ。 */
enum {
    CONFIRM_NONE = 0,
    CONFIRM_SAVE,        /* ZIP へ保存 */
    CONFIRM_CHECKOUT,    /* 1 ファイル上書き */
    CONFIRM_CHECKOUT_ALL,
    CONFIRM_DELETE_BRANCH,
    CONFIRM_SWITCH       /* ブランチ切り替え */
};
static int confirm_mode = CONFIRM_NONE;
static char confirm_text[256];
static char pending_ref[GIT_REF_NAME];

static char status[256];
static gui_ime_io ime;
static char clip_buf[GUI_TEXTCLIP_MAX + 1];
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* ファイル選択。 */
static int picker_open;
static int picker_for_add; /* 未追跡への追加用 */
static char ent_name[MAX_ENT][NAME_CAP];
static uint32_t ent_size[MAX_ENT];
static int ent_count;
static int pick_sel;
static int pick_scroll;
static char pick_filter[FILTER_CAP];
static int filter_editing;

#define BTN_COUNT 6
static int geo_btn_x[BTN_COUNT];
static int geo_btn_w[BTN_COUNT];
static int geo_btn_y;
static int geo_btn_h;
static int geo_list_x, geo_list_y, geo_list_w, geo_list_h;
static int geo_list_row_y, geo_list_vis;
static int geo_main_x, geo_main_y, geo_main_w, geo_main_h;
static int geo_main_row_y, geo_main_vis;
static int geo_pick_x, geo_pick_y, geo_pick_w, geo_pick_h;
static int geo_pick_row_y, geo_pick_vis;

#define COL_ERR_FG 0xB03030u
#define COL_WARN_FG 0xC05030u
#define COL_ADD_FG 0x1E7A34u
#define COL_DEL_FG 0xB03030u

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

static int starts_with(const char *s, const char *prefix) {
    size_t i = 0;
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) {
            return 0;
        }
        i++;
    }
    return 1;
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

static void short_sha(const uint8_t sha[20], char out[8]) {
    char hex[41];
    git_sha_hex(sha, hex);
    g_memcpy(out, hex, 7);
    out[7] = '\0';
}

/* Unix 秒を YYYY-MM-DD HH:MM (UTC) にする。 */
static void format_time(int64_t t, char *out, size_t cap) {
    if (t < 0) {
        t = 0;
    }
    int64_t days = t / 86400;
    int secs = (int)(t % 86400);
    int year = 1970;
    for (;;) {
        int leap = (year % 4 == 0 && year % 100 != 0) ||
                   year % 400 == 0;
        int dy = leap ? 366 : 365;
        if (days < dy) {
            break;
        }
        days -= dy;
        year++;
    }
    static const int mdays[12] = {31, 28, 31, 30, 31, 30,
                                  31, 31, 30, 31, 30, 31};
    int leap = (year % 4 == 0 && year % 100 != 0) ||
               year % 400 == 0;
    int month = 1;
    for (;;) {
        int dm = mdays[month - 1] + (month == 2 && leap);
        if (days < dm) {
            break;
        }
        days -= dm;
        month++;
    }
    int day = (int)days + 1;
    out[0] = '\0';
    append_num(out, cap, year);
    append_str(out, cap, "-");
    if (month < 10) {
        append_str(out, cap, "0");
    }
    append_num(out, cap, month);
    append_str(out, cap, "-");
    if (day < 10) {
        append_str(out, cap, "0");
    }
    append_num(out, cap, day);
    append_str(out, cap, " ");
    int hh = secs / 3600;
    int mm = (secs % 3600) / 60;
    if (hh < 10) {
        append_str(out, cap, "0");
    }
    append_num(out, cap, hh);
    append_str(out, cap, ":");
    if (mm < 10) {
        append_str(out, cap, "0");
    }
    append_num(out, cap, mm);
}

static int64_t now_epoch(void) {
    gui_time t;
    gui_now(&t);
    return (int64_t)t.epoch;
}

/* ---- リポジトリ操作 ---- */

static void log_line2(const char *a, const char *b) {
    char line[256];
    line[0] = '\0';
    append_str(line, sizeof(line), a);
    append_str(line, sizeof(line), b);
    gui_log(line);
}

/* 参照一覧の表示順: ブランチ、タグ、その他。戻り値は
 * repo.refs の位置。 */
static int ref_order_at(int k) {
    int seen = 0;
    const char *prefixes[3] = {"refs/heads/", "refs/tags/",
                               NULL};
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < repo.nrefs; i++) {
            const char *name = repo.refs[i].name;
            int is_head = starts_with(name, "refs/heads/");
            int is_tag = starts_with(name, "refs/tags/");
            int match = pass == 0   ? is_head
                        : pass == 1 ? is_tag
                                    : !is_head && !is_tag;
            (void)prefixes;
            if (!match) {
                continue;
            }
            if (seen == k) {
                return i;
            }
            seen++;
        }
    }
    return -1;
}

static void reload_history(void) {
    nhist = 0;
    hist_truncated = 0;
    hist_sel = 0;
    hist_scroll = 0;
    if (!repo_loaded) {
        return;
    }
    uint8_t tip[20];
    const char *ref = view_ref[0] != '\0' ? view_ref
                                          : repo.head_ref;
    if (ref[0] == '\0' ||
        git_lookup_ref(&repo, ref, tip) != GIT_OK) {
        if (!repo.head_valid) {
            return;
        }
        g_memcpy(tip, repo.head_sha, 20);
    }
    uint8_t commit[20];
    if (git_peel_to_commit(&repo, tip, commit) != GIT_OK) {
        gui_log("gitclient: history failed (peel)");
        set_status("The ref does not point to a commit",
                   "参照先がコミットではありません");
        return;
    }
    int n = git_history(&repo, commit, history, HIST_MAX,
                        &hist_truncated);
    if (n < 0) {
        set_status("Could not read the history (damaged "
                   "repository?)",
                   "履歴を読めませんでした (リポジトリ"
                   "破損の可能性)");
        gui_log("gitclient: history failed");
        return;
    }
    nhist = n;
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line), "gitclient: history commits=");
    append_num(line, sizeof(line), nhist);
    append_str(line, sizeof(line), " ref=");
    append_str(line, sizeof(line),
               ref[0] != '\0' ? ref : "(detached)");
    gui_log(line);
}

static void parse_loaded(const char *name) {
    repo_loaded = 1;
    copy_str(repo_name, sizeof(repo_name), name);
    repo_dirty = 0;
    view_mode = VIEW_HISTORY;
    focus_pane = FOCUS_MAIN;
    ref_sel = 0;
    nuntracked = 0;
    copy_str(view_ref, sizeof(view_ref), repo.head_ref);
    copy_str(identity_name, sizeof(identity_name),
             repo.user_name);
    copy_str(identity_email, sizeof(identity_email),
             repo.user_email);
    char line[256];
    line[0] = '\0';
    append_str(line, sizeof(line), "gitclient: opened ");
    append_str(line, sizeof(line), repo_name);
    append_str(line, sizeof(line), " branch=");
    append_str(line, sizeof(line),
               repo.head_ref[0] != '\0' ? repo.head_ref
                                        : "(detached)");
    append_str(line, sizeof(line), " refs=");
    append_num(line, sizeof(line), repo.nrefs);
    append_str(line, sizeof(line), " packs=");
    append_num(line, sizeof(line), repo.npacks);
    gui_log(line);
    reload_history();
}

static void open_named_file(const char *name, int quiet) {
    if (name_protected(name)) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("gitclient: protected file refused");
        return;
    }
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)zip_buf;
    io.cap = ZIP_CAP;
    copy_str(io.name, sizeof(io.name), name);
    int rc = gui_files(&io);
    if (rc == -13) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("gitclient: protected file refused");
        return;
    }
    if (rc != 0 || io.result != 0 || io.total == 0) {
        if (!quiet) {
            set_status("Could not read the file",
                       "ファイルを読み取れませんでした");
            gui_log("gitclient: read failed");
        }
        return;
    }
    if (io.total > ZIP_CAP) {
        set_status("File is over the 131072-byte limit; "
                   "not opened",
                   "上限 131072 バイトを超えるため"
                   "開きませんでした");
        gui_log("gitclient: open refused (too large)");
        return;
    }
    int grc = git_open(&repo, zip_buf, io.len, arena,
                       sizeof(arena), scratch, sizeof(scratch),
                       scratch2, sizeof(scratch2));
    if (grc != GIT_OK) {
        repo_loaded = 0;
        if (grc == GIT_ERR_UNSUPPORTED) {
            set_status("Unsupported repository format "
                       "(SHA-256 or newer index/pack)",
                       "未対応のリポジトリ形式です "
                       "(SHA-256 形式など)");
            gui_log("gitclient: open refused (unsupported)");
        } else if (grc == GIT_ERR_LIMIT) {
            set_status("Repository is over the size limits; "
                       "not opened",
                       "上限を超えるリポジトリのため"
                       "開きませんでした");
            gui_log("gitclient: open refused (limit)");
        } else {
            set_status("Not a readable repository ZIP "
                       "(needs a zipped .git directory)",
                       "読めるリポジトリ ZIP ではありま"
                       "せん (.git を固めた ZIP が必要)");
            gui_log("gitclient: open refused (format)");
        }
        return;
    }
    picker_open = 0;
    parse_loaded(name);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Opened: ", "開きました: "));
    append_str(status, sizeof(status), repo_name);
}

/* ZIP へ保存する。成功で 1。 */
static int save_repo(void) {
    if (!repo_loaded) {
        return 0;
    }
    /* zip_buf は開くときに使っただけなので出力に再利用
     * する。 */
    int n = git_serialize(&repo, zip_buf, ZIP_CAP);
    if (n < 0) {
        set_status("Could not serialize the repository "
                   "(over the size limit)",
                   "リポジトリを書き出せませんでした "
                   "(上限超過)");
        gui_log("gitclient: save failed (serialize)");
        return 0;
    }
    if (gui_file_write(repo_name, zip_buf, (size_t)n) != 0) {
        set_status("Could not write the repository file",
                   "リポジトリファイルを書けませんでした");
        gui_log("gitclient: save failed (write)");
        return 0;
    }
    repo_dirty = 0;
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line), "gitclient: saved bytes=");
    append_num(line, sizeof(line), n);
    gui_log(line);
    set_status("Saved the repository ZIP",
               "リポジトリ ZIP を保存しました");
    return 1;
}

/* 作業ツリーファイルを読む。戻り値は長さ (負は無い/
 * 失敗)。path は VFS 名上限内であること。 */
static int read_worktree(const char *path, uint8_t *buf,
                         size_t cap) {
    if (name_protected(path)) {
        return -1;
    }
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)buf;
    io.cap = (uint32_t)cap;
    copy_str(io.name, sizeof(io.name), path);
    if (gui_files(&io) != 0 || io.result != 0) {
        return -1;
    }
    if (io.total > cap) {
        return -2;
    }
    return (int)io.len;
}

/* blob の SHA と作業ツリー内容が一致するか。 */
static int worktree_matches(const char *path,
                            const uint8_t sha[20]) {
    if (g_strlen(path) > 31 || !git_path_safe(path)) {
        return 0;
    }
    int n = read_worktree(path, wt_buf, sizeof(wt_buf));
    if (n < 0) {
        return 0;
    }
    uint8_t got[20];
    /* ハッシュだけ計算する (オブジェクトは作らない)。
     * git_write_blob は既存なら追加しないが、新規だと
     * 追加してしまうため、ここでは直接計算する。 */
    char hdr[32];
    size_t hp = 0;
    const char *tn = "blob ";
    while (tn[hp] != '\0') {
        hdr[hp] = tn[hp];
        hp++;
    }
    char rev[16];
    int ri = 0;
    int v = n;
    if (v == 0) {
        hdr[hp++] = '0';
    }
    while (v > 0) {
        rev[ri++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (ri > 0) {
        hdr[hp++] = rev[--ri];
    }
    hdr[hp++] = '\0';
    prism_sha1 c;
    sha1_init(&c);
    sha1_update(&c, (const uint8_t *)hdr, hp);
    sha1_update(&c, wt_buf, (size_t)n);
    sha1_final(&c, got);
    for (int i = 0; i < 20; i++) {
        if (got[i] != sha[i]) {
            return 0;
        }
    }
    return 1;
}

static const git_flat *find_flat(const git_flat *list, int n,
                                 const char *path) {
    for (int i = 0; i < n; i++) {
        if (str_eq(list[i].path, path)) {
            return &list[i];
        }
    }
    return NULL;
}

/* 状態一覧を作る (HEAD / index / 作業ツリー)。 */
static void reload_status(void) {
    nstatus = 0;
    status_sel = 0;
    status_scroll = 0;
    if (!repo_loaded) {
        return;
    }
    int nhead = 0;
    if (repo.head_valid) {
        git_commit_detail d;
        if (git_read_commit(&repo, repo.head_sha, &d, NULL, 0,
                            NULL, 0, NULL, 0) == GIT_OK) {
            nhead = git_flatten_tree(&repo, d.tree, flat_a,
                                     GIT_MAX_FLAT);
            if (nhead < 0) {
                nhead = 0;
            }
        }
    }
    int nindex = git_read_index(&repo, flat_b, GIT_MAX_FLAT);
    if (nindex < 0) {
        nindex = 0;
    }
    /* index 側を基準に並べ、HEAD にだけあるものを足す。 */
    for (int i = 0; i < nindex && nstatus < GIT_MAX_FLAT;
         i++) {
        struct status_entry *se = &status_list[nstatus];
        g_memset(se, 0, sizeof(*se));
        copy_str(se->path, sizeof(se->path), flat_b[i].path);
        se->mode = flat_b[i].mode;
        g_memcpy(se->index_sha, flat_b[i].sha, 20);
        se->in_index = 1;
        const git_flat *hf =
            find_flat(flat_a, nhead, flat_b[i].path);
        if (hf == NULL) {
            se->staged = CH_ADDED;
        } else {
            int same = 1;
            for (int k = 0; k < 20; k++) {
                if (hf->sha[k] != flat_b[i].sha[k]) {
                    same = 0;
                }
            }
            se->staged = same ? CH_NONE : CH_MODIFIED;
        }
        if (se->mode == 0160000 || se->mode == 0120000) {
            se->unstaged = CH_NONE; /* 展開しないもの */
        } else if (g_strlen(se->path) > 31) {
            se->unstaged = CH_MISSING;
        } else {
            int n = read_worktree(se->path, wt_buf,
                                  sizeof(wt_buf));
            if (n == -1) {
                se->unstaged = CH_MISSING;
            } else if (worktree_matches(se->path,
                                        se->index_sha)) {
                se->unstaged = CH_NONE;
            } else {
                se->unstaged = CH_MODIFIED;
            }
        }
        nstatus++;
    }
    for (int i = 0; i < nhead && nstatus < GIT_MAX_FLAT; i++) {
        if (find_flat(flat_b, nindex, flat_a[i].path) != NULL) {
            continue;
        }
        struct status_entry *se = &status_list[nstatus];
        g_memset(se, 0, sizeof(*se));
        copy_str(se->path, sizeof(se->path), flat_a[i].path);
        se->mode = flat_a[i].mode;
        se->staged = CH_DELETED;
        se->unstaged = CH_NONE;
        se->in_index = 0;
        nstatus++;
    }
    for (int i = 0; i < nuntracked && nstatus < GIT_MAX_FLAT;
         i++) {
        if (find_flat(flat_b, nindex, untracked[i]) != NULL) {
            continue;
        }
        struct status_entry *se = &status_list[nstatus];
        g_memset(se, 0, sizeof(*se));
        copy_str(se->path, sizeof(se->path), untracked[i]);
        se->mode = 0100644;
        se->staged = CH_NONE;
        se->unstaged = CH_UNTRACKED;
        se->in_index = 0;
        nstatus++;
    }
    int staged = 0, unstaged = 0;
    for (int i = 0; i < nstatus; i++) {
        if (status_list[i].staged != CH_NONE) {
            staged++;
        }
        if (status_list[i].unstaged == CH_MODIFIED ||
            status_list[i].unstaged == CH_UNTRACKED) {
            unstaged++;
        }
    }
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line), "gitclient: status staged=");
    append_num(line, sizeof(line), staged);
    append_str(line, sizeof(line), " unstaged=");
    append_num(line, sizeof(line), unstaged);
    append_str(line, sizeof(line), " files=");
    append_num(line, sizeof(line), nstatus);
    gui_log(line);
}

/* コミット詳細と変更ファイル一覧を作る。 */
static void load_commit_detail(const uint8_t sha[20]) {
    g_memcpy(detail_sha, sha, 20);
    nchanged = 0;
    changed_sel = 0;
    changed_scroll = 0;
    if (git_read_commit(&repo, sha, &detail, detail_message,
                        sizeof(detail_message), detail_author,
                        sizeof(detail_author), detail_committer,
                        sizeof(detail_committer)) != GIT_OK) {
        set_status("Could not read the commit",
                   "コミットを読めませんでした");
        return;
    }
    int nnew = git_flatten_tree(&repo, detail.tree, flat_b,
                                GIT_MAX_FLAT);
    if (nnew < 0) {
        nnew = 0;
    }
    int nold = 0;
    if (detail.nparents > 0) {
        git_commit_detail pd;
        if (git_read_commit(&repo, detail.parents[0], &pd,
                            NULL, 0, NULL, 0, NULL, 0) ==
            GIT_OK) {
            nold = git_flatten_tree(&repo, pd.tree, flat_a,
                                    GIT_MAX_FLAT);
            if (nold < 0) {
                nold = 0;
            }
        }
    }
    for (int i = 0; i < nnew && nchanged < GIT_MAX_FLAT; i++) {
        const git_flat *of =
            find_flat(flat_a, nold, flat_b[i].path);
        int same = 0;
        if (of != NULL) {
            same = 1;
            for (int k = 0; k < 20; k++) {
                if (of->sha[k] != flat_b[i].sha[k]) {
                    same = 0;
                }
            }
        }
        if (same) {
            continue;
        }
        struct changed_file *cf = &changed[nchanged++];
        g_memset(cf, 0, sizeof(*cf));
        copy_str(cf->path, sizeof(cf->path), flat_b[i].path);
        cf->kind = of == NULL ? CH_ADDED : CH_MODIFIED;
        cf->new_mode = flat_b[i].mode;
        g_memcpy(cf->new_sha, flat_b[i].sha, 20);
        if (of != NULL) {
            cf->old_mode = of->mode;
            g_memcpy(cf->old_sha, of->sha, 20);
        }
    }
    for (int i = 0; i < nold && nchanged < GIT_MAX_FLAT; i++) {
        if (find_flat(flat_b, nnew, flat_a[i].path) != NULL) {
            continue;
        }
        struct changed_file *cf = &changed[nchanged++];
        g_memset(cf, 0, sizeof(*cf));
        copy_str(cf->path, sizeof(cf->path), flat_a[i].path);
        cf->kind = CH_DELETED;
        cf->old_mode = flat_a[i].mode;
        g_memcpy(cf->old_sha, flat_a[i].sha, 20);
    }
    char line[160];
    line[0] = '\0';
    append_str(line, sizeof(line), "gitclient: commit ");
    char ss[8];
    short_sha(sha, ss);
    append_str(line, sizeof(line), ss);
    append_str(line, sizeof(line), " files=");
    append_num(line, sizeof(line), nchanged);
    gui_log(line);
}

static int looks_binary(const uint8_t *data, int len) {
    int n = len < 512 ? len : 512;
    for (int i = 0; i < n; i++) {
        if (data[i] == 0) {
            return 1;
        }
    }
    return 0;
}

/* 変更ファイルの差分を作る。 */
static void load_diff(struct changed_file *cf) {
    diff_scroll = 0;
    diff_binary = 0;
    copy_str(diff_title, sizeof(diff_title), cf->path);
    int old_len = 0, new_len = 0;
    int type = 0;
    if (cf->kind != CH_ADDED) {
        old_len = git_read_object(&repo, cf->old_sha, &type,
                                  obj_buf, sizeof(obj_buf));
        if (old_len < 0) {
            old_len = 0;
        }
    }
    if (cf->kind != CH_DELETED) {
        new_len = git_read_object(&repo, cf->new_sha, &type,
                                  obj_buf2, sizeof(obj_buf2));
        if (new_len < 0) {
            /* 32KB 超は差分表示の上限として明示する。 */
            diff_binary = 2;
            new_len = 0;
        }
    }
    if (looks_binary(obj_buf, old_len) ||
        looks_binary(obj_buf2, new_len)) {
        diff_binary = 1;
    }
    if (!diff_binary) {
        int rc = diff_compute(&diff, (const char *)obj_buf,
                              (size_t)old_len,
                              (const char *)obj_buf2,
                              (size_t)new_len, 0);
        if (rc != DIFF_OK) {
            diff_binary = 2;
        }
    }
    char line[160];
    line[0] = '\0';
    append_str(line, sizeof(line), "gitclient: diff ");
    append_str(line, sizeof(line), cf->path);
    append_str(line, sizeof(line), " added=");
    append_num(line, sizeof(line),
               diff_binary ? -1 : diff.added_count);
    append_str(line, sizeof(line), " deleted=");
    append_num(line, sizeof(line),
               diff_binary ? -1 : diff.deleted_count);
    gui_log(line);
}

/* ---- 状態操作 ---- */

/* index の平坦化リストを flat_b に読み、path の項目を
 * 置き換え/追加/削除して書き戻す。sha が NULL なら
 * 削除。成功で 1。 */
static int index_update(const char *path, uint32_t mode,
                        const uint8_t *sha) {
    int n = git_read_index(&repo, flat_b, GIT_MAX_FLAT);
    if (n < 0) {
        n = 0;
    }
    int at = -1;
    for (int i = 0; i < n; i++) {
        if (str_eq(flat_b[i].path, path)) {
            at = i;
            break;
        }
    }
    if (sha == NULL) {
        if (at < 0) {
            return 1;
        }
        for (int i = at; i + 1 < n; i++) {
            flat_b[i] = flat_b[i + 1];
        }
        n--;
    } else if (at >= 0) {
        flat_b[at].mode = mode;
        g_memcpy(flat_b[at].sha, sha, 20);
    } else {
        if (n >= GIT_MAX_FLAT) {
            set_status("Too many files (limit 256)",
                       "ファイル数が上限 256 を超えています");
            return 0;
        }
        int ins = n;
        for (int i = 0; i < n; i++) {
            if (g_strlen(flat_b[i].path) > 0) {
                /* パス順の挿入位置を探す (単純比較)。 */
                const char *a = flat_b[i].path;
                const char *b = path;
                size_t k = 0;
                while (a[k] != '\0' && a[k] == b[k]) {
                    k++;
                }
                if ((uint8_t)a[k] > (uint8_t)b[k]) {
                    ins = i;
                    break;
                }
            }
        }
        for (int i = n; i > ins; i--) {
            flat_b[i] = flat_b[i - 1];
        }
        g_memset(&flat_b[ins], 0, sizeof(git_flat));
        copy_str(flat_b[ins].path, sizeof(flat_b[ins].path),
                 path);
        flat_b[ins].mode = mode;
        g_memcpy(flat_b[ins].sha, sha, 20);
        n++;
    }
    if (git_write_index(&repo, flat_b, n) != GIT_OK) {
        set_status("Could not update the index",
                   "index を更新できませんでした");
        return 0;
    }
    repo_dirty = 1;
    return 1;
}

static void stage_selected(void) {
    if (status_sel < 0 || status_sel >= nstatus) {
        return;
    }
    struct status_entry *se = &status_list[status_sel];
    if (se->unstaged == CH_NONE &&
        se->staged != CH_NONE) {
        /* ステージ済みを取り消す (HEAD の内容へ戻す)。 */
        int nhead = 0;
        if (repo.head_valid) {
            git_commit_detail d;
            if (git_read_commit(&repo, repo.head_sha, &d,
                                NULL, 0, NULL, 0, NULL, 0) ==
                GIT_OK) {
                nhead = git_flatten_tree(&repo, d.tree, flat_a,
                                         GIT_MAX_FLAT);
                if (nhead < 0) {
                    nhead = 0;
                }
            }
        }
        const git_flat *hf = find_flat(flat_a, nhead, se->path);
        if (hf == NULL) {
            if (index_update(se->path, 0, NULL)) {
                log_line2("gitclient: unstaged ", se->path);
                set_status("Unstaged", "ステージを取り消しました");
            }
        } else {
            if (index_update(se->path, hf->mode, hf->sha)) {
                log_line2("gitclient: unstaged ", se->path);
                set_status("Unstaged", "ステージを取り消しました");
            }
        }
        reload_status();
        return;
    }
    if (se->unstaged == CH_MISSING) {
        /* 削除をステージする。 */
        if (index_update(se->path, 0, NULL)) {
            log_line2("gitclient: staged delete ", se->path);
            set_status("Staged the deletion",
                       "削除をステージしました");
        }
        reload_status();
        return;
    }
    if (se->unstaged != CH_MODIFIED &&
        se->unstaged != CH_UNTRACKED) {
        set_status("Nothing to stage",
                   "ステージする変更がありません");
        return;
    }
    if (!git_path_safe(se->path) || g_strlen(se->path) > 31) {
        set_status("Path is too long for the worktree",
                   "パスが長く作業ツリーに出せません");
        return;
    }
    int n = read_worktree(se->path, wt_buf, sizeof(wt_buf));
    if (n < 0) {
        set_status("Could not read the worktree file",
                   "作業ツリーのファイルを読めませんでした");
        return;
    }
    uint8_t sha[20];
    if (git_write_blob(&repo, wt_buf, (size_t)n, sha) !=
        GIT_OK) {
        set_status("Could not store the file content",
                   "ファイル内容を保存できませんでした");
        return;
    }
    if (index_update(se->path, se->mode, sha)) {
        log_line2("gitclient: staged ", se->path);
        set_status("Staged (unsaved ZIP: press S to save)",
                   "ステージしました (ZIP 未保存: S で保存)");
    }
    reload_status();
}

/* 1 ファイルをチェックアウトする (index の内容を
 * 作業ツリーへ書く)。 */
static int checkout_one(struct status_entry *se, int force) {
    if (!se->in_index) {
        return 0;
    }
    if (se->mode == 0160000 || se->mode == 0120000) {
        set_status("Submodules and links are not checked out",
                   "サブモジュールとリンクは展開しません");
        return 0;
    }
    if (!git_path_safe(se->path) || g_strlen(se->path) > 31 ||
        name_protected(se->path)) {
        set_status("Path cannot be written to the worktree",
                   "作業ツリーへ書けないパスです");
        gui_log("gitclient: checkout refused (path)");
        return 0;
    }
    if (!force && se->unstaged == CH_MODIFIED) {
        confirm_mode = CONFIRM_CHECKOUT;
        copy_str(pending_ref, sizeof(pending_ref), se->path);
        confirm_text[0] = '\0';
        append_str(confirm_text, sizeof(confirm_text),
                   L("Overwrite the modified file ",
                     "変更済みファイルを上書きしますか: "));
        append_str(confirm_text, sizeof(confirm_text),
                   se->path);
        append_str(confirm_text, sizeof(confirm_text),
                   L("? (y/n)", " (y/n)"));
        return 0;
    }
    int type = 0;
    int n = git_read_object(&repo, se->index_sha, &type,
                            obj_buf, sizeof(obj_buf));
    if (n < 0 || type != GIT_OBJ_BLOB) {
        set_status("Could not read the file content",
                   "ファイル内容を読めませんでした");
        return 0;
    }
    if (gui_file_write(se->path, obj_buf, (size_t)n) != 0) {
        set_status("Could not write the worktree file",
                   "作業ツリーへ書けませんでした");
        return 0;
    }
    log_line2("gitclient: checkout ", se->path);
    return 1;
}

static void checkout_all(int force) {
    int done = 0;
    for (int i = 0; i < nstatus; i++) {
        if (status_list[i].in_index &&
            status_list[i].unstaged != CH_NONE) {
            if (checkout_one(&status_list[i], force)) {
                done++;
            }
        }
    }
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "gitclient: checkout-all ");
    append_num(line, sizeof(line), done);
    gui_log(line);
    set_status("Checked out files to the worktree",
               "作業ツリーへ書き出しました");
    reload_status();
}

/* コミットを作成する。 */
static void do_commit(const char *subject) {
    if (subject[0] == '\0') {
        set_status("Enter a commit subject",
                   "コミットの件名を入力してください");
        return;
    }
    if (identity_name[0] == '\0' ||
        identity_email[0] == '\0') {
        set_status("Set your name and email first",
                   "名前とメールアドレスを設定してください");
        return;
    }
    if (repo.head_ref[0] == '\0') {
        set_status("Detached HEAD: create a branch first",
                   "detached HEAD です。先にブランチを"
                   "作ってください");
        return;
    }
    if (repo.index_conflicts > 0) {
        set_status("The index has conflicts; cannot commit",
                   "index に衝突があるためコミット"
                   "できません");
        return;
    }
    int n = git_read_index(&repo, flat_b, GIT_MAX_FLAT);
    if (n < 0) {
        set_status("Could not read the index",
                   "index を読めませんでした");
        return;
    }
    uint8_t tree_sha[20];
    if (git_build_tree(&repo, flat_b, n, tree_sha) != GIT_OK) {
        set_status("Could not build the tree",
                   "tree を作れませんでした");
        return;
    }
    uint8_t parents[1][20];
    int nparents = 0;
    if (repo.head_valid) {
        g_memcpy(parents[0], repo.head_sha, 20);
        nparents = 1;
        /* 変更が無いコミットは作らない。 */
        git_commit_detail d;
        if (git_read_commit(&repo, repo.head_sha, &d, NULL, 0,
                            NULL, 0, NULL, 0) == GIT_OK) {
            int same = 1;
            for (int k = 0; k < 20; k++) {
                if (d.tree[k] != tree_sha[k]) {
                    same = 0;
                }
            }
            if (same) {
                set_status("Nothing staged to commit",
                           "コミットする変更がありません");
                gui_log("gitclient: commit refused (empty)");
                return;
            }
        }
    }
    int64_t now = now_epoch();
    uint8_t commit_sha[20];
    if (git_write_commit(&repo, tree_sha, parents, nparents,
                         identity_name, identity_email, now,
                         "+0900", subject, commit_sha) !=
        GIT_OK) {
        set_status("Could not create the commit",
                   "コミットを作れませんでした");
        return;
    }
    char identity[192];
    identity[0] = '\0';
    append_str(identity, sizeof(identity), identity_name);
    append_str(identity, sizeof(identity), " <");
    append_str(identity, sizeof(identity), identity_email);
    append_str(identity, sizeof(identity), ">");
    char logmsg[320];
    logmsg[0] = '\0';
    append_str(logmsg, sizeof(logmsg),
               nparents == 0 ? "commit (initial): " : "commit: ");
    append_str(logmsg, sizeof(logmsg), subject);
    if (git_update_ref(&repo, repo.head_ref, commit_sha,
                       identity, now, "+0900", logmsg) !=
        GIT_OK) {
        set_status("Could not update the branch",
                   "ブランチを更新できませんでした");
        return;
    }
    repo_dirty = 1;
    char ss[8];
    short_sha(commit_sha, ss);
    log_line2("gitclient: committed ", ss);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Committed ", "コミットしました "));
    append_str(status, sizeof(status), ss);
    append_str(status, sizeof(status),
               L(" (unsaved ZIP: press S to save)",
                 " (ZIP 未保存: S で保存)"));
    copy_str(view_ref, sizeof(view_ref), repo.head_ref);
    reload_history();
    reload_status();
    view_mode = VIEW_HISTORY;
}

/* ブランチ切り替え: HEAD と index を切り替え、作業
 * ツリーを書き出す。未ステージ変更があるファイルは
 * 上書きしない (先に拒否する)。 */
static void switch_branch(const char *ref_name) {
    uint8_t tip[20];
    if (git_lookup_ref(&repo, ref_name, tip) != GIT_OK) {
        return;
    }
    uint8_t commit[20];
    if (git_peel_to_commit(&repo, tip, commit) != GIT_OK) {
        set_status("The branch does not point to a commit",
                   "ブランチ先がコミットではありません");
        return;
    }
    /* 未ステージ変更の確認。 */
    reload_status();
    for (int i = 0; i < nstatus; i++) {
        if (status_list[i].unstaged == CH_MODIFIED) {
            set_status("Worktree has unstaged changes; "
                       "stage or checkout first",
                       "未ステージの変更があるため切り"
                       "替えできません");
            gui_log("gitclient: switch refused (dirty)");
            return;
        }
    }
    git_commit_detail d;
    if (git_read_commit(&repo, commit, &d, NULL, 0, NULL, 0,
                        NULL, 0) != GIT_OK) {
        return;
    }
    int n = git_flatten_tree(&repo, d.tree, flat_b,
                             GIT_MAX_FLAT);
    if (n < 0) {
        set_status("Too many files in the branch",
                   "ブランチのファイル数が上限を超えて"
                   "います");
        return;
    }
    char identity[192];
    identity[0] = '\0';
    append_str(identity, sizeof(identity),
               identity_name[0] != '\0' ? identity_name
                                        : "PrismOS User");
    append_str(identity, sizeof(identity), " <");
    append_str(identity, sizeof(identity),
               identity_email[0] != '\0'
                   ? identity_email
                   : "user@prismos.local");
    append_str(identity, sizeof(identity), ">");
    char logmsg[256];
    logmsg[0] = '\0';
    append_str(logmsg, sizeof(logmsg), "checkout: moving to ");
    append_str(logmsg, sizeof(logmsg), ref_name + 11);
    uint8_t old_sha[20];
    g_memcpy(old_sha, repo.head_sha, 20);
    if (git_set_head_ref(&repo, ref_name, old_sha, commit,
                         identity, now_epoch(), "+0900",
                         logmsg) != GIT_OK ||
        git_write_index(&repo, flat_b, n) != GIT_OK) {
        set_status("Could not switch the branch",
                   "ブランチを切り替えられませんでした");
        return;
    }
    repo_dirty = 1;
    copy_str(view_ref, sizeof(view_ref), ref_name);
    log_line2("gitclient: switched ", ref_name);
    reload_history();
    reload_status();
    checkout_all(1);
    view_mode = VIEW_HISTORY;
    set_status("Switched branch (unsaved ZIP: press S)",
               "ブランチを切り替えました (ZIP 未保存: S)");
}

static void create_ref(const char *short_name, int is_tag) {
    /* 短い名前から参照名を作る。 */
    char ref[GIT_REF_NAME];
    ref[0] = '\0';
    append_str(ref, sizeof(ref),
               is_tag ? "refs/tags/" : "refs/heads/");
    append_str(ref, sizeof(ref), short_name);
    if (!git_ref_name_ok(ref)) {
        set_status("Invalid name", "使えない名前です");
        return;
    }
    uint8_t existing[20];
    if (git_lookup_ref(&repo, ref, existing) == GIT_OK) {
        set_status("That name already exists",
                   "同じ名前が既にあります");
        return;
    }
    uint8_t target[20];
    if (is_tag && view_mode == VIEW_HISTORY && nhist > 0) {
        g_memcpy(target, history[hist_sel].sha, 20);
    } else if (repo.head_valid) {
        g_memcpy(target, repo.head_sha, 20);
    } else {
        set_status("No commit yet",
                   "まだコミットがありません");
        return;
    }
    char identity[192];
    identity[0] = '\0';
    append_str(identity, sizeof(identity),
               identity_name[0] != '\0' ? identity_name
                                        : "PrismOS User");
    append_str(identity, sizeof(identity), " <");
    append_str(identity, sizeof(identity),
               identity_email[0] != '\0'
                   ? identity_email
                   : "user@prismos.local");
    append_str(identity, sizeof(identity), ">");
    char logmsg[256];
    logmsg[0] = '\0';
    append_str(logmsg, sizeof(logmsg),
               is_tag ? "tag: " : "branch: Created ");
    append_str(logmsg, sizeof(logmsg), short_name);
    if (git_update_ref(&repo, ref, target, identity,
                       now_epoch(), "+0900", logmsg) !=
        GIT_OK) {
        set_status("Could not create it",
                   "作成できませんでした");
        return;
    }
    repo_dirty = 1;
    log_line2(is_tag ? "gitclient: tag " : "gitclient: branch ",
              ref);
    set_status(is_tag ? "Tag created (unsaved ZIP: press S)"
                      : "Branch created (unsaved ZIP: "
                        "press S)",
               is_tag ? "タグを作成しました (ZIP 未保存: S)"
                      : "ブランチを作成しました "
                        "(ZIP 未保存: S)");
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
            const char *a = ent_name[j];
            size_t k = 0;
            while (a[k] != '\0' && a[k] == nm[k]) {
                k++;
            }
            if ((uint8_t)a[k] <= (uint8_t)nm[k]) {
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
    append_str(line, sizeof(line), "gitclient: listed ");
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

static void open_picker(int for_add) {
    picker_open = 1;
    picker_for_add = for_add;
    filter_editing = 0;
    pick_filter[0] = '\0';
    pick_sel = 0;
    pick_scroll = 0;
    refresh_files();
    set_status(for_add ? "Choose a file to track"
                       : "Choose a repository ZIP to open",
               for_add ? "追跡するファイルを選んでください"
                       : "開くリポジトリ ZIP を選んで"
                         "ください");
}

static void pick_selected(void) {
    int ei = pick_ent_at(pick_sel);
    if (ei < 0) {
        return;
    }
    if (picker_for_add) {
        const char *name = ent_name[ei];
        if (name_protected(name) || !git_path_safe(name)) {
            set_status("That file cannot be tracked",
                       "そのファイルは追跡できません");
            gui_log("gitclient: add refused");
            return;
        }
        for (int i = 0; i < nuntracked; i++) {
            if (str_eq(untracked[i], name)) {
                picker_open = 0;
                return;
            }
        }
        if (nuntracked >= 32) {
            set_status("Too many untracked files (limit 32)",
                       "未追跡ファイルが上限 32 を超えて"
                       "います");
            return;
        }
        copy_str(untracked[nuntracked],
                 sizeof(untracked[0]), name);
        nuntracked++;
        picker_open = 0;
        log_line2("gitclient: untracked add ", name);
        reload_status();
        view_mode = VIEW_STATUS;
        return;
    }
    if (ent_size[ei] > ZIP_CAP) {
        set_status("File is over the 131072-byte limit; "
                   "not opened",
                   "上限 131072 バイトを超えるため"
                   "開きませんでした");
        gui_log("gitclient: open refused (too large)");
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
    return input_mode != INPUT_NONE;
}

static char *input_target(void) {
    if (input_mode == INPUT_COMMIT) {
        if (input_field == 1) {
            return identity_name;
        }
        if (input_field == 2) {
            return identity_email;
        }
    }
    return input_text;
}

static size_t input_target_cap(void) {
    if (input_mode == INPUT_COMMIT) {
        if (input_field == 1) {
            return sizeof(identity_name);
        }
        if (input_field == 2) {
            return sizeof(identity_email);
        }
    }
    return sizeof(input_text);
}

static void ime_commit_text(const char *s) {
    if (picker_open) {
        append_str(pick_filter, sizeof(pick_filter), s);
        pick_sel = 0;
        pick_scroll = 0;
    } else if (input_mode != INPUT_NONE) {
        append_str(input_target(), input_target_cap(), s);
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

static void draw_box(int x, int y, int w, int h, int focused) {
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                   (uint32_t)h, 4, g_theme.card);
    gui_stroke_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                     (uint32_t)h, 4,
                     focused ? g_theme.accent : g_theme.border);
}

static void draw_button(int idx, int x, int y,
                        const char *label, int on) {
    int ch = (int)g_theme.cell_h;
    uint32_t bw = gui_text_aa_w(label, g_theme.aa_body_px) + 18;
    geo_btn_x[idx] = x;
    geo_btn_w[idx] = (int)bw;
    uint32_t face = on ? g_theme.accent : g_theme.card;
    if (!on && !picker_open && gui_hover(x, y, (int)bw, ch + 4)) {
        face = g_theme.hover;
    }
    gui_fill_round((uint32_t)x, (uint32_t)y, bw,
                   (uint32_t)(ch + 4), 6, face);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2), label,
                   on ? 0xFFFFFF : g_theme.text, (int32_t)face);
}

static void draw_clipped(int x, int y, int w, const char *s,
                         uint32_t fg) {
    if (w <= 8) {
        return;
    }
    char buf[512];
    copy_str(buf, sizeof(buf), s);
    if (g_strlen(buf) > 160) {
        int cut = 160;
        while (cut > 0 && ((uint8_t)buf[cut] & 0xC0) == 0x80) {
            cut--;
        }
        buf[cut] = '\0';
        append_str(buf, sizeof(buf), "...");
    }
    if ((int)gui_text_aa_w(buf, g_theme.aa_body_px) <= w) {
        gui_text_small((uint32_t)x, (uint32_t)y, buf, fg, -1);
        return;
    }
    int n = (int)g_strlen(buf);
    while (n > 0) {
        n = u8_prev(buf, n);
        buf[n] = '\0';
        char tmp[520];
        copy_str(tmp, sizeof(tmp), buf);
        append_str(tmp, sizeof(tmp), "...");
        if ((int)gui_text_aa_w(tmp, g_theme.aa_body_px) <= w) {
            gui_text_small((uint32_t)x, (uint32_t)y, tmp, fg,
                           -1);
            return;
        }
    }
}

/* 参照に付ける印 (HEAD / 表示中)。 */
static void draw_ref_list(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_list_x = x;
    geo_list_y = y;
    geo_list_w = w;
    geo_list_h = h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_REFS && !picker_open);
    gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 4),
                   L("Branches / tags", "ブランチ / タグ"),
                   g_theme.accent, -1);
    int row_y = y + 4 + ch + 4;
    geo_list_row_y = row_y;
    int row_h = ch + 6;
    int vis = (y + h - 6 - row_y) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_list_vis = vis;
    if (!repo_loaded || repo.nrefs == 0) {
        gui_text_small((uint32_t)(x + 8), (uint32_t)row_y,
                       L("(none)", "(なし)"), g_theme.dim,
                       -1);
        return;
    }
    static int list_scroll;
    if (ref_sel < list_scroll) {
        list_scroll = ref_sel;
    }
    if (ref_sel >= list_scroll + vis) {
        list_scroll = ref_sel - vis + 1;
    }
    for (int k = list_scroll;
         k < repo.nrefs && k < list_scroll + vis; k++) {
        int ri = ref_order_at(k);
        if (ri < 0) {
            break;
        }
        const char *name = repo.refs[ri].name;
        int ry = row_y + (k - list_scroll) * row_h;
        if (k == ref_sel && focus_pane == FOCUS_REFS) {
            gui_fill_round((uint32_t)(x + 4), (uint32_t)(ry - 2),
                           (uint32_t)(w - 8),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        char label[128];
        label[0] = '\0';
        if (str_eq(name, repo.head_ref)) {
            append_str(label, sizeof(label), "* ");
        } else {
            append_str(label, sizeof(label), "  ");
        }
        if (starts_with(name, "refs/heads/")) {
            append_str(label, sizeof(label), name + 11);
        } else if (starts_with(name, "refs/tags/")) {
            append_str(label, sizeof(label),
                       L("tag: ", "タグ: "));
            append_str(label, sizeof(label), name + 10);
        } else {
            append_str(label, sizeof(label), name);
        }
        if (str_eq(name, view_ref)) {
            append_str(label, sizeof(label),
                       L(" (viewing)", " (表示中)"));
        }
        draw_clipped(x + 10, ry, w - 20, label,
                     str_eq(name, repo.head_ref)
                         ? g_theme.text
                         : g_theme.dim);
    }
}

/* コミットに付く参照ラベル文字列。 */
static void commit_labels(const uint8_t sha[20], char *out,
                          size_t cap) {
    out[0] = '\0';
    for (int i = 0; i < repo.nrefs; i++) {
        uint8_t peeled[20];
        if (git_peel_to_commit(&repo, repo.refs[i].sha,
                               peeled) != GIT_OK) {
            continue;
        }
        int same = 1;
        for (int k = 0; k < 20; k++) {
            if (peeled[k] != sha[k]) {
                same = 0;
            }
        }
        if (!same) {
            continue;
        }
        const char *name = repo.refs[i].name;
        if (out[0] != '\0') {
            append_str(out, cap, " ");
        }
        append_str(out, cap, "[");
        if (starts_with(name, "refs/heads/")) {
            if (str_eq(name, repo.head_ref)) {
                append_str(out, cap, "HEAD:");
            }
            append_str(out, cap, name + 11);
        } else if (starts_with(name, "refs/tags/")) {
            append_str(out, cap, "tag:");
            append_str(out, cap, name + 10);
        } else {
            append_str(out, cap, name);
        }
        append_str(out, cap, "]");
    }
}

static void draw_history(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_main_x = x;
    geo_main_y = y;
    geo_main_w = w;
    geo_main_h = h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_MAIN && !picker_open &&
                 view_mode == VIEW_HISTORY);
    char title[160];
    title[0] = '\0';
    append_str(title, sizeof(title),
               L("History: ", "履歴: "));
    append_str(title, sizeof(title),
               view_ref[0] != '\0' ? view_ref : "(detached)");
    if (hist_truncated) {
        append_str(title, sizeof(title),
                   L(" (first 128)", " (先頭 128 件)"));
    }
    gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 4), title,
                   g_theme.accent, -1);
    int row_y = y + 4 + ch + 4;
    geo_main_row_y = row_y;
    int row_h = ch + 6;
    int vis = (y + h - 6 - row_y) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_main_vis = vis;
    if (hist_sel < hist_scroll) {
        hist_scroll = hist_sel;
    }
    if (hist_sel >= hist_scroll + vis) {
        hist_scroll = hist_sel - vis + 1;
    }
    if (!repo_loaded || nhist == 0) {
        gui_text_small(
            (uint32_t)(x + 8), (uint32_t)row_y,
            repo_loaded
                ? L("(no commits yet)", "(コミットなし)")
                : L("(no repository open)",
                    "(リポジトリ未選択)"),
            g_theme.dim, -1);
        return;
    }
    for (int k = hist_scroll;
         k < nhist && k < hist_scroll + vis; k++) {
        int ry = row_y + (k - hist_scroll) * row_h;
        if (k == hist_sel) {
            gui_fill_round((uint32_t)(x + 4), (uint32_t)(ry - 2),
                           (uint32_t)(w - 8),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        char ss[8];
        short_sha(history[k].sha, ss);
        char when[32];
        format_time(history[k].time, when, sizeof(when));
        char labels[192];
        commit_labels(history[k].sha, labels, sizeof(labels));
        char line[512];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   history[k].nparents >= 2 ? "*\\ " : "* ");
        append_str(line, sizeof(line), ss);
        append_str(line, sizeof(line), " ");
        if (labels[0] != '\0') {
            append_str(line, sizeof(line), labels);
            append_str(line, sizeof(line), " ");
        }
        append_str(line, sizeof(line), history[k].subject);
        append_str(line, sizeof(line), "  (");
        append_str(line, sizeof(line), history[k].author);
        append_str(line, sizeof(line), ", ");
        append_str(line, sizeof(line), when);
        append_str(line, sizeof(line), ")");
        draw_clipped(x + 10, ry, w - 20, line, g_theme.text);
    }
}

static const char *kind_label(int kind) {
    switch (kind) {
    case CH_ADDED: return L("added", "追加");
    case CH_MODIFIED: return L("modified", "変更");
    case CH_DELETED: return L("deleted", "削除");
    case CH_UNTRACKED: return L("untracked", "未追跡");
    case CH_MISSING: return L("missing", "作業ツリーに無し");
    default: return "-";
    }
}

static void draw_commit(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_main_x = x;
    geo_main_y = y;
    geo_main_w = w;
    geo_main_h = h;
    draw_box(x, y, w, h, !picker_open);
    char ss[8];
    short_sha(detail_sha, ss);
    char title[160];
    title[0] = '\0';
    append_str(title, sizeof(title), L("Commit ", "コミット "));
    append_str(title, sizeof(title), ss);
    gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 4), title,
                   g_theme.accent, -1);
    int ly = y + 4 + ch + 2;
    char line[512];
    line[0] = '\0';
    append_str(line, sizeof(line), L("Author: ", "作者: "));
    append_str(line, sizeof(line), detail_author);
    draw_clipped(x + 8, ly, w - 16, line, g_theme.dim);
    ly += ch + 2;
    line[0] = '\0';
    append_str(line, sizeof(line),
               L("Committer: ", "コミッター: "));
    append_str(line, sizeof(line), detail_committer);
    draw_clipped(x + 8, ly, w - 16, line, g_theme.dim);
    ly += ch + 2;
    /* メッセージ (最大 4 行)。 */
    const char *p = detail_message;
    for (int i = 0; i < 4 && *p != '\0'; i++) {
        char mline[256];
        size_t k = 0;
        while (p[k] != '\0' && p[k] != '\n' &&
               k + 1 < sizeof(mline)) {
            mline[k] = p[k];
            k++;
        }
        mline[k] = '\0';
        draw_clipped(x + 8, ly, w - 16, mline, g_theme.text);
        ly += ch + 2;
        p += k;
        if (*p == '\n') {
            p++;
        }
    }
    ly += 4;
    char ftitle[96];
    ftitle[0] = '\0';
    append_str(ftitle, sizeof(ftitle),
               L("Changed files: ", "変更ファイル: "));
    append_num(ftitle, sizeof(ftitle), nchanged);
    append_str(ftitle, sizeof(ftitle),
               L(" (Enter = diff)", " (Enter = 差分)"));
    gui_text_small((uint32_t)(x + 8), (uint32_t)ly, ftitle,
                   g_theme.accent, -1);
    ly += ch + 4;
    geo_main_row_y = ly;
    int row_h = ch + 6;
    int vis = (y + h - 6 - ly) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_main_vis = vis;
    if (changed_sel < changed_scroll) {
        changed_scroll = changed_sel;
    }
    if (changed_sel >= changed_scroll + vis) {
        changed_scroll = changed_sel - vis + 1;
    }
    for (int k = changed_scroll;
         k < nchanged && k < changed_scroll + vis; k++) {
        int ry = ly + (k - changed_scroll) * row_h;
        if (k == changed_sel) {
            gui_fill_round((uint32_t)(x + 4), (uint32_t)(ry - 2),
                           (uint32_t)(w - 8),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        char fline[256];
        fline[0] = '\0';
        append_str(fline, sizeof(fline),
                   changed[k].kind == CH_ADDED    ? "A "
                   : changed[k].kind == CH_DELETED ? "D "
                                                   : "M ");
        append_str(fline, sizeof(fline), changed[k].path);
        append_str(fline, sizeof(fline), "  (");
        append_str(fline, sizeof(fline),
                   kind_label(changed[k].kind));
        append_str(fline, sizeof(fline), ")");
        uint32_t fg = changed[k].kind == CH_ADDED   ? COL_ADD_FG
                      : changed[k].kind == CH_DELETED
                          ? COL_DEL_FG
                          : g_theme.text;
        draw_clipped(x + 10, ry, w - 20, fline, fg);
    }
}

static void draw_diff(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_main_x = x;
    geo_main_y = y;
    geo_main_w = w;
    geo_main_h = h;
    draw_box(x, y, w, h, !picker_open);
    char title[256];
    title[0] = '\0';
    append_str(title, sizeof(title), L("Diff: ", "差分: "));
    append_str(title, sizeof(title), diff_title);
    if (!diff_binary) {
        append_str(title, sizeof(title), "  +");
        append_num(title, sizeof(title), diff.added_count);
        append_str(title, sizeof(title), " -");
        append_num(title, sizeof(title), diff.deleted_count);
    }
    gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 4), title,
                   g_theme.accent, -1);
    int ly = y + 4 + ch + 4;
    int row_h = ch + 2;
    int vis = (y + h - 6 - ly) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_main_row_y = ly;
    geo_main_vis = vis;
    if (diff_binary) {
        gui_text_small(
            (uint32_t)(x + 8), (uint32_t)ly,
            diff_binary == 1
                ? L("(binary file: no text diff)",
                    "(バイナリファイル: テキスト差分なし)")
                : L("(too large for diff display)",
                    "(差分表示の上限を超えています)"),
            g_theme.dim, -1);
        return;
    }
    if (diff_scroll > diff.op_count - vis) {
        diff_scroll = diff.op_count - vis;
    }
    if (diff_scroll < 0) {
        diff_scroll = 0;
    }
    for (int k = diff_scroll;
         k < diff.op_count && k < diff_scroll + vis; k++) {
        int ry = ly + (k - diff_scroll) * row_h;
        diff_op *op = &diff.ops[k];
        uint32_t len = 0;
        const char *text = NULL;
        char sign = ' ';
        uint32_t fg = g_theme.dim;
        if (op->kind == DIFF_OP_INSERT) {
            sign = '+';
            fg = COL_ADD_FG;
            text = diff_line_text(&diff, 1, op->b, &len);
        } else if (op->kind == DIFF_OP_DELETE) {
            sign = '-';
            fg = COL_DEL_FG;
            text = diff_line_text(&diff, 0, op->a, &len);
        } else {
            text = diff_line_text(&diff, 0, op->a, &len);
        }
        char line[512];
        line[0] = sign;
        line[1] = ' ';
        size_t cl = len < sizeof(line) - 3 ? len
                                           : sizeof(line) - 3;
        if (text != NULL) {
            g_memcpy(line + 2, text, cl);
        } else {
            cl = 0;
        }
        line[2 + cl] = '\0';
        draw_clipped(x + 8, ry, w - 16, line, fg);
    }
}

static void draw_status(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_main_x = x;
    geo_main_y = y;
    geo_main_w = w;
    geo_main_h = h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_MAIN && !picker_open &&
                 view_mode == VIEW_STATUS);
    gui_text_small(
        (uint32_t)(x + 8), (uint32_t)(y + 4),
        L("Status (Space stage/unstage, c checkout, "
          "C checkout all, a add untracked)",
          "状態 (Space ステージ切替、c チェックアウト、"
          "C 全体、a 未追跡追加)"),
        g_theme.accent, -1);
    int ly = y + 4 + ch + 4;
    geo_main_row_y = ly;
    int row_h = ch + 6;
    int vis = (y + h - 6 - ly) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_main_vis = vis;
    if (status_sel < status_scroll) {
        status_scroll = status_sel;
    }
    if (status_sel >= status_scroll + vis) {
        status_scroll = status_sel - vis + 1;
    }
    if (nstatus == 0) {
        gui_text_small((uint32_t)(x + 8), (uint32_t)ly,
                       L("(no files)", "(ファイルなし)"),
                       g_theme.dim, -1);
        return;
    }
    for (int k = status_scroll;
         k < nstatus && k < status_scroll + vis; k++) {
        struct status_entry *se = &status_list[k];
        int ry = ly + (k - status_scroll) * row_h;
        if (k == status_sel) {
            gui_fill_round((uint32_t)(x + 4), (uint32_t)(ry - 2),
                           (uint32_t)(w - 8),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        char line[384];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   se->staged == CH_ADDED    ? "A"
                   : se->staged == CH_MODIFIED ? "M"
                   : se->staged == CH_DELETED  ? "D"
                                               : " ");
        append_str(line, sizeof(line),
                   se->unstaged == CH_MODIFIED   ? "M "
                   : se->unstaged == CH_UNTRACKED ? "? "
                   : se->unstaged == CH_MISSING   ? "! "
                                                  : "  ");
        append_str(line, sizeof(line), se->path);
        if (se->staged != CH_NONE ||
            se->unstaged != CH_NONE) {
            append_str(line, sizeof(line), "  (");
            if (se->staged != CH_NONE) {
                append_str(line, sizeof(line),
                           L("staged ", "ステージ済み "));
                append_str(line, sizeof(line),
                           kind_label(se->staged));
            }
            if (se->unstaged != CH_NONE) {
                if (se->staged != CH_NONE) {
                    append_str(line, sizeof(line), ", ");
                }
                append_str(line, sizeof(line),
                           kind_label(se->unstaged));
            }
            append_str(line, sizeof(line), ")");
        }
        uint32_t fg = g_theme.text;
        if (se->unstaged == CH_UNTRACKED) {
            fg = COL_WARN_FG;
        } else if (se->staged != CH_NONE &&
                   se->unstaged == CH_NONE) {
            fg = COL_ADD_FG;
        }
        draw_clipped(x + 10, ry, w - 20, line, fg);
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
    gui_fill_round((uint32_t)px, (uint32_t)py, (uint32_t)pw,
                   (uint32_t)ph, 8, g_theme.window_bg);
    gui_stroke_round((uint32_t)px, (uint32_t)py, (uint32_t)pw,
                     (uint32_t)ph, 8, g_theme.accent);
    gui_text_small((uint32_t)(px + 12), (uint32_t)(py + 8),
                   picker_for_add
                       ? L("Choose a file to track",
                           "追跡するファイルを選ぶ")
                       : L("Open a repository ZIP",
                           "リポジトリ ZIP を開く"),
                   g_theme.accent, -1);
    int fy = py + 8 + ch + 4;
    char fline[FILTER_CAP + 96];
    fline[0] = '\0';
    append_str(fline, sizeof(fline),
               filter_editing
                   ? L("Filter (Enter = apply): ",
                       "絞り込み (Enter = 適用): ")
                   : L("Filter (f): ", "絞り込み (f): "));
    append_str(fline, sizeof(fline), pick_filter);
    if (filter_editing) {
        append_str(fline, sizeof(fline), "_");
    }
    gui_text_small((uint32_t)(px + 12), (uint32_t)fy, fline,
                   filter_editing ? g_theme.text : g_theme.dim,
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
        gui_text_small((uint32_t)(px + 12), (uint32_t)row_y,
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
                       prot ? g_theme.dim : g_theme.text, -1);
        char info_line[160];
        info_line[0] = '\0';
        append_num(info_line, sizeof(info_line),
                   (int)ent_size[ei]);
        append_str(info_line, sizeof(info_line), " B");
        if (prot) {
            append_str(info_line, sizeof(info_line),
                       L("  (protected)", "  (保護ファイル)"));
        } else if (!picker_for_add &&
                   ent_size[ei] > ZIP_CAP) {
            append_str(info_line, sizeof(info_line),
                       L("  (over 131072 B)",
                         "  (131072 B 超)"));
        }
        gui_text_small((uint32_t)(px + pw / 2), (uint32_t)ry,
                       info_line,
                       prot ? COL_ERR_FG : g_theme.dim, -1);
    }
    gui_text_small((uint32_t)(px + 12),
                   (uint32_t)(py + ph - ch - 8),
                   L("Enter = choose, f = filter, r = refresh",
                     "Enter = 選択、f = 絞り込み、r = 更新"),
                   g_theme.dim, -1);
}

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active || !ime_wanted()) {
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
    uint32_t maxw =
        g_theme.surf_w > 24 ? g_theme.surf_w - 24 : w;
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
        char line[96];
        line[0] = '\0';
        append_num(line, sizeof(line), (int)i + 1);
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), ime.cand[i]);
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry, line,
                       chosen ? 0xFFFFFF : g_theme.text,
                       (int32_t)(chosen ? acc : panel));
    }
    ime_panel_x = px;
    ime_panel_y = py;
    ime_panel_w = (int)w;
    ime_panel_rows = rows;
}

/* 入力フォームと確認の重ね表示。 */
static void draw_overlay(int w, int h) {
    int ch = (int)g_theme.cell_h;
    if (confirm_mode != CONFIRM_NONE) {
        int pw = w - 160;
        if (pw > 560) {
            pw = 560;
        }
        int ph = ch * 3 + 28;
        int px = (w - pw) / 2;
        int py = (h - ph) / 2;
        gui_fill_round((uint32_t)px, (uint32_t)py, (uint32_t)pw,
                       (uint32_t)ph, 8, g_theme.window_bg);
        gui_stroke_round((uint32_t)px, (uint32_t)py,
                         (uint32_t)pw, (uint32_t)ph, 8,
                         COL_WARN_FG);
        draw_clipped(px + 12, py + 10, pw - 24, confirm_text,
                     g_theme.text);
        gui_text_small((uint32_t)(px + 12),
                       (uint32_t)(py + 10 + ch + 6),
                       L("y = yes, n = no", "y = はい、n = いいえ"),
                       g_theme.dim, -1);
        return;
    }
    if (input_mode == INPUT_NONE) {
        return;
    }
    int pw = w - 160;
    if (pw > 600) {
        pw = 600;
    }
    int fields = input_mode == INPUT_COMMIT ? 3 : 1;
    int ph = (fields + 2) * (ch + 8) + 24;
    int px = (w - pw) / 2;
    int py = (h - ph) / 2;
    gui_fill_round((uint32_t)px, (uint32_t)py, (uint32_t)pw,
                   (uint32_t)ph, 8, g_theme.window_bg);
    gui_stroke_round((uint32_t)px, (uint32_t)py, (uint32_t)pw,
                     (uint32_t)ph, 8, g_theme.accent);
    const char *title =
        input_mode == INPUT_COMMIT
            ? L("Commit (Tab = field, Enter = commit)",
                "コミット (Tab = 欄、Enter = 実行)")
        : input_mode == INPUT_BRANCH
            ? L("New branch name (Enter = create)",
                "新しいブランチ名 (Enter = 作成)")
            : L("New tag name (Enter = create)",
                "新しいタグ名 (Enter = 作成)");
    gui_text_small((uint32_t)(px + 12), (uint32_t)(py + 8),
                   title, g_theme.accent, -1);
    int ly = py + 8 + ch + 8;
    if (input_mode == INPUT_COMMIT) {
        const char *labels[3] = {
            L("Subject: ", "件名: "),
            L("Name: ", "名前: "),
            L("Email: ", "メール: ")};
        const char *vals[3] = {input_text, identity_name,
                               identity_email};
        for (int i = 0; i < 3; i++) {
            char line[384];
            line[0] = '\0';
            append_str(line, sizeof(line), labels[i]);
            append_str(line, sizeof(line), vals[i]);
            if (input_field == i) {
                append_str(line, sizeof(line), "_");
            }
            draw_clipped(px + 12, ly, pw - 24, line,
                         input_field == i ? g_theme.text
                                          : g_theme.dim);
            ly += ch + 8;
        }
    } else {
        char line[320];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   input_mode == INPUT_BRANCH
                       ? L("Branch: ", "ブランチ: ")
                       : L("Tag: ", "タグ: "));
        append_str(line, sizeof(line), input_text);
        append_str(line, sizeof(line), "_");
        draw_clipped(px + 12, ly, pw - 24, line, g_theme.text);
    }
}

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    int ch = (int)g_theme.cell_h;
    gui_clear(g_theme.window_bg);
    gui_text_small(8, 10, L("Git Client", "Gitクライアント"),
                   g_theme.accent, -1);
    const char *labels[BTN_COUNT] = {
        L("Open", "開く"),
        L("History", "履歴"),
        L("Status", "状態"),
        L("Commit", "コミット"),
        L("Branch", "ブランチ"),
        L("Save", "保存")};
    int widths[BTN_COUNT];
    int total_w = 0;
    for (int i = 0; i < BTN_COUNT; i++) {
        widths[i] =
            (int)gui_text_aa_w(labels[i], g_theme.aa_body_px) +
            18;
        total_w += widths[i] + 6;
    }
    int bx = w - 8 - total_w + 6;
    geo_btn_y = 6;
    geo_btn_h = ch + 4;
    for (int i = 0; i < BTN_COUNT; i++) {
        int on = (i == 1 && view_mode == VIEW_HISTORY) ||
                 (i == 2 && view_mode == VIEW_STATUS) ||
                 (i == 5 && repo_dirty);
        draw_button(i, bx, 6, labels[i], on);
        bx += widths[i] + 6;
    }
    int y = 6 + ch + 10;
    char summary[512];
    summary[0] = '\0';
    if (repo_loaded) {
        append_str(summary, sizeof(summary), repo_name);
        append_str(summary, sizeof(summary), "  |  ");
        append_str(summary, sizeof(summary),
                   repo.head_ref[0] != '\0'
                       ? repo.head_ref
                       : "(detached HEAD)");
        if (repo.head_valid) {
            char ss[8];
            short_sha(repo.head_sha, ss);
            append_str(summary, sizeof(summary), " ");
            append_str(summary, sizeof(summary), ss);
        } else {
            append_str(summary, sizeof(summary),
                       L(" (no commits yet)",
                         " (コミットなし)"));
        }
        append_str(summary, sizeof(summary),
                   L("  |  refs ", "  |  参照 "));
        append_num(summary, sizeof(summary), repo.nrefs);
        if (repo_dirty) {
            append_str(summary, sizeof(summary),
                       L("  |  unsaved changes (S = save)",
                         "  |  未保存の変更 (S = 保存)"));
        }
        if (repo.index_conflicts > 0) {
            append_str(summary, sizeof(summary),
                       L("  |  index conflicts: ",
                         "  |  index 衝突: "));
            append_num(summary, sizeof(summary),
                       repo.index_conflicts);
        }
    } else {
        append_str(summary, sizeof(summary),
                   L("No repository open",
                     "リポジトリ未選択"));
    }
    append_str(summary, sizeof(summary),
               L("  |  zipped .git, limit 131072 B, "
                 "no remote",
                 "  |  .git ZIP 形式、上限 131072 B、"
                 "リモートなし"));
    draw_clipped(8, y, w - 16, summary, g_theme.text);
    y += ch + 4;
    int status_h = 2 * ch + 14;
    int main_h = h - status_h - y - 6;
    if (main_h < 4 * ch) {
        main_h = 4 * ch;
    }
    int list_w = REF_LIST_W;
    if (list_w > w / 3) {
        list_w = w / 3;
    }
    draw_ref_list(8, y, list_w, main_h);
    int main_x = 8 + list_w + 8;
    int main_w = w - main_x - 8;
    if (view_mode == VIEW_COMMIT) {
        draw_commit(main_x, y, main_w, main_h);
    } else if (view_mode == VIEW_DIFF) {
        draw_diff(main_x, y, main_w, main_h);
    } else if (view_mode == VIEW_STATUS) {
        draw_status(main_x, y, main_w, main_h);
    } else {
        draw_history(main_x, y, main_w, main_h);
    }
    int sy = h - status_h;
    gui_fill(0, (uint32_t)sy, (uint32_t)w, (uint32_t)status_h,
             g_theme.card);
    draw_clipped(8, sy + 4, w - 16,
                 status[0] != '\0' ? status : "", g_theme.text);
    draw_clipped(
        8, sy + 4 + ch + 2, w - 16,
        L("Alt+O open, Alt+H history, Alt+S status, "
          "Alt+C commit, Alt+B branch, Alt+T tag, "
          "S save, Tab pane, Esc back",
          "Alt+O 開く、Alt+H 履歴、Alt+S 状態、"
          "Alt+C コミット、Alt+B ブランチ、Alt+T タグ、"
          "S 保存、Tab 欄切替、Esc 戻る"),
        g_theme.dim);
    if (picker_open) {
        draw_picker(w, h);
    }
    draw_overlay(w, h);
    draw_ime_panel(sy);
}

/* ---- 操作 ---- */

static void open_input(int mode) {
    if (!repo_loaded) {
        set_status("Open a repository first",
                   "先にリポジトリを開いてください");
        return;
    }
    input_mode = mode;
    input_field = 0;
    input_text[0] = '\0';
}

static void confirm_answer(int yes) {
    int mode = confirm_mode;
    confirm_mode = CONFIRM_NONE;
    if (!yes) {
        set_status("Cancelled", "取消しました");
        return;
    }
    if (mode == CONFIRM_SAVE) {
        save_repo();
    } else if (mode == CONFIRM_CHECKOUT) {
        for (int i = 0; i < nstatus; i++) {
            if (str_eq(status_list[i].path, pending_ref)) {
                if (checkout_one(&status_list[i], 1)) {
                    set_status("Checked out",
                               "チェックアウトしました");
                }
                break;
            }
        }
        reload_status();
    } else if (mode == CONFIRM_CHECKOUT_ALL) {
        checkout_all(1);
    } else if (mode == CONFIRM_DELETE_BRANCH) {
        if (git_delete_ref(&repo, pending_ref) == GIT_OK) {
            repo_dirty = 1;
            log_line2("gitclient: branch deleted ",
                      pending_ref);
            set_status("Branch deleted (unsaved ZIP: S)",
                       "ブランチを削除しました "
                       "(ZIP 未保存: S)");
            if (str_eq(view_ref, pending_ref)) {
                copy_str(view_ref, sizeof(view_ref),
                         repo.head_ref);
                reload_history();
            }
            ref_sel = 0;
        } else {
            set_status("Could not delete the branch",
                       "ブランチを削除できませんでした");
        }
    } else if (mode == CONFIRM_SWITCH) {
        switch_branch(pending_ref);
    }
}

static void view_selected_ref(void) {
    int ri = ref_order_at(ref_sel);
    if (ri < 0) {
        return;
    }
    copy_str(view_ref, sizeof(view_ref), repo.refs[ri].name);
    reload_history();
    view_mode = VIEW_HISTORY;
    log_line2("gitclient: view ", view_ref);
}

static void switch_selected_ref(void) {
    int ri = ref_order_at(ref_sel);
    if (ri < 0) {
        return;
    }
    const char *name = repo.refs[ri].name;
    if (!starts_with(name, "refs/heads/")) {
        set_status("Only branches can be switched to",
                   "切り替えられるのはブランチだけです");
        return;
    }
    if (str_eq(name, repo.head_ref)) {
        set_status("Already on this branch",
                   "既にこのブランチです");
        return;
    }
    copy_str(pending_ref, sizeof(pending_ref), name);
    confirm_mode = CONFIRM_SWITCH;
    confirm_text[0] = '\0';
    append_str(confirm_text, sizeof(confirm_text),
               L("Switch to ", "切り替えますか: "));
    append_str(confirm_text, sizeof(confirm_text), name + 11);
    append_str(confirm_text, sizeof(confirm_text),
               L("? Worktree files are rewritten.",
                 " 作業ツリーを書き換えます。"));
}

static void delete_selected_ref(void) {
    int ri = ref_order_at(ref_sel);
    if (ri < 0) {
        return;
    }
    const char *name = repo.refs[ri].name;
    if (!starts_with(name, "refs/heads/")) {
        set_status("Only branches can be deleted here",
                   "削除できるのはブランチだけです");
        return;
    }
    if (str_eq(name, repo.head_ref)) {
        set_status("Cannot delete the current branch",
                   "現在のブランチは削除できません");
        return;
    }
    copy_str(pending_ref, sizeof(pending_ref), name);
    confirm_mode = CONFIRM_DELETE_BRANCH;
    confirm_text[0] = '\0';
    append_str(confirm_text, sizeof(confirm_text),
               L("Delete branch ", "ブランチを削除しますか: "));
    append_str(confirm_text, sizeof(confirm_text), name + 11);
    append_str(confirm_text, sizeof(confirm_text), "?");
}

static void request_save(void) {
    if (!repo_loaded) {
        return;
    }
    if (!repo_dirty) {
        set_status("No unsaved changes",
                   "未保存の変更はありません");
        return;
    }
    confirm_mode = CONFIRM_SAVE;
    confirm_text[0] = '\0';
    append_str(confirm_text, sizeof(confirm_text),
               L("Save over ", "上書き保存しますか: "));
    append_str(confirm_text, sizeof(confirm_text), repo_name);
    append_str(confirm_text, sizeof(confirm_text), "?");
}

static int input_backspace(void) {
    char *t = input_target();
    size_t n = g_strlen(t);
    if (n == 0) {
        return 0;
    }
    t[u8_prev(t, (int)n)] = '\0';
    return 1;
}

static void paste_into_input(void) {
    if (gui_textclip_get(clip_buf, sizeof(clip_buf)) != 0) {
        return;
    }
    clip_buf[sizeof(clip_buf) - 1] = '\0';
    for (size_t i = 0; clip_buf[i] != '\0'; i++) {
        if (clip_buf[i] == '\n' || clip_buf[i] == '\r') {
            clip_buf[i] = ' ';
        }
    }
    if (picker_open) {
        append_str(pick_filter, sizeof(pick_filter), clip_buf);
        pick_sel = 0;
        pick_scroll = 0;
    } else if (input_mode != INPUT_NONE) {
        append_str(input_target(), input_target_cap(),
                   clip_buf);
    }
}

static void handle_key(int c) {
    if (confirm_mode != CONFIRM_NONE) {
        if (c == 'y' || c == 'Y') {
            confirm_answer(1);
        } else if (c == 'n' || c == 'N' || c == 0x1B) {
            confirm_answer(0);
        }
        return;
    }
    if (picker_open) {
        if (c == 0x1B) {
            picker_open = 0;
            filter_editing = 0;
            set_status("Cancelled", "取消しました");
            return;
        }
        if (filter_editing) {
            if (c == '\n' || c == '\r') {
                filter_editing = 0;
                return;
            }
            if (c == K_CTRL_V) {
                paste_into_input();
                return;
            }
            if (ime_try_feed(c)) {
                return;
            }
            if (c == '\b' || c == 0x7F) {
                size_t n = g_strlen(pick_filter);
                if (n > 0) {
                    pick_filter[u8_prev(pick_filter, (int)n)] =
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
        if (c == KEY_UP) {
            if (pick_sel > 0) {
                pick_sel--;
            }
        } else if (c == KEY_DOWN) {
            if (pick_sel + 1 < total) {
                pick_sel++;
            }
        } else if (c == KEY_PGUP) {
            pick_sel -= geo_pick_vis;
            if (pick_sel < 0) {
                pick_sel = 0;
            }
        } else if (c == KEY_PGDN) {
            pick_sel += geo_pick_vis;
            if (pick_sel >= total) {
                pick_sel = total > 0 ? total - 1 : 0;
            }
        } else if (c == K_HOME) {
            pick_sel = 0;
        } else if (c == K_END) {
            pick_sel = total > 0 ? total - 1 : 0;
        } else if (c == '\n' || c == '\r') {
            pick_selected();
        } else if (c == 'f' || c == 'F') {
            filter_editing = 1;
        } else if (c == 'r' || c == 'R') {
            refresh_files();
        }
        return;
    }
    if (input_mode != INPUT_NONE) {
        if (c == 0x1B) {
            input_mode = INPUT_NONE;
            set_status("Cancelled", "取消しました");
            return;
        }
        if (c == '\t' || c == K_SHIFT_TAB) {
            if (input_mode == INPUT_COMMIT) {
                input_field = (input_field +
                               (c == '\t' ? 1 : 2)) % 3;
            }
            return;
        }
        if (c == '\n' || c == '\r') {
            int mode = input_mode;
            input_mode = INPUT_NONE;
            if (mode == INPUT_COMMIT) {
                do_commit(input_text);
            } else {
                create_ref(input_text, mode == INPUT_TAG);
            }
            return;
        }
        if (c == K_CTRL_V) {
            paste_into_input();
            return;
        }
        if (ime_try_feed(c)) {
            return;
        }
        if (c == '\b' || c == 0x7F) {
            input_backspace();
            return;
        }
        if (c >= 32 && c <= 126) {
            char s[2] = {(char)c, '\0'};
            append_str(input_target(), input_target_cap(), s);
        }
        return;
    }
    /* Alt ショートカット (0xD2 + 文字)。 */
    if (c >= 0xD2 && c < 0xD2 + 26) {
        int letter = c - 0xD2 + 'a';
        if (letter == 'o') {
            open_picker(0);
        } else if (letter == 'h') {
            view_mode = VIEW_HISTORY;
            focus_pane = FOCUS_MAIN;
        } else if (letter == 's') {
            if (repo_loaded) {
                reload_status();
                view_mode = VIEW_STATUS;
                focus_pane = FOCUS_MAIN;
            }
        } else if (letter == 'c') {
            open_input(INPUT_COMMIT);
        } else if (letter == 'b') {
            open_input(INPUT_BRANCH);
        } else if (letter == 't') {
            open_input(INPUT_TAG);
        }
        return;
    }
    if (c == 0x1B) {
        if (view_mode == VIEW_DIFF) {
            view_mode = VIEW_COMMIT;
        } else if (view_mode == VIEW_COMMIT) {
            view_mode = VIEW_HISTORY;
        } else if (view_mode == VIEW_STATUS) {
            view_mode = VIEW_HISTORY;
        }
        return;
    }
    if (c == '\t' || c == K_SHIFT_TAB) {
        focus_pane = focus_pane == FOCUS_REFS ? FOCUS_MAIN
                                              : FOCUS_REFS;
        return;
    }
    if (c == 'S') {
        request_save();
        return;
    }
    if (focus_pane == FOCUS_REFS) {
        if (c == KEY_UP) {
            if (ref_sel > 0) {
                ref_sel--;
            }
        } else if (c == KEY_DOWN) {
            if (ref_sel + 1 < repo.nrefs) {
                ref_sel++;
            }
        } else if (c == '\n' || c == '\r') {
            view_selected_ref();
        } else if (c == 'c' || c == 'C') {
            switch_selected_ref();
        } else if (c == 'd' || c == 'D') {
            delete_selected_ref();
        } else if (c == 'b' || c == 'B') {
            open_input(INPUT_BRANCH);
        } else if (c == 't' || c == 'T') {
            open_input(INPUT_TAG);
        }
        return;
    }
    if (view_mode == VIEW_HISTORY) {
        if (c == KEY_UP) {
            if (hist_sel > 0) {
                hist_sel--;
            }
        } else if (c == KEY_DOWN) {
            if (hist_sel + 1 < nhist) {
                hist_sel++;
            }
        } else if (c == KEY_PGUP) {
            hist_sel -= geo_main_vis;
            if (hist_sel < 0) {
                hist_sel = 0;
            }
        } else if (c == KEY_PGDN) {
            hist_sel += geo_main_vis;
            if (hist_sel >= nhist) {
                hist_sel = nhist > 0 ? nhist - 1 : 0;
            }
        } else if (c == K_HOME) {
            hist_sel = 0;
        } else if (c == K_END) {
            hist_sel = nhist > 0 ? nhist - 1 : 0;
        } else if ((c == '\n' || c == '\r') && nhist > 0) {
            load_commit_detail(history[hist_sel].sha);
            view_mode = VIEW_COMMIT;
        } else if (c == K_CTRL_C && nhist > 0) {
            char hex[41];
            git_sha_hex(history[hist_sel].sha, hex);
            (void)gui_textclip_set(hex, 40, 0);
            set_status("Copied the commit id",
                       "コミット ID をコピーしました");
        }
    } else if (view_mode == VIEW_COMMIT) {
        if (c == KEY_UP) {
            if (changed_sel > 0) {
                changed_sel--;
            }
        } else if (c == KEY_DOWN) {
            if (changed_sel + 1 < nchanged) {
                changed_sel++;
            }
        } else if ((c == '\n' || c == '\r') && nchanged > 0) {
            load_diff(&changed[changed_sel]);
            view_mode = VIEW_DIFF;
        }
    } else if (view_mode == VIEW_DIFF) {
        if (c == KEY_UP) {
            if (diff_scroll > 0) {
                diff_scroll--;
            }
        } else if (c == KEY_DOWN) {
            diff_scroll++;
        } else if (c == KEY_PGUP) {
            diff_scroll -= geo_main_vis;
            if (diff_scroll < 0) {
                diff_scroll = 0;
            }
        } else if (c == KEY_PGDN) {
            diff_scroll += geo_main_vis;
        } else if (c == K_HOME) {
            diff_scroll = 0;
        } else if (c == K_END) {
            diff_scroll = diff.op_count;
        }
    } else if (view_mode == VIEW_STATUS) {
        if (c == KEY_UP) {
            if (status_sel > 0) {
                status_sel--;
            }
        } else if (c == KEY_DOWN) {
            if (status_sel + 1 < nstatus) {
                status_sel++;
            }
        } else if (c == KEY_PGUP) {
            status_sel -= geo_main_vis;
            if (status_sel < 0) {
                status_sel = 0;
            }
        } else if (c == KEY_PGDN) {
            status_sel += geo_main_vis;
            if (status_sel >= nstatus) {
                status_sel = nstatus > 0 ? nstatus - 1 : 0;
            }
        } else if (c == ' ') {
            stage_selected();
        } else if (c == 'c') {
            if (status_sel < nstatus &&
                checkout_one(&status_list[status_sel], 0)) {
                set_status("Checked out",
                           "チェックアウトしました");
                reload_status();
            }
        } else if (c == 'C') {
            confirm_mode = CONFIRM_CHECKOUT_ALL;
            copy_str(confirm_text, sizeof(confirm_text),
                     L("Check out all files (overwrites "
                       "worktree files)?",
                       "全ファイルをチェックアウトします"
                       "か (作業ツリーを上書き)"));
        } else if (c == 'a' || c == 'A') {
            open_picker(1);
        } else if (c == 'r' || c == 'R') {
            reload_status();
        }
    }
}

static void handle_click(int mx, int my) {
    int ch = (int)g_theme.cell_h;
    int row_h = ch + 6;
    if (confirm_mode != CONFIRM_NONE ||
        input_mode != INPUT_NONE) {
        return;
    }
    if (ime_panel_rows > 0 && mx >= ime_panel_x &&
        mx < ime_panel_x + ime_panel_w && my >= ime_panel_y &&
        my < ime_panel_y + ime_panel_rows * ch + 8) {
        int row = (my - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < (int)ime.cand_count) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.c = row - 1;
            if (gui_ime(&ime) == 0 &&
                ime.commit[0] != '\0' && ime_wanted()) {
                ime_commit_text(ime.commit);
            }
        }
        return;
    }
    if (picker_open) {
        if (mx >= geo_pick_x && mx < geo_pick_x + geo_pick_w &&
            my >= geo_pick_row_y &&
            my < geo_pick_row_y + geo_pick_vis * row_h) {
            int k = pick_scroll +
                    (my - geo_pick_row_y) / row_h;
            if (k < pick_visible_count()) {
                if (k == pick_sel) {
                    pick_selected();
                } else {
                    pick_sel = k;
                }
            }
        }
        return;
    }
    if (my >= geo_btn_y && my < geo_btn_y + geo_btn_h) {
        for (int i = 0; i < BTN_COUNT; i++) {
            if (mx >= geo_btn_x[i] &&
                mx < geo_btn_x[i] + geo_btn_w[i]) {
                if (i == 0) {
                    open_picker(0);
                } else if (i == 1) {
                    view_mode = VIEW_HISTORY;
                    focus_pane = FOCUS_MAIN;
                } else if (i == 2) {
                    if (repo_loaded) {
                        reload_status();
                        view_mode = VIEW_STATUS;
                        focus_pane = FOCUS_MAIN;
                    }
                } else if (i == 3) {
                    open_input(INPUT_COMMIT);
                } else if (i == 4) {
                    open_input(INPUT_BRANCH);
                } else if (i == 5) {
                    request_save();
                }
                return;
            }
        }
    }
    if (mx >= geo_list_x && mx < geo_list_x + geo_list_w &&
        my >= geo_list_y && my < geo_list_y + geo_list_h) {
        focus_pane = FOCUS_REFS;
        if (my >= geo_list_row_y &&
            my < geo_list_row_y + geo_list_vis * row_h) {
            int k = (my - geo_list_row_y) / row_h;
            /* スクロール位置は描画側の静的変数に依存する
             * ため、表示範囲内の相対位置をそのまま使う
             * (選択が範囲内に収まるよう描画で調整済み)。 */
            if (k < repo.nrefs) {
                if (k == ref_sel) {
                    view_selected_ref();
                } else {
                    ref_sel = k;
                }
            }
        }
        return;
    }
    if (mx >= geo_main_x && mx < geo_main_x + geo_main_w &&
        my >= geo_main_y && my < geo_main_y + geo_main_h) {
        focus_pane = FOCUS_MAIN;
        if (my >= geo_main_row_y) {
            int k = (my - geo_main_row_y) / row_h;
            if (view_mode == VIEW_HISTORY) {
                int idx = hist_scroll + k;
                if (idx < nhist) {
                    if (idx == hist_sel) {
                        load_commit_detail(
                            history[idx].sha);
                        view_mode = VIEW_COMMIT;
                    } else {
                        hist_sel = idx;
                    }
                }
            } else if (view_mode == VIEW_COMMIT) {
                int idx = changed_scroll + k;
                if (idx < nchanged) {
                    if (idx == changed_sel) {
                        load_diff(&changed[idx]);
                        view_mode = VIEW_DIFF;
                    } else {
                        changed_sel = idx;
                    }
                }
            } else if (view_mode == VIEW_STATUS) {
                int idx = status_scroll + k;
                if (idx < nstatus) {
                    status_sel = idx;
                }
            }
        }
    }
}

void app_main(void) {
    gui_log("gitclient: isolated app started");
    gui_theme_refresh();
    status[0] = '\0';
    view_mode = VIEW_HISTORY;
    focus_pane = FOCUS_MAIN;
    open_named_file("sample-repo.zip", 1);
    draw();
    for (;;) {
        gui_event ev;
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("gitclient: faulting now (on purpose)");
            volatile uint8_t *bad =
                (volatile uint8_t *)0x0000DEAD00000000ULL;
            *bad = 1;
        } else if (ev.type == GUI_EV_KEY) {
            handle_key((int)ev.code);
        } else if (ev.type == GUI_EV_CLICK) {
            handle_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
