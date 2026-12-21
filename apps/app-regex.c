/* PrismOS — 正規表現テスター (分離ゲスト)
 *
 * 110 本プログラム第 22 弾。純ロジック型の分離
 * ゲストで、新規 GUI syscall は使わない。正規表現
 * エンジンは kernel/regex.c (自前実装) を取り込んで
 * 使い、日本語入力は IME 橋渡し (F9)、貼り付けと
 * コピーはクリップボード syscall を使う。
 *
 * 対応構文 (画面にも表示する): リテラル、.、
 * [abc] [a-z] [^...]、\d \w \s \D \W \S とメタ文字
 * エスケープ、* + ? {n} {n,} {n,m} (貪欲/非貪欲)、
 * ( ) キャプチャ、(?: )、|、^ $ \A \z \b \B、
 * フラグ i (大文字小文字無視) と m (複数行)。
 * 後方参照・先読み等の未対応構文は、位置付きの
 * 構文エラーとして表示する (黙って無視しない)。
 * 実行は NFA シミュレーションで指数的バックトラック
 * が起きず、ステップ上限を超えたらその旨を表示する。
 *
 * 上限 (画面にも表示し、超過時は理由を出して拒否
 * する。黙って切り捨てない): パターン 255 バイト、
 * 対象テキスト 4095 バイト、置換文字列 255 バイト、
 * 一覧表示は一致 128 件まで、置換プレビュー
 * 8191 バイトまで。開くとサンプルが入っている。
 */
#include "guilib.h"

#include "../kernel/regex.h"
#include "../kernel/regex.c"

#define PAT_CAP 256
#define TEXT_CAP 4096
#define REPL_CAP 256
#define PREVIEW_CAP 8192
#define MATCH_MAX 128
#define STEP_LIMIT 2000000u

#define K_CTRL_C 0xB2
#define K_CTRL_V 0xA2
#define K_CTRL_W 0xC6
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
#define K_ALT_I 0xDA /* Alt+i */
#define K_ALT_M 0xDE /* Alt+m */
#define K_ALT_R 0xE3 /* Alt+r */

enum { F_PATTERN = 0, F_TEXT, F_REPL, F_COUNT };

static char pattern_buf[PAT_CAP];
static char text_buf[TEXT_CAP];
static char repl_buf[REPL_CAP];
static char preview_buf[PREVIEW_CAP];
static char clip_buf[GUI_TEXTCLIP_MAX + 1];

static char *field_bufs[F_COUNT] = {pattern_buf, text_buf,
                                    repl_buf};
static const int field_caps[F_COUNT] = {PAT_CAP, TEXT_CAP,
                                        REPL_CAP};
static int cursor_pos[F_COUNT];
static int focus_field = F_PATTERN;
static int flag_i;
static int flag_m;

static regex_t re;
static regex_match matches[MATCH_MAX];
static int match_n;
static int match_truncated;
static int selected_match;
static int match_scroll;
static int eval_err;       /* REGEX_ERR_*、0 = 正常 */
static int eval_err_pos;
static int eval_err_detail;
static int preview_truncated;
static int replace_count;
static uint8_t hl_kind[TEXT_CAP]; /* 0 なし 1 一致 2 選択 */
static uint8_t hl_empty[TEXT_CAP + 1];

static char status_note[128];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* ログの重複防止 (変化したときだけ出す)。 */
static int logged_match_n = -2;
static int logged_err_pos = -2;
static int logged_err_detail = -2;
static char logged_preview[96];

/* 描画時に記録する配置 (クリック判定用)。 */
static int geo_left_w;
static int geo_right_x;
static int geo_right_w;
static int geo_pat_y;
static int geo_text_y;
static int geo_text_h;
static int geo_text_lines;
static int geo_repl_y;
static int geo_field_h;
static int geo_btn_y;
static int geo_btn_x[3];
static int geo_btn_w[3];
#define MATCH_RECT_MAX 24
static int match_rect_y[MATCH_RECT_MAX];
static int match_rect_h[MATCH_RECT_MAX];
static int match_rect_idx[MATCH_RECT_MAX];
static int match_rect_n;
static int text_scroll_line;
static int field_hscroll[F_COUNT];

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

