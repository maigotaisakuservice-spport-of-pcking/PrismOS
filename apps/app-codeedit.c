/* PrismOS — コードエディター (分離ゲスト)
 *
 * 110 本プログラム第 21 弾。純ロジック型の分離ゲストで、
 * 新規 GUI syscall は使わず、既存のファイル読み書き
 * (GUI_FILES の READ_RAW / GUI_FILE_WRITE)、IME
 * (GUI_IME、F9)、クリップボード (GUI_TEXTCLIP) だけを
 * 使う。保存はシェル側でディスクへ同期されるため、
 * 再起動後も内容が残る。
 *
 * 既存のテキストエディタ (apps/app-editor.c) との住み
 * 分け: あちらは単一ファイルの平文編集 (末尾へ入力して
 * いく簡易型) で、こちらはソースコード向けに複数タブ、
 * 行番号、拡張子によるシンタックスハイライト (行を跨ぐ
 * ブロックコメント・複数行文字列も状態を保って色分け)、
 * 括弧対応表示、インデント保持、検索・置換、選択と
 * コピー/貼り付けを持つ。平文メモはテキストエディタ、
 * コードは本アプリ、という分担。
 *
 * 上限 (画面にも表示し、超過時は理由を出して拒否する。
 * 黙って切り捨てない): 1 ファイル 32KB、2000 行、
 * 同時 6 タブ、新規ファイル名 31 文字まで。保護ファイル
 * (アカウント・設定・許可リスト・監査ログ・鍵など) は
 * 一覧に「保護」と明示して開けず、保存先にもできない
 * (ゲストのファイル syscall 側でも拒否される。ここでの
 * 判定は UI 表示用で、最終判定はシェル側)。
 * 改行は LF に正規化して開き、保存も LF で書く。
 * 取り消しはあるが、やり直しは無い (Ctrl+Y はアプリ
 * 起動キーに割り当て済みのため)。
 */
#include "guilib.h"

#define MAX_TABS 6
#define FILE_CAP 32768
#define MAX_LINES 2000
#define MAX_ENT 256
#define NAME_CAP 64
#define FIND_CAP 96
#define UNDO_DEPTH 6

/* デスクトップの特殊コード (desktop.c / keyboard.h と
 * 同じ値)。起動キーに割り当て済みの Ctrl+英字は
 * デスクトップ側で先に取られて届かないため、保存は
 * 既存エディタと同じ F6、貼り付け Ctrl+V は
 * デスクトップ側で本アプリ宛てに転送してもらう。 */
#define K_CTRL_C 0xB2
#define K_CTRL_F 0xB5
#define K_CTRL_G 0xB6
#define K_CTRL_H 0xB7
#define K_CTRL_V 0xA2
#define K_CTRL_W 0xC6
#define K_CTRL_Z 0xC9
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
#define K_SHIFT_UP 0x99
#define K_SHIFT_DOWN 0x9A
#define K_SHIFT_RIGHT 0x9B
#define K_SHIFT_LEFT 0x9C
#define K_SHIFT_HOME 0x9D
#define K_SHIFT_END 0x9E
#define K_ALT_A 0xD2
#define K_ALT_1 0xED /* Alt+数字: 0xEC + 数字 */

enum {
    MODE_PICK = 0,
    MODE_EDIT,
};

enum {
    INPUT_NONE = 0,
    INPUT_FIND,
    INPUT_REPLACE_FIND,
    INPUT_REPLACE_WITH,
    INPUT_NEW_NAME,
    INPUT_FILTER,
    INPUT_CLOSE_CONFIRM,
};

enum {
    LANG_TEXT = 0,
    LANG_C,
    LANG_SH,
    LANG_PY,
    LANG_JS,
    LANG_JSON,
    LANG_MD,
    LANG_XML,
    LANG_CSS,
    LANG_CONFIG,
};

/* ハイライトの分類 (cls[] の値)。 */
enum {
    CLS_PLAIN = 0,
    CLS_KEYWORD,
    CLS_STRING,
    CLS_COMMENT,
    CLS_NUMBER,
    CLS_TYPE, /* 型・組み込み・キー・タグなど */
};

typedef struct {
    int used;
    int gen; /* 使い回し検出用 (取り消し履歴の無効化) */
    char name[NAME_CAP];
    int lang;
    int len;
    int cursor; /* バイト位置 */
    int anchor; /* 選択の起点 (cursor と同じなら選択なし) */
    int goal_col;
    int scroll_line;
    int hscroll; /* 横スクロール (px) */
    int dirty;
    char buf[FILE_CAP + 1];
} tab_t;

static tab_t tabs[MAX_TABS];
static int tab_count;
static int tab_cur = -1;
static int mode = MODE_PICK;

static char ent_name[MAX_ENT][NAME_CAP];
static uint32_t ent_size[MAX_ENT];
static int ent_count;
static int pick_sel;
static int pick_scroll;
static char pick_filter[FIND_CAP];

static int input_kind = INPUT_NONE;
static char input_buf[FIND_CAP];
static char find_text[FIND_CAP];
static char replace_text[FIND_CAP];
static int close_tab_idx = -1;

static char status[224];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* 取り消し: アクティブタブのスナップショット列。 */
typedef struct {
    int slot;
    int gen;
    int len;
    int cursor;
    char buf[FILE_CAP + 1];
} undo_t;
static undo_t undo_stack[UNDO_DEPTH];
static int undo_count;
static int undo_group;
static int undo_run;

/* ハイライト分類と置換作業用 (アクティブタブ分)。 */
static uint8_t cls[FILE_CAP + 1];
static char repl_buf[FILE_CAP + 1];

/* 描画時に記録する配置 (クリック判定用)。 */
static int tab_x[MAX_TABS];
static int tab_w[MAX_TABS];
static int tabs_y;
static int code_top;
static int code_bottom;
static int row_h_px;
static int vis_rows;
static int pick_y0;
static int pick_row_h;
static int pick_vis;
#define BTN_N 4
static int btn_x[BTN_N];
static int btn_w[BTN_N];
static int btn_n;
static int btn_y;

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

static int str_eq_ci(const char *a, const char *b) {
    size_t i = 0;
    for (;;) {
        char x = a[i];
        char y = b[i];
        if (x >= 'A' && x <= 'Z') {
            x = (char)(x - 'A' + 'a');
        }
        if (y >= 'A' && y <= 'Z') {
            y = (char)(y - 'A' + 'a');
        }
        if (x != y) {
            return 0;
        }
        if (x == '\0') {
            return 1;
        }
        i++;
    }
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

static void log_name(const char *prefix, const char *name) {
    char buf[160];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), prefix);
    append_str(buf, sizeof(buf), name);
    gui_log(buf);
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

/* ---- ファイル名・言語・保護判定 ---- */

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

static const char *ext_of(const char *name) {
    const char *dot = NULL;
    for (size_t i = 0; name[i] != '\0'; i++) {
        if (name[i] == '/') {
            dot = NULL;
        } else if (name[i] == '.') {
            dot = name + i;
        }
    }
    return dot;
}

static int lang_of(const char *name) {
    const char *base = name;
    for (size_t i = 0; name[i] != '\0'; i++) {
        if (name[i] == '/') {
            base = name + i + 1;
        }
    }
    if (str_eq(base, "Makefile") || str_eq(base, "makefile")) {
        return LANG_SH;
    }
    const char *ext = ext_of(name);
    if (ext == NULL) {
        return LANG_TEXT;
    }
    ext++;
    if (str_eq_ci(ext, "c") || str_eq_ci(ext, "h") ||
        str_eq_ci(ext, "cc") || str_eq_ci(ext, "cpp") ||
        str_eq_ci(ext, "cxx") || str_eq_ci(ext, "hpp") ||
        str_eq_ci(ext, "rs") || str_eq_ci(ext, "go") ||
        str_eq_ci(ext, "java") || str_eq_ci(ext, "php")) {
        return LANG_C;
    }
    if (str_eq_ci(ext, "sh") || str_eq_ci(ext, "bash")) {
        return LANG_SH;
    }
    if (str_eq_ci(ext, "py") || str_eq_ci(ext, "rb") ||
        str_eq_ci(ext, "pl")) {
        return LANG_PY;
    }
    if (str_eq_ci(ext, "js") || str_eq_ci(ext, "ts") ||
        str_eq_ci(ext, "mjs")) {
        return LANG_JS;
    }
    if (str_eq_ci(ext, "json")) {
        return LANG_JSON;
    }
    if (str_eq_ci(ext, "md") || str_eq_ci(ext, "markdown")) {
        return LANG_MD;
    }
    if (str_eq_ci(ext, "html") || str_eq_ci(ext, "htm") ||
        str_eq_ci(ext, "xml") || str_eq_ci(ext, "svg") ||
        str_eq_ci(ext, "plist")) {
        return LANG_XML;
    }
    if (str_eq_ci(ext, "css")) {
        return LANG_CSS;
    }
    if (str_eq_ci(ext, "toml") || str_eq_ci(ext, "ini") ||
        str_eq_ci(ext, "cfg") || str_eq_ci(ext, "conf") ||
        str_eq_ci(ext, "yaml") || str_eq_ci(ext, "yml")) {
        return LANG_CONFIG;
    }
    return LANG_TEXT;
}

static const char *lang_name(int lang) {
    switch (lang) {
    case LANG_C: return "C";
    case LANG_SH: return "Shell";
    case LANG_PY: return "Python";
    case LANG_JS: return "JavaScript";
    case LANG_JSON: return "JSON";
    case LANG_MD: return "Markdown";
    case LANG_XML: return "XML/HTML";
    case LANG_CSS: return "CSS";
    case LANG_CONFIG: return "Config";
    default: return "Text";
    }
}

/* 一覧に出すファイルか (テキスト系の拡張子、拡張子
 * なし、保護ファイルは明示のため常に出す)。 */
static int pickable(const char *name) {
    if (name_protected(name)) {
        return 1;
    }
    const char *ext = ext_of(name);
    if (ext == NULL) {
        return 1;
    }
    ext++;
    static const char *const exts[] = {
        "c", "h", "cc", "cpp", "cxx", "hpp", "rs", "go",
        "java", "php", "sh", "bash", "py", "rb", "pl",
        "js", "ts", "mjs", "json", "md", "markdown",
        "html", "htm", "xml", "svg", "plist", "css",
        "toml", "ini", "cfg", "conf", "yaml", "yml",
        "txt", "log", "csv",
    };
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]);
         i++) {
        if (str_eq_ci(ext, exts[i])) {
            return 1;
        }
    }
    return 0;
}

