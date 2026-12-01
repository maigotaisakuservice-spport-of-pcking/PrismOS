/* PrismOS — テキストエディタ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_editor /
 * editor_handle_key) と同じ表示と操作を、自分の
 * アドレス空間で動くゲストとして実装し直したもの。
 * 本文・取り消し履歴・ファイル名入力の状態はゲスト
 * 側が保持し、ファイルはターンごとに読み書きして
 * 開いたままにしない。読み取りは無変換 (GUI_FILES
 * の READ_RAW) で、名前を取る操作はすべてシェル側の
 * 保護ファイル検査を通る: 保護ファイル (アカウント・
 * 設定・許可リスト・監査ログ・鍵ファイル等) はゲスト
 * 経由では開けず、保存もできない (内蔵版は同一
 * アドレス空間で直接触れたため、これは意図的に
 * 厳しくした側の差)。日本語入力は委譲型 (GUI_IME =
 * 43、変換エンジンはシェル側) で、候補パネルはこの
 * ゲストのサーフェス内に描く。貼り付けはシェル保持
 * のクリップボード (GUI_TEXTCLIP = 44) を使う。
 *
 * Esc の扱いは内蔵版の実効挙動に合わせる: ファイル名
 * 入力中でも Esc は (変換中でなければ) 終了して
 * ターミナルへ戻る (内蔵版の入力側 Esc 分岐はデスク
 * トップ側の Esc 前処理に先に取られて届かない)。
 */
#include "guilib.h"

/* 内蔵版の寸法 (kernel/desktop.c と同じ値)。 */
#define X0 8 /* text_x() の内容相対 */
#define Y0 8 /* text_y() の内容相対 */
#define TEXT_CAP 16384 /* PRISM_VFS_MAX_APP_FILE_SIZE */

/* デスクトップの特殊コード (desktop.c と同じ値)。 */
#define K_CTRL_G 0xB6
#define K_CTRL_V 0xA2
#define K_CTRL_Y 0xC8
#define K_CTRL_Z 0xC9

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

static int cp_adv(const char *s, int nb, int px) {
    char tmp[5];
    int n = nb > 4 ? 4 : nb;
    for (int i = 0; i < n; i++) {
        tmp[i] = s[i];
    }
    tmp[n] = '\0';
    return (int)gui_text_aa_w(tmp, (uint32_t)px);
}

/* ---- 状態 (内蔵版の editor_* に対応) ---- */
static char name_[32] = "edit.txt";
static int btn_x, btn_w, btn2_x, btn2_w;
static char buf[TEXT_CAP + 1];
static size_t len_;
static int loaded;
static int stage; /* 0 編集, 1 ファイル名入力 */
static char namebuf[32];
static char status[80];

static void set_status(const char *en, const char *ja) {
    s_cpy(status, L(en, ja), sizeof(status));
}

/* ---- 取り消し (内蔵版 editor_undo_* と同じ) ---- */
#define UNDO_DEPTH 8
static char undo_bufs[UNDO_DEPTH][TEXT_CAP + 1];
static size_t undo_lens[UNDO_DEPTH];
static int undo_count;
static int undo_group;
static int undo_run;
static char redo_buf[TEXT_CAP + 1];
static size_t redo_len;
static int redo_valid;

static void undo_push(int group) {
    if (group == undo_group && undo_count > 0 && undo_run < 24) {
        undo_run++;
        return;
    }
    if (undo_count > 0 &&
        undo_lens[undo_count - 1] == len_ &&
        s_cmpb(undo_bufs[undo_count - 1], buf, len_) == 0) {
        undo_group = group;
        undo_run = 0;
        return;
    }
    if (undo_count == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) {
            g_memcpy(undo_bufs[i - 1], undo_bufs[i], TEXT_CAP + 1);
            undo_lens[i - 1] = undo_lens[i];
        }
        undo_count--;
    }
    g_memcpy(undo_bufs[undo_count], buf, len_ + 1);
    undo_lens[undo_count] = len_;
    undo_count++;
    undo_group = group;
    undo_run = 0;
    redo_valid = 0;
}

static void undo_apply(void) {
    if (undo_count == 0) {
        set_status("Nothing to undo.", "取り消せる操作がありません");
        return;
    }
    g_memcpy(redo_buf, buf, len_ + 1);
    redo_len = len_;
    redo_valid = 1;
    undo_count--;
    len_ = undo_lens[undo_count];
    g_memcpy(buf, undo_bufs[undo_count], len_ + 1);
    gui_log("editor: undo");
}

static void redo_apply(void) {
    if (!redo_valid) {
        set_status("Nothing to redo.", "やり直せる操作がありません");
        return;
    }
    if (undo_count == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) {
            g_memcpy(undo_bufs[i - 1], undo_bufs[i], TEXT_CAP + 1);
            undo_lens[i - 1] = undo_lens[i];
        }
        undo_count--;
    }
    g_memcpy(undo_bufs[undo_count], buf, len_ + 1);
    undo_lens[undo_count] = len_;
    undo_count++;
    len_ = redo_len;
    g_memcpy(buf, redo_buf, len_ + 1);
    redo_valid = 0;
    gui_log("editor: redo");
}