static void set_note(const char *en, const char *ja) {
    copy_str(status_note, sizeof(status_note), L(en, ja));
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

static int field_len(int f) {
    return (int)g_strlen(field_bufs[f]);
}

static void clamp_cursor(int f) {
    int len = field_len(f);
    if (cursor_pos[f] > len) {
        cursor_pos[f] = len;
    }
    if (cursor_pos[f] < 0) {
        cursor_pos[f] = 0;
    }
}

/* ---- 評価 ---- */

static void rebuild_highlight(void) {
    for (int i = 0; i < TEXT_CAP; i++) {
        hl_kind[i] = 0;
        hl_empty[i] = 0;
    }
    hl_empty[TEXT_CAP] = 0;
    for (int i = 0; i < match_n; i++) {
        int s = matches[i].start;
        int e = matches[i].end;
        if (s == e) {
            if (s >= 0 && s <= TEXT_CAP) {
                hl_empty[s] = 1;
            }
            continue;
        }
        uint8_t kind = i == selected_match ? 2 : 1;
        for (int p = s; p < e && p < TEXT_CAP; p++) {
            if (p >= 0 && hl_kind[p] < kind) {
                hl_kind[p] = kind;
            }
        }
    }
}

static void log_eval(void) {
    if (eval_err != 0) {
        if (logged_err_pos != eval_err_pos ||
            logged_err_detail != eval_err_detail) {
            char line[96];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "regex: error at ");
            append_num(line, sizeof(line), eval_err_pos);
            append_str(line, sizeof(line), " code ");
            append_num(line, sizeof(line), eval_err_detail);
            gui_log(line);
            logged_err_pos = eval_err_pos;
            logged_err_detail = eval_err_detail;
            logged_match_n = -2;
        }
        return;
    }
    logged_err_pos = -2;
    logged_err_detail = -2;
    if (logged_match_n != match_n) {
        char line[64];
        line[0] = '\0';
        append_str(line, sizeof(line), "regex: matches ");
        append_num(line, sizeof(line), match_n);
        gui_log(line);
        logged_match_n = match_n;
    }
    /* プレビューの先頭行が変わったら出す。 */
    char first[96];
    int i = 0;
    while (preview_buf[i] != '\0' && preview_buf[i] != '\n' &&
           i < 90) {
        first[i] = preview_buf[i];
        i++;
    }
    first[i] = '\0';
    int same = 1;
    for (int k = 0;; k++) {
        if (first[k] != logged_preview[k]) {
            same = 0;
            break;
        }
        if (first[k] == '\0') {
            break;
        }
    }
    if (!same) {
        char line[128];
        line[0] = '\0';
        append_str(line, sizeof(line), "regex: preview ");
        append_str(line, sizeof(line), first);
        gui_log(line);
        copy_str(logged_preview, sizeof(logged_preview),
                 first);
    }
}

static void evaluate(void) {
    uint32_t flags = (flag_i ? REGEX_F_ICASE : 0u) |
                     (flag_m ? REGEX_F_MULTILINE : 0u);
    int err_pos = -1;
    int rc = regex_compile(&re, pattern_buf, flags, &err_pos);
    match_n = 0;
    match_truncated = 0;
    preview_truncated = 0;
    replace_count = 0;
    preview_buf[0] = '\0';
    if (rc != REGEX_OK) {
        eval_err = rc;
        eval_err_pos = err_pos;
        eval_err_detail = regex_error_detail(&re);
        rebuild_highlight();
        log_eval();
        return;
    }
    regex_set_step_limit(&re, STEP_LIMIT);
    size_t tlen = g_strlen(text_buf);
    int truncated = 0;
    int n = regex_find_all(&re, text_buf, tlen, matches,
                           MATCH_MAX, &truncated);
    if (n < 0) {
        eval_err = n;
        eval_err_pos = -1;
        eval_err_detail = REGEX_DET_NONE;
        rebuild_highlight();
        log_eval();
        return;
    }
    match_n = n;
    match_truncated = truncated;
    int ptrunc = 0;
    int rn = regex_replace_all(&re, text_buf, tlen, repl_buf,
                               preview_buf, PREVIEW_CAP,
                               &ptrunc);
    if (rn < 0) {
        eval_err = rn;
        eval_err_pos = -1;
        eval_err_detail = REGEX_DET_NONE;
        preview_buf[0] = '\0';
        rebuild_highlight();
        log_eval();
        return;
    }
    eval_err = 0;
    eval_err_pos = -1;
    eval_err_detail = REGEX_DET_NONE;
    replace_count = rn;
    preview_truncated = ptrunc;
    if (selected_match >= match_n) {
        selected_match = match_n > 0 ? match_n - 1 : 0;
    }
    if (match_scroll > selected_match) {
        match_scroll = selected_match;
    }
    rebuild_highlight();
    log_eval();
}

static void load_sample(void) {
    copy_str(pattern_buf, sizeof(pattern_buf),
             "(\\w+)@(\\w+)\\.com");
    copy_str(text_buf, sizeof(text_buf),
             "alice@example.com\n"
             "bob@test.com\n"
             "not-an-email\n"
             "carol@sample.com");
    copy_str(repl_buf, sizeof(repl_buf), "$1 at $2");
    cursor_pos[F_PATTERN] = field_len(F_PATTERN);
    cursor_pos[F_TEXT] = 0;
    cursor_pos[F_REPL] = field_len(F_REPL);
    focus_field = F_PATTERN;
    flag_i = 0;
    flag_m = 0;
    selected_match = 0;
    match_scroll = 0;
    text_scroll_line = 0;
    status_note[0] = '\0';
}

/* ---- 編集 ---- */

/* カーソル位置へ挿入する。入らない分は拒否して
 * 理由を出す (貼り付け等では入る分だけ入れる)。 */