/* ---- シンタックスハイライト ----
 * 本文全体を走査して cls[] に分類を入れる。ブロック
 * コメントや複数行文字列の状態は行を跨いで保つため、
 * 描画はこの分類を色に変えるだけになる。 */

static int word_in(const char *list, const char *w, int wlen) {
    int i = 0;
    while (list[i] != '\0') {
        int j = 0;
        while (list[i + j] != '\0' && list[i + j] != ' ') {
            j++;
        }
        if (j == wlen) {
            int k = 0;
            while (k < wlen && list[i + k] == w[k]) {
                k++;
            }
            if (k == wlen) {
                return 1;
            }
        }
        i += j;
        while (list[i] == ' ') {
            i++;
        }
    }
    return 0;
}

static const char *keywords_for(int lang) {
    switch (lang) {
    case LANG_C:
        return "if else for while do switch case default "
               "break continue return goto sizeof struct "
               "union enum typedef static extern const "
               "volatile inline restrict register auto "
               "fn let mut impl trait pub match use mod "
               "package import func var type interface "
               "defer select chan class public private "
               "protected virtual override new delete "
               "this self super extends implements final "
               "abstract throws try catch finally throw "
               "namespace using template typename friend "
               "operator constexpr noexcept nullptr true "
               "false null nil echo function";
    case LANG_SH:
        return "if then else elif fi for while until do "
               "done case esac function select in time "
               "coproc return break continue exit local "
               "export readonly declare typeset set unset "
               "shift trap source";
    case LANG_PY:
        return "if elif else for while break continue "
               "return def class lambda pass with as "
               "import from try except finally raise "
               "yield global nonlocal assert del in is "
               "not and or True False None async await "
               "print end begin rescue ensure module "
               "require puts my sub use";
    case LANG_JS:
        return "if else for while do switch case default "
               "break continue return function var let "
               "const class extends new delete typeof "
               "instanceof in of try catch finally throw "
               "async await yield static get set import "
               "from export this super null undefined "
               "true false void";
    case LANG_JSON:
        return "true false null";
    case LANG_CSS:
        return "important media import font-face "
               "keyframes root hover focus active";
    default:
        return "";
    }
}

static const char *types_for(int lang) {
    switch (lang) {
    case LANG_C:
        return "void char short int long float double "
               "signed unsigned bool size_t ssize_t "
               "uint8_t uint16_t uint32_t uint64_t "
               "int8_t int16_t int32_t int64_t uintptr_t "
               "intptr_t FILE string str bool byte rune "
               "error i8 i16 i32 i64 u8 u16 u32 u64 "
               "usize isize f32 f64 boolean var val";
    case LANG_PY:
        return "print len range str int float bool list "
               "dict set tuple type open input sum min "
               "max abs enumerate zip map filter sorted "
               "repr isinstance append self cls";
    case LANG_SH:
        return "echo printf cd pwd ls cp mv rm mkdir "
               "rmdir cat grep sed awk find test true "
               "false read eval exec command builtin";
    case LANG_JS:
        return "console Math JSON Object Array String "
               "Number Boolean Promise Symbol Error "
               "parseInt parseFloat isNaN require module "
               "exports process window document";
    default:
        return "";
    }
}

static int is_ident_start(uint8_t c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           c == '_' || c == '$' || c >= 0x80;
}

static int is_ident_char(uint8_t c) {
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

static void mark(int from, int to, uint8_t cl) {
    for (int i = from; i < to; i++) {
        cls[i] = cl;
    }
}

/* 文字列リテラルを走査し、終端の次を返す。quote は
 * 引用符、triple は 3 連引用符 (Python)、escape は
 * バックスラッシュ逃避の有無、multi は行跨ぎ可否。 */
static int scan_string(const char *b, int len, int i,
                       char quote, int triple, int escape,
                       int multi) {
    int start = i;
    if (triple) {
        i += 3;
        while (i < len) {
            if (b[i] == '\\' && escape && i + 1 < len) {
                i += 2;
                continue;
            }
            if (b[i] == quote && i + 2 < len &&
                b[i + 1] == quote && b[i + 2] == quote) {
                i += 3;
                break;
            }
            i++;
        }
    } else {
        i++;
        while (i < len) {
            char c = b[i];
            if (c == '\\' && escape && i + 1 < len) {
                i += 2;
                continue;
            }
            if (c == quote) {
                i++;
                break;
            }
            if (c == '\n' && !multi) {
                break;
            }
            i++;
        }
    }
    mark(start, i, CLS_STRING);
    return i;
}

static void compute_classes(tab_t *t) {
    const char *b = t->buf;
    int len = t->len;
    int lang = t->lang;
    for (int i = 0; i < len; i++) {
        cls[i] = CLS_PLAIN;
    }
    cls[len] = CLS_PLAIN;
    if (lang == LANG_TEXT) {
        return;
    }
    const char *kws = keywords_for(lang);
    const char *tys = types_for(lang);
    int i = 0;
    int line_start = 1; /* 行頭の空白だけ見た状態 */
    int in_tag = 0;     /* XML: < ... > の中 */
    int tag_first = 0;  /* XML: タグ名の位置 */
    int md_fence = 0;   /* Markdown: コードフェンス内 */
    while (i < len) {
        char c = b[i];
        char c1 = i + 1 < len ? b[i + 1] : '\0';
        if (c == '\n') {
            line_start = 1;
            i++;
            continue;
        }
        /* Markdown のフェンスと見出し。 */
        if (lang == LANG_MD && line_start && c == '`' &&
            c1 == '`' && i + 2 < len && b[i + 2] == '`') {
            int j = i;
            while (j < len && b[j] != '\n') {
                j++;
            }
            mark(i, j, CLS_TYPE);
            md_fence = !md_fence;
            i = j;
            continue;
        }
        if (lang == LANG_MD && md_fence) {
            int j = i;
            while (j < len && b[j] != '\n') {
                j++;
            }
            mark(i, j, CLS_STRING);
            i = j;
            continue;
        }
        if (lang == LANG_MD && line_start && c == '#') {
            int j = i;
            while (j < len && b[j] != '\n') {
                j++;
            }
            mark(i, j, CLS_KEYWORD);
            i = j;
            continue;
        }
        /* コメント。 */
        if ((lang == LANG_C || lang == LANG_JS ||
             lang == LANG_CSS) &&
            c == '/' && c1 == '*') {
            int j = i + 2;
            while (j + 1 < len &&
                   !(b[j] == '*' && b[j + 1] == '/')) {
                j++;
            }
            j = j + 1 < len ? j + 2 : len;
            mark(i, j, CLS_COMMENT);
            i = j;
            line_start = 0;
            continue;
        }
        if ((lang == LANG_C || lang == LANG_JS) && c == '/' &&
            c1 == '/') {
            int j = i;
            while (j < len && b[j] != '\n') {
                j++;
            }
            mark(i, j, CLS_COMMENT);
            i = j;
            continue;
        }
        if (lang == LANG_XML && c == '<' && c1 == '!' &&
            i + 3 < len && b[i + 2] == '-' &&
            b[i + 3] == '-') {
            int j = i + 4;
            while (j + 2 < len &&
                   !(b[j] == '-' && b[j + 1] == '-' &&
                     b[j + 2] == '>')) {
                j++;
            }
            j = j + 2 < len ? j + 3 : len;
            mark(i, j, CLS_COMMENT);
            i = j;
            line_start = 0;
            continue;
        }
        if ((lang == LANG_SH || lang == LANG_PY ||
             lang == LANG_CONFIG) &&
            c == '#') {
            int j = i;
            while (j < len && b[j] != '\n') {
                j++;
            }
            mark(i, j, CLS_COMMENT);
            i = j;
            continue;
        }
        /* C 系のプリプロセッサ行。 */
        if (lang == LANG_C && line_start && c == '#') {
            int j = i;
            while (j < len && b[j] != '\n') {
                j++;
            }
            mark(i, j, CLS_TYPE);
            i = j;
            continue;
        }
        /* 設定ファイルのセクション行。 */
        if (lang == LANG_CONFIG && line_start && c == '[') {
            int j = i;
            while (j < len && b[j] != '\n') {
                j++;
            }
            mark(i, j, CLS_TYPE);
            i = j;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            continue;
        }
        int was_line_start = line_start;
        line_start = 0;
        /* 文字列。 */
        if (lang == LANG_PY &&
            (c == '"' || c == '\'') && c1 == c &&
            i + 2 < len && b[i + 2] == c) {
            i = scan_string(b, len, i, c, 1, 1, 1);
            continue;
        }
        if (c == '"' || c == '\'' ||
            (lang == LANG_JS && c == '`') ||
            (lang == LANG_MD && c == '`')) {
            if (lang == LANG_JSON && c != '"') {
                i++;
                continue;
            }
            int escape = !(lang == LANG_SH && c == '\'') &&
                         lang != LANG_MD;
            int multi = lang == LANG_JS && c == '`';
            int start = i;
            i = scan_string(b, len, i, c, 0, escape, multi);
            /* JSON のキーは色を変える。 */
            if (lang == LANG_JSON) {
                int j = i;
                while (j < len &&
                       (b[j] == ' ' || b[j] == '\t')) {
                    j++;
                }
                if (j < len && b[j] == ':') {
                    mark(start, i, CLS_TYPE);
                }
            }
            continue;
        }
        /* XML のタグ。 */
        if (lang == LANG_XML && c == '<') {
            in_tag = 1;
            tag_first = 1;
            cls[i] = CLS_KEYWORD;
            i++;
            if (i < len && (b[i] == '/' || b[i] == '!' ||
                            b[i] == '?')) {
                cls[i] = CLS_KEYWORD;
                i++;
            }
            continue;
        }
        if (lang == LANG_XML && c == '>') {
            cls[i] = CLS_KEYWORD;
            in_tag = 0;
            i++;
            continue;
        }
        /* 数値。 */
        if ((c >= '0' && c <= '9') ||
            (c == '.' && c1 >= '0' && c1 <= '9')) {
            int j = i;
            while (j < len) {
                char d = b[j];
                if ((d >= '0' && d <= '9') ||
                    (d >= 'a' && d <= 'z') ||
                    (d >= 'A' && d <= 'Z') || d == '.' ||
                    d == '_') {
                    j++;
                } else {
                    break;
                }
            }
            mark(i, j, CLS_NUMBER);
            i = j;
            continue;
        }
        /* 識別子・キーワード。 */
        if (is_ident_start((uint8_t)c) ||
            (lang == LANG_CSS && (c == '.' || c == '#') &&
             is_ident_start((uint8_t)c1))) {
            int j = i;
            if (lang == LANG_CSS && (c == '.' || c == '#')) {
                j++;
            }
            while (j < len && is_ident_char((uint8_t)b[j])) {
                j++;
            }
            int wlen = j - i;
            const char *w = b + i;
            if (lang == LANG_XML && in_tag) {
                mark(i, j, tag_first ? CLS_KEYWORD : CLS_TYPE);
                tag_first = 0;
            } else if (lang == LANG_CSS && (c == '.' ||
                                            c == '#')) {
                mark(i, j, CLS_KEYWORD);
            } else if (lang == LANG_CONFIG &&
                       was_line_start) {
                /* キー (後ろに = か : がある場合)。 */
                int k = j;
                while (k < len &&
                       (b[k] == ' ' || b[k] == '\t')) {
                    k++;
                }
                if (k < len && (b[k] == '=' || b[k] == ':')) {
                    mark(i, j, CLS_TYPE);
                }
            } else if (word_in(kws, w, wlen)) {
                mark(i, j, CLS_KEYWORD);
            } else if (word_in(tys, w, wlen)) {
                mark(i, j, CLS_TYPE);
            } else if (lang == LANG_CSS) {
                /* プロパティ名 (後ろが :)。 */
                int k = j;
                while (k < len &&
                       (b[k] == ' ' || b[k] == '\t')) {
                    k++;
                }
                if (k < len && b[k] == ':') {
                    mark(i, j, CLS_TYPE);
                }
            } else if ((lang == LANG_SH) && was_line_start) {
                mark(i, j, CLS_TYPE);
            }
            i = j;
            continue;
        }
        i++;
    }
}

/* ---- 行・カーソル ---- */

static tab_t *cur_tab(void) {
    if (tab_cur < 0 || tab_cur >= tab_count) {
        return NULL;
    }
    return &tabs[tab_cur];
}

static int line_count(tab_t *t) {
    int n = 1;
    for (int i = 0; i < t->len; i++) {
        if (t->buf[i] == '\n') {
            n++;
        }
    }
    return n;
}

static int count_newlines(const char *s, int len) {
    int n = 0;
    for (int i = 0; i < len; i++) {
        if (s[i] == '\n') {
            n++;
        }
    }
    return n;
}

static int line_start_of(tab_t *t, int pos) {
    int i = pos;
    while (i > 0 && t->buf[i - 1] != '\n') {
        i--;
    }
    return i;
}

static int line_end_of(tab_t *t, int pos) {
    int i = pos;
    while (i < t->len && t->buf[i] != '\n') {
        i++;
    }
    return i;
}

static int line_no_of(tab_t *t, int pos) {
    int n = 0;
    for (int i = 0; i < pos && i < t->len; i++) {
        if (t->buf[i] == '\n') {
            n++;
        }
    }
    return n;
}

static int nth_line_start(tab_t *t, int line) {
    int i = 0;
    int n = 0;
    while (n < line && i < t->len) {
        if (t->buf[i] == '\n') {
            n++;
        }
        i++;
    }
    return i;
}

/* 行頭からの視覚列 (タブは 4 列刻み、日本語等は
 * 2 列として数える)。 */
static int col_of(tab_t *t, int pos) {
    int ls = line_start_of(t, pos);
    int col = 0;
    int i = ls;
    while (i < pos) {
        if (t->buf[i] == '\t') {
            col += 4 - (col % 4);
            i++;
        } else {
            int step = u8_step(t->buf + i, t->len - i);
            col += step > 1 ? 2 : 1;
            i += step;
        }
    }
    return col;
}

static int pos_at_col(tab_t *t, int ls, int goal) {
    int le = line_end_of(t, ls);
    int col = 0;
    int i = ls;
    while (i < le && col < goal) {
        if (t->buf[i] == '\t') {
            col += 4 - (col % 4);
            i++;
        } else {
            int step = u8_step(t->buf + i, t->len - i);
            col += step > 1 ? 2 : 1;
            i += step;
        }
    }
    return i;
}

static void clamp_cursor(tab_t *t) {
    if (t->cursor < 0) {
        t->cursor = 0;
    }
    if (t->cursor > t->len) {
        t->cursor = t->len;
    }
    if (t->anchor < 0) {
        t->anchor = 0;
    }
    if (t->anchor > t->len) {
        t->anchor = t->len;
    }
}

static int sel_lo(tab_t *t) {
    return t->anchor < t->cursor ? t->anchor : t->cursor;
}

static int sel_hi(tab_t *t) {
    return t->anchor < t->cursor ? t->cursor : t->anchor;
}

/* ---- 取り消し ---- */

static void undo_push(tab_t *t, int group) {
    if (group == undo_group && undo_count > 0 &&
        undo_run < 24 &&
        undo_stack[undo_count - 1].slot == tab_cur &&
        undo_stack[undo_count - 1].gen == t->gen) {
        undo_run++;
        return;
    }
    if (undo_count == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) {
            undo_stack[i - 1] = undo_stack[i];
        }
        undo_count--;
    }
    undo_t *u = &undo_stack[undo_count++];
    u->slot = tab_cur;
    u->gen = t->gen;
    u->len = t->len;
    u->cursor = t->cursor;
    g_memcpy(u->buf, t->buf, (size_t)t->len + 1);
    undo_group = group;
    undo_run = 0;
}

