/* PrismOS — 文書 (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_docs / Docs のキー・
 * クリック処理) と同じ表示と操作を、自分のアドレス空間
 * で動くゲストとして実装し直したもの。純粋ロジックは
 * shell/doc.c、.docx の読み書きは shell/docx.c
 * (+ xml.c / zip.c) をカーネルとホストテストと共有の
 * ままゲストにも組み込む (スライドの .pptx と同じ形)。
 * 文書・取り消し履歴・検索置換の状態はゲスト側が保持
 * し、ファイル (doc.txt / doc.docx) はターンごとに
 * 読み書きして開いたままにしない。読み取りは無変換
 * (GUI_FILES の READ_RAW) で、名前を取る操作はすべて
 * シェル側の保護ファイル検査を通る。書き出しも保護
 * 検査つきの経路 (GUI_FILE_WRITE) を使う。.docx 変換
 * 自体は純粋ロジックなのでゲスト内で行い、副作用は
 * 検査済みの書き出しだけに限る。印刷経路は内蔵版にも
 * 無い (書き出しが .docx のみ)。
 *
 * 日本語入力は委譲型 (GUI_IME = 43、変換エンジンは
 * シェル側) で、候補パネルはこのゲストのサーフェス
 * 内に描く。貼り付けはシェル保持のクリップボード
 * (GUI_TEXTCLIP = 44) を使う。太字区間と見出し 2 の
 * 太字は、TEXT_AA の px に太字ビットを足す ABI 拡張
 * (第 9 バッチ) で内蔵版の太字マスター描画を再現する。
 *
 * Esc の扱いは内蔵版の実効挙動に合わせる: 変換中なら
 * 取り消し、それ以外は (検索置換の入力中でも) 終わって
 * ターミナルへ戻る (内蔵版の入力側 Esc 分岐はデスク
 * トップ側の Esc 前処理に先に取られて届かない)。
 *
 * 内蔵版との差 (正直な範囲): 取り消し/やり直しが空の
 * ときと置換結果の通知 (トースト) はゲストからは出せ
 * ないため、状態行の表示で代える (操作自体は同じ)。
 * ゲストのログには "[app] " 接頭辞が付く。
 */
/* 共有ロジック (docx.c 等) が <string.h> を引き、ホストの
 * 強化版インラインと自前の定義が衝突するため、この翻訳単位
 * では強化を切る (ゲストは nostdlib で libc を使わない)。 */
#undef _FORTIFY_SOURCE
#define _FORTIFY_SOURCE 0
#include "guilib.h"

/* guilib が持たない libc 小物 (共有ロジックが使う分だけ)。 */
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i]) {
            return x[i] < y[i] ? -1 : 1;
        }
    }
    return 0;
}

int strcmp(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == '\0') {
            return (unsigned char)a[i] - (unsigned char)b[i];
        }
    }
    return 0;
}

char *strcpy(char *dst, const char *src) {
    char *d = dst;
    while (*src != '\0') {
        *d++ = *src++;
    }
    *d = '\0';
    return dst;
}

char *strstr(const char *hay, const char *needle) {
    if (*needle == '\0') {
        return (char *)hay;
    }
    for (const char *h = hay; *h != '\0'; h++) {
        const char *a = h;
        const char *b = needle;
        while (*a != '\0' && *b != '\0' && *a == *b) {
            a++;
            b++;
        }
        if (*b == '\0') {
            return (char *)h;
        }
    }
    return NULL;
}

void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d == s) {
        return dst;
    }
    if (d < s) {
        for (size_t i = 0; i < n; i++) {
            d[i] = s[i];
        }
    } else {
        for (size_t i = n; i > 0; i--) {
            d[i - 1] = s[i - 1];
        }
    }
    return dst;
}

#include "../shell/doc.h"
#include "../shell/doc.c"
#include "../shell/docx.h"
#include "../shell/xml.c"
#include "../shell/deflate.c"
/* inflate.c は deflate.c と同じ名前の静的表を持つため、
 * 1 つの翻訳単位に含める間だけ名前をずらす。 */