static void insert_bytes(int f, const char *s, int n,
                         int partial_ok) {
    char *buf = field_bufs[f];
    int cap = field_caps[f];
    int len = field_len(f);
    clamp_cursor(f);
    int cur = cursor_pos[f];
    if (len + n >= cap) {
        if (!partial_ok) {
            set_note("Field is full (limit shown above)",
                     "入力欄が上限です (上限は欄の上に表示)");
            return;
        }
        int room = cap - 1 - len;
        if (room <= 0) {
            set_note("Field is full (limit shown above)",
                     "入力欄が上限です (上限は欄の上に表示)");
            return;
        }
        /* UTF-8 の境界で切る。 */
        int cut = 0;
        while (cut < room && cut < n) {
            int step = u8_step(s + cut, n - cut);
            if (cut + step > room) {
                break;
            }
            cut += step;
        }
        n = cut;
        set_note("Pasted text was cut at the field limit",
                 "貼り付けが入力欄の上限で切れました");
        if (n == 0) {
            return;
        }
    } else {
        status_note[0] = '\0';
    }
    for (int i = len; i >= cur; i--) {
        buf[i + n] = buf[i];
    }
    for (int i = 0; i < n; i++) {
        buf[cur + i] = s[i];
    }
    cursor_pos[f] = cur + n;
    evaluate();
}

static void insert_str(int f, const char *s, int partial_ok) {
    insert_bytes(f, s, (int)g_strlen(s), partial_ok);
}

static void backspace(int f) {
    char *buf = field_bufs[f];
    clamp_cursor(f);
    int cur = cursor_pos[f];
    if (cur == 0) {
        return;
    }
    int prev = u8_prev(buf, cur);
    int len = field_len(f);
    for (int i = cur; i <= len; i++) {
        buf[i - (cur - prev)] = buf[i];
    }
    cursor_pos[f] = prev;
    status_note[0] = '\0';
    evaluate();
}

static void clear_field(int f) {
    field_bufs[f][0] = '\0';
    cursor_pos[f] = 0;
    field_hscroll[f] = 0;
    status_note[0] = '\0';
    evaluate();
}

static int line_start_of(const char *buf, int pos) {
    while (pos > 0 && buf[pos - 1] != '\n') {
        pos--;
    }
    return pos;
}

static int line_end_of(const char *buf, int pos) {
    int len = (int)g_strlen(buf);
    while (pos < len && buf[pos] != '\n') {
        pos++;
    }
    return pos;
}

static void move_vertical(int dir) {
    char *buf = text_buf;
    int cur = cursor_pos[F_TEXT];
    int ls = line_start_of(buf, cur);
    int col = 0;
    for (int p = ls; p < cur;) {
        p += u8_step(buf + p, cur - p);
        col++;
    }
    int target;
    if (dir < 0) {
        if (ls == 0) {
            return;
        }
        target = line_start_of(buf, ls - 1);
    } else {
        int le = line_end_of(buf, cur);
        if (buf[le] != '\n') {
            return;
        }
        target = le + 1;
    }
    int le = line_end_of(buf, target);
    int p = target;
    for (int i = 0; i < col && p < le; i++) {
        p += u8_step(buf + p, le - p);
    }
    cursor_pos[F_TEXT] = p;
}

static void toggle_flag(int which) {
    if (which == 0) {
        flag_i = !flag_i;
    } else {
        flag_m = !flag_m;
    }
    char line[64];
    line[0] = '\0';
    append_str(line, sizeof(line), "regex: flags i=");
    append_num(line, sizeof(line), flag_i);
    append_str(line, sizeof(line), " m=");
    append_num(line, sizeof(line), flag_m);
    gui_log(line);
    status_note[0] = '\0';
    evaluate();
}

static void copy_preview(void) {
    size_t len = g_strlen(preview_buf);
    int truncated = 0;
    if (len > GUI_TEXTCLIP_MAX) {
        len = GUI_TEXTCLIP_MAX;
        truncated = 1;
    }
    if (gui_textclip_set(preview_buf, len, 0) != 0) {
        set_note("Copy failed", "コピーに失敗しました");
        return;
    }
    gui_log("regex: preview copied");
    if (truncated) {
        set_note("Preview copied (cut at clipboard limit)",
                 "プレビューをコピーしました "
                 "(クリップボード上限で切断)");
    } else {
        set_note("Preview copied",
                 "プレビューをコピーしました");
    }
}