static void undo_drop_slot(int slot) {
    int w = 0;
    for (int i = 0; i < undo_count; i++) {
        if (undo_stack[i].slot != slot) {
            if (w != i) {
                undo_stack[w] = undo_stack[i];
            }
            w++;
        }
    }
    undo_count = w;
    undo_group = 0;
}

static void undo_apply(void) {
    tab_t *t = cur_tab();
    if (t == NULL) {
        return;
    }
    while (undo_count > 0) {
        undo_t *u = &undo_stack[undo_count - 1];
        if (u->slot == tab_cur && u->gen == t->gen) {
            break;
        }
        undo_count--;
    }
    if (undo_count == 0) {
        set_status("Nothing to undo",
                   "取り消せる操作がありません");
        return;
    }
    undo_t *u = &undo_stack[--undo_count];
    t->len = u->len;
    g_memcpy(t->buf, u->buf, (size_t)u->len + 1);
    t->cursor = u->cursor;
    t->anchor = t->cursor;
    t->dirty = 1;
    undo_group = 0;
    clamp_cursor(t);
    gui_log("codeedit: undo");
    set_status("Undone", "取り消しました");
}

/* ---- 編集の基本操作 ---- */

static void refuse_limit(const char *en, const char *ja,
                         const char *logmsg) {
    set_status(en, ja);
    gui_log(logmsg);
}

/* 選択範囲を消す (取り消し記録は呼び出し側)。 */
static void delete_selection_raw(tab_t *t) {
    int lo = sel_lo(t);
    int hi = sel_hi(t);
    if (lo == hi) {
        return;
    }
    int n = hi - lo;
    for (int i = lo; i + n <= t->len; i++) {
        t->buf[i] = t->buf[i + n];
    }
    t->len -= n;
    t->cursor = lo;
    t->anchor = lo;
}

/* data をカーソル位置へ挿入する (選択があれば置換)。
 * 上限を超える場合は何もせず理由を出す。 */
static int insert_text(tab_t *t, const char *data, int dlen,
                       int group) {
    int seln = sel_hi(t) - sel_lo(t);
    if (t->len - seln + dlen > FILE_CAP) {
        refuse_limit("File size limit (32KB) reached; "
                     "nothing inserted",
                     "ファイル上限 (32KB) のため"
                     "挿入しませんでした",
                     "codeedit: insert refused (size)");
        return 0;
    }
    int lines = line_count(t) -
                count_newlines(t->buf + sel_lo(t), seln) +
                count_newlines(data, dlen);
    if (lines > MAX_LINES) {
        refuse_limit("Line limit (2000) reached; "
                     "nothing inserted",
                     "行数上限 (2000) のため"
                     "挿入しませんでした",
                     "codeedit: insert refused (lines)");
        return 0;
    }
    undo_push(t, group);
    delete_selection_raw(t);
    int pos = t->cursor;
    for (int i = t->len; i >= pos; i--) {
        t->buf[i + dlen] = t->buf[i];
    }
    g_memcpy(t->buf + pos, data, (size_t)dlen);
    t->len += dlen;
    t->cursor = pos + dlen;
    t->anchor = t->cursor;
    t->dirty = 1;
    t->goal_col = col_of(t, t->cursor);
    return 1;
}

static void delete_range(tab_t *t, int lo, int hi, int group) {
    if (lo >= hi) {
        return;
    }
    undo_push(t, group);
    int n = hi - lo;
    for (int i = lo; i + n <= t->len; i++) {
        t->buf[i] = t->buf[i + n];
    }
    t->len -= n;
    t->cursor = lo;
    t->anchor = lo;
    t->dirty = 1;
    t->goal_col = col_of(t, t->cursor);
}

/* 改行 + インデント保持。直前が開き括弧やコロン
 * (Python) なら 1 段深くする。 */
static void insert_newline(tab_t *t) {
    int ls = line_start_of(t, t->cursor);
    int indent_end = ls;
    while (indent_end < t->len &&
           (t->buf[indent_end] == ' ' ||
            t->buf[indent_end] == '\t')) {
        indent_end++;
    }
    if (indent_end > t->cursor) {
        indent_end = t->cursor;
    }
    char tmp[80];
    int n = 0;
    tmp[n++] = '\n';
    for (int i = ls; i < indent_end && n < 60; i++) {
        tmp[n++] = t->buf[i];
    }
    int p = t->cursor - 1;
    while (p >= ls && (t->buf[p] == ' ' || t->buf[p] == '\t')) {
        p--;
    }
    if (p >= ls) {
        char c = t->buf[p];
        if (c == '{' || c == '[' || c == '(' ||
            (t->lang == LANG_PY && c == ':')) {
            for (int i = 0; i < 4 && n < 64; i++) {
                tmp[n++] = ' ';
            }
        }
    }
    (void)insert_text(t, tmp, n, 3);
}