#define LENGTH_BASE INF_LENGTH_BASE
#define LENGTH_EXTRA INF_LENGTH_EXTRA
#define DIST_BASE INF_DIST_BASE
#define DIST_EXTRA INF_DIST_EXTRA
#include "../shell/inflate.c"
#undef LENGTH_BASE
#undef LENGTH_EXTRA
#undef DIST_BASE
#undef DIST_EXTRA
#include "../shell/zip.c"
#include "../shell/docx.c"

/* 内蔵版の寸法 (kernel/desktop.c と同じ値)。 */
#define X0 8 /* text_x() の内容相対 */
#define Y0 8 /* text_y() の内容相対 */
#define IO_CAP 16384 /* PRISM_VFS_MAX_APP_FILE_SIZE */

/* デスクトップの特殊コード (keyboard.h / desktop.h と
 * 同じ値)。 */
#define K_CTRL_E 0xA8 /* PRISM_KEY_CTRL_E */
#define K_CTRL_R 0xA9 /* PRISM_KEY_CTRL_R */
#define K_CTRL_V 0xA2 /* PRISM_KEY_CTRL_V */
#define K_CTRL_F 0xB5 /* CTRL_LETTER_BASE + ('f' - 'a') */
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

static int s_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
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

/* ---- 状態 (内蔵版の docs_* に対応) ---- */
static doc_state doc;
static int loaded;
static int dirty;
static int saved;
static int fmt_pending; /* '\' の次キーで書式設定 */
static int btn_x[7];
static int btn_w[7];
static char status[96];

/* ---- 取り消し (内蔵版 docs_history_* と同じ) ---- */
#define UNDO_DEPTH 6
static doc_state undo_stack[UNDO_DEPTH];
static int undo_count;
static doc_state redo_state;
static int redo_valid;

static void history_push(void) {
    if (undo_count > 0) {
        doc_state *top = &undo_stack[undo_count - 1];
        if (top->len == doc.len &&
            memcmp(top->buf, doc.buf, doc.len) == 0) {
            return;
        }
    }
    if (undo_count == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) {
            undo_stack[i - 1] = undo_stack[i];
        }
        undo_count--;
    }
    undo_stack[undo_count++] = doc;
    redo_valid = 0;
}

static void undo_apply(void) {
    if (undo_count == 0) {
        s_cpy(status, L("Nothing to undo",
                        "取り消せる操作がありません"),
              sizeof(status));
        return;
    }
    redo_state = doc;
    redo_valid = 1;
    doc = undo_stack[--undo_count];
    dirty = 1;
    saved = 0;
    gui_log("docs: undo");
}

static void redo_apply(void) {
    if (!redo_valid) {
        s_cpy(status, L("Nothing to redo",
                        "やり直せる操作がありません"),
              sizeof(status));
        return;
    }
    if (undo_count < UNDO_DEPTH) {
        undo_stack[undo_count++] = doc;
    }
    doc = redo_state;
    redo_valid = 0;
    dirty = 1;
    saved = 0;
    gui_log("docs: redo");
}

/* ---- 検索置換 (内蔵版 docs_fr_* と同じ) ---- */
static int fr_stage; /* 0 = off, 1 = find, 2 = replace */
static char fr_find[48];
static char fr_repl[48];
static int fr_len;
static char fr_buf[DOC_MAX + 1];

static void fr_show(void) {
    const char *lab = fr_stage == 1 ? L("Find: ", "検索: ")
                                    : L("Replace with: ", "置換: ");
    const char *val = fr_stage == 1 ? fr_find : fr_repl;
    size_t p = 0;
    while (*lab != '\0' && p + 1 < sizeof(status)) {
        status[p++] = *lab++;
    }
    while (*val != '\0' && p + 1 < sizeof(status)) {
        status[p++] = *val++;
    }
    status[p] = '\0';
}