static void paste_into_focus(void) {
    long n = gui_textclip_get(clip_buf, sizeof(clip_buf));
    if (n <= 0) {
        set_note("Clipboard is empty",
                 "クリップボードが空です");
        return;
    }
    /* 改行の正規化。1 行欄では空白にする。 */
    int w = 0;
    for (long i = 0; i < n; i++) {
        char c = clip_buf[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n' && focus_field != F_TEXT) {
            c = ' ';
        }
        if ((uint8_t)c < 0x20 && c != '\n' && c != '\t') {
            continue;
        }
        clip_buf[w++] = c;
    }
    clip_buf[w] = '\0';
    insert_bytes(focus_field, clip_buf, w, 1);
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        insert_str(focus_field, ime.commit, 1);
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

static const char *detail_text(int detail) {
    static const char *const en[] = {
        "",
        "unbalanced '('",
        "unbalanced '['",
        "bad escape",
        "unsupported syntax (backreference / lookaround / "
        "named group etc.)",
        "misused quantifier",
        "bad repeat range {n,m}",
        "too many groups (max 16)",
        "pattern too large",
        "bad character class range",
        "trailing backslash",
        "unexpected character",
        "nesting too deep",
    };
    static const char *const ja[] = {
        "",
        "閉じていない '('",
        "閉じていない '['",
        "読めないエスケープ",
        "未対応の構文 (後方参照・先読み・名前付き"
        "グループ等)",
        "量指定子の誤用",
        "{n,m} の範囲が不正",
        "グループが多すぎます (最大 16)",
        "パターンが大きすぎます",
        "文字クラスの範囲が不正",
        "末尾のバックスラッシュ",
        "予期しない文字",
        "ネストが深すぎます",
    };
    int count = (int)(sizeof(en) / sizeof(en[0]));
    if (detail < 0 || detail >= count) {
        detail = 0;
    }
    return LANG_JA ? ja[detail] : en[detail];
}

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

/* 1 行を描く。hl が真なら一致ハイライト付き。
 * 戻り値はカーソル位置の x (cursor_at の位置、
 * -1 なら範囲外)。 */
static int draw_line(int x0, int y, int width,
                     const char *buf, int start, int end,
                     int hscroll, int cursor_at, int hl) {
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
            uint32_t fg = g_theme.text;
            int32_t bg = -1;
            if (hl && p < TEXT_CAP && hl_kind[p] != 0) {
                uint32_t hbg = hl_kind[p] == 2 ? 0xE67E22u
                                               : 0xF2C14Eu;
                gui_fill((uint32_t)x, (uint32_t)y,
                         (uint32_t)w, (uint32_t)ch, hbg);
                fg = hl_kind[p] == 2 ? 0xFFFFFFu : 0x1A1A1Au;
                bg = (int32_t)hbg;
            }
            if (hl && p <= TEXT_CAP && hl_empty[p]) {
                gui_fill((uint32_t)x, (uint32_t)y, 2,
                         (uint32_t)ch, 0xE67E22u);
            }
            char tmp[8];
            int n = step < 7 ? step : 7;
            for (int i = 0; i < n; i++) {
                tmp[i] = buf[p + i];
            }
            tmp[n] = '\0';
            if (step == 1 && buf[p] == '\t') {
                /* 空白として描かない。 */
            } else if (step == 1 && (uint8_t)buf[p] < 0x20) {
                gui_text_small((uint32_t)x, (uint32_t)y, ".",
                               g_theme.dim, bg);
            } else {
                gui_text_small((uint32_t)x, (uint32_t)y, tmp,
                               fg, bg);
            }
        }
        x += w;
        p += step;
    }
    if (cursor_at == end) {
        cursor_x = x;
    }
    if (hl && end <= TEXT_CAP && hl_empty[end] &&
        x >= x0 && x < x0 + width) {
        gui_fill((uint32_t)x, (uint32_t)y, 2, (uint32_t)ch,
                 0xE67E22u);
    }
    return cursor_x;
}

/* カーソルまでの幅 (px)。 */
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

static void draw_field_box(int x, int y, int w, int h,
                           int focused) {
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                   (uint32_t)h, 4, g_theme.card);
    gui_stroke_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                     (uint32_t)h, 4,
                     focused ? g_theme.accent
                             : g_theme.border);
}

static void draw_single_field(int f, int x, int y, int w,
                              int h) {
    draw_field_box(x, y, w, h, focus_field == f);
    char *buf = field_bufs[f];
    int len = field_len(f);
    clamp_cursor(f);
    int px = (int)g_theme.aa_body_px;
    int inner_w = w - 12;
    int cur_w = width_until(buf, 0, cursor_pos[f], px);
    if (focus_field == f) {
        if (cur_w - field_hscroll[f] > inner_w - 4) {
            field_hscroll[f] = cur_w - inner_w + 4;
        }
        if (cur_w - field_hscroll[f] < 0) {
            field_hscroll[f] = cur_w;
        }
        if (field_hscroll[f] < 0) {
            field_hscroll[f] = 0;
        }
    }
    int ty = y + (h - (int)g_theme.cell_h) / 2 + 1;
    int cursor_x = draw_line(x + 6, ty, inner_w, buf, 0, len,
                             field_hscroll[f],
                             focus_field == f ? cursor_pos[f]
                                              : -1,
                             0);
    if (focus_field == f && cursor_x >= x + 6 &&
        cursor_x < x + w - 4) {
        gui_fill((uint32_t)cursor_x, (uint32_t)(y + 3), 2,
                 (uint32_t)(h - 6), g_theme.accent);
    }
    /* 構文エラーの位置に赤い下線。 */
    if (f == F_PATTERN && eval_err != 0 && eval_err_pos >= 0 &&
        eval_err_pos <= len) {
        int ew = width_until(buf, 0, eval_err_pos, px);
        int ex = x + 6 + ew - field_hscroll[f];
        if (ex >= x + 4 && ex < x + w - 8) {
            gui_fill((uint32_t)ex, (uint32_t)(y + h - 4), 10,
                     3, 0xC0392Bu);
        }
    }
}

