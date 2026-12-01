/* PrismOS — メモ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_notes / Notes の
 * キー・マウス処理) と同じ表示と操作を、自分のアドレス
 * 空間で動くゲストとして実装し直したもの。本文・カー
 * ソル・取り消し履歴・検索/置換の状態はゲスト側が保持
 * し、ファイル (note.txt) はターンごとに読み書きして
 * 開いたままにしない。日本語入力は委譲型: 変換エンジン
 * と状態はシェル側に残し (GUI_IME = 43)、ゲストはキー
 * を渡して確定文字列と表示状態を受け取る。候補パネル
 * は内蔵版のシェル側ポップアップと同じ見た目で、この
 * ゲストのサーフェス内に描く (表示と選択はウィンドウ
 * 内で完結する)。クリップボードはシェル保持の共有物
 * (GUI_TEXTCLIP = 44) を使う。
 *
 * 内蔵版との差 (正直な範囲): 保存と「見つかりません
 * でした」と「取り消せる操作がありません」の通知
 * (トースト) はゲストからは出せないため、フッターの
 * 状態表示で代える (保存そのものと検索・取り消しの
 * 動作は同じ)。行コピー/切り取りの通知はクリップ
 * ボード経由でシェル側が内蔵版と同じに出す。
 */
#include "guilib.h"

/* 内蔵版の寸法 (kernel/desktop.c と同じ値)。 */
#define X0 8 /* text_x() の内容相対 */
#define Y0 8 /* text_y() の内容相対 */
#define TEXT_CAP 16384 /* PRISM_VFS_MAX_APP_FILE_SIZE */

/* デスクトップの特殊コード (desktop.c と同じ値)。 */
#define K_CTRL_C 0xB2
#define K_CTRL_F 0xB5
#define K_CTRL_H 0xB7
#define K_CTRL_V 0xA2
#define K_CTRL_X 0xC7
#define K_CTRL_Y 0xC8
#define K_CTRL_Z 0xC9

static int s_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static void s_cpy(char *dst, const char *src, size_t cap) {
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

static int s_cmpb(const void *a, const void *b, size_t n) {
    const uint8_t *x = (const uint8_t *)a;
    const uint8_t *y = (const uint8_t *)b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i]) {
            return (int)x[i] - (int)y[i];
        }
    }
    return 0;
}

/* UTF-8 の 1 コードポイントを解く (内蔵版の
 * jfont_utf8_decode と同じ規則)。 */
static int u8_decode(const char *s, size_t avail, uint32_t *cp) {
    if (avail == 0) {
        *cp = 0;
        return 0;
    }
    uint8_t c = (uint8_t)s[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    int n;
    uint32_t v;
    if ((c & 0xE0) == 0xC0) {
        n = 2;
        v = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        n = 3;
        v = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        n = 4;
        v = c & 0x07;
    } else {
        *cp = c;
        return 1;
    }
    if ((size_t)n > avail) {
        *cp = c;
        return 1;
    }
    for (int i = 1; i < n; i++) {
        uint8_t d = (uint8_t)s[i];
        if ((d & 0xC0) != 0x80) {
            *cp = c;
            return 1;
        }
        v = (v << 6) | (uint32_t)(d & 0x3F);
    }
    *cp = v;
    return n;
}

/* 1 コードポイントの表示幅 (シェルに測らせる)。 */
static int cp_adv(const char *s, int nb, int px) {
    char tmp[5];
    int n = nb > 4 ? 4 : nb;
    for (int i = 0; i < n; i++) {
        tmp[i] = s[i];
    }
    tmp[n] = '\0';
    return (int)gui_text_aa_w(tmp, (uint32_t)px);
}

/* ---- 状態 (内蔵版の notes_* に対応) ---- */
static char buf[TEXT_CAP + 1];
static size_t len_;
static size_t cursor_;
static int loaded;
static int dirty;
static int saved;
static int btn_x[5];
static int btn_w[5];

/* ゲスト側の状態表示 (内蔵版の通知の代わり)。 */
static char status[96];
static void set_status(const char *en, const char *ja) {
    s_cpy(status, L(en, ja), sizeof(status));
}

/* ---- 取り消し/やり直し (内蔵版 notes_undo_* と同じ) ---- */
#define UNDO_DEPTH 8
static char undo_bufs[UNDO_DEPTH][TEXT_CAP + 1];
static size_t undo_lens[UNDO_DEPTH];
static size_t undo_curs[UNDO_DEPTH];
static int undo_count;
static char redo_buf[TEXT_CAP + 1];
static size_t redo_len;
static size_t redo_cur;
static int redo_valid;
static int undo_group; /* 0 無し, 1 挿入, 2 削除 */
static int undo_run;

static void undo_push(int group) {
    if (group == undo_group && undo_count > 0 && undo_run < 24) {
        undo_run++;
        return;
    }
    if (undo_count > 0) {
        int top = undo_count - 1;
        if (undo_lens[top] == len_ &&
            s_cmpb(undo_bufs[top], buf, len_) == 0) {
            undo_group = group;
            undo_run = 0;
            return;
        }
    }
    if (undo_count == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) {
            g_memcpy(undo_bufs[i - 1], undo_bufs[i], TEXT_CAP + 1);
            undo_lens[i - 1] = undo_lens[i];
            undo_curs[i - 1] = undo_curs[i];
        }
        undo_count--;
    }
    g_memcpy(undo_bufs[undo_count], buf, len_ + 1);
    undo_lens[undo_count] = len_;
    undo_curs[undo_count] = cursor_;
    undo_count++;
    undo_group = group;
    undo_run = 0;
    redo_valid = 0;
}