static void fr_execute(void) {
    size_t fl = 0;
    while (fr_find[fl] != '\0') {
        fl++;
    }
    if (fl == 0 || doc.len == 0) {
        return;
    }
    history_push();
    size_t op = 0;
    int replaced = 0;
    size_t k = 0;
    while (k < doc.len) {
        size_t m = 0;
        while (m < fl && k + m < doc.len &&
               doc.buf[k + m] == fr_find[m]) {
            m++;
        }
        if (m == fl) {
            replaced++;
            for (size_t r = 0; fr_repl[r] != '\0' && op < DOC_MAX;
                 r++) {
                fr_buf[op++] = fr_repl[r];
            }
            k += fl;
        } else {
            if (op < DOC_MAX) {
                fr_buf[op++] = doc.buf[k];
            }
            k++;
        }
    }
    fr_buf[op] = '\0';
    for (size_t i = 0; i <= op; i++) {
        doc.buf[i] = fr_buf[i];
    }
    doc.len = op;
    if (doc.cursor > op) {
        doc.cursor = op;
    }
    if (replaced > 0) {
        dirty = 1;
        saved = 0;
    }
    {
        char log[48];
        log[0] = '\0';
        g_strcat(log, "docs: replaced ");
        g_append_u32(log + g_strlen(log), (uint32_t)replaced);
        gui_log(log);
    }
    s_cpy(status, replaced > 0 ? L("Replaced", "置換しました")
                               : L("Not found",
                                   "見つかりませんでした"),
          sizeof(status));
}

static void fr_key(int c) {
    char *buf = fr_stage == 1 ? fr_find : fr_repl;
    if (c == '\n' || c == '\r') {
        buf[fr_len] = '\0';
        if (fr_stage == 1) {
            fr_stage = 2;
            fr_len = 0;
            while (fr_repl[fr_len] != '\0') {
                fr_len++;
            }
            fr_show();
        } else {
            fr_stage = 0;
            status[0] = '\0';
            fr_execute();
        }
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (fr_len > 0) {
            buf[--fr_len] = '\0';
        }
        fr_show();
        return;
    }
    if (c >= 32 && c <= 126 && fr_len < 47) {
        buf[fr_len++] = (char)c;
        buf[fr_len] = '\0';
        fr_show();
        return;
    }
    /* Esc は on_key 側で処理する (内蔵版の実効挙動)。
     * それ以外のキーは内蔵版と同じく飲み込む。 */
}

/* ---- ファイル (ターンごとに読み書きする) ---- */
/* 無変換の読み取り。戻り値は長さ (無ければ 0)。 */
static size_t read_raw(const char *name, char *buf, size_t cap) {
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)buf;
    io.cap = (uint32_t)cap;
    s_cpy(io.name, name, sizeof(io.name));
    if (gui_files(&io) != 0 || io.result != 0) {
        return 0;
    }
    return io.len;
}

static int file_exists(const char *name) {
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_GET_STATE;
    if (gui_files(&io) != 0) {
        return 0;
    }
    uint32_t count = io.count;
    for (uint32_t i = 0; i < count; i++) {
        g_memset(&io, 0, sizeof(io));
        io.op = GUI_FILES_GET_ENTRY;
        io.index = i;
        if (gui_files(&io) != 0) {
            return 0;
        }
        if (s_eq(io.name, name)) {
            return 1;
        }
    }
    return 0;
}

static char load_buf[IO_CAP + 1];

static void load_doc(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    dirty = 0;
    saved = 0;
    fmt_pending = 0;
    status[0] = '\0';
    doc_clear(&doc);
    /* 初期サンプルが未編集で残っている場合は、表示言語に
     * 合わせたサンプルに差し替える (内蔵版と同じ)。 */
    static const char default_en[] =
        "# Welcome to Docs\n"
        "## Getting started\n"
        "Type text, then use \\ and a key to set the format:\n"
        "- \\ then 1 for a big heading\n"
        "- \\ then 2 for a smaller heading\n"
        "- \\ then - for a bullet line\n"
        "This is **bold text** inside a plain line.\n";
    int exists = file_exists("doc.txt");
    size_t len = 0;
    if (exists) {
        len = read_raw("doc.txt", load_buf, IO_CAP);
        load_buf[len] = '\0';
    }
    if (exists && len > 0 &&
        !(LANG_JA && len == strlen(default_en) &&
          memcmp(load_buf, default_en, len) == 0)) {
        doc_load(&doc, load_buf, len);
    } else if (!exists ||
               (LANG_JA && exists && len == strlen(default_en) &&
                memcmp(load_buf, default_en, len) == 0)) {
        /* 初回はサンプル文を入れる (内蔵版と同じ)。 */
        const char *sample =
            LANG_JA
                ? "# Prism Office ドキュメント\n"
                  "これはサンプル文書です。自由に編集してください。\n"
                  "## 使い方\n"
                  "- 上のボタンで見出しや箇条書きを設定できます\n"
                  "- F6 で doc.txt に保存します\n"
                  "- Ctrl+E で .docx に書き出します\n"
                : "# Prism Office Document\n"
                  "This is a sample document. Edit it freely.\n"
                  "## How to use\n"
                  "- Use the buttons above for headings and bullets\n"
                  "- F6 saves to doc.txt\n"
                  "- Ctrl+E exports to .docx\n";
        doc_load(&doc, sample, strlen(sample));
    }
}