/* 閉じ括弧を打ったとき、行頭のインデントを 1 段戻す。 */
static void maybe_dedent(tab_t *t, char c) {
    if (c != '}' && c != ']' && c != ')') {
        return;
    }
    int ls = line_start_of(t, t->cursor);
    int spaces = 0;
    for (int i = ls; i < t->cursor; i++) {
        if (t->buf[i] != ' ') {
            return;
        }
        spaces++;
    }
    if (spaces >= 4) {
        /* insert_text の取り消し記録にまとめるため、
         * ここでは直接消して dirty だけ立てる。
         * 直後の insert_text が group 3 で記録するが、
         * 記録は削除後の状態になる点に注意: 先に
         * 記録してから消す。 */
        undo_push(t, 3);
        int lo = t->cursor - 4;
        for (int i = lo; i + 4 <= t->len; i++) {
            t->buf[i] = t->buf[i + 4];
        }
        t->len -= 4;
        t->cursor = lo;
        t->anchor = lo;
        t->dirty = 1;
        /* 直後の挿入 (group 3) はこの記録にまとまる。 */
    }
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
        if (!pickable(e.name)) {
            continue;
        }
        copy_str(ent_name[ent_count], NAME_CAP, e.name);
        ent_size[ent_count] = (uint32_t)e.size;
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
    char buf[64];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "codeedit: listed ");
    append_num(buf, sizeof(buf), ent_count);
    gui_log(buf);
}

static int tab_index_of(const char *name) {
    for (int i = 0; i < tab_count; i++) {
        if (str_eq(tabs[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static void switch_tab(int idx) {
    if (idx < 0 || idx >= tab_count) {
        return;
    }
    tab_cur = idx;
    mode = MODE_EDIT;
    undo_group = 0;
    char buf[160];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "codeedit: tab ");
    append_num(buf, sizeof(buf), idx + 1);
    append_str(buf, sizeof(buf), " ");
    append_str(buf, sizeof(buf), tabs[idx].name);
    gui_log(buf);
}

/* 新しいタブ枠を確保する。満杯なら -1。 */
static int alloc_tab(const char *name) {
    if (tab_count >= MAX_TABS) {
        refuse_limit("Tab limit (6) reached; close a tab "
                     "with Ctrl+W first",
                     "タブ上限 (6) です。Ctrl+W で"
                     "閉じてから開いてください",
                     "codeedit: tab limit refused");
        return -1;
    }
    int idx = tab_count++;
    tab_t *t = &tabs[idx];
    int gen = t->gen + 1;
    g_memset(t, 0, sizeof(*t));
    t->gen = gen;
    t->used = 1;
    copy_str(t->name, sizeof(t->name), name);
    t->lang = lang_of(name);
    t->buf[0] = '\0';
    return idx;
}

static void open_file(const char *name, uint32_t size) {
    if (name_protected(name)) {
        refuse_limit("Protected file: cannot open it here",
                     "保護ファイルは開けません",
                     "codeedit: protected file refused");
        return;
    }
    int existing = tab_index_of(name);
    if (existing >= 0) {
        switch_tab(existing);
        set_status("Already open; switched to its tab",
                   "開いているタブへ切り替えました");
        return;
    }
    if (size > FILE_CAP) {
        char buf[224];
        buf[0] = '\0';
        append_str(buf, sizeof(buf), name);
        append_str(buf, sizeof(buf),
                   L(" is over the 32KB limit (",
                     " は上限 32KB を超えています ("));
        append_num(buf, sizeof(buf), (int)(size / 1024));
        append_str(buf, sizeof(buf),
                   L("KB); not opened",
                     "KB)。開きませんでした"));
        copy_str(status, sizeof(status), buf);
        gui_log("codeedit: open refused (too large)");
        return;
    }
    int idx = alloc_tab(name);
    if (idx < 0) {
        return;
    }
    tab_t *t = &tabs[idx];
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)t->buf;
    io.cap = FILE_CAP;
    copy_str(io.name, sizeof(io.name), name);
    int rc = gui_files(&io);
    if (rc == -13) {
        tab_count--;
        refuse_limit("Protected file: cannot open it here",
                     "保護ファイルは開けません",
                     "codeedit: protected file refused");
        return;
    }
    if (rc != 0 || io.result != 0) {
        tab_count--;
        set_status("Could not read the file",
                   "ファイルを読み取れませんでした");
        gui_log("codeedit: read failed");
        return;
    }
    if (io.total > FILE_CAP) {
        tab_count--;
        set_status("File is over the 32KB limit; "
                   "not opened",
                   "上限 32KB を超えるため"
                   "開きませんでした");
        gui_log("codeedit: open refused (too large)");
        return;
    }
    t->len = (int)io.len;
    t->buf[t->len] = '\0';
    /* バイナリ (NUL 含む) は開かない。 */
    for (int i = 0; i < t->len; i++) {
        if (t->buf[i] == '\0') {
            tab_count--;
            set_status("Binary file; not opened",
                       "バイナリファイルのため"
                       "開きませんでした");
            gui_log("codeedit: open refused (binary)");
            return;
        }
    }
    /* CRLF / CR を LF へ正規化する。 */
    int converted = 0;
    int w = 0;
    for (int i = 0; i < t->len; i++) {
        char c = t->buf[i];
        if (c == '\r') {
            converted = 1;
            if (i + 1 < t->len && t->buf[i + 1] == '\n') {
                continue;
            }
            c = '\n';
        }
        t->buf[w++] = c;
    }
    t->len = w;
    t->buf[t->len] = '\0';
    if (line_count(t) > MAX_LINES) {
        tab_count--;
        set_status("File is over the 2000-line limit; "
                   "not opened",
                   "行数上限 (2000) を超えるため"
                   "開きませんでした");
        gui_log("codeedit: open refused (lines)");
        return;
    }
    t->cursor = 0;
    t->anchor = 0;
    t->dirty = 0;
    switch_tab(idx);
    char buf[192];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "codeedit: opened ");
    append_str(buf, sizeof(buf), name);
    append_str(buf, sizeof(buf), " bytes=");
    append_num(buf, sizeof(buf), t->len);
    append_str(buf, sizeof(buf), " lines=");
    append_num(buf, sizeof(buf), line_count(t));
    gui_log(buf);
    if (converted) {
        set_status("Opened (line endings converted to LF)",
                   "開きました (改行を LF に変換)");
    } else {
        set_status("Opened", "開きました");
    }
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

static void new_file(const char *name) {
    if (name_protected(name)) {
        refuse_limit("Protected file name: cannot use it",
                     "保護ファイル名は使えません",
                     "codeedit: protected file refused");
        return;
    }
    if (!name_valid_new(name)) {
        set_status("Invalid name (letters, digits, . - _ / "
                   "up to 31 chars)",
                   "使えない名前です (英数字と . - _ /、"
                   "31 文字まで)");
        gui_log("codeedit: invalid name refused");
        return;
    }
    int existing = tab_index_of(name);
    if (existing >= 0) {
        switch_tab(existing);
        return;
    }
    /* 既にあるファイルなら開く。一覧に出ない形式の
     * 既存ファイルを新規タブで上書きしないよう、
     * VFS 全件で存在を確認する。 */
    {
        gui_files_io io;
        g_memset(&io, 0, sizeof(io));
        io.op = GUI_FILES_GET_STATE;
        int count = gui_files(&io) == 0 ? (int)io.count : 0;
        if (count > MAX_ENT) {
            count = MAX_ENT;
        }
        for (int i = 0; i < count; i++) {
            gui_files_io e;
            g_memset(&e, 0, sizeof(e));
            e.op = GUI_FILES_GET_ENTRY;
            e.index = (uint32_t)i;
            if (gui_files(&e) != 0 || e.result != 0) {
                continue;
            }
            e.name[sizeof(e.name) - 1] = '\0';
            if (str_eq(e.name, name)) {
                if (pickable(name)) {
                    open_file(name, (uint32_t)e.size);
                } else {
                    set_status("That name already exists "
                               "and is not a text file",
                               "同名の非テキストファイルが"
                               "既にあります");
                    gui_log("codeedit: new refused "
                            "(exists)");
                }
                return;
            }
        }
    }
    int idx = alloc_tab(name);
    if (idx < 0) {
        return;
    }
    tabs[idx].dirty = 1; /* 未保存の新規 */
    switch_tab(idx);
    log_name("codeedit: new ", name);
    set_status("New file (F6 saves it)",
               "新規ファイル (F6 で保存)");
}

static void log_highlight_stats(tab_t *t) {
    compute_classes(t);
    int kw = 0;
    int str = 0;
    int com = 0;
    int num = 0;
    for (int i = 0; i < t->len; i++) {
        if (cls[i] == CLS_KEYWORD) {
            kw++;
        } else if (cls[i] == CLS_STRING) {
            str++;
        } else if (cls[i] == CLS_COMMENT) {
            com++;
        } else if (cls[i] == CLS_NUMBER) {
            num++;
        }
    }
    char buf[128];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "codeedit: highlight kw=");
    append_num(buf, sizeof(buf), kw);
    append_str(buf, sizeof(buf), " str=");
    append_num(buf, sizeof(buf), str);
    append_str(buf, sizeof(buf), " com=");
    append_num(buf, sizeof(buf), com);
    append_str(buf, sizeof(buf), " num=");
    append_num(buf, sizeof(buf), num);
    gui_log(buf);
}

static void save_tab(void) {
    tab_t *t = cur_tab();
    if (t == NULL) {
        return;
    }
    if (name_protected(t->name)) {
        refuse_limit("Protected file: cannot save to it",
                     "保護ファイルへは保存できません",
                     "codeedit: protected save refused");
        return;
    }
    if (g_strlen(t->name) > 31) {
        set_status("Name is over 31 chars; cannot save "
                   "under this name",
                   "名前が 31 文字を超えるため"
                   "この名前では保存できません");
        gui_log("codeedit: save refused (name)");
        return;
    }
    if (gui_file_write(t->name, t->buf, (size_t)t->len) != 0) {
        set_status("Save failed (name or size problem)",
                   "保存に失敗しました (名前か大きさ)");
        gui_log("codeedit: save failed");
        return;
    }
    t->dirty = 0;
    char buf[192];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "codeedit: saved ");
    append_str(buf, sizeof(buf), t->name);
    append_str(buf, sizeof(buf), " bytes=");
    append_num(buf, sizeof(buf), t->len);
    gui_log(buf);
    log_highlight_stats(t);
    status[0] = '\0';
    append_str(status, sizeof(status), L("Saved ", "保存しました: "));
    append_str(status, sizeof(status), t->name);
}

static void close_tab(int idx) {
    if (idx < 0 || idx >= tab_count) {
        return;
    }
    log_name("codeedit: closed ", tabs[idx].name);
    undo_drop_slot(idx);
    /* 後ろのタブを詰める。取り消し履歴の slot も直す。 */
    for (int i = idx; i + 1 < tab_count; i++) {
        tabs[i] = tabs[i + 1];
    }
    tab_count--;
    for (int i = 0; i < undo_count; i++) {
        if (undo_stack[i].slot > idx) {
            undo_stack[i].slot--;
        }
    }
    if (idx < tab_cur) {
        tab_cur--;
    }
    if (tab_count == 0) {
        tab_cur = -1;
        mode = MODE_PICK;
        refresh_files();
        set_status("Choose a file (Enter opens, n = new)",
                   "ファイルを選んでください "
                   "(Enter = 開く、n = 新規)");
        return;
    }
    if (tab_cur >= tab_count) {
        tab_cur = tab_count - 1;
    }
    mode = MODE_EDIT;
}

static void request_close_tab(int idx) {
    if (idx < 0 || idx >= tab_count) {
        return;
    }
    if (tabs[idx].dirty) {
        close_tab_idx = idx;
        input_kind = INPUT_CLOSE_CONFIRM;
        status[0] = '\0';
        append_str(status, sizeof(status), tabs[idx].name);
        append_str(status, sizeof(status),
                   L(" has unsaved changes. Close anyway? "
                     "(y/n)",
                     " は未保存です。閉じますか? (y/n)"));
        gui_log("codeedit: close confirmation");
        return;
    }
    close_tab(idx);
}

/* ---- 検索・置換 ---- */

static int find_from(tab_t *t, const char *needle, int from) {
    int nn = (int)g_strlen(needle);
    if (nn == 0 || nn > t->len) {
        return -1;
    }
    for (int i = from; i + nn <= t->len; i++) {
        int j = 0;
        while (j < nn && t->buf[i + j] == needle[j]) {
            j++;
        }
        if (j == nn) {
            return i;
        }
    }
    return -1;
}

static int count_matches(tab_t *t, const char *needle) {
    int nn = (int)g_strlen(needle);
    int n = 0;
    int i = 0;
    if (nn == 0) {
        return 0;
    }
    while ((i = find_from(t, needle, i)) >= 0) {
        n++;
        i += nn;
    }
    return n;
}

static void find_next(void) {
    tab_t *t = cur_tab();
    if (t == NULL || find_text[0] == '\0') {
        return;
    }
    /* 選択中が検索文字列そのものなら次へ、そうで
     * なければカーソル位置から探す。 */
    int from = sel_lo(t);
    int nn = (int)g_strlen(find_text);
    if (sel_hi(t) - sel_lo(t) == nn &&
        from + nn <= t->len) {
        int j = 0;
        while (j < nn && t->buf[from + j] == find_text[j]) {
            j++;
        }
        if (j == nn) {
            from++;
        }
    }
    int at = find_from(t, find_text, from);
    int wrapped = 0;
    if (at < 0) {
        at = find_from(t, find_text, 0);
        wrapped = 1;
    }
    if (at < 0) {
        set_status("Not found", "見つかりませんでした");
        gui_log("codeedit: find not found");
        return;
    }
    t->anchor = at;
    t->cursor = at + (int)g_strlen(find_text);
    t->goal_col = col_of(t, t->cursor);
    int line = line_no_of(t, at) + 1;
    char buf[96];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "codeedit: find line ");
    append_num(buf, sizeof(buf), line);
    append_str(buf, sizeof(buf), " of ");
    append_num(buf, sizeof(buf), count_matches(t, find_text));
    gui_log(buf);
    status[0] = '\0';
    append_str(status, sizeof(status),
               wrapped ? L("Found at line ", "見つかりました (行 ")
                       : L("Found at line ", "見つかりました (行 "));
    append_num(status, sizeof(status), line);
    append_str(status, sizeof(status), L(" (", ") (全 "));
    append_num(status, sizeof(status),
               count_matches(t, find_text));
    append_str(status, sizeof(status),
               L(" matches, Enter = next, Ctrl+G = done)",
                 " 件、Enter = 次、Ctrl+G = 終了)"));
}