static void undo_apply(void) {
    if (undo_count == 0) {
        set_status("Nothing to undo", "取り消せる操作がありません");
        return;
    }
    g_memcpy(redo_buf, buf, len_ + 1);
    redo_len = len_;
    redo_cur = cursor_;
    redo_valid = 1;
    undo_count--;
    g_memcpy(buf, undo_bufs[undo_count], undo_lens[undo_count] + 1);
    len_ = undo_lens[undo_count];
    cursor_ = undo_curs[undo_count];
    undo_group = 0;
    undo_run = 0;
    dirty = 1;
    saved = 0;
    gui_log("notes: undo");
}

static void redo_apply(void) {
    if (!redo_valid) {
        set_status("Nothing to redo", "やり直せる操作がありません");
        return;
    }
    if (undo_count == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) {
            g_memcpy(undo_bufs[i - 1], undo_bufs[i], TEXT_CAP + 1);
            undo_lens[i - 1] = undo_lens[i];
            undo_curs[i - 1] = undo_curs[i];
        }
        undo_count--;
    }
    g_memcpy(undo_bufs[undo_count], buf, len_ + 1);
    undo_lens[undo_count] = len_;
    undo_curs[undo_count] = cursor_;
    undo_count++;
    g_memcpy(buf, redo_buf, redo_len + 1);
    len_ = redo_len;
    cursor_ = redo_cur;
    redo_valid = 0;
    undo_group = 0;
    undo_run = 0;
    dirty = 1;
    saved = 0;
    gui_log("notes: redo");
}

/* ---- 検索・置換 (内蔵版と同じ) ---- */
static int find_stage;
static int find_replace;
static char find_buf[64];
static size_t find_len;
static char find_term[64];
static char repl_buf[64];
static size_t repl_len;

static int find_next(void) {
    size_t tl = g_strlen(find_term);
    if (tl == 0) {
        return -1;
    }
    for (size_t start = cursor_;;) {
        size_t i = start;
        int found = 0;
        while (i + tl <= len_) {
            if (s_cmpb(buf + i, find_term, tl) == 0) {
                found = 1;
                break;
            }
            i++;
        }
        if (found) {
            cursor_ = i + tl;
            return (int)i;
        }
        if (start == 0) {
            return -1;
        }
        start = 0;
    }
}

static int replace_all(void) {
    size_t tl = g_strlen(find_term);
    size_t rl = g_strlen(repl_buf);
    if (tl == 0) {
        return 0;
    }
    undo_push(1);
    static char tmp[TEXT_CAP + 1];
    size_t out = 0;
    size_t i = 0;
    int count = 0;
    while (i < len_) {
        if (i + tl <= len_ && s_cmpb(buf + i, find_term, tl) == 0) {
            if (out + rl > TEXT_CAP) {
                break;
            }
            g_memcpy(tmp + out, repl_buf, rl);
            out += rl;
            i += tl;
            count++;
        } else {
            if (out + 1 > TEXT_CAP) {
                break;
            }
            tmp[out++] = buf[i++];
        }
    }
    tmp[out] = '\0';
    g_memcpy(buf, tmp, out + 1);
    len_ = out;
    if (count > 0) {
        dirty = 1;
        saved = 0;
        if (cursor_ > len_) {
            cursor_ = len_;
        }
    }
    return count;
}