static void save_doc(void) {
    load_doc();
    if (gui_file_write("doc.txt", doc.buf, doc.len) != 0) {
        gui_log("docs: save failed");
        return;
    }
    dirty = 0;
    saved = 1;
    gui_log("docs: saved doc.txt");
}

static void export_docx(void) {
    load_doc();
    static uint8_t out[IO_CAP];
    int n = docx_export(doc.buf, doc.len, out, sizeof(out));
    if (n < 0) {
        gui_log("docs: export failed (too big for the file limit)");
        return;
    }
    if (gui_file_write("doc.docx", out, (size_t)n) != 0) {
        gui_log("docs: export failed (write)");
        return;
    }
    char log[64];
    log[0] = '\0';
    g_strcat(log, "docs: exported doc.docx (");
    char *e = g_append_u32(log + g_strlen(log), (uint32_t)n);
    (void)e;
    g_strcat(log, " bytes)");
    gui_log(log);
}

static void import_docx(void) {
    load_doc();
    static char raw[IO_CAP + 1];
    size_t len = read_raw("doc.docx", raw, IO_CAP);
    if (len == 0) {
        gui_log("docs: import failed (no doc.docx)");
        return;
    }
    static char text[IO_CAP + 1];
    int n = docx_import((const uint8_t *)raw, len, text,
                        sizeof(text));
    if (n < 0) {
        gui_log("docs: import failed");
        return;
    }
    doc_load(&doc, text, (size_t)n);
    dirty = 1;
    saved = 0;
    gui_log("docs: imported doc.docx");
}

/* ---- IME (状態はシェル保持、表示はゲスト側) ---- */
static gui_ime_io ime;

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