static void replace_all(void) {
    tab_t *t = cur_tab();
    if (t == NULL || find_text[0] == '\0') {
        return;
    }
    int nn = (int)g_strlen(find_text);
    int rn = (int)g_strlen(replace_text);
    int matches = count_matches(t, find_text);
    if (matches == 0) {
        set_status("Not found; nothing replaced",
                   "見つからないため置換しませんでした");
        gui_log("codeedit: replace not found");
        return;
    }
    int new_len = t->len + matches * (rn - nn);
    if (new_len > FILE_CAP) {
        refuse_limit("Replacement would exceed the 32KB "
                     "limit; nothing changed",
                     "置換後は上限 32KB を超えるため"
                     "変更しませんでした",
                     "codeedit: replace refused (size)");
        return;
    }
    int new_lines = line_count(t) +
                    matches * (count_newlines(replace_text, rn) -
                               count_newlines(find_text, nn));
    if (new_lines > MAX_LINES) {
        refuse_limit("Replacement would exceed the "
                     "2000-line limit; nothing changed",
                     "置換後は行数上限 (2000) を超えるため"
                     "変更しませんでした",
                     "codeedit: replace refused (lines)");
        return;
    }
    undo_push(t, 3);
    int r = 0;
    int w = 0;
    int first = -1;
    while (r < t->len) {
        int j = 0;
        while (j < nn && r + j < t->len &&
               t->buf[r + j] == find_text[j]) {
            j++;
        }
        if (j == nn) {
            if (first < 0) {
                first = w;
            }
            g_memcpy(repl_buf + w, replace_text, (size_t)rn);
            w += rn;
            r += nn;
        } else {
            repl_buf[w++] = t->buf[r++];
        }
    }
    repl_buf[w] = '\0';
    g_memcpy(t->buf, repl_buf, (size_t)w + 1);
    t->len = w;
    t->dirty = 1;
    if (first >= 0) {
        t->anchor = first;
        t->cursor = first + rn;
    }
    clamp_cursor(t);
    char buf[96];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "codeedit: replaced ");
    append_num(buf, sizeof(buf), matches);
    gui_log(buf);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Replaced ", "置換しました: "));
    append_num(status, sizeof(status), matches);
    append_str(status, sizeof(status),
               L(" occurrence(s)", " 件"));
}

/* ---- 括弧対応 ---- */

/* カーソル位置 (または直前) の括弧と対応する位置。
 * 文字列・コメント内の括弧は数えない。無ければ -1。
 * *bracket_pos には対象の括弧位置を入れる。 */
static int bracket_match(tab_t *t, int *bracket_pos) {
    *bracket_pos = -1;
    compute_classes(t);
    int pos = -1;
    if (t->cursor < t->len &&
        cls[t->cursor] == CLS_PLAIN &&
        (t->buf[t->cursor] == '(' || t->buf[t->cursor] == ')' ||
         t->buf[t->cursor] == '[' || t->buf[t->cursor] == ']' ||
         t->buf[t->cursor] == '{' || t->buf[t->cursor] == '}')) {
        pos = t->cursor;
    } else if (t->cursor > 0 &&
               cls[t->cursor - 1] == CLS_PLAIN &&
               (t->buf[t->cursor - 1] == '(' ||
                t->buf[t->cursor - 1] == ')' ||
                t->buf[t->cursor - 1] == '[' ||
                t->buf[t->cursor - 1] == ']' ||
                t->buf[t->cursor - 1] == '{' ||
                t->buf[t->cursor - 1] == '}')) {
        pos = t->cursor - 1;
    }
    if (pos < 0) {
        return -1;
    }
    *bracket_pos = pos;
    char open = t->buf[pos];
    char close;
    int dir;
    if (open == '(' || open == '[' || open == '{') {
        close = open == '(' ? ')' : open == '[' ? ']' : '}';
        dir = 1;
    } else {
        close = open;
        open = open == ')' ? '(' : open == ']' ? '[' : '{';
        dir = -1;
    }
    int depth = 0;
    int i = pos;
    while (i >= 0 && i < t->len) {
        if (cls[i] == CLS_PLAIN) {
            if (dir > 0 && t->buf[i] == open) {
                depth++;
            } else if (dir > 0 && t->buf[i] == close) {
                depth--;
                if (depth == 0) {
                    return i;
                }
            } else if (dir < 0 && t->buf[i] == close) {
                depth++;
            } else if (dir < 0 && t->buf[i] == open) {
                depth--;
                if (depth == 0) {
                    return i;
                }
            }
        }
        i += dir;
    }
    return -1;
}

static int last_bracket_logged = -2;

static void log_bracket_if_new(tab_t *t) {
    int bp = -1;
    int m = bracket_match(t, &bp);
    if (m >= 0 && bp != last_bracket_logged) {
        char buf[96];
        buf[0] = '\0';
        append_str(buf, sizeof(buf),
                   "codeedit: bracket match line ");
        append_num(buf, sizeof(buf), line_no_of(t, m) + 1);
        gui_log(buf);
    }
    last_bracket_logged = bp;
}

/* ---- クリップボード ---- */

static void copy_selection_or_line(void) {
    tab_t *t = cur_tab();
    if (t == NULL) {
        return;
    }
    int lo = sel_lo(t);
    int hi = sel_hi(t);
    if (lo == hi) {
        lo = line_start_of(t, t->cursor);
        hi = line_end_of(t, t->cursor);
        if (hi < t->len) {
            hi++; /* 改行も含める */
        }
    }
    int n = hi - lo;
    if (n <= 0) {
        set_status("Nothing to copy", "コピーするものがありません");
        return;
    }
    if (n > GUI_TEXTCLIP_MAX) {
        set_status("Too large for the clipboard (1023 "
                   "bytes); not copied",
                   "クリップボード上限 (1023 バイト) を"
                   "超えるためコピーしませんでした");
        gui_log("codeedit: copy refused (size)");
        return;
    }
    static char clip[GUI_TEXTCLIP_MAX + 1];
    g_memcpy(clip, t->buf + lo, (size_t)n);
    clip[n] = '\0';
    if (gui_textclip_set(clip, (size_t)n, 0) != 0) {
        set_status("Copy failed", "コピーに失敗しました");
        return;
    }
    char buf[64];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "codeedit: copied ");
    append_num(buf, sizeof(buf), n);
    gui_log(buf);
    set_status("Copied", "コピーしました");
}