/* ---- ファイル (ターンごとに読み書きする) ---- */
static void load_note(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    len_ = 0;
    cursor_ = 0;
    dirty = 0;
    saved = 0;
    buf[0] = '\0';
    /* 無変換の読み取り (保護検査はシェル側の振り分けで
     * 通る)。note.txt は保護対象ではない。 */
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)buf;
    io.cap = TEXT_CAP;
    s_cpy(io.name, "note.txt", sizeof(io.name));
    if (gui_files(&io) == 0 && io.result == 0) {
        len_ = io.len;
        if (len_ > TEXT_CAP) {
            len_ = TEXT_CAP;
        }
        buf[len_] = '\0';
        cursor_ = len_;
    }
}

static void save_note(void) {
    if (gui_file_write("note.txt", buf, len_) == 0) {
        dirty = 0;
        saved = 1;
        set_status("Saved to note.txt", "note.txtに保存しました");
    } else {
        set_status("Save failed", "保存に失敗しました");
    }
}

/* ---- IME (状態はシェル保持、表示はゲスト側) ---- */
static gui_ime_io ime;

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

/* キーを IME へ渡す。消費したら 1。確定文字列があれば
 * カーソル位置へ挿入する (内蔵版 notes_insert_text)。 */
static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        undo_push(1);
        for (size_t i = 0; ime.commit[i] != '\0'; i++) {
            if (len_ + 1 < TEXT_CAP) {
                for (size_t j = len_; j > cursor_; j--) {
                    buf[j] = buf[j - 1];
                }
                buf[cursor_++] = ime.commit[i];
                len_++;
                buf[len_] = '\0';
                dirty = 1;
                saved = 0;
            }
        }
    }
    return ime.consumed != 0;
}

/* ---- 編集操作 ---- */
static void insert_byte(char c) {
    if (len_ + 1 < TEXT_CAP) {
        undo_push(1);
        for (size_t i = len_; i > cursor_; i--) {
            buf[i] = buf[i - 1];
        }
        buf[cursor_] = c;
        len_++;
        cursor_++;
        buf[len_] = '\0';
        dirty = 1;
        saved = 0;
    }
}

static void paste_clipboard(void) {
    static char clip[GUI_TEXTCLIP_MAX + 1];
    long n = gui_textclip_get(clip, sizeof(clip));
    if (n <= 0) {
        return;
    }
    undo_push(1);
    for (long i = 0; i < n; i++) {
        if (len_ + 1 < TEXT_CAP) {
            for (size_t j = len_; j > cursor_; j--) {
                buf[j] = buf[j - 1];
            }
            buf[cursor_++] = clip[i];
            len_++;
            buf[len_] = '\0';
            dirty = 1;
            saved = 0;
        }
    }
    /* 内蔵版はこの経路で "mail: pasted" と出す (元の
     * まま合わせる)。 */
    gui_log("mail: pasted");
}

static void copy_or_cut_line(int cut) {
    size_t ls = cursor_;
    while (ls > 0 && buf[ls - 1] != '\n') {
        ls--;
    }
    size_t le = cursor_;
    while (le < len_ && buf[le] != '\n') {
        le++;
    }
    gui_textclip_set(buf + ls, le - ls, cut ? 2 : 1);
    if (cut) {
        undo_push(2);
        size_t end = le < len_ ? le + 1 : le;
        for (size_t i = ls; i + (end - ls) <= len_; i++) {
            buf[i] = buf[i + (end - ls)];
        }
        len_ -= end - ls;
        buf[len_] = '\0';
        cursor_ = ls;
        dirty = 1;
        saved = 0;
    }
}

/* ---- 描画 ---- */
static int cell_w(void) { return (int)g_theme.cell_w; }
static int cell_h(void) { return (int)g_theme.cell_h; }
static int text_rows(void) {
    int sh = (int)g_theme.surf_h;
    if (sh < 16) {
        return 0;
    }
    return (sh - 16) / cell_h();
}
static int wrap_w(void) {
    int w = (int)g_theme.surf_w - 16;
    return w < 40 ? 40 : w;
}