static void draw_text_box(int x, int y, int w, int h,
                          int lines_vis) {
    draw_field_box(x, y, w, h, focus_field == F_TEXT);
    int ch = (int)g_theme.cell_h;
    int px = (int)g_theme.aa_body_px;
    /* カーソル行が見えるようスクロールを合わせる。 */
    int cursor_line = 0;
    for (int p = 0; p < cursor_pos[F_TEXT]; p++) {
        if (text_buf[p] == '\n') {
            cursor_line++;
        }
    }
    if (focus_field == F_TEXT) {
        if (cursor_line < text_scroll_line) {
            text_scroll_line = cursor_line;
        }
        if (cursor_line >= text_scroll_line + lines_vis) {
            text_scroll_line = cursor_line - lines_vis + 1;
        }
        int ls = line_start_of(text_buf, cursor_pos[F_TEXT]);
        int cur_w = width_until(text_buf, ls,
                                cursor_pos[F_TEXT], px);
        int inner_w = w - 12;
        if (cur_w - field_hscroll[F_TEXT] > inner_w - 4) {
            field_hscroll[F_TEXT] = cur_w - inner_w + 4;
        }
        if (cur_w - field_hscroll[F_TEXT] < 0) {
            field_hscroll[F_TEXT] = cur_w;
        }
        if (field_hscroll[F_TEXT] < 0) {
            field_hscroll[F_TEXT] = 0;
        }
    }
    int len = field_len(F_TEXT);
    int pos = 0;
    int line = 0;
    while (line < text_scroll_line && pos < len) {
        if (text_buf[pos] == '\n') {
            line++;
        }
        pos++;
    }
    for (int row = 0; row < lines_vis; row++) {
        int le = line_end_of(text_buf, pos);
        int ty = y + 4 + row * ch;
        int cursor_x = draw_line(
            x + 6, ty, w - 12, text_buf, pos, le,
            field_hscroll[F_TEXT],
            focus_field == F_TEXT &&
                    cursor_pos[F_TEXT] >= pos &&
                    cursor_pos[F_TEXT] <= le
                ? cursor_pos[F_TEXT]
                : -1,
            1);
        if (focus_field == F_TEXT && cursor_x >= x + 6 &&
            cursor_x < x + w - 4 &&
            cursor_pos[F_TEXT] >= pos &&
            cursor_pos[F_TEXT] <= le) {
            gui_fill((uint32_t)cursor_x, (uint32_t)ty, 2,
                     (uint32_t)ch, g_theme.accent);
        }
        if (le >= len) {
            break;
        }
        pos = le + 1;
    }
}

static void draw_preview(int x, int y, int w, int h,
                         int lines_vis) {
    draw_field_box(x, y, w, h, 0);
    int ch = (int)g_theme.cell_h;
    int len = (int)g_strlen(preview_buf);
    int pos = 0;
    for (int row = 0; row < lines_vis && pos <= len; row++) {
        int le = pos;
        while (le < len && preview_buf[le] != '\n') {
            le++;
        }
        draw_line(x + 6, y + 4 + row * ch, w - 12,
                  preview_buf, pos, le, 0, -1, 0);
        if (le >= len) {
            break;
        }
        pos = le + 1;
    }
}

/* 一致テキストの抜粋 (改行等は空白に)。 */
static void snippet(char *dst, size_t cap, int start,
                    int end) {
    size_t w = 0;
    int p = start;
    while (p < end && w + 4 < cap) {
        int step = u8_step(text_buf + p, end - p);
        if (step == 1 && (uint8_t)text_buf[p] < 0x20) {
            dst[w++] = ' ';
            p++;
            continue;
        }
        for (int i = 0; i < step && w + 1 < cap; i++) {
            dst[w++] = text_buf[p + i];
        }
        p += step;
    }
    if (p < end && w + 4 < cap) {
        dst[w++] = '.';
        dst[w++] = '.';
        dst[w++] = '.';
    }
    dst[w] = '\0';
}