static void paste_clipboard(void) {
    tab_t *t = cur_tab();
    if (t == NULL) {
        return;
    }
    static char clip[GUI_TEXTCLIP_MAX + 1];
    long n = gui_textclip_get(clip, sizeof(clip));
    if (n <= 0) {
        set_status("Clipboard is empty",
                   "クリップボードが空です");
        return;
    }
    /* 制御文字は落とし、CR は LF へ。 */
    int w = 0;
    for (long i = 0; i < n; i++) {
        char c = clip[i];
        if (c == '\r') {
            if (i + 1 < n && clip[i + 1] == '\n') {
                continue;
            }
            c = '\n';
        }
        if ((uint8_t)c < 0x20 && c != '\n' && c != '\t') {
            continue;
        }
        clip[w++] = c;
    }
    if (w == 0) {
        set_status("Clipboard has no text",
                   "貼り付けられる文字がありません");
        return;
    }
    if (insert_text(t, clip, w, 3)) {
        char buf[64];
        buf[0] = '\0';
        append_str(buf, sizeof(buf), "codeedit: pasted ");
        append_num(buf, sizeof(buf), w);
        gui_log(buf);
        set_status("Pasted", "貼り付けました");
    }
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

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        if (input_kind != INPUT_NONE &&
            input_kind != INPUT_CLOSE_CONFIRM) {
            input_append_text(ime.commit);
        } else if (mode == MODE_EDIT) {
            tab_t *t = cur_tab();
            if (t != NULL) {
                (void)insert_text(t, ime.commit,
                                  (int)g_strlen(ime.commit), 1);
            }
        }
    }
    return ime.consumed != 0;
}

static int ime_try_feed(int c) {
    if (!ime.on) {
        return 0;
    }
    if (ime.active || (c >= 32 && c <= 126) || c == '\b' ||
        c == 0x7F) {
        return ime_feed_key(c);
    }
    return 0;
}

/* ---- 描画 ---- */

static int dark_theme(void) {
    uint32_t bg = g_theme.window_bg;
    int r = (int)(bg >> 16) & 0xFF;
    int g = (int)(bg >> 8) & 0xFF;
    int b = (int)bg & 0xFF;
    return (r * 3 + g * 6 + b) / 10 < 128;
}

static uint32_t class_color(uint8_t cl) {
    int dark = dark_theme();
    switch (cl) {
    case CLS_KEYWORD:
        return dark ? 0x7AB8FF : 0x1D4ED8;
    case CLS_STRING:
        return dark ? 0x8CE99A : 0x15803D;
    case CLS_COMMENT:
        return dark ? 0x9AA4B2 : 0x6B7280;
    case CLS_NUMBER:
        return dark ? 0xFFB86B : 0xB45309;
    case CLS_TYPE:
        return dark ? 0xD8A7FF : 0x7C3AED;
    default:
        return g_theme.text;
    }
}

static int text_w_range(const char *s, int len, int px) {
    char tmp[160];
    int total = 0;
    int i = 0;
    while (i < len) {
        int n = len - i;
        if (n > 120) {
            n = 120;
            while (n > 1 && ((uint8_t)s[i + n] & 0xC0) == 0x80) {
                n--;
            }
        }
        g_memcpy(tmp, s + i, (size_t)n);
        tmp[n] = '\0';
        total += (int)gui_text_aa_w(tmp, (uint32_t)px);
        i += n;
    }
    return total;
}

/* 行頭から pos までの表示幅 (px)。タブは 4 列刻み。 */
static int content_x_of(tab_t *t, int pos, int px,
                        int space_w) {
    int ls = line_start_of(t, pos);
    int x = 0;
    int i = ls;
    while (i < pos) {
        if (t->buf[i] == '\t') {
            int tab_w = 4 * space_w;
            x += tab_w - (x % tab_w);
            i++;
        } else {
            int j = i;
            while (j < pos && t->buf[j] != '\t') {
                j++;
            }
            x += text_w_range(t->buf + i, j - i, px);
            i = j;
        }
    }
    return x;
}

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

static void draw_tabs(int w, int y) {
    tabs_y = y;
    int ch = (int)g_theme.cell_h;
    int x = 8;
    for (int i = 0; i < tab_count; i++) {
        char label[NAME_CAP + 8];
        label[0] = '\0';
        append_num(label, sizeof(label), i + 1);
        append_str(label, sizeof(label), " ");
        /* 名前は末尾側を見せる (長いパス対策)。 */
        const char *nm = tabs[i].name;
        size_t nl = g_strlen(nm);
        if (nl > 22) {
            append_str(label, sizeof(label), "..");
            append_str(label, sizeof(label), nm + nl - 20);
        } else {
            append_str(label, sizeof(label), nm);
        }
        if (tabs[i].dirty) {
            append_str(label, sizeof(label), " *");
        }
        append_str(label, sizeof(label), "  x");
        uint32_t tw =
            gui_text_aa_w(label, g_theme.aa_body_px) + 16;
        if (x + (int)tw > w - 8) {
            tw = (uint32_t)(w - 8 - x);
            if ((int)tw < 24) {
                tab_x[i] = -1;
                tab_w[i] = 0;
                continue;
            }
        }
        tab_x[i] = x;
        tab_w[i] = (int)tw;
        uint32_t face = i == tab_cur && mode == MODE_EDIT
                            ? g_theme.accent
                            : g_theme.card;
        gui_fill_round((uint32_t)x, (uint32_t)y, tw,
                       (uint32_t)(ch + 4), 6, face);
        gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 2),
                       label,
                       i == tab_cur && mode == MODE_EDIT
                           ? 0xFFFFFF
                           : g_theme.text,
                       (int32_t)face);
        x += (int)tw + 6;
    }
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

/* フィルタ後の k 番目が ent の何番目か。 */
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
        char info[128];
        info[0] = '\0';
        append_num(info, sizeof(info),
                   (int)(ent_size[ei] / 1024));
        append_str(info, sizeof(info), " KB  ");
        append_str(info, sizeof(info),
                   lang_name(lang_of(ent_name[ei])));
        if (prot) {
            append_str(info, sizeof(info),
                       L("  (protected: cannot open)",
                         "  (保護ファイル: 開けません)"));
        } else if (ent_size[ei] > FILE_CAP) {
            append_str(info, sizeof(info),
                       L("  (over 32KB: cannot open)",
                         "  (32KB 超: 開けません)"));
        }
        int open_idx = tab_index_of(ent_name[ei]);
        if (open_idx >= 0) {
            append_str(info, sizeof(info),
                       L("  (open in tab ", "  (タブ "));
            append_num(info, sizeof(info), open_idx + 1);
            append_str(info, sizeof(info), ")");
        }
        gui_text_small(w / 2, (uint32_t)ry, info,
                       prot ? 0xC05030 : g_theme.dim, -1);
    }
}

static void draw_code(tab_t *t, int w, int top, int bottom) {
    int ch = (int)g_theme.cell_h;
    int px = (int)g_theme.aa_body_px;
    row_h_px = ch + 2;
    code_top = top;
    code_bottom = bottom;
    vis_rows = (bottom - top) / row_h_px;
    if (vis_rows < 1) {
        vis_rows = 1;
    }
    compute_classes(t);
    int bp = -1;
    int bm = bracket_match(t, &bp);
    int space_w = (int)gui_text_aa_w(" ", (uint32_t)px);
    if (space_w <= 0) {
        space_w = 6;
    }
    int gutter_w = 56;
    int code_x = 8 + gutter_w;
    /* カーソルが見えるようスクロールを寄せる。 */
    int cur_line = line_no_of(t, t->cursor);
    if (cur_line < t->scroll_line) {
        t->scroll_line = cur_line;
    }
    if (cur_line >= t->scroll_line + vis_rows) {
        t->scroll_line = cur_line - vis_rows + 1;
    }
    int cur_cx = content_x_of(t, t->cursor, px, space_w);
    if (cur_cx < t->hscroll) {
        t->hscroll = cur_cx;
    }
    if (code_x + cur_cx - t->hscroll > w - 24) {
        t->hscroll = cur_cx - (w - 24 - code_x);
    }
    if (t->hscroll < 0) {
        t->hscroll = 0;
    }
    int sel_a = sel_lo(t);
    int sel_b = sel_hi(t);
    int total_lines = line_count(t);
    /* 行番号の桁背景。 */
    gui_fill(8, (uint32_t)top, (uint32_t)gutter_w,
             (uint32_t)(bottom - top), g_theme.title_bg);
    for (int row = 0; row < vis_rows; row++) {
        int line = t->scroll_line + row;
        if (line >= total_lines) {
            break;
        }
        int ry = top + row * row_h_px;
        int ls = nth_line_start(t, line);
        int le = line_end_of(t, ls);
        if (line == cur_line) {
            gui_fill(8, (uint32_t)ry, (uint32_t)(w - 16),
                     (uint32_t)row_h_px, g_theme.card);
            gui_fill(8, (uint32_t)ry, (uint32_t)gutter_w,
                     (uint32_t)row_h_px, g_theme.hover);
        }
        char num[12];
        num[0] = '\0';
        append_num(num, sizeof(num), line + 1);
        int nw = text_w_range(num, (int)g_strlen(num), px);
        gui_text_aa((uint32_t)(8 + gutter_w - 8 - nw),
                    (uint32_t)(ry + 1), num,
                    line == cur_line ? g_theme.text
                                     : g_theme.dim,
                    -1, (uint32_t)px);
        /* 本文を分類・選択・括弧の区間で描く。 */
        int x = code_x - t->hscroll;
        int i = ls;
        while (i < le) {
            if (t->buf[i] == '\t') {
                int tab_w = 4 * space_w;
                int adv = tab_w - ((x - code_x +
                                    t->hscroll) %
                                   tab_w);
                if (i >= sel_a && i < sel_b &&
                    x + adv > code_x && x < w - 8) {
                    int sx = x < code_x ? code_x : x;
                    gui_fill((uint32_t)sx, (uint32_t)ry,
                             (uint32_t)(x + adv - sx),
                             (uint32_t)row_h_px,
                             g_theme.accent);
                }
                x += adv;
                i++;
                continue;
            }
            int j = i;
            while (j < le && t->buf[j] != '\t' &&
                   cls[j] == cls[i] &&
                   (j >= sel_a && j < sel_b) ==
                       (i >= sel_a && i < sel_b) &&
                   (j == bp || j == bm) ==
                       (i == bp || i == bm)) {
                j++;
            }
            int seg_w = text_w_range(t->buf + i, j - i, px);
            if (x + seg_w > code_x && x < w - 8) {
                int draw_from = i;
                int draw_x = x;
                /* 左端で切れる分は文字単位で落とす。 */
                while (draw_from < j && draw_x < code_x) {
                    int step = u8_step(t->buf + draw_from,
                                       j - draw_from);
                    int cw = text_w_range(
                        t->buf + draw_from, step, px);
                    if (draw_x + cw > code_x) {
                        break;
                    }
                    draw_x += cw;
                    draw_from += step;
                }
                int selected = i >= sel_a && i < sel_b;
                int bracket = i == bp || i == bm;
                if ((selected || bracket) && draw_from < j) {
                    int bg_x = draw_x < code_x ? code_x
                                                : draw_x;
                    int bg_w = x + seg_w - bg_x;
                    if (bg_x + bg_w > w - 8) {
                        bg_w = w - 8 - bg_x;
                    }
                    if (bg_w > 0) {
                        gui_fill((uint32_t)bg_x,
                                 (uint32_t)ry,
                                 (uint32_t)bg_w,
                                 (uint32_t)row_h_px,
                                 bracket ? 0xC05030
                                         : g_theme.accent);
                    }
                }
                if (draw_from < j) {
                    char tmp[160];
                    int p = draw_from;
                    int tx = draw_x;
                    while (p < j && tx < w - 8) {
                        int n = j - p;
                        if (n > 120) {
                            n = 120;
                            while (n > 1 &&
                                   ((uint8_t)t->buf[p + n] &
                                    0xC0) == 0x80) {
                                n--;
                            }
                        }
                        g_memcpy(tmp, t->buf + p, (size_t)n);
                        tmp[n] = '\0';
                        uint32_t fg = (selected || bracket)
                                          ? 0xFFFFFF
                                          : class_color(cls[i]);
                        gui_text_aa((uint32_t)tx,
                                    (uint32_t)(ry + 1), tmp,
                                    fg, -1, (uint32_t)px);
                        tx += text_w_range(t->buf + p, n, px);
                        p += n;
                    }
                }
            }
            x += seg_w;
            i = j;
        }
        /* カーソル。 */
        if (line == cur_line) {
            int cx = code_x + cur_cx - t->hscroll;
            if (cx >= code_x && cx < w - 8) {
                gui_fill((uint32_t)cx, (uint32_t)ry, 2,
                         (uint32_t)row_h_px, g_theme.accent);
            }
        }
    }
}