/* [ls, i) の範囲を 1 行として描く。 */
static void draw_range(uint32_t x, uint32_t y, size_t ls, size_t n,
                       uint32_t fg, int32_t bg) {
    static char line[TEXT_CAP + 1];
    if (n > TEXT_CAP) {
        n = TEXT_CAP;
    }
    for (size_t k = 0; k < n; k++) {
        line[k] = buf[ls + k];
    }
    line[n] = '\0';
    gui_text_aa(x, y, line, fg, bg, g_theme.aa_body_px);
}

static int ime_panel_x, ime_panel_y, ime_panel_w, ime_panel_rows;

static void draw_ime_panel(void) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active) {
        return;
    }
    int px_body = (int)g_theme.aa_body_px;
    int ncand = (int)ime.cand_count;
    uint32_t w = gui_text_aa_w(ime.display, (uint32_t)px_body) +
                 (uint32_t)(8 * cell_w());
    for (int i = 0; i < ncand; i++) {
        uint32_t cw = gui_text_aa_w(ime.cand[i], (uint32_t)px_body) +
                      (uint32_t)(8 * cell_w());
        if (cw > w) {
            w = cw;
        }
    }
    uint32_t maxw = g_theme.surf_w > 24 ? g_theme.surf_w - 24 : w;
    if (w > maxw) {
        w = maxw;
    }
    int rows = 1 + ncand;
    uint32_t h = (uint32_t)(rows * cell_h()) + 8;
    int px = X0;
    int py = Y0 + (text_rows() - 1) * cell_h() - (int)h - 2;
    if (py < 0) {
        py = 0;
    }
    uint32_t panel = g_theme.title_bg;
    uint32_t acc = g_theme.accent;
    gui_fill((uint32_t)px, (uint32_t)py, w, h, panel);
    gui_fill((uint32_t)px, (uint32_t)py, w, 2, acc);
    gui_fill((uint32_t)px, (uint32_t)(py + (int)h - 2), w, 2, acc);
    gui_fill((uint32_t)px, (uint32_t)py, 2, h, acc);
    gui_fill((uint32_t)(px + (int)w - 2), (uint32_t)py, 2, h, acc);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime.display, 0xFFFFFF, (int32_t)panel);
    uint32_t dw = gui_text_aa_w(ime.display, (uint32_t)px_body);
    gui_fill((uint32_t)(px + 8),
             (uint32_t)(py + 4 + cell_h() - 3), dw, 2, acc);
    for (int i = 0; i < ncand; i++) {
        int ry = py + 4 + (i + 1) * cell_h();
        int sel = i == (int)ime.cand_index;
        if (sel) {
            gui_fill((uint32_t)(px + 3), (uint32_t)ry, w - 6,
                     (uint32_t)cell_h(), acc);
        }
        char line[96];
        size_t lp = 0;
        line[lp++] = (char)('1' + i);
        line[lp++] = ' ';
        size_t cp = 0;
        while (ime.cand[i][cp] != '\0' && lp + 1 < sizeof(line)) {
            line[lp++] = ime.cand[i][cp++];
        }
        line[lp] = '\0';
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry, line,
                       sel ? 0xFFFFFF : g_theme.text,
                       sel ? (int32_t)acc : (int32_t)panel);
    }
    ime_panel_x = px;
    ime_panel_y = py;
    ime_panel_w = (int)w;
    ime_panel_rows = ncand;
}

