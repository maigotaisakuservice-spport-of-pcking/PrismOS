/* PrismOS — PDF 編集 (分離ゲスト)
 *
 * 110 本プログラム第 20 弾。PDF の解析と書き出しは
 * kernel/pdfcore.c (自前実装) を取り込んで行う。
 * 複数 PDF からページを選んで結合、範囲抽出
 * (分割)、回転、削除、並び替え、スタンプ文字列の
 * 追記ができる。出力は xref を再生成した新しい
 * PDF として別名で書き出し、元ファイルは壊さない
 * (同名の上書きは確認を挟む)。
 *
 * 上限 (画面にも表示): 入力は 1 ファイル 64KB
 * まで、同時に 3 文書まで、出力ページ 128 まで、
 * 出力 192KB まで。暗号化 PDF は開けない。
 * 注釈・しおり・署名は出力へ引き継がない。
 * スタンプ文字列は ASCII のみ。
 */
#include "guilib.h"

/* 複数文書を同時に開くため pdfcore の上限を縮める。 */
#define PDF_MAX_OBJ 1024
#define PDF_MAX_PAGES 128
#define PDF_MAX_OUTLINE 8
#define PDF_STREAM_CAP (32 * 1024)
#define PDF_IMAGE_MAX_W 16
#define PDF_IMAGE_MAX_H 16

#include "../kernel/pdfcore.h"
#include "../kernel/pdfcore.c"
#include "../shell/inflate.c"
#include "../shell/sha3.c"
#include "../shell/mldsa.c"

/* pdfcore / ML-DSA が使う関数 (guilib には無い)。 */
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = (const uint8_t *)a;
    const uint8_t *y = (const uint8_t *)b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    }
    return 0;
}
void *__memset_chk(void *dst, int v, size_t n, size_t cap) {
    (void)cap;
    return memset(dst, v, n);
}
void *__memcpy_chk(void *dst, const void *src, size_t n,
                   size_t cap) {
    (void)cap;
    return memcpy(dst, src, n);
}
void *__memmove_chk(void *dst, const void *src, size_t n,
                    size_t cap) {
    (void)cap;
    return memmove(dst, src, n);
}
void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        for (size_t i = 0; i < n; i++) d[i] = s[i];
    } else {
        for (size_t i = n; i > 0; i--) d[i - 1] = s[i - 1];
    }
    return dst;
}

#define MAX_FILES 64
#define MAX_DOCS 3
#define DOC_CAP (64 * 1024)
#define OUT_CAP (192 * 1024)
#define MAX_ENTRIES 128
#define STAMP_CAP 40

enum {
    MODE_FILES = 0,
    MODE_PAGES,
};

enum {
    INPUT_NONE = 0,
    INPUT_STAMP,
    INPUT_RANGE,
    INPUT_NAME,
    INPUT_OVERWRITE,
};

typedef struct {
    int used;
    char name[64];
    pdf_doc doc;
} loaded_doc;

typedef struct {
    int doc_idx;
    int page;
    int rotate;
    char stamp[STAMP_CAP];
} entry;

static int mode = MODE_FILES;
static char file_names[MAX_FILES][64];
static uint32_t file_sizes[MAX_FILES];
static int file_count;
static int file_sel;
static char status[224];

static uint8_t doc_data[MAX_DOCS][DOC_CAP];
static loaded_doc docs[MAX_DOCS];
static entry entries[MAX_ENTRIES];
static int entry_count;
static int entry_sel;
static int entry_scroll;

static uint8_t out_buf[OUT_CAP];

static int input_kind = INPUT_NONE;
static char input_buf[80];
static char out_name[64];

static void set_status(const char *en, const char *ja) {
    const char *s = L(en, ja);
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = s[i];
        i++;
    }
    status[i] = '\0';
}

static void append_str(char *dst, size_t cap, const char *s) {
    size_t cur = g_strlen(dst);
    size_t i = 0;
    while (s[i] != '\0' && cur + 1 < cap) {
        dst[cur++] = s[i++];
    }
    dst[cur] = '\0';
}