static void draw_input_bar(int w, int y) {
    if (input_kind == INPUT_NONE ||
        input_kind == INPUT_CLOSE_CONFIRM) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    gui_fill(8, (uint32_t)y, (uint32_t)(w - 16),
             (uint32_t)(ch + 10), g_theme.title_bg);
    const char *label = "";
    if (input_kind == INPUT_FIND) {
        label = L("Find (Enter = next, Ctrl+G = done): ",
                  "検索 (Enter = 次、Ctrl+G = 終了): ");
    } else if (input_kind == INPUT_REPLACE_FIND) {
        label = L("Replace: find text (Enter = next step, "
                  "Ctrl+G = cancel): ",
                  "置換: 探す文字列 (Enter = 次へ、"
                  "Ctrl+G = 取消): ");
    } else if (input_kind == INPUT_REPLACE_WITH) {
        label = L("Replace with (Enter = replace all, "
                  "Ctrl+G = cancel): ",
                  "置換後の文字列 (Enter = 全置換、"
                  "Ctrl+G = 取消): ");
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
    char line[FIND_CAP + 128];
    line[0] = '\0';
    append_str(line, sizeof(line), label);
    append_str(line, sizeof(line), input_buf);
    append_str(line, sizeof(line), "_");
    gui_text_small(16, (uint32_t)(y + 5), line, g_theme.text,
                   -1);
}

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active) {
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
    /* 見出しとボタン。 */
    gui_text_small(8, 10,
                   mode == MODE_PICK
                       ? L("Code Editor - choose a file",
                           "コードエディター - ファイル選択")
                       : L("Code Editor", "コードエディター"),
                   g_theme.accent, -1);
    if (mode == MODE_PICK) {
        const char *labels[2] = {L("New (n)", "新規 (n)"),
                                 L("Refresh (r)", "更新 (r)")};
        draw_buttons(w, 6, labels, 2);
    } else {
        const char *labels[4] = {
            L("Save (F6)", "保存 (F6)"),
            L("Files (Ctrl+G)", "一覧 (Ctrl+G)"),
            L("Find (Ctrl+F)", "検索 (Ctrl+F)"),
            L("Replace (Ctrl+H)", "置換 (Ctrl+H)")};
        draw_buttons(w, 6, labels, 4);
    }
    int y = 6 + ch + 10;
    if (tab_count > 0) {
        draw_tabs(w, y);
        y += ch + 12;
    }
    int status_h = 2 * ch + 14;
    int input_h = (input_kind != INPUT_NONE &&
                   input_kind != INPUT_CLOSE_CONFIRM)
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
        tab_t *t = cur_tab();
        if (t != NULL) {
            draw_code(t, w, y, bottom);
        }
    }
    if (input_h > 0) {
        draw_input_bar(w, bottom + 4);
    }
    /* 状態行: 1 行目メッセージ/位置、2 行目ヘルプと上限。 */
    int sy = h - status_h;
    gui_fill(0, (uint32_t)sy, (uint32_t)w,
             (uint32_t)status_h, g_theme.card);
    char line1[320];
    line1[0] = '\0';
    if (status[0] != '\0') {
        append_str(line1, sizeof(line1), status);
        append_str(line1, sizeof(line1), "   ");
    }
    if (mode == MODE_EDIT) {
        tab_t *t = cur_tab();
        if (t != NULL) {
            append_str(line1, sizeof(line1), t->name);
            append_str(line1, sizeof(line1), "  ");
            append_str(line1, sizeof(line1),
                       lang_name(t->lang));
            append_str(line1, sizeof(line1),
                       L("  Ln ", "  行 "));
            append_num(line1, sizeof(line1),
                       line_no_of(t, t->cursor) + 1);
            append_str(line1, sizeof(line1), "/");
            append_num(line1, sizeof(line1), line_count(t));
            append_str(line1, sizeof(line1),
                       L("  Col ", "  列 "));
            append_num(line1, sizeof(line1),
                       col_of(t, t->cursor) + 1);
            append_str(line1, sizeof(line1), "  ");
            append_num(line1, sizeof(line1), t->len);
            append_str(line1, sizeof(line1), " B");
            if (t->dirty) {
                append_str(line1, sizeof(line1),
                           L("  (unsaved)", "  (未保存)"));
            }
            if (ime.on) {
                append_str(line1, sizeof(line1), "  [IME]");
            }
        }
    }
    gui_text_small(12, (uint32_t)(sy + 5), line1,
                   g_theme.text, -1);
    gui_text_small(
        12, (uint32_t)(sy + 7 + ch),
        mode == MODE_PICK
            ? L("Enter = open, n = new, Ctrl+F = filter, "
                "r = refresh, Esc = terminal. Limits: "
                "32KB/file, 2000 lines, 6 tabs.",
                "Enter = 開く、n = 新規、Ctrl+F = 絞り込み、"
                "r = 更新、Esc = ターミナル。上限: "
                "1ファイル32KB・2000行・6タブ。")
            : L("F6 save, Ctrl+F find, Ctrl+H replace, "
                "Ctrl+G files, Ctrl+W close tab, Alt+1-6 "
                "tabs, Ctrl+C/V copy/paste, Ctrl+Z undo, "
                "F9 IME. Limits: 32KB, 2000 lines, 6 tabs.",
                "F6 保存、Ctrl+F 検索、Ctrl+H 置換、"
                "Ctrl+G 一覧、Ctrl+W タブを閉じる、"
                "Alt+1-6 タブ切替、Ctrl+C/V コピー/貼付、"
                "Ctrl+Z 取り消し、F9 日本語入力。"
                "上限: 32KB・2000行・6タブ。"),
        0xC05030, -1);
    draw_ime_panel(sy);
}

/* ---- キー ---- */

static void start_input(int kind, const char *initial) {
    input_kind = kind;
    copy_str(input_buf, sizeof(input_buf), initial);
}