/* 確定文字列の挿入 (内蔵版 docs_insert_text と同じ)。 */
static void insert_text(const char *text) {
    history_push();
    for (size_t i = 0; text[i] != '\0'; i++) {
        doc_insert_char(&doc, text[i]);
    }
    dirty = 1;
    saved = 0;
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
static int text_cols(void) {
    int w = (int)g_theme.surf_w;
    if (w < 16) {
        return 0;
    }
    return (w - 16) / cell_w();
}
static int text_rows(void) {
    int h = (int)g_theme.surf_h;
    if (h < 16) {
        return 0;
    }
    return (h - 16) / cell_h();
}

/* 本文セグメントを AA で描く (内蔵版 draw_doc_segments_b
 * と同じ)。太字は太字ビットつきの呼び出しで描く。 */
static uint32_t draw_segments_b(uint32_t x, uint32_t y,
                                const char *text, size_t len,
                                uint32_t fg, uint32_t bg,
                                int scale, int force_bold) {
    int px = (int)g_theme.aa_body_px * scale;
    size_t pos = 0;
    uint32_t cx = x;
    while (pos < len) {
        size_t ss = 0;
        size_t sl = 0;
        int bold = 0;
        if (!doc_next_segment(text, len, pos, &ss, &sl, &bold)) {
            break;
        }
        char seg[DOC_LINE_MAX + 1];
        size_t n = sl < sizeof(seg) - 1 ? sl : sizeof(seg) - 1;
        for (size_t i = 0; i < n; i++) {
            seg[i] = text[ss + i];
        }
        seg[n] = '\0';
        cx += gui_text_aa_b(cx, y, seg, fg, (int32_t)bg,
                            (uint32_t)px, bold || force_bold);
        pos = ss + sl + (bold ? 2 : 0);
    }
    return cx;
}

/* キャレット位置用: 接頭辞の AA 描画幅 (内蔵版
 * doc_prefix_width_aa と同じ)。 */
static uint32_t prefix_width_aa(const char *text, size_t len,
                                int scale) {
    int px = (int)g_theme.aa_body_px * scale;
    uint32_t w = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t ss = 0;
        size_t sl = 0;
        int bold = 0;
        if (!doc_next_segment(text, len, pos, &ss, &sl, &bold)) {
            break;
        }
        char seg[DOC_LINE_MAX + 1];
        size_t n = sl < sizeof(seg) - 1 ? sl : sizeof(seg) - 1;
        for (size_t i = 0; i < n; i++) {
            seg[i] = text[ss + i];
        }
        seg[n] = '\0';
        w += gui_text_aa_w_b(seg, (uint32_t)px, bold);
        pos = ss + sl + (bold ? 2 : 0);
    }
    return w;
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
    load_doc();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    int ch = cell_h();
    gui_clear(bg);
    gui_text_small(X0, Y0, L("Docs - doc.txt", "ドキュメント - doc.txt"),
                   acc, (int32_t)bg);
    /* ツールバー (内蔵版と同じ)。 */
    {
        static const char *const tb_en[7] = {
            "H1", "H2", "H3", "Bullet", "Plain", "Save",
            "Export"};
        static const char *const tb_ja[7] = {
            "見出し1", "見出し2", "見出し3", "箇条書き",
            "標準", "保存", "書き出し"};
        uint32_t bx = X0;
        uint32_t by = (uint32_t)(Y0 + ch + 2);
        for (int i = 0; i < 7; i++) {
            const char *s = LANG_JA ? tb_ja[i] : tb_en[i];
            uint32_t bw = gui_text_aa_w(s, g_theme.aa_body_px) +
                          16;
            btn_x[i] = (int)bx;
            btn_w[i] = (int)bw;
            uint32_t face =
                gui_hover((int)bx, (int)by, (int)bw, ch - 2)
                    ? g_theme.hover
                    : g_theme.title_bg;
            gui_fill(bx, by, bw, (uint32_t)(ch - 2), face);
            gui_text_small(bx + 8, by - 1, s, fg, (int32_t)face);
            bx += bw + 6;
        }
    }
    int cols = text_cols();
    int rows = text_rows() - 3;
    if (rows < 1) {
        rows = 1;
    }
    size_t total_rows = doc_line_count(&doc);
    size_t cur_row = doc_cursor_row(&doc);
    size_t cur_col = doc_cursor_col(&doc);
    /* 表示行数 (見出し 1 は 2 行分)。カーソルの表示行と
     * 先頭の表示行を内蔵版と同じに求める。 */
    size_t cur_disp = 0;
    for (size_t r = 0; r < cur_row && r < total_rows; r++) {
        size_t s = 0;
        size_t e = 0;
        if (!doc_line_bounds(&doc, r, &s, &e)) {
            break;
        }
        char tmp[8];
        size_t tl = e - s < sizeof(tmp) - 1 ? e - s
                                           : sizeof(tmp) - 1;
        for (size_t i = 0; i < tl; i++) {
            tmp[i] = doc.buf[s + i];
        }
        tmp[tl] = '\0';
        cur_disp += doc_classify_line(tmp) == DOC_LINE_H1 ? 2 : 1;
    }
    size_t top_disp = 0;
    if (cur_disp >= (size_t)rows) {
        top_disp = cur_disp - (size_t)rows + 1;
    }
    size_t disp = 0;
    for (size_t r = 0; r < total_rows; r++) {
        size_t s = 0;
        size_t e = 0;
        if (!doc_line_bounds(&doc, r, &s, &e)) {
            break;
        }
        char line[DOC_LINE_MAX + 1];
        size_t ll = e - s;
        if (ll > (size_t)cols) {
            ll = (size_t)cols;
        }
        if (ll > sizeof(line) - 1) {
            ll = sizeof(line) - 1;
        }
        for (size_t i = 0; i < ll; i++) {
            line[i] = doc.buf[s + i];
        }
        line[ll] = '\0';
        doc_line_type type = doc_classify_line(line);
        size_t marker = doc_line_marker_len(line);
        int scale = type == DOC_LINE_H1 ? 2 : 1;
        size_t height = type == DOC_LINE_H1 ? 2 : 1;
        if (disp + height > top_disp && disp < top_disp + (size_t)rows) {
            uint32_t py =
                (uint32_t)(Y0 + (int)(disp - top_disp + 2) * ch);
            uint32_t c = fg;
            if (type == DOC_LINE_H1 || type == DOC_LINE_H3) {
                c = acc;
            }
            const char *text = line + marker;
            size_t tlen = ll - marker;
            if (type == DOC_LINE_H2) {
                /* 見出し 2: 行全体を太字で描く。 */
                draw_segments_b(X0, py, text, tlen, c, bg, 1, 1);
            } else {
                draw_segments_b(X0, py, text, tlen, c, bg, scale,
                                0);
            }
            if (r == cur_row) {
                size_t dcol = cur_col;
                if (marker > 0) {
                    dcol = cur_col >= marker ? cur_col - marker : 0;
                }
                if (dcol > tlen) {
                    dcol = tlen;
                }
                /* キャレット x は接頭辞の AA 実幅で求める。 */
                int px = (int)g_theme.aa_body_px * scale;
                uint32_t cx = (uint32_t)X0 +
                              prefix_width_aa(text, dcol, scale);
                int cw = px / 2;
                size_t cs = dcol;
                if (dcol < tlen) {
                    while (cs > 0 && (text[cs] & 0xC0) == 0x80) {
                        cs--;
                    }
                    uint32_t cp = 0;
                    int nb = u8_decode(text + cs, tlen - cs, &cp);
                    if (nb > 0) {
                        /* 内蔵版の aa_cp_advance に相当する
                         * 1 文字分の実幅をシェルに測らせる。 */
                        char one[5];
                        int m = nb > 4 ? 4 : nb;
                        for (int i = 0; i < m; i++) {
                            one[i] = text[cs + i];
                        }
                        one[m] = '\0';
                        cw = (int)gui_text_aa_w(one, (uint32_t)px);
                    }
                }
                gui_fill(cx, py, (uint32_t)cw,
                         (uint32_t)(height * (size_t)ch), fg);
                if (dcol < tlen && cs == dcol) {
                    uint32_t cp = 0;
                    int nb = u8_decode(text + cs, tlen - cs, &cp);
                    if (nb > 0) {
                        char one[5];
                        int m = nb > 4 ? 4 : nb;
                        for (int i = 0; i < m; i++) {
                            one[i] = text[cs + i];
                        }
                        one[m] = '\0';
                        gui_text_aa(cx, py, one, bg, -1,
                                    (uint32_t)px);
                    }
                }
            }
        }
        disp += height;
    }
    if (total_rows == 0 || cur_row == total_rows) {
        uint32_t py =
            (uint32_t)(Y0 + (int)(cur_disp - top_disp + 2) * ch);
        gui_fill((uint32_t)X0, py,
                 (uint32_t)(g_theme.aa_body_px / 2), (uint32_t)ch,
                 fg);
    }
    if (status[0] != '\0') {
        gui_text_small(X0,
                       (uint32_t)(Y0 + (text_rows() - 2) * ch),
                       status, acc, (int32_t)bg);
    }
    const char *foot;
    if (fmt_pending) {
        foot = L("Format: 1=H1 2=H2 3=H3 -=bullet 0=plain", "書式: 1=見出し1 2=見出し2 3=見出し3 -=箇条書き 0=通常");
    } else if (dirty) {
        foot = L("F6 = save (unsaved)  \\ + key = format  Ctrl+E = .docx",
                 "F6 = 保存 (未保存)  \\ + キー = 書式  Ctrl+E = .docx");
    } else if (saved) {
        foot = L("Saved to doc.txt  \\ + key = format  Ctrl+E = .docx",
                 "doc.txt に保存しました  \\ + キー = 書式  Ctrl+E = .docx");
    } else {
        foot = L("F6 = save  \\ + key = format  Ctrl+E = .docx  Ctrl+R = import",
                 "F6 = 保存  \\ + キー = 書式  Ctrl+E = .docx  Ctrl+R = 読み込み");
    }
    gui_text_small(X0, (uint32_t)(Y0 + (text_rows() - 1) * ch),
                   foot, dirty ? acc : g_theme.dim, (int32_t)bg);
    draw_ime_panel();
}