static void draw_matches(int x, int y, int w, int bottom) {
    int ch = (int)g_theme.cell_h;
    match_rect_n = 0;
    if (eval_err != 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("(fix the pattern)",
                         "(パターンを直してください)"),
                       g_theme.dim, -1);
        return;
    }
    if (match_n == 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("No matches", "一致なし"),
                       g_theme.dim, -1);
        return;
    }
    if (match_scroll < 0) {
        match_scroll = 0;
    }
    if (match_scroll >= match_n) {
        match_scroll = match_n - 1;
    }
    int cy = y;
    for (int i = match_scroll; i < match_n; i++) {
        int groups = matches[i].group_count;
        int block_h = (1 + groups) * ch;
        if (cy + block_h > bottom && i > match_scroll) {
            break;
        }
        if (match_rect_n < MATCH_RECT_MAX) {
            match_rect_y[match_rect_n] = cy;
            match_rect_h[match_rect_n] = block_h;
            match_rect_idx[match_rect_n] = i;
            match_rect_n++;
        }
        if (i == selected_match) {
            gui_fill_round((uint32_t)x, (uint32_t)cy,
                           (uint32_t)w, (uint32_t)block_h, 4,
                           g_theme.hover);
        }
        char line[160];
        char snip[64];
        snippet(snip, sizeof(snip), matches[i].start,
                matches[i].end);
        line[0] = '\0';
        append_str(line, sizeof(line), "#");
        append_num(line, sizeof(line), i + 1);
        append_str(line, sizeof(line), " @");
        append_num(line, sizeof(line), matches[i].start);
        append_str(line, sizeof(line), " +");
        append_num(line, sizeof(line),
                   matches[i].end - matches[i].start);
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), snip);
        gui_text_small((uint32_t)(x + 4), (uint32_t)cy, line,
                       i == selected_match ? g_theme.accent
                                           : g_theme.text,
                       -1);
        cy += ch;
        for (int g = 1; g <= groups; g++) {
            int gs = matches[i].caps[2 * g];
            int ge = matches[i].caps[2 * g + 1];
            line[0] = '\0';
            append_str(line, sizeof(line), "  $");
            append_num(line, sizeof(line), g);
            append_str(line, sizeof(line), " ");
            if (gs < 0) {
                append_str(line, sizeof(line),
                           L("(no match)", "(参加なし)"));
            } else {
                snippet(snip, sizeof(snip), gs, ge);
                append_str(line, sizeof(line), snip);
            }
            gui_text_small((uint32_t)(x + 4), (uint32_t)cy,
                           line, g_theme.dim, -1);
            cy += ch;
        }
    }
    if (match_truncated || match_scroll > 0) {
        char line[96];
        line[0] = '\0';
        if (match_truncated) {
            append_str(line, sizeof(line),
                       L("List capped at 128 matches. ",
                         "一覧は 128 件まで。"));
        }
        append_str(line, sizeof(line),
                   L("PgUp/PgDn scrolls the list",
                     "PgUp/PgDn で一覧スクロール"));
        if (cy + ch <= bottom + ch) {
            gui_text_small((uint32_t)x, (uint32_t)cy, line,
                           g_theme.dim, -1);
        }
    }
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
    int left_w = w * 58 / 100;
    int right_x = left_w + 16;
    int right_w = w - right_x - 8;
    if (right_w < 120) {
        left_w = w - 16;
        right_x = w;
        right_w = 0;
    }
    geo_left_w = left_w;
    geo_right_x = right_x;
    geo_right_w = right_w;

    /* 見出しとフラグボタン。 */
    gui_text_small(8, 6,
                   L("Regex Tester", "正規表現テスター"),
                   g_theme.accent, -1);
    const char *btn_labels[3];
    char btn_i[16];
    char btn_m[16];
    btn_i[0] = '\0';
    append_str(btn_i, sizeof(btn_i), flag_i ? "[i] on"
                                            : "[i] off");
    btn_m[0] = '\0';
    append_str(btn_m, sizeof(btn_m), flag_m ? "[m] on"
                                            : "[m] off");
    btn_labels[0] = btn_i;
    btn_labels[1] = btn_m;
    btn_labels[2] = L("Sample", "サンプル");
    int btn_w[3] = {64, 64, 84};
    int bx = w - 8;
    geo_btn_y = 4;
    for (int i = 2; i >= 0; i--) {
        bx -= btn_w[i];
        geo_btn_x[i] = bx;
        geo_btn_w[i] = btn_w[i];
        int on = (i == 0 && flag_i) || (i == 1 && flag_m);
        uint32_t face = on ? g_theme.accent : g_theme.card;
        if (!on && gui_hover(bx, geo_btn_y, btn_w[i], ch + 4)) {
            face = g_theme.hover;
        }
        gui_fill_round((uint32_t)bx, (uint32_t)geo_btn_y,
                       (uint32_t)btn_w[i], (uint32_t)(ch + 4),
                       4, face);
        uint32_t tw = gui_text_aa_w(
            btn_labels[i], g_theme.aa_body_px);
        gui_text_small(
            (uint32_t)(bx + (btn_w[i] - (int)tw) / 2),
            (uint32_t)(geo_btn_y + 3), btn_labels[i],
            on ? 0xFFFFFFu : g_theme.text, (int32_t)face);
        bx -= 6;
    }

    int y = 6 + ch + 2;
    gui_text_small(
        8, (uint32_t)y,
        L("Pattern (max 255 bytes)",
          "パターン (最大 255 バイト)"),
        g_theme.dim, -1);
    y += ch;
    geo_pat_y = y;
    geo_field_h = ch + 6;
    draw_single_field(F_PATTERN, 8, y, left_w - 8,
                      geo_field_h);
    y += geo_field_h + 4;

    /* 状態行。 */
    char status[224];
    status[0] = '\0';
    uint32_t status_color = g_theme.dim;
    if (eval_err == REGEX_ERR_STEPS) {
        append_str(status, sizeof(status),
                   L("Step limit exceeded - simplify the "
                     "pattern or shorten the text",
                     "ステップ上限を超えました。"
                     "パターンを単純にするか対象を"
                     "短くしてください"));
        status_color = 0xC0392Bu;
    } else if (eval_err != 0) {
        append_str(status, sizeof(status),
                   L("Error at byte ", "エラー: "));
        append_num(status, sizeof(status), eval_err_pos);
        append_str(status, sizeof(status),
                   L(": ", " バイト目: "));
        append_str(status, sizeof(status),
                   detail_text(eval_err_detail));
        status_color = 0xC0392Bu;
    } else {
        append_num(status, sizeof(status), match_n);
        append_str(status, sizeof(status),
                   L(" matches, ", " 件一致、グループ "));
        append_num(status, sizeof(status),
                   regex_group_count(&re));
        append_str(status, sizeof(status),
                   L(" groups, ", " 個、置換 "));
        append_num(status, sizeof(status), replace_count);
        append_str(status, sizeof(status),
                   L(" replacements", " 件"));
        if (match_truncated) {
            append_str(status, sizeof(status),
                       L(" (list capped)",
                         " (一覧は上限まで)"));
        }
        if (preview_truncated) {
            append_str(status, sizeof(status),
                       L(" (preview cut at limit)",
                         " (プレビューは上限で切断)"));
        }
    }
    if (status_note[0] != '\0') {
        append_str(status, sizeof(status), "  ");
        append_str(status, sizeof(status), status_note);
    }
    gui_text_small(8, (uint32_t)y, status, status_color, -1);
    y += ch + 2;

    gui_text_small(
        8, (uint32_t)y,
        L("Text (max 4095 bytes, Enter = new line)",
          "対象テキスト (最大 4095 バイト、"
          "Enter = 改行)"),
        g_theme.dim, -1);
    y += ch;
    geo_text_y = y;
    geo_text_lines = 5;
    geo_text_h = geo_text_lines * ch + 8;
    draw_text_box(8, y, left_w - 8, geo_text_h,
                  geo_text_lines);
    y += geo_text_h + 4;

    gui_text_small(
        8, (uint32_t)y,
        L("Replace ($1..$9, ${n}, $&, $$; max 255 bytes)",
          "置換文字列 ($1..$9、${n}、$&、$$、"
          "最大 255 バイト)"),
        g_theme.dim, -1);
    y += ch;
    geo_repl_y = y;
    draw_single_field(F_REPL, 8, y, left_w - 8, geo_field_h);
    y += geo_field_h + 4;

    gui_text_small(8, (uint32_t)y,
                   L("Replace preview", "置換プレビュー"),
                   g_theme.dim, -1);
    y += ch;
    int prev_lines = 4;
    int prev_h = prev_lines * ch + 8;
    draw_preview(8, y, left_w - 8, prev_h, prev_lines);
    y += prev_h + 6;

    /* 構文と操作の説明。 */
    gui_text_small(
        8, (uint32_t)y,
        ". [a-z] [^..] \\d \\w \\s \\b ^ $ * + ? {n,m} "
        "( ) (?: ) |",
        g_theme.dim, -1);
    y += ch;
    gui_text_small(
        8, (uint32_t)y,
        L("Unsupported (error shown): backreferences, "
          "lookaround, named groups",
          "未対応 (エラー表示): 後方参照・先読み・"
          "名前付きグループ"),
        g_theme.dim, -1);
    y += ch;
    gui_text_small(
        8, (uint32_t)y,
        L("Tab: field, Alt+i/m: flags, Ctrl+W: clear, "
          "Ctrl+C/V: copy/paste, F9: IME, Esc: close",
          "Tab: 欄移動、Alt+i/m: フラグ、Ctrl+W: 消去、"
          "Ctrl+C/V: コピー/貼付、F9: 日本語入力、"
          "Esc: 閉じる"),
        g_theme.dim, -1);

    /* 右側: 一致一覧。 */
    if (right_w > 0) {
        char title[96];
        title[0] = '\0';
        append_str(title, sizeof(title),
                   L("Matches", "一致一覧"));
        if (eval_err == 0) {
            append_str(title, sizeof(title), " (");
            append_num(title, sizeof(title), match_n);
            if (match_truncated) {
                append_str(title, sizeof(title), "+");
            }
            append_str(title, sizeof(title), ")");
        }
        gui_text_small((uint32_t)right_x,
                       (uint32_t)(6 + ch + 2), title,
                       g_theme.dim, -1);
        draw_matches(right_x, 6 + 2 * ch + 2, right_w,
                     h - 8);
    }
    draw_ime_panel(h);
}