/* ---- ファイル (ターンごとに読み書きする) ---- */
/* 読み取り。0 = 成功 (無いファイルは空で成功)、
 * -13 = 保護ファイル、その他の負は失敗。 */
static int load_file(void) {
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)buf;
    io.cap = TEXT_CAP;
    s_cpy(io.name, name_, sizeof(io.name));
    int rc = gui_files(&io);
    if (rc != 0) {
        return rc;
    }
    if (io.result != 0) {
        return -1;
    }
    len_ = io.len;
    if (len_ > TEXT_CAP) {
        len_ = TEXT_CAP;
    }
    buf[len_] = '\0';
    loaded = 1;
    return 0;
}

static void ensure_loaded(void) {
    if (!loaded) {
        (void)load_file();
        loaded = 1;
    }
}

static void save_file(void) {
    ensure_loaded();
    if (gui_file_write(name_, buf, len_) == 0) {
        set_status("Saved.", "保存しました");
        gui_log("editor: saved");
    } else {
        set_status("Save failed (file too large?).",
                   "保存に失敗しました (ファイルが大きすぎ?)");
    }
}

/* ---- IME (状態はシェル保持、表示はゲスト側) ---- */
static gui_ime_io ime;

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

/* 確定文字列を末尾へ追加 (内蔵版 editor_insert_text)。 */
static void insert_text(const char *text) {
    undo_push(1);
    for (size_t i = 0; text[i] != '\0'; i++) {
        if (len_ + 1 < sizeof(buf)) {
            buf[len_++] = text[i];
            buf[len_] = '\0';
        }
    }
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        insert_text(ime.commit);
    }
    return ime.consumed != 0;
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
    ensure_loaded();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    int ch = cell_h();
    gui_clear(bg);
    /* 見出し (内蔵版と同じ組み立て)。 */
    {
        char head[192];
        size_t p = 0;
        const char *parts[3] = {
            L("Text Editor - ", "テキストエディタ - "), name_,
            L(" - plain text files - F6 save, Ctrl+G open",
              " - テキストファイル編集 - F6 保存、Ctrl+G 開く")};
        if (stage == 1) {
            parts[1] = namebuf;
            parts[2] = L(" - type a file name, Enter opens",
                         " - ファイル名を入力、Enter で開く");
        }
        for (int k = 0; k < 3; k++) {
            const char *s = parts[k];
            while (*s != '\0' && p + 1 < sizeof(head)) {
                head[p++] = *s++;
            }
        }
        head[p] = '\0';
        gui_text_small(X0, Y0, head, acc, (int32_t)bg);
    }
    /* 保存ボタン (内蔵版と同じ位置)。 */
    {
        const char *sv = L("Save", "保存");
        uint32_t sw = gui_text_aa_w(sv, g_theme.aa_body_px) + 18;
        uint32_t sx = (uint32_t)((int)g_theme.surf_w - 8 - (int)sw);
        btn_x = (int)sx;
        btn_w = (int)sw;
        uint32_t face = gui_hover((int)sx, Y0, (int)sw, ch - 2)
                            ? g_theme.hover
                            : g_theme.title_bg;
        gui_fill(sx, Y0, sw, (uint32_t)(ch - 2), face);
        gui_text_small(sx + 9, Y0 - 1, sv, fg, (int32_t)face);
        const char *ov = L("Open", "開く");
        uint32_t ow = gui_text_aa_w(ov, g_theme.aa_body_px) + 18;
        uint32_t ox = sx - 8 - ow;
        btn2_x = (int)ox;
        btn2_w = (int)ow;
        uint32_t face2 = gui_hover((int)ox, Y0, (int)ow, ch - 2)
                             ? g_theme.hover
                             : g_theme.title_bg;
        gui_fill(ox, Y0, ow, (uint32_t)(ch - 2), face2);
        gui_text_small(ox + 9, Y0 - 1, ov, fg, (int32_t)face2);
    }
    /* 本文 (内蔵版と同じ: 行番号つき折り返し、最大 20 行、
     * 入力中の最終行は背景色で示す)。 */
    {
        int px = (int)g_theme.aa_body_px;
        int wrap_w = (int)g_theme.surf_w - 16 - 40;
        if (wrap_w < 40) {
            wrap_w = 40;
        }
        int row = 0;
        int lno = 1;
        int fresh = 1;
        size_t i = 0;
        static char line[TEXT_CAP + 1];
        while (row < 20) {
            size_t ls = i;
            int x = 0;
            int has = 0;
            while (i < len_ && buf[i] != '\n') {
                uint32_t cp = 0;
                int nb = u8_decode(buf + i, len_ - i, &cp);
                if (nb <= 0) {
                    nb = 1;
                    cp = (uint8_t)buf[i];
                }
                int adv = cp_adv(buf + i, nb, px);
                if (x + adv > wrap_w && has) {
                    break;
                }
                x += adv;
                has = 1;
                i += (size_t)nb;
            }
            int last = i >= len_;
            uint32_t py = (uint32_t)(Y0 + (row + 2) * ch);
            if (last) {
                gui_fill(X0, py, g_theme.surf_w - 16, (uint32_t)ch,
                         g_theme.title_bg);
            }
            if (fresh) {
                char nb2[6];
                int ni = 0;
                int v = lno;
                char rev[6];
                int ri = 0;
                while (v > 0 && ri < 5) {
                    rev[ri++] = (char)('0' + v % 10);
                    v /= 10;
                }
                if (ri == 0) {
                    rev[ri++] = '0';
                }
                while (ri > 0) {
                    nb2[ni++] = rev[--ri];
                }
                nb2[ni] = '\0';
                gui_text_aa((uint32_t)(X0 + 4), py, nb2,
                            g_theme.dim,
                            last ? -1 : (int32_t)bg, (uint32_t)px);
            }
            if (i > ls) {
                size_t n = i - ls;
                if (n > TEXT_CAP) {
                    n = TEXT_CAP;
                }
                for (size_t k = 0; k < n; k++) {
                    line[k] = buf[ls + k];
                }
                line[n] = '\0';
                gui_text_aa((uint32_t)(X0 + 40), py, line, fg,
                            last ? -1 : (int32_t)bg, (uint32_t)px);
            }
            row++;
            if (last) {
                break;
            }
            if (i < len_ && buf[i] == '\n') {
                i++;
                lno++;
                fresh = 1;
            } else {
                fresh = 0;
            }
        }
    }
    if (status[0] != '\0') {
        gui_text_small(X0, (uint32_t)(Y0 + 23 * ch), status, acc,
                       (int32_t)bg);
    }
    draw_ime_panel();
}