static void draw(void) {
    gui_theme_refresh();
    load_note();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    int ch = cell_h();
    gui_clear(bg);
    gui_text_small(X0, Y0, L("Notes - note.txt", "メモ - note.txt"),
                   acc, (int32_t)bg);
    /* ツールバー (内蔵版と同じ並びと寸法)。 */
    {
        static const char *const nb_en[5] = {
            "Save", "Undo", "Redo", "Find", "Replace"};
        static const char *const nb_ja[5] = {
            "保存", "元に戻す", "やり直し", "検索", "置換"};
        uint32_t bx = X0;
        uint32_t by = (uint32_t)(Y0 + ch + 2);
        for (int i = 0; i < 5; i++) {
            const char *s = LANG_JA ? nb_ja[i] : nb_en[i];
            uint32_t sw = gui_text_aa_w(s, g_theme.aa_body_px) + 18;
            btn_x[i] = (int)bx;
            btn_w[i] = (int)sw;
            uint32_t face =
                gui_hover((int)bx, (int)by, (int)sw, ch - 2)
                    ? g_theme.hover
                    : g_theme.title_bg;
            gui_fill(bx, by, sw, (uint32_t)(ch - 2), face);
            gui_text_small(bx + 9, by - 1, s, fg, (int32_t)face);
            bx += sw + 8;
        }
        if (dirty) {
            gui_fill(bx + 4, (uint32_t)(Y0 + ch + 8), 8, 8, acc);
            gui_text_small(bx + 18, (uint32_t)(Y0 + ch + 1),
                           L("unsaved", "未保存"), acc, (int32_t)bg);
        }
    }
    /* 本文 (内蔵版と同じ折り返し・キャレット・スクロール)。 */
    {
        int px = (int)g_theme.aa_body_px;
        int rows = text_rows() - 3;
        if (rows < 1) {
            rows = 1;
        }
        int ww = wrap_w();
        int cur_vline = 0;
        int cur_x = 0;
        int cur_adv = px / 2;
        size_t cur_cstart = cursor_;
        {
            size_t i = 0;
            int vline = 0;
            int x = 0;
            int has = 0;
            int done = 0;
            while (!done) {
                if (i >= len_) {
                    if (cursor_ >= i) {
                        cur_vline = vline;
                        cur_x = x;
                        cur_adv = px / 2;
                        cur_cstart = len_;
                    }
                    break;
                }
                if (buf[i] == '\n') {
                    if (cursor_ == i) {
                        cur_vline = vline;
                        cur_x = x;
                        cur_adv = px / 2;
                        cur_cstart = i;
                    }
                    i++;
                    vline++;
                    x = 0;
                    has = 0;
                    continue;
                }
                uint32_t cp = 0;
                int nb = u8_decode(buf + i, len_ - i, &cp);
                if (nb <= 0) {
                    nb = 1;
                }
                int adv = cp_adv(buf + i, nb, px);
                if (x + adv > ww && has) {
                    vline++;
                    x = 0;
                    has = 0;
                }
                if (cursor_ >= i && cursor_ < i + (size_t)nb) {
                    cur_vline = vline;
                    cur_x = x;
                    cur_adv = adv;
                    cur_cstart = i;
                    done = 1;
                }
                x += adv;
                has = 1;
                i += (size_t)nb;
            }
        }
        int top_vline = 0;
        if (cur_vline >= rows) {
            top_vline = cur_vline - rows + 1;
        }
        {
            size_t i = 0;
            int vline = 0;
            while (vline <= top_vline + rows) {
                size_t ls = i;
                int x = 0;
                int has = 0;
                while (i < len_ && buf[i] != '\n') {
                    uint32_t cp = 0;
                    int nb = u8_decode(buf + i, len_ - i, &cp);
                    if (nb <= 0) {
                        nb = 1;
                    }
                    int adv = cp_adv(buf + i, nb, px);
                    if (x + adv > ww && has) {
                        break;
                    }
                    x += adv;
                    has = 1;
                    i += (size_t)nb;
                }
                if (vline >= top_vline &&
                    vline < top_vline + rows) {
                    uint32_t py = (uint32_t)(Y0 +
                        (vline - top_vline + 2) * ch);
                    if (i > ls) {
                        draw_range((uint32_t)X0, py, ls, i - ls,
                                   fg, (int32_t)bg);
                    }
                    if (vline == cur_vline) {
                        uint32_t cx = (uint32_t)(X0 + cur_x);
                        gui_fill(cx, py, (uint32_t)cur_adv,
                                 (uint32_t)ch, fg);
                        if (cur_cstart < len_ &&
                            buf[cur_cstart] != '\n') {
                            uint32_t cp = 0;
                            int nb = u8_decode(buf + cur_cstart,
                                               len_ - cur_cstart,
                                               &cp);
                            if (nb > 0) {
                                char tmp[5];
                                int n = nb > 4 ? 4 : nb;
                                for (int k = 0; k < n; k++) {
                                    tmp[k] = buf[cur_cstart + k];
                                }
                                tmp[n] = '\0';
                                gui_text_aa(cx, py, tmp, bg, -1,
                                            (uint32_t)px);
                            }
                        }
                    }
                }
                if (i >= len_) {
                    break;
                }
                i++; /* newline */
                vline++;
                if (vline > top_vline + rows && vline > cur_vline) {
                    break;
                }
            }
        }
    }
    /* フッター (内蔵版と同じ文 + IME 状態)。 */
    {
        char foot[256];
        size_t p = 0;
        const char *f = status[0] != '\0'
                            ? status
                            : (dirty ? L("F6 = save (unsaved changes)  Ctrl+F = find  Ctrl+Z = undo", "F6 = 保存 (未保存の変更あり)  Ctrl+F = 検索  Ctrl+Z = 元に戻す")
                                     : (saved ? L("Saved to note.txt", "note.txtに保存しました")
                                              : L("F6 = save  Ctrl+F = find  Ctrl+Z = undo", "F6 = 保存  Ctrl+F = 検索  Ctrl+Z = 元に戻す")));
        while (*f != '\0' && p + 1 < sizeof(foot)) {
            foot[p++] = *f++;
        }
        if (ime.on) {
            const char *tag = "  [IME F9";
            while (*tag != '\0' && p + 1 < sizeof(foot)) {
                foot[p++] = *tag++;
            }
            if (ime.active) {
                const char *d = ime.display;
                foot[p++] = ':';
                foot[p++] = ' ';
                while (*d != '\0' && p + 1 < sizeof(foot)) {
                    foot[p++] = *d++;
                }
                if (ime.cand_count > 0) {
                    char num[16];
                    int ni = 0;
                    num[ni++] = ' ';
                    num[ni++] = '(';
                    num[ni++] = (char)('0' + (int)ime.cand_index + 1);
                    num[ni++] = '/';
                    num[ni++] = (char)('0' + (int)ime.cand_count);
                    num[ni++] = ')';
                    num[ni] = '\0';
                    const char *np = num;
                    while (*np != '\0' && p + 1 < sizeof(foot)) {
                        foot[p++] = *np++;
                    }
                }
            }
            if (p + 1 < sizeof(foot)) {
                foot[p++] = ']';
            }
        }
        foot[p] = '\0';
        uint32_t fy = (uint32_t)(Y0 + (text_rows() - 1) * ch);
        gui_text_small(X0, fy, foot, dirty ? acc : g_theme.dim,
                       (int32_t)bg);
        if (find_stage > 0) {
            char line[128];
            size_t q = 0;
            const char *pre = find_stage == 1
                                  ? (find_replace ? L("Replace: ", "置換: ")
                                                  : L("Find: ", "検索: "))
                                  : L("With: ", "置換後: ");
            while (*pre != '\0' && q + 1 < sizeof(line)) {
                line[q++] = *pre++;
            }
            const char *b2 = find_stage == 1 ? find_buf : repl_buf;
            size_t bl = find_stage == 1 ? find_len : repl_len;
            for (size_t i = 0; i < bl && q + 1 < sizeof(line); i++) {
                line[q++] = b2[i];
            }
            if (q + 1 < sizeof(line)) {
                line[q++] = '_';
            }
            line[q] = '\0';
            gui_fill(X0, fy, g_theme.surf_w - 16, (uint32_t)ch, bg);
            gui_text_small(X0, fy, line, acc, (int32_t)bg);
        }
    }
    draw_ime_panel();
}