/* ---- キー ---- */

static void on_key(int c) {
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (c == K_ALT_I) {
        toggle_flag(0);
        return;
    }
    if (c == K_ALT_M) {
        toggle_flag(1);
        return;
    }
    if (c == K_ALT_R) {
        load_sample();
        evaluate();
        return;
    }
    if (c == K_CTRL_W) {
        clear_field(focus_field);
        return;
    }
    if (c == K_CTRL_C) {
        copy_preview();
        return;
    }
    if (c == K_CTRL_V) {
        paste_into_focus();
        return;
    }
    if (c == '\t') {
        focus_field = (focus_field + 1) % F_COUNT;
        return;
    }
    if (c == K_SHIFT_TAB) {
        focus_field = (focus_field + F_COUNT - 1) % F_COUNT;
        return;
    }
    if (c == KEY_PGDN) {
        match_scroll += 4;
        if (match_scroll >= match_n) {
            match_scroll = match_n > 0 ? match_n - 1 : 0;
        }
        return;
    }
    if (c == KEY_PGUP) {
        match_scroll -= 4;
        if (match_scroll < 0) {
            match_scroll = 0;
        }
        return;
    }
    if (c == KEY_LEFT) {
        int f = focus_field;
        cursor_pos[f] = u8_prev(field_bufs[f],
                                cursor_pos[f]);
        return;
    }
    if (c == KEY_RIGHT) {
        int f = focus_field;
        int len = field_len(f);
        if (cursor_pos[f] < len) {
            cursor_pos[f] += u8_step(
                field_bufs[f] + cursor_pos[f],
                len - cursor_pos[f]);
        }
        return;
    }
    if (c == KEY_UP && focus_field == F_TEXT) {
        move_vertical(-1);
        return;
    }
    if (c == KEY_DOWN && focus_field == F_TEXT) {
        move_vertical(1);
        return;
    }
    if (c == K_HOME) {
        int f = focus_field;
        cursor_pos[f] = f == F_TEXT
                            ? line_start_of(text_buf,
                                            cursor_pos[f])
                            : 0;
        return;
    }
    if (c == K_END) {
        int f = focus_field;
        cursor_pos[f] = f == F_TEXT
                            ? line_end_of(text_buf,
                                          cursor_pos[f])
                            : field_len(f);
        return;
    }
    if (ime_try_feed(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        backspace(focus_field);
        return;
    }
    if (c == '\n' || c == '\r') {
        if (ime.active) {
            return;
        }
        if (focus_field == F_TEXT) {
            insert_str(F_TEXT, "\n", 0);
        } else if (focus_field == F_PATTERN) {
            focus_field = F_TEXT;
        } else {
            focus_field = F_PATTERN;
        }
        return;
    }
    if (c >= 32 && c <= 126) {
        char s[2] = {(char)c, '\0'};
        insert_str(focus_field, s, 0);
    }
}

/* ---- クリック ---- */

/* 1 行欄のクリック位置からカーソル位置を求める。 */
static int pos_at_x(int f, int x, int box_x) {
    char *buf = field_bufs[f];
    int len = field_len(f);
    int px = (int)g_theme.aa_body_px;
    int target = x - (box_x + 6) + field_hscroll[f];
    int cx = 0;
    int p = 0;
    while (p < len) {
        int step = u8_step(buf + p, len - p);
        int w = char_width(buf + p, step, px);
        if (cx + w / 2 > target) {
            break;
        }
        cx += w;
        p += step;
    }
    return p;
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
                insert_str(focus_field, ime.commit, 1);
            }
        }
        return;
    }
    /* フラグ/サンプルボタン。 */
    if (y >= geo_btn_y && y < geo_btn_y + ch + 4) {
        for (int i = 0; i < 3; i++) {
            if (x >= geo_btn_x[i] &&
                x < geo_btn_x[i] + geo_btn_w[i]) {
                if (i == 2) {
                    load_sample();
                    evaluate();
                } else {
                    toggle_flag(i);
                }
                return;
            }
        }
    }
    /* 入力欄。 */
    if (x >= 8 && x < geo_left_w) {
        if (y >= geo_pat_y && y < geo_pat_y + geo_field_h) {
            focus_field = F_PATTERN;
            cursor_pos[F_PATTERN] = pos_at_x(F_PATTERN, x, 8);
            return;
        }
        if (y >= geo_repl_y &&
            y < geo_repl_y + geo_field_h) {
            focus_field = F_REPL;
            cursor_pos[F_REPL] = pos_at_x(F_REPL, x, 8);
            return;
        }
        if (y >= geo_text_y && y < geo_text_y + geo_text_h) {
            focus_field = F_TEXT;
            int row = (y - geo_text_y - 4) / ch;
            if (row < 0) {
                row = 0;
            }
            int target_line = text_scroll_line + row;
            int len = field_len(F_TEXT);
            int pos = 0;
            int line = 0;
            while (line < target_line && pos < len) {
                if (text_buf[pos] == '\n') {
                    line++;
                }
                pos++;
            }
            int le = line_end_of(text_buf, pos);
            int px = (int)g_theme.aa_body_px;
            int target = x - 14 + field_hscroll[F_TEXT];
            int cx = 0;
            int p = pos;
            while (p < le) {
                int step = u8_step(text_buf + p, le - p);
                int w = char_width(text_buf + p, step, px);
                if (cx + w / 2 > target) {
                    break;
                }
                cx += w;
                p += step;
            }
            cursor_pos[F_TEXT] = p;
            return;
        }
    }
    /* 一致一覧。 */
    if (x >= geo_right_x && x < geo_right_x + geo_right_w) {
        for (int i = 0; i < match_rect_n; i++) {
            if (y >= match_rect_y[i] &&
                y < match_rect_y[i] + match_rect_h[i]) {
                selected_match = match_rect_idx[i];
                if (selected_match < match_n) {
                    cursor_pos[F_TEXT] =
                        matches[selected_match].start;
                }
                rebuild_highlight();
                return;
            }
        }
    }
}

void app_main(void) {
    gui_log("regex: isolated app started");
    load_sample();
    ime_query();
    evaluate();
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("regex: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("regex: fault did NOT happen "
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