static void append_num(char *dst, size_t cap, int v) {
    char tmp[16];
    int n = 0;
    if (v < 0) {
        append_str(dst, cap, "-");
        v = -v;
    }
    if (v == 0) tmp[n++] = '0';
    char rev[16];
    int r = 0;
    while (v > 0) {
        rev[r++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (r > 0) tmp[n++] = rev[--r];
    tmp[n] = '\0';
    append_str(dst, cap, tmp);
}

static void log_num(const char *prefix, int v) {
    char buf[96];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), prefix);
    append_num(buf, sizeof(buf), v);
    gui_log(buf);
}

static int str_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

/* ---- ファイル一覧 ---- */

static void refresh_files(void) {
    file_count = 0;
    for (int i = 0; i < MAX_FILES; i++) {
        gui_file_ent ent;
        g_memset(&ent, 0, sizeof(ent));
        if (gui_file_list(".pdf", (uint32_t)i, &ent) != 0) {
            break;
        }
        g_strcpy(file_names[file_count], ent.name);
        file_sizes[file_count] = ent.size;
        file_count++;
    }
    if (file_sel >= file_count) file_sel = file_count - 1;
    if (file_sel < 0) file_sel = 0;
    log_num("pdfedit: listed ", file_count);
}

static int doc_index_of(const char *name) {
    for (int i = 0; i < MAX_DOCS; i++) {
        if (docs[i].used && str_eq(docs[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static void log_entries(void) {
    log_num("pdfedit: entries ", entry_count);
}

/* 文書の全ページを出力一覧へ足す。 */
static int append_doc_pages(int doc_idx) {
    int pages = docs[doc_idx].doc.page_count;
    if (entry_count + pages > MAX_ENTRIES) {
        set_status("Page limit (128) would be exceeded",
                   "ページ上限 (128) を超えます");
        gui_log("pdfedit: entry limit refused");
        return 0;
    }
    for (int p = 0; p < pages; p++) {
        entry *e = &entries[entry_count++];
        e->doc_idx = doc_idx;
        e->page = p;
        e->rotate = 0;
        e->stamp[0] = '\0';
    }
    log_entries();
    return 1;
}

/* 選択ファイルを読み込んで全ページを足す。 */
static void load_selected(void) {
    if (file_count == 0) return;
    const char *name = file_names[file_sel];
    int existing = doc_index_of(name);
    if (existing >= 0) {
        if (append_doc_pages(existing)) {
            mode = MODE_PAGES;
            set_status("Pages added from the loaded file",
                       "読み込み済みファイルのページを"
                       "追加しました");
        }
        return;
    }
    int slot = -1;
    for (int i = 0; i < MAX_DOCS; i++) {
        if (!docs[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        set_status("At most 3 documents at once; "
                   "unload one with x",
                   "同時 3 文書までです。x で外してください");
        gui_log("pdfedit: doc limit refused");
        return;
    }
    if (file_sizes[file_sel] > DOC_CAP) {
        set_status("File is over 64KB and cannot be loaded",
                   "64KB を超えるため読み込めません");
        gui_log("pdfedit: load refused (too large)");
        return;
    }
    long n = gui_file_read(name, doc_data[slot], DOC_CAP);
    if (n <= 0) {
        set_status("Could not read the file",
                   "ファイルを読み取れませんでした");
        gui_log("pdfedit: read failed");
        return;
    }
    int rc = pdf_open(&docs[slot].doc, doc_data[slot],
                      (size_t)n);
    if (rc == PDF_ERR_ENCRYPTED) {
        set_status("Encrypted PDFs are not supported",
                   "暗号化 PDF には未対応です");
        gui_log("pdfedit: encrypted pdf refused");
        return;
    }
    if (rc != PDF_OK) {
        set_status("This file could not be parsed as PDF",
                   "PDF として解析できませんでした");
        gui_log("pdfedit: parse failed");
        return;
    }
    docs[slot].used = 1;
    g_strcpy(docs[slot].name, name);
    char log[128];
    log[0] = '\0';
    append_str(log, sizeof(log), "pdfedit: loaded ");
    append_str(log, sizeof(log), name);
    append_str(log, sizeof(log), " pages=");
    append_num(log, sizeof(log), docs[slot].doc.page_count);
    gui_log(log);
    if (append_doc_pages(slot)) {
        mode = MODE_PAGES;
        set_status("r = rotate, u/d = move, x = delete, "
                   "t = stamp, s = keep range, w = write, "
                   "b = files",
                   "r = 回転、u/d = 移動、x = 削除、"
                   "t = スタンプ、s = 範囲抽出、"
                   "w = 書き出し、b = 一覧");
    }
}

/* 読み込み済み文書を外し、そのページも除く。 */
static void unload_selected(void) {
    if (file_count == 0) return;
    int idx = doc_index_of(file_names[file_sel]);
    if (idx < 0) return;
    int w = 0;
    for (int i = 0; i < entry_count; i++) {
        if (entries[i].doc_idx != idx) {
            entries[w++] = entries[i];
        }
    }
    entry_count = w;
    if (entry_sel >= entry_count) {
        entry_sel = entry_count > 0 ? entry_count - 1 : 0;
    }
    docs[idx].used = 0;
    docs[idx].name[0] = '\0';
    gui_log("pdfedit: unloaded document");
    log_entries();
    set_status("Document unloaded", "文書を外しました");
}

/* ---- 書き出し ---- */

static void do_write(void) {
    if (entry_count == 0) {
        set_status("No pages to write",
                   "書き出すページがありません");
        return;
    }
    static pdf_page_src srcs[MAX_ENTRIES];
    for (int i = 0; i < entry_count; i++) {
        srcs[i].doc = &docs[entries[i].doc_idx].doc;
        srcs[i].page = entries[i].page;
        srcs[i].rotate = entries[i].rotate;
        srcs[i].stamp = entries[i].stamp[0] != '\0'
                            ? entries[i].stamp
                            : NULL;
    }
    size_t out_len = 0;
    int rc = pdf_write_pages(srcs, entry_count, out_buf,
                             OUT_CAP, &out_len);
    if (rc != PDF_OK) {
        if (rc == PDF_ERR_TOO_BIG) {
            set_status("Output exceeds the limit "
                       "(192KB / object count)",
                       "出力が上限 (192KB / "
                       "オブジェクト数) を超えました");
            gui_log("pdfedit: write refused (too big)");
        } else if (rc == PDF_ERR_UNSUPPORTED) {
            set_status("Unsupported structure; "
                       "nothing was written",
                       "対応できない構造のため"
                       "書き出しませんでした");
            gui_log("pdfedit: write refused (unsupported)");
        } else if (rc == PDF_ERR_ENCRYPTED) {
            set_status("Encrypted PDFs are not supported",
                       "暗号化 PDF には未対応です");
            gui_log("pdfedit: write refused (encrypted)");
        } else {
            set_status("The input is broken; "
                       "nothing was written",
                       "入力が壊れているため"
                       "書き出しませんでした");
            gui_log("pdfedit: write refused (broken)");
        }
        return;
    }
    if (gui_file_write(out_name, out_buf, out_len) != 0) {
        set_status("Could not write the file",
                   "ファイルを書き出せませんでした");
        gui_log("pdfedit: file write failed");
        return;
    }
    char log[160];
    log[0] = '\0';
    append_str(log, sizeof(log), "pdfedit: wrote ");
    append_str(log, sizeof(log), out_name);
    append_str(log, sizeof(log), " pages=");
    append_num(log, sizeof(log), entry_count);
    append_str(log, sizeof(log), " bytes=");
    append_num(log, sizeof(log), (int)out_len);
    gui_log(log);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Wrote ", "書き出しました: "));
    append_str(status, sizeof(status), out_name);
    append_str(status, sizeof(status), " (");
    append_num(status, sizeof(status), entry_count);
    append_str(status, sizeof(status),
               L(" pages)", " ページ)"));
    refresh_files();
}

static int name_exists(const char *name) {
    for (int i = 0; i < file_count; i++) {
        if (str_eq(file_names[i], name)) return 1;
    }
    return 0;
}

static void confirm_name(void) {
    /* 末尾が .pdf でなければ足す。 */
    size_t n = g_strlen(input_buf);
    if (n == 0) {
        set_status("Enter a file name",
                   "ファイル名を入れてください");
        input_kind = INPUT_NONE;
        return;
    }
    out_name[0] = '\0';
    append_str(out_name, sizeof(out_name), input_buf);
    int has_ext = n >= 4 && input_buf[n - 4] == '.' &&
                  input_buf[n - 3] == 'p' &&
                  input_buf[n - 2] == 'd' &&
                  input_buf[n - 1] == 'f';
    if (!has_ext) {
        append_str(out_name, sizeof(out_name), ".pdf");
    }
    refresh_files();
    if (name_exists(out_name)) {
        input_kind = INPUT_OVERWRITE;
        status[0] = '\0';
        append_str(status, sizeof(status), out_name);
        append_str(status, sizeof(status),
                   L(" already exists. Overwrite? (y/n)",
                     " は既にあります。上書きしますか? "
                     "(y/n)"));
        gui_log("pdfedit: overwrite confirmation");
        return;
    }
    input_kind = INPUT_NONE;
    do_write();
}

/* 範囲 "a-b" / "a" を出力一覧へ適用する (分割)。 */
static void apply_range(void) {
    int a = 0;
    int b = -1;
    int i = 0;
    int digits = 0;
    while (input_buf[i] >= '0' && input_buf[i] <= '9') {
        a = a * 10 + (input_buf[i] - '0');
        i++;
        digits++;
    }
    if (digits > 0 && input_buf[i] == '-') {
        i++;
        b = 0;
        digits = 0;
        while (input_buf[i] >= '0' && input_buf[i] <= '9') {
            b = b * 10 + (input_buf[i] - '0');
            i++;
            digits++;
        }
        if (digits == 0) b = entry_count;
    }
    if (a < 1 || a > entry_count) {
        set_status("Range is out of bounds",
                   "範囲がページ数の外です");
        gui_log("pdfedit: range refused");
        return;
    }
    if (b < 0) b = a;
    if (b > entry_count) b = entry_count;
    if (b < a) {
        set_status("Range is empty", "範囲が空です");
        gui_log("pdfedit: range refused");
        return;
    }
    int w = 0;
    for (int k = a - 1; k < b; k++) {
        entries[w++] = entries[k];
    }
    entry_count = w;
    entry_sel = 0;
    entry_scroll = 0;
    log_entries();
    set_status("Kept the selected range (split)",
               "選択範囲だけ残しました (分割)");
}

/* ---- 描画 ---- */

static void draw_header(const char *title) {
    gui_fill(0, 0, g_theme.surf_w, 40, g_theme.title_bg);
    gui_text_aa(16, 10, title, g_theme.text, -1,
                g_theme.aa_body_px + 4);
}

static void draw_status(void) {
    int y = (int)g_theme.surf_h - 48;
    gui_fill(0, (uint32_t)y, g_theme.surf_w, 48,
             g_theme.card);
    gui_text_small(16, (uint32_t)(y + 6), status,
                   g_theme.dim, -1);
    gui_text_small(
        16, (uint32_t)(y + 26),
        L("Limits: 64KB per file, 3 documents, "
          "128 pages, 192KB output. Notes/outline/"
          "signatures are not carried over.",
          "上限: 1ファイル64KB・3文書・128ページ・"
          "出力192KB。注釈・しおり・署名は引き継ぎ"
          "ません。"),
        0xC05030, -1);
}

static void draw_files(void) {
    draw_header(L("PDF Editor - choose documents to merge",
                  "PDF 編集 - 結合する文書を選んでください"));
    int y = 56;
    if (file_count == 0) {
        gui_text_small(16, (uint32_t)y,
                       L("No .pdf files found.",
                         ".pdf ファイルがありません。"),
                       g_theme.dim, -1);
    }
    for (int i = 0; i < file_count; i++) {
        if (y > (int)g_theme.surf_h - 80) break;
        if (i == file_sel) {
            gui_fill_round(12, (uint32_t)(y - 4),
                           g_theme.surf_w - 24, 30, 6,
                           g_theme.hover);
        }
        gui_text_small(24, (uint32_t)y, file_names[i],
                       g_theme.text, -1);
        char info[96];
        info[0] = '\0';
        append_num(info, sizeof(info),
                   (int)(file_sizes[i] / 1024));
        append_str(info, sizeof(info), " KB");
        int di = doc_index_of(file_names[i]);
        if (di >= 0) {
            append_str(info, sizeof(info),
                       L(" (loaded, ", " (読み込み済み、"));
            append_num(info, sizeof(info),
                       docs[di].doc.page_count);
            append_str(info, sizeof(info),
                       L(" pages)", " ページ)"));
        } else if (file_sizes[i] > DOC_CAP) {
            append_str(info, sizeof(info),
                       L(" (over 64KB, cannot load)",
                         " (64KB 超、読み込めません)"));
        }
        gui_text_small(320, (uint32_t)y, info, g_theme.dim,
                       -1);
        y += 34;
    }
    char info[96];
    info[0] = '\0';
    append_str(info, sizeof(info),
               L("Output pages: ", "出力ページ: "));
    append_num(info, sizeof(info), entry_count);
    gui_text_small(16, (uint32_t)(y + 8), info,
                   g_theme.accent, -1);
    draw_status();
}

static void draw_pages(void) {
    char title[128];
    title[0] = '\0';
    append_str(title, sizeof(title),
               L("PDF Editor - output pages (",
                 "PDF 編集 - 出力ページ ("));
    append_num(title, sizeof(title), entry_count);
    append_str(title, sizeof(title), ")");
    draw_header(title);
    int top = 56;
    int row_h = 34;
    int visible = ((int)g_theme.surf_h - 80 - top) / row_h;
    if (visible < 1) visible = 1;
    if (entry_sel < entry_scroll) entry_scroll = entry_sel;
    if (entry_sel >= entry_scroll + visible) {
        entry_scroll = entry_sel - visible + 1;
    }
    if (entry_count == 0) {
        gui_text_small(16, (uint32_t)top,
                       L("No pages yet. Press b and load "
                         "a document.",
                         "ページがありません。b で一覧へ"
                         "戻って文書を読み込んでください。"),
                       g_theme.dim, -1);
    }
    for (int i = entry_scroll;
         i < entry_count && i < entry_scroll + visible;
         i++) {
        int y = top + (i - entry_scroll) * row_h;
        if (i == entry_sel) {
            gui_fill_round(12, (uint32_t)(y - 4),
                           g_theme.surf_w - 24, 30, 6,
                           g_theme.hover);
        }
        char line[192];
        line[0] = '\0';
        append_num(line, sizeof(line), i + 1);
        append_str(line, sizeof(line), ". ");
        append_str(line, sizeof(line),
                   docs[entries[i].doc_idx].name);
        append_str(line, sizeof(line), " p.");
        append_num(line, sizeof(line), entries[i].page + 1);
        if (entries[i].rotate != 0) {
            append_str(line, sizeof(line),
                       L(" rotate ", " 回転 "));
            append_num(line, sizeof(line),
                       entries[i].rotate);
        }
        if (entries[i].stamp[0] != '\0') {
            append_str(line, sizeof(line), " stamp: ");
            append_str(line, sizeof(line), entries[i].stamp);
        }
        gui_text_small(24, (uint32_t)y, line, g_theme.text,
                       -1);
    }
    draw_status();
}

static void draw_input(void) {
    if (input_kind == INPUT_NONE ||
        input_kind == INPUT_OVERWRITE) {
        return;
    }
    int y = (int)g_theme.surf_h - 110;
    gui_fill(12, (uint32_t)y, g_theme.surf_w - 24, 56,
             g_theme.card);
    const char *label = "";
    if (input_kind == INPUT_STAMP) {
        label = L("Stamp text for this page (ASCII only, "
                  "Enter = apply, empty = clear, "
                  "Ctrl+G = cancel)",
                  "このページのスタンプ文字列 (ASCII のみ、"
                  "Enter = 適用、空 = 解除、"
                  "Ctrl+G = 取消)");
    } else if (input_kind == INPUT_RANGE) {
        label = L("Keep page range, e.g. 2-4 or 3 "
                  "(Enter = apply, Ctrl+G = cancel)",
                  "残すページ範囲 例: 2-4、3 "
                  "(Enter = 適用、Ctrl+G = 取消)");
    } else if (input_kind == INPUT_NAME) {
        label = L("Output file name (Enter = write, "
                  "Ctrl+G = cancel)",
                  "出力ファイル名 (Enter = 書き出し、"
                  "Ctrl+G = 取消)");
    }
    gui_text_small(20, (uint32_t)(y + 6), label,
                   g_theme.dim, -1);
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), input_buf);
    append_str(line, sizeof(line), "_");
    gui_text_aa(20, (uint32_t)(y + 28), line, g_theme.text,
                -1, g_theme.aa_body_px + 2);
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    if (mode == MODE_FILES) {
        draw_files();
    } else {
        draw_pages();
    }
    draw_input();
}

/* ---- 入力 ---- */

static void start_input(int kind, const char *initial) {
    input_kind = kind;
    input_buf[0] = '\0';
    append_str(input_buf, sizeof(input_buf), initial);
}

static void on_key_input(int c) {
    if (input_kind == INPUT_OVERWRITE) {
        if (c == 'y' || c == 'Y') {
            input_kind = INPUT_NONE;
            do_write();
        } else if (c == 'n' || c == 'N' || c == 0xB6) {
            input_kind = INPUT_NONE;
            set_status("Overwrite cancelled",
                       "上書きを取り消しました");
            gui_log("pdfedit: overwrite cancelled");
        }
        return;
    }
    if (c == 0xB6) { /* Ctrl+G */
        input_kind = INPUT_NONE;
        set_status("Cancelled", "取り消しました");
        return;
    }
    if (c == '\n' || c == '\r') {
        int kind = input_kind;
        input_kind = INPUT_NONE;
        if (kind == INPUT_STAMP) {
            if (entry_count > 0) {
                g_strcpy(entries[entry_sel].stamp, input_buf);
                gui_log("pdfedit: stamp set");
                set_status("Stamp set for this page",
                           "スタンプを設定しました");
            }
        } else if (kind == INPUT_RANGE) {
            apply_range();
        } else if (kind == INPUT_NAME) {
            confirm_name();
        }
        return;
    }
    if (c == 8 || c == 127) {
        size_t n = g_strlen(input_buf);
        if (n > 0) input_buf[n - 1] = '\0';
        return;
    }
    size_t cap = sizeof(input_buf) - 1;
    if (input_kind == INPUT_STAMP) cap = STAMP_CAP - 1;
    if (c >= 0x20 && c < 0x7F) {
        if (input_kind == INPUT_NAME && c == '/') return;
        if (input_kind == INPUT_RANGE &&
            !(c >= '0' && c <= '9') && c != '-') {
            return;
        }
        size_t cur = g_strlen(input_buf);
        if (cur < cap) {
            input_buf[cur] = (char)c;
            input_buf[cur + 1] = '\0';
        }
    }
}

static void on_key_files(int c) {
    if (c == KEY_DOWN) {
        if (file_sel + 1 < file_count) file_sel++;
    } else if (c == KEY_UP) {
        if (file_sel > 0) file_sel--;
    } else if (c == '\n' || c == '\r') {
        load_selected();
    } else if (c == 'x') {
        unload_selected();
    } else if (c == 'p') {
        mode = MODE_PAGES;
    } else if (c == 'r') {
        refresh_files();
        set_status("List refreshed", "一覧を更新しました");
    }
}

static void on_key_pages(int c) {
    switch (c) {
    case KEY_DOWN:
        if (entry_sel + 1 < entry_count) entry_sel++;
        break;
    case KEY_UP:
        if (entry_sel > 0) entry_sel--;
        break;
    case KEY_PGDN:
        entry_sel += 10;
        if (entry_sel >= entry_count) {
            entry_sel = entry_count > 0 ? entry_count - 1 : 0;
        }
        break;
    case KEY_PGUP:
        entry_sel -= 10;
        if (entry_sel < 0) entry_sel = 0;
        break;
    case 'u':
        if (entry_sel > 0) {
            entry tmp = entries[entry_sel - 1];
            entries[entry_sel - 1] = entries[entry_sel];
            entries[entry_sel] = tmp;
            entry_sel--;
            gui_log("pdfedit: moved page up");
        }
        break;
    case 'd':
        if (entry_sel + 1 < entry_count) {
            entry tmp = entries[entry_sel + 1];
            entries[entry_sel + 1] = entries[entry_sel];
            entries[entry_sel] = tmp;
            entry_sel++;
            gui_log("pdfedit: moved page down");
        }
        break;
    case 'x':
        if (entry_count > 0) {
            for (int i = entry_sel; i + 1 < entry_count;
                 i++) {
                entries[i] = entries[i + 1];
            }
            entry_count--;
            if (entry_sel >= entry_count &&
                entry_sel > 0) {
                entry_sel--;
            }
            gui_log("pdfedit: deleted page");
            log_entries();
        }
        break;
    case 'r':
        if (entry_count > 0) {
            entries[entry_sel].rotate =
                (entries[entry_sel].rotate + 90) % 360;
            log_num("pdfedit: rotate ",
                    entries[entry_sel].rotate);
        }
        break;
    case 'R':
        if (entry_count > 0) {
            entries[entry_sel].rotate =
                (entries[entry_sel].rotate + 270) % 360;
            log_num("pdfedit: rotate ",
                    entries[entry_sel].rotate);
        }
        break;
    case 't':
        if (entry_count > 0) {
            start_input(INPUT_STAMP,
                        entries[entry_sel].stamp);
        }
        break;
    case 's':
        if (entry_count > 0) start_input(INPUT_RANGE, "");
        break;
    case 'w':
        if (entry_count > 0) {
            start_input(INPUT_NAME, "edited.pdf");
        } else {
            set_status("No pages to write",
                       "書き出すページがありません");
        }
        break;
    case 'c':
        entry_count = 0;
        entry_sel = 0;
        entry_scroll = 0;
        log_entries();
        set_status("Cleared all output pages",
                   "出力ページをすべて消しました");
        break;
    case 'b':
    case 8:
        mode = MODE_FILES;
        refresh_files();
        break;
    default:
        break;
    }
}

static void on_click(int x, int y) {
    (void)x;
    if (mode == MODE_FILES) {
        int idx = (y - 52) / 34;
        if (idx >= 0 && idx < file_count) {
            if (idx == file_sel) {
                load_selected();
            } else {
                file_sel = idx;
            }
        }
    } else {
        int idx = entry_scroll + (y - 52) / 34;
        if (idx >= 0 && idx < entry_count) {
            entry_sel = idx;
        }
    }
}

void app_main(void) {
    gui_log("pdfedit: isolated app started");
    refresh_files();
    set_status("Enter = load and add all pages, "
               "x = unload, p = output pages, "
               "r = refresh",
               "Enter = 読み込んで全ページ追加、"
               "x = 外す、p = 出力ページ、r = 更新");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("pdfedit: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("pdfedit: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (input_kind != INPUT_NONE) {
                on_key_input(c);
            } else if (mode == MODE_FILES) {
                on_key_files(c);
            } else {
                on_key_pages(c);
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