/* ---- キー ---- */
static void open_named(void) {
    if (namebuf[0] == '\0') {
        stage = 0;
        return;
    }
    char prev[32];
    s_cpy(prev, name_, sizeof(prev));
    s_cpy(name_, namebuf, sizeof(name_));
    loaded = 0;
    int rc = load_file();
    if (rc == -13) {
        /* 保護ファイルはゲスト経由では開けない。名前も
         * 元に戻し、前の内容を保持する。 */
        gui_log("editor: protected file refused");
        set_status("Cannot open a protected file",
                   "保護ファイルは開けません");
        s_cpy(name_, prev, sizeof(name_));
        loaded = 1;
    } else if (rc != 0) {
        set_status("Open failed", "開けませんでした");
        s_cpy(name_, prev, sizeof(name_));
        loaded = 1;
    } else {
        set_status("Opened.", "開きました");
        gui_log("editor: opened file");
    }
    stage = 0;
}

static void on_key(int c) {
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (c == KEY_F6) {
        save_file();
        return;
    }
    if (c == K_CTRL_V && stage == 0) {
        static char clip[GUI_TEXTCLIP_MAX + 1];
        long n = gui_textclip_get(clip, sizeof(clip));
        if (n > 0) {
            insert_text(clip);
            gui_log("editor: pasted");
        }
        return;
    }
    if (c == 0x1B) { /* Esc (実効挙動は本文頭の注記) */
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
    if (stage == 1) {
        if (c == '\n' || c == '\r') {
            open_named();
            return;
        }
        if (c == '\b' || c == 0x7F) {
            size_t n = g_strlen(namebuf);
            if (n > 0) {
                namebuf[n - 1] = '\0';
            }
            return;
        }
        if (c >= ' ' && c < 0x7F) {
            size_t n = g_strlen(namebuf);
            if (n + 1 < sizeof(namebuf)) {
                namebuf[n] = (char)c;
                namebuf[n + 1] = '\0';
            }
        }
        return;
    }
    if (c == K_CTRL_G) {
        s_cpy(namebuf, name_, sizeof(namebuf));
        stage = 1;
        return;
    }
    if (ime_feed_key(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (len_ > 0) {
            undo_push(2);
            len_--;
            buf[len_] = '\0';
        }
        return;
    }
    if (c == '\n' || c == '\r' || c == '\t' ||
        (c >= ' ' && c < 0x7F)) {
        if (len_ + 1 < sizeof(buf)) {
            undo_push(1);
            buf[len_++] = c == '\t' ? ' ' : (char)c;
            buf[len_] = '\0';
        }
        return;
    }
}

/* ---- クリック ---- */
static void on_click(int x, int y) {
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
    if (stage == 0 && y >= Y0 && y < Y0 + cell_h()) {
        if (x >= btn_x && x < btn_x + btn_w) {
            save_file();
            return;
        }
        if (x >= btn2_x && x < btn2_x + btn2_w) {
            on_key(K_CTRL_G);
            return;
        }
    }
}

void app_main(void) {
    gui_log("editor: isolated app started");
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