static void on_key_input(int c) {
    if (c == K_CTRL_G) {
        if (ime.active) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_CANCEL;
            (void)gui_ime(&ime);
            return;
        }
        if (input_kind == INPUT_FILTER) {
            pick_filter[0] = '\0';
            pick_sel = 0;
            pick_scroll = 0;
            set_status("Filter cleared", "絞り込みを解除しました");
        } else {
            set_status("Cancelled", "取り消しました");
        }
        input_kind = INPUT_NONE;
        return;
    }
    if (input_kind == INPUT_CLOSE_CONFIRM) {
        if (c == 'y' || c == 'Y') {
            int idx = close_tab_idx;
            input_kind = INPUT_NONE;
            close_tab(idx);
            set_status("Closed without saving",
                       "保存せずに閉じました");
        } else if (c == 'n' || c == 'N') {
            input_kind = INPUT_NONE;
            set_status("Close cancelled",
                       "閉じるのをやめました");
            gui_log("codeedit: close cancelled");
        }
        return;
    }
    if ((c == '\n' || c == '\r') && !ime.active) {
        int kind = input_kind;
        if (kind == INPUT_FIND) {
            copy_str(find_text, sizeof(find_text), input_buf);
            find_next();
            /* 検索バーは開いたまま (Enter で次へ)。 */
            return;
        }
        input_kind = INPUT_NONE;
        if (kind == INPUT_REPLACE_FIND) {
            copy_str(find_text, sizeof(find_text), input_buf);
            start_input(INPUT_REPLACE_WITH, replace_text);
        } else if (kind == INPUT_REPLACE_WITH) {
            copy_str(replace_text, sizeof(replace_text),
                     input_buf);
            replace_all();
        } else if (kind == INPUT_NEW_NAME) {
            new_file(input_buf);
        } else if (kind == INPUT_FILTER) {
            copy_str(pick_filter, sizeof(pick_filter),
                     input_buf);
            pick_sel = 0;
            pick_scroll = 0;
            char buf[64];
            buf[0] = '\0';
            append_str(buf, sizeof(buf),
                       "codeedit: filter matches ");
            append_num(buf, sizeof(buf),
                       pick_visible_count());
            gui_log(buf);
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

static void move_cursor(tab_t *t, int pos, int extend) {
    if (pos < 0) {
        pos = 0;
    }
    if (pos > t->len) {
        pos = t->len;
    }
    t->cursor = pos;
    if (!extend) {
        t->anchor = pos;
    }
    t->goal_col = col_of(t, pos);
}

static void move_vertical(tab_t *t, int delta, int extend) {
    int line = line_no_of(t, t->cursor);
    int goal = t->goal_col;
    int target = line + delta;
    int total = line_count(t);
    if (target < 0) {
        target = 0;
    }
    if (target >= total) {
        target = total - 1;
    }
    int ls = nth_line_start(t, target);
    int pos = pos_at_col(t, ls, goal);
    t->cursor = pos;
    if (!extend) {
        t->anchor = pos;
    }
    t->goal_col = goal;
}

static void on_key_edit(int c) {
    tab_t *t = cur_tab();
    if (t == NULL) {
        mode = MODE_PICK;
        return;
    }
    switch (c) {
    case KEY_F6:
        save_tab();
        return;
    case K_CTRL_G:
        mode = MODE_PICK;
        refresh_files();
        set_status("Choose a file (Enter opens, n = new)",
                   "ファイルを選んでください "
                   "(Enter = 開く、n = 新規)");
        return;
    case K_CTRL_F:
        start_input(INPUT_FIND, find_text);
        return;
    case K_CTRL_H:
        start_input(INPUT_REPLACE_FIND, find_text);
        return;
    case K_CTRL_W:
        request_close_tab(tab_cur);
        return;
    case K_CTRL_C:
        copy_selection_or_line();
        return;
    case K_CTRL_V:
        paste_clipboard();
        return;
    case K_CTRL_Z:
        undo_apply();
        return;
    case K_ALT_A:
        t->anchor = 0;
        t->cursor = t->len;
        set_status("Selected all", "すべて選択しました");
        return;
    case KEY_LEFT:
        move_cursor(t, u8_prev(t->buf, t->cursor), 0);
        return;
    case KEY_RIGHT: {
        int step = u8_step(t->buf + t->cursor,
                           t->len - t->cursor);
        move_cursor(t, t->cursor + step, 0);
        return;
    }
    case K_SHIFT_LEFT:
        move_cursor(t, u8_prev(t->buf, t->cursor), 1);
        return;
    case K_SHIFT_RIGHT: {
        int step = u8_step(t->buf + t->cursor,
                           t->len - t->cursor);
        move_cursor(t, t->cursor + step, 1);
        return;
    }
    case KEY_UP:
        move_vertical(t, -1, 0);
        return;
    case KEY_DOWN:
        move_vertical(t, 1, 0);
        return;
    case K_SHIFT_UP:
        move_vertical(t, -1, 1);
        return;
    case K_SHIFT_DOWN:
        move_vertical(t, 1, 1);
        return;
    case KEY_PGUP:
        move_vertical(t, -(vis_rows > 1 ? vis_rows - 1 : 1),
                      0);
        return;
    case KEY_PGDN:
        move_vertical(t, vis_rows > 1 ? vis_rows - 1 : 1, 0);
        return;
    case K_HOME:
    case K_SHIFT_HOME: {
        int ls = line_start_of(t, t->cursor);
        int first = ls;
        while (first < t->len &&
               (t->buf[first] == ' ' ||
                t->buf[first] == '\t')) {
            first++;
        }
        int pos = t->cursor == first ? ls : first;
        move_cursor(t, pos, c == K_SHIFT_HOME);
        return;
    }
    case K_END:
    case K_SHIFT_END:
        move_cursor(t, line_end_of(t, t->cursor),
                    c == K_SHIFT_END);
        return;
    case K_SHIFT_TAB: {
        /* 行頭のインデントを 1 段戻す。 */
        int ls = line_start_of(t, t->cursor);
        int n = 0;
        while (n < 4 && ls + n < t->len &&
               t->buf[ls + n] == ' ') {
            n++;
        }
        if (n > 0) {
            int cur = t->cursor;
            delete_range(t, ls, ls + n, 3);
            t->cursor = cur - n < ls ? ls : cur - n;
            t->anchor = t->cursor;
        }
        return;
    }
    default:
        break;
    }
    if (c >= K_ALT_1 && c < K_ALT_1 + MAX_TABS) {
        switch_tab(c - K_ALT_1);
        return;
    }
    if (ime_try_feed(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (sel_lo(t) != sel_hi(t)) {
            delete_range(t, sel_lo(t), sel_hi(t), 2);
            return;
        }
        if (t->cursor == 0) {
            return;
        }
        /* 行頭インデント内では 1 段分まとめて消す。 */
        int ls = line_start_of(t, t->cursor);
        int all_space = 1;
        for (int i = ls; i < t->cursor; i++) {
            if (t->buf[i] != ' ') {
                all_space = 0;
                break;
            }
        }
        int indent = t->cursor - ls;
        if (all_space && indent > 0) {
            int n = indent % 4;
            if (n == 0) {
                n = 4;
            }
            delete_range(t, t->cursor - n, t->cursor, 2);
            return;
        }
        delete_range(t, u8_prev(t->buf, t->cursor),
                     t->cursor, 2);
        return;
    }
    if (c == '\n' || c == '\r') {
        if (ime.active) {
            return;
        }
        insert_newline(t);
        return;
    }
    if (c == '\t') {
        int col = col_of(t, t->cursor);
        int n = 4 - (col % 4);
        char spaces[4] = {' ', ' ', ' ', ' '};
        (void)insert_text(t, spaces, n, 3);
        return;
    }
    if (c >= 32 && c <= 126) {
        char s[2] = {(char)c, '\0'};
        int group = 1;
        if (sel_lo(t) == sel_hi(t)) {
            int before = t->len;
            maybe_dedent(t, (char)c);
            if (t->len != before) {
                group = 3;
            }
        }
        (void)insert_text(t, s, 1, group);
        return;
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
    if (c >= K_ALT_1 && c < K_ALT_1 + MAX_TABS) {
        switch_tab(c - K_ALT_1);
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
        tab_t *t = cur_tab();
        if (t != NULL && mode == MODE_EDIT &&
            input_kind == INPUT_NONE) {
            log_bracket_if_new(t);
        }
    }
}

/* ---- クリック ---- */

static int pos_at_point(tab_t *t, int x, int y) {
    int px = (int)g_theme.aa_body_px;
    int space_w = (int)gui_text_aa_w(" ", (uint32_t)px);
    if (space_w <= 0) {
        space_w = 6;
    }
    int code_x = 8 + 56;
    int row = (y - code_top) / (row_h_px > 0 ? row_h_px : 1);
    if (row < 0) {
        row = 0;
    }
    int line = t->scroll_line + row;
    int total = line_count(t);
    if (line >= total) {
        line = total - 1;
    }
    int ls = nth_line_start(t, line);
    int le = line_end_of(t, ls);
    int target = x - code_x + t->hscroll;
    int cx = 0;
    int i = ls;
    while (i < le) {
        int adv;
        int step;
        if (t->buf[i] == '\t') {
            int tab_w = 4 * space_w;
            adv = tab_w - (cx % tab_w);
            step = 1;
        } else {
            step = u8_step(t->buf + i, le - i);
            adv = text_w_range(t->buf + i, step, px);
        }
        if (cx + adv / 2 > target) {
            break;
        }
        cx += adv;
        i += step;
    }
    return i;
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
            if (ime.commit[0] != '\0') {
                if (input_kind != INPUT_NONE &&
                    input_kind != INPUT_CLOSE_CONFIRM) {
                    input_append_text(ime.commit);
                } else if (mode == MODE_EDIT) {
                    tab_t *t = cur_tab();
                    if (t != NULL) {
                        (void)insert_text(
                            t, ime.commit,
                            (int)g_strlen(ime.commit), 1);
                    }
                }
            }
        }
        return;
    }
    /* ボタン列。 */
    if (y >= btn_y && y < btn_y + ch + 4) {
        for (int i = 0; i < btn_n; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (mode == MODE_PICK) {
                    on_key_pick(i == 0 ? 'n' : 'r');
                } else if (i == 0) {
                    save_tab();
                } else if (i == 1) {
                    on_key_edit(K_CTRL_G);
                } else if (i == 2) {
                    start_input(INPUT_FIND, find_text);
                } else {
                    start_input(INPUT_REPLACE_FIND,
                                find_text);
                }
                return;
            }
        }
    }
    /* タブ列 (右端の x で閉じる)。 */
    if (tab_count > 0 && y >= tabs_y &&
        y < tabs_y + ch + 4) {
        for (int i = 0; i < tab_count; i++) {
            if (tab_x[i] >= 0 && x >= tab_x[i] &&
                x < tab_x[i] + tab_w[i]) {
                if (x >= tab_x[i] + tab_w[i] - 22) {
                    request_close_tab(i);
                } else {
                    switch_tab(i);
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
    tab_t *t = cur_tab();
    if (t != NULL && y >= code_top && y < code_bottom) {
        int pos = pos_at_point(t, x, y);
        move_cursor(t, pos, 0);
        log_bracket_if_new(t);
    }
}

static void on_move(int x, int y, uint32_t buttons) {
    if (mode != MODE_EDIT || input_kind != INPUT_NONE) {
        return;
    }
    if ((buttons & 1u) == 0) {
        return;
    }
    tab_t *t = cur_tab();
    if (t != NULL && y >= code_top && y < code_bottom) {
        int pos = pos_at_point(t, x, y);
        t->cursor = pos;
        t->goal_col = col_of(t, pos);
    }
}

void app_main(void) {
    gui_log("codeedit: isolated app started");
    refresh_files();
    ime_query();
    set_status("Choose a file (Enter opens, n = new)",
               "ファイルを選んでください "
               "(Enter = 開く、n = 新規)");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("codeedit: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("codeedit: fault did NOT happen "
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