/* ---- キー ---- */
static void on_key(int c) {
    load_doc();
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (c == KEY_F6) {
        save_doc();
        return;
    }
    if (c == K_CTRL_E) {
        export_docx();
        return;
    }
    if (c == K_CTRL_R) {
        import_docx();
        return;
    }
    if (c == K_CTRL_V) {
        static char clip[GUI_TEXTCLIP_MAX + 1];
        long n = gui_textclip_get(clip, sizeof(clip));
        if (n > 0) {
            insert_text(clip);
            gui_log("docs: pasted");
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
    if (fr_stage > 0) {
        fr_key(c);
        return;
    }
    if (c == K_CTRL_F) {
        fr_stage = 1;
        fr_len = 0;
        while (fr_find[fr_len] != '\0') {
            fr_len++;
        }
        fr_show();
        return;
    }
    if (c == K_CTRL_Z) {
        undo_apply();
        return;
    }
    if (c == K_CTRL_Y) {
        redo_apply();
        return;
    }
    if (fmt_pending) {
        if (c == '1' || c == '2' || c == '3' || c == '-' ||
            c == '0') {
            doc_line_type kind = DOC_LINE_PLAIN;
            if (c == '1') {
                kind = DOC_LINE_H1;
            } else if (c == '2') {
                kind = DOC_LINE_H2;
            } else if (c == '3') {
                kind = DOC_LINE_H3;
            } else if (c == '-') {
                kind = DOC_LINE_BULLET;
            }
            history_push();
            doc_set_line_type(&doc, kind);
            dirty = 1;
            saved = 0;
            fmt_pending = 0;
            return;
        }
        if (c == '\\') {
            /* バックスラッシュ 2 つで 1 つ入力する。 */
            fmt_pending = 0;
            history_push();
            doc_insert_char(&doc, '\\');
            dirty = 1;
            saved = 0;
            return;
        }
        /* それ以外のキー: 書式指定を取り消し、先に '\' を
         * 入れてから下の処理へ落とす (内蔵版と同じ)。 */
        fmt_pending = 0;
        history_push();
        doc_insert_char(&doc, '\\');
        dirty = 1;
        saved = 0;
    }
    if (c == '\\') {
        fmt_pending = 1;
        return;
    }
    if (c == KEY_LEFT) {
        doc_cursor_left(&doc);
        return;
    }
    if (c == KEY_RIGHT) {
        doc_cursor_right(&doc);
        return;
    }
    if (c == KEY_UP) {
        size_t row = doc_cursor_row(&doc);
        if (row == 0) {
            return;
        }
        size_t col = doc_cursor_col(&doc);
        size_t s = 0;
        size_t e = 0;
        if (!doc_line_bounds(&doc, row - 1, &s, &e)) {
            return;
        }
        size_t len = e - s;
        doc.cursor = s + (col < len ? col : len);
        return;
    }
    if (c == KEY_DOWN) {
        size_t row = doc_cursor_row(&doc);
        size_t col = doc_cursor_col(&doc);
        size_t total = doc_line_count(&doc);
        if (row + 1 >= total) {
            return;
        }
        size_t s = 0;
        size_t e = 0;
        if (!doc_line_bounds(&doc, row + 1, &s, &e)) {
            return;
        }
        size_t len = e - s;
        doc.cursor = s + (col < len ? col : len);
        return;
    }
    if (ime_feed_key(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        history_push();
        doc_backspace(&doc);
        dirty = 1;
        saved = 0;
        return;
    }
    if (c == '\n' || c == '\r') {
        history_push();
        doc_insert_newline(&doc);
        dirty = 1;
        saved = 0;
        return;
    }
    if (c >= 32 && c <= 126) {
        history_push();
        doc_insert_char(&doc, (char)c);
        dirty = 1;
        saved = 0;
        return;
    }
}

/* ---- クリック ---- */
static void on_click(int x, int y) {
    load_doc();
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
    /* ツールバーのクリック (内蔵版と同じ)。 */
    int by = Y0 + cell_h() + 2;
    if (y >= by && y < by + cell_h()) {
        for (int i = 0; i < 7; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i <= 4) {
                    static const doc_line_type kinds[5] = {
                        DOC_LINE_H1, DOC_LINE_H2, DOC_LINE_H3,
                        DOC_LINE_BULLET, DOC_LINE_PLAIN};
                    history_push();
                    doc_set_line_type(&doc, kinds[i]);
                    dirty = 1;
                    saved = 0;
                } else if (i == 5) {
                    save_doc();
                } else {
                    export_docx();
                }
                return;
            }
        }
    }
}

void app_main(void) {
    gui_log("docs: isolated app started");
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