/* ---- キー ---- */
static void on_key(int c) {
    status[0] = '\0';
    load_note();
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (c == KEY_F6) {
        save_note();
        return;
    }
    if (c == K_CTRL_V) {
        paste_clipboard();
        return;
    }
    if (c == 0x1B) { /* Esc: 内蔵版の実効挙動に合わせ、
                      * 変換中なら取り消し、それ以外は
                      * 終わってターミナルへ戻る (検索入力
                      * 中でも同じ)。 */
        if (ime.active) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_CANCEL;
            (void)gui_ime(&ime);
            return;
        }
        gui_exit(0);
    }
    if (c == K_CTRL_Z) {
        undo_apply();
        return;
    }
    if (c == K_CTRL_Y) {
        redo_apply();
        return;
    }
    if (c == K_CTRL_F) {
        find_stage = 1;
        find_replace = 0;
        find_len = 0;
        find_buf[0] = '\0';
        return;
    }
    if (c == K_CTRL_H) {
        find_stage = 1;
        find_replace = 1;
        find_len = 0;
        find_buf[0] = '\0';
        return;
    }
    if (find_stage > 0) {
        char *b2 = find_stage == 1 ? find_buf : repl_buf;
        size_t *blen = find_stage == 1 ? &find_len : &repl_len;
        if (c == '\n' || c == '\r') {
            b2[*blen] = '\0';
            if (find_stage == 1) {
                s_cpy(find_term, find_buf, sizeof(find_term));
                if (find_replace) {
                    find_stage = 2;
                    repl_len = 0;
                    repl_buf[0] = '\0';
                } else {
                    find_stage = 0;
                    if (find_next() >= 0) {
                        gui_log("notes: found");
                    } else {
                        set_status("Not found", "見つかりませんでした");
                    }
                }
            } else {
                find_stage = 0;
                int n = replace_all();
                char log[64];
                log[0] = '\0';
                g_strcat(log, "notes: replaced ");
                char *e = g_append_u32(log + g_strlen(log),
                                       (uint32_t)n);
                (void)e;
                g_strcat(log, " occurrence(s)");
                gui_log(log);
            }
        } else if (c == '\b' || c == 0x7F) {
            if (*blen > 0) {
                (*blen)--;
            }
        } else if (c >= 32 && c <= 126) {
            if (*blen + 1 < 64) {
                b2[(*blen)++] = (char)c;
            }
        }
        return;
    }
    if (ime_feed_key(c)) {
        return;
    }
    if (c == KEY_LEFT) {
        if (cursor_ > 0) {
            cursor_--;
        }
        return;
    }
    if (c == KEY_RIGHT) {
        if (cursor_ < len_) {
            cursor_++;
        }
        return;
    }
    if (c == KEY_UP) {
        size_t col = 0;
        size_t i = cursor_;
        while (i > 0 && buf[i - 1] != '\n') {
            i--;
            col++;
        }
        if (i == 0) {
            return;
        }
        i--; /* skip the newline */
        size_t prev_start = i;
        while (prev_start > 0 && buf[prev_start - 1] != '\n') {
            prev_start--;
        }
        size_t prev_len = i - prev_start;
        cursor_ = prev_start + (col < prev_len ? col : prev_len);
        return;
    }
    if (c == KEY_DOWN) {
        size_t i = cursor_;
        size_t line_start = i;
        while (line_start > 0 && buf[line_start - 1] != '\n') {
            line_start--;
        }
        size_t col = i - line_start;
        while (i < len_ && buf[i] != '\n') {
            i++;
        }
        if (i >= len_) {
            return;
        }
        i++;
        size_t next_end = i;
        while (next_end < len_ && buf[next_end] != '\n') {
            next_end++;
        }
        size_t next_len = next_end - i;
        cursor_ = i + (col < next_len ? col : next_len);
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (cursor_ > 0) {
            undo_push(2);
            for (size_t i = cursor_ - 1; i < len_; i++) {
                buf[i] = buf[i + 1];
            }
            len_--;
            cursor_--;
            buf[len_] = '\0';
            dirty = 1;
            saved = 0;
        }
        return;
    }
    if (c == K_CTRL_C || c == K_CTRL_X) {
        copy_or_cut_line(c == K_CTRL_X);
        return;
    }
    if (c == '\n' || c == '\r') {
        insert_byte('\n');
        return;
    }
    if (c >= 32 && c <= 126) {
        insert_byte((char)c);
        return;
    }
}

/* ---- クリック ---- */
static void on_click(int x, int y) {
    status[0] = '\0';
    load_note();
    /* IME 候補パネルの行クリックで選択 (内蔵版と同じ)。 */
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / cell_h();
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
        }
        return;
    }
    /* ツールバー (内蔵版と同じ経路)。 */
    int by = Y0 + cell_h() + 2;
    if (y >= by && y < by + cell_h()) {
        static const int nkeys[5] = {0, K_CTRL_Z, K_CTRL_Y,
                                     K_CTRL_F, K_CTRL_H};
        for (int i = 0; i < 5; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i == 0) {
                    save_note();
                } else {
                    on_key(nkeys[i]);
                }
                return;
            }
        }
    }
}

void app_main(void) {
    gui_log("notes: isolated app started");
    ime_query();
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
