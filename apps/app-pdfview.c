/* PrismOS — PDF ビューアー (分離ゲスト)
 *
 * 110 本プログラム第 19 弾。PDF の解析と描画は
 * kernel/pdfcore.c (自前実装) を取り込んで行う。
 * ファイルは VFS の *.pdf 一覧から選び、ページ送り、
 * ズーム、スクロール、しおり、テキスト抽出と
 * クリップボードコピー、付箋注釈ができる。
 *
 * 注釈は PDF 本体へ書き戻さず、同じ名前の .pdn
 * サイドカーファイルへ保存する (画面にも明記)。
 * 署名は PrismOS 形式 (ML-DSA) の検証結果と、
 * 一般形式の署名の有無・ByteRange 整合を表示する。
 * 署名の付与はしない (鍵はシェル側に置くべきで、
 * ゲストで作った鍵の署名は身元を証明しないため)。
 *
 * 読み込める PDF は 256KB まで (ゲストのファイル
 * 読み取り上限)。超えるファイルは一覧で明記する。
 */
#include "guilib.h"

#include "../kernel/pdfcore.h"
/* 書き出しは編集アプリ側の仕事。作業領域を
 * 含めるとゲストの上限を超えるため外す。 */
#define PDF_NO_WRITER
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

/* pdfcore が使う memmove (guilib には無い)。 */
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
#define FILE_CAP (256 * 1024)
#define MAX_NOTES 64
#define NOTE_CAP 160

enum {
    MODE_LIST = 0,
    MODE_VIEW,
    MODE_TEXT,
    MODE_OUTLINE,
};

static int mode = MODE_LIST;
static char file_names[MAX_FILES][64];
static uint32_t file_sizes[MAX_FILES];
static int file_count;
static int file_sel;
static char status[192];

static uint8_t file_data[FILE_CAP];
static pdf_doc doc;
static int doc_open;
static char cur_name[64];
static int page;
static int zoom_pct; /* 0 = 幅に合わせる */
static int scroll_x;
static int scroll_y;
static uint32_t page_warnings;

/* 抽出テキストと一時 BMP は同時には使わないため
 * 同じ領域を共有する (ゲストのメモリ上限対策)。 */
static union {
    char extract[16384];
    uint8_t bmp[64 * 1024];
} scratch;
#define extract_buf scratch.extract
static int text_scroll;

typedef struct {
    int page;
    char text[NOTE_CAP];
} note;
static note notes[MAX_NOTES];
static int note_count;
static int editing_note;
static char note_buf[NOTE_CAP];
static gui_ime_io ime;

static int goto_editing;
static char goto_buf[8];

static int outline_sel;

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
    log_num("pdfview: listed ", file_count);
}

/* ---- 注釈 (サイドカー .pdn) ---- */

static void sidecar_name(char *out, size_t cap) {
    size_t i = 0;
    while (cur_name[i] != '\0' && i + 1 < cap) {
        out[i] = cur_name[i];
        i++;
    }
    out[i] = '\0';
    /* 末尾の .pdf を .pdn に替える。 */
    if (i >= 4 && out[i - 4] == '.') {
        out[i - 3] = 'p';
        out[i - 2] = 'd';
        out[i - 1] = 'n';
    } else {
        append_str(out, cap, ".pdn");
    }
}

static void load_notes(void) {
    note_count = 0;
    char name[64];
    sidecar_name(name, sizeof(name));
    static char buf[16384];
    long n = gui_file_read(name, buf, sizeof(buf) - 1);
    if (n <= 0) return;
    buf[n] = '\0';
    size_t i = 0;
    while (i < (size_t)n && note_count < MAX_NOTES) {
        /* "page|text\n" */
        int pg = 0;
        int digits = 0;
        while (i < (size_t)n && buf[i] >= '0' && buf[i] <= '9') {
            pg = pg * 10 + (buf[i] - '0');
            i++;
            digits++;
        }
        if (digits == 0 || i >= (size_t)n || buf[i] != '|') {
            while (i < (size_t)n && buf[i] != '\n') i++;
            if (i < (size_t)n) i++;
            continue;
        }
        i++;
        size_t o = 0;
        while (i < (size_t)n && buf[i] != '\n') {
            if (o + 1 < NOTE_CAP) {
                notes[note_count].text[o++] = buf[i];
            }
            i++;
        }
        if (i < (size_t)n) i++;
        notes[note_count].text[o] = '\0';
        notes[note_count].page = pg;
        if (o > 0) note_count++;
    }
    log_num("pdfview: loaded notes ", note_count);
}

static void save_notes(void) {
    char name[64];
    sidecar_name(name, sizeof(name));
    static char buf[16384];
    buf[0] = '\0';
    for (int i = 0; i < note_count; i++) {
        append_num(buf, sizeof(buf), notes[i].page);
        append_str(buf, sizeof(buf), "|");
        append_str(buf, sizeof(buf), notes[i].text);
        append_str(buf, sizeof(buf), "\n");
    }
    if (gui_file_write(name, buf, g_strlen(buf)) == 0) {
        log_num("pdfview: saved notes ", note_count);
        set_status("Note saved (sidecar .pdn file)",
                   "注釈を保存しました (サイドカー .pdn)");
    } else {
        gui_log("pdfview: note save failed");
        set_status("Could not save the note",
                   "注釈を保存できませんでした");
    }
}

static int notes_on_page(int pg) {
    int n = 0;
    for (int i = 0; i < note_count; i++) {
        if (notes[i].page == pg) n++;
    }
    return n;
}

/* ---- 文書を開く ---- */

static void open_selected(void) {
    if (file_count == 0) return;
    const char *name = file_names[file_sel];
    if (file_sizes[file_sel] > FILE_CAP) {
        set_status("File is over 256KB and cannot be opened",
                   "256KB を超えるため開けません");
        gui_log("pdfview: open refused (too large)");
        return;
    }
    long n = gui_file_read(name, file_data, FILE_CAP);
    if (n <= 0) {
        set_status("Could not read the file",
                   "ファイルを読み取れませんでした");
        gui_log("pdfview: read failed");
        return;
    }
    int rc = pdf_open(&doc, file_data, (size_t)n);
    if (rc == PDF_ERR_ENCRYPTED) {
        doc_open = 0;
        set_status("Encrypted PDFs are not supported",
                   "暗号化 PDF には未対応です");
        gui_log("pdfview: encrypted pdf refused");
        return;
    }
    if (rc != PDF_OK) {
        doc_open = 0;
        set_status("This file could not be parsed as PDF",
                   "PDF として解析できませんでした");
        gui_log("pdfview: parse failed");
        return;
    }
    doc_open = 1;
    g_strcpy(cur_name, name);
    page = 0;
    zoom_pct = 0;
    scroll_x = 0;
    scroll_y = 0;
    mode = MODE_VIEW;
    load_notes();
    char log[128];
    log[0] = '\0';
    append_str(log, sizeof(log), "pdfview: opened ");
    append_str(log, sizeof(log), name);
    append_str(log, sizeof(log), " pages=");
    append_num(log, sizeof(log), doc.page_count);
    gui_log(log);
    if (doc.sig.present) {
        gui_log(doc.sig.verified
                    ? "pdfview: signature verified"
                    : "pdfview: signature present");
    }
    set_status("n/p = page, +/- = zoom, t = text, "
               "o = outline, a = note, b = files",
               "n/p = ページ、+/- = ズーム、t = テキスト、"
               "o = しおり、a = 注釈、b = 一覧");
}

/* ---- 描画 (ページ) ---- */

static int view_top(void) { return 44; }
static int view_bottom(void) {
    return (int)g_theme.surf_h - 52;
}

typedef struct {
    pdf_fx scale; /* px / pt (16.16) */
    int ox;
    int oy;
} view_tf;

static int tf_x(const view_tf *tf, pdf_fx x) {
    return tf->ox + (int)(((int64_t)x * tf->scale) >> 32);
}
static int tf_y(const view_tf *tf, pdf_fx y) {
    return tf->oy + (int)(((int64_t)y * tf->scale) >> 32);
}
static int tf_len(const view_tf *tf, pdf_fx v) {
    return (int)(((int64_t)v * tf->scale) >> 32);
}

static view_tf cur_tf;

static void sink_fill_rect(void *user, pdf_fx x, pdf_fx y,
                           pdf_fx w, pdf_fx h, uint32_t rgb) {
    (void)user;
    int px = tf_x(&cur_tf, x);
    int py = tf_y(&cur_tf, y);
    int pw = tf_len(&cur_tf, w);
    int ph = tf_len(&cur_tf, h);
    if (pw < 1) pw = 1;
    if (ph < 1) ph = 1;
    int top = view_top();
    int bottom = view_bottom();
    if (py + ph < top || py > bottom) return;
    if (py < top) {
        ph -= top - py;
        py = top;
    }
    if (py + ph > bottom) ph = bottom - py;
    if (ph <= 0) return;
    if (px < 0) {
        pw += px;
        px = 0;
    }
    if (px + pw > (int)g_theme.surf_w)
        pw = (int)g_theme.surf_w - px;
    if (pw <= 0) return;
    gui_fill((uint32_t)px, (uint32_t)py, (uint32_t)pw,
             (uint32_t)ph, rgb);
}

static void sink_fill_path(void *user, const pdf_pt *pts,
                           const int *sub_counts, int n_sub,
                           int even_odd, uint32_t rgb) {
    (void)user;
    /* 走査線塗り。交点を集めて巻き数/偶奇で塗る。 */
    int min_y = 1 << 30;
    int max_y = -(1 << 30);
    int total = 0;
    for (int s = 0; s < n_sub; s++) total += sub_counts[s];
    for (int i = 0; i < total; i++) {
        int y = tf_y(&cur_tf, pts[i].y);
        if (y < min_y) min_y = y;
        if (y > max_y) max_y = y;
    }
    int top = view_top();
    int bottom = view_bottom();
    if (min_y < top) min_y = top;
    if (max_y > bottom) max_y = bottom;
    int offset = 0;
    for (int y = min_y; y <= max_y; y++) {
        struct {
            int x;
            int dir;
        } cross[256];
        int nc = 0;
        offset = 0;
        for (int s = 0; s < n_sub; s++) {
            int count = sub_counts[s];
            for (int i = 0; i < count; i++) {
                pdf_pt a = pts[offset + i];
                pdf_pt b = pts[offset + (i + 1) % count];
                int ay = tf_y(&cur_tf, a.y);
                int by = tf_y(&cur_tf, b.y);
                if (ay == by) continue;
                int lo = ay < by ? ay : by;
                int hi = ay < by ? by : ay;
                if (y < lo || y >= hi) continue;
                int ax = tf_x(&cur_tf, a.x);
                int bx = tf_x(&cur_tf, b.x);
                int x = ax + (bx - ax) * (y - ay) / (by - ay);
                if (nc < 256) {
                    cross[nc].x = x;
                    cross[nc].dir = by > ay ? 1 : -1;
                    nc++;
                }
            }
            offset += count;
        }
        /* x で挿入ソート。 */
        for (int i = 1; i < nc; i++) {
            int x = cross[i].x;
            int d = cross[i].dir;
            int j = i - 1;
            while (j >= 0 && cross[j].x > x) {
                cross[j + 1] = cross[j];
                j--;
            }
            cross[j + 1].x = x;
            cross[j + 1].dir = d;
        }
        int winding = 0;
        for (int i = 0; i + 1 < nc; i++) {
            winding += cross[i].dir;
            int inside = even_odd ? (winding & 1) != 0
                                  : winding != 0;
            if (!inside) continue;
            int x0 = cross[i].x;
            int x1 = cross[i + 1].x;
            if (x1 <= x0) continue;
            if (x0 < 0) x0 = 0;
            if (x1 > (int)g_theme.surf_w)
                x1 = (int)g_theme.surf_w;
            if (x1 > x0) {
                gui_fill((uint32_t)x0, (uint32_t)y,
                         (uint32_t)(x1 - x0), 1, rgb);
            }
        }
    }
}

static void sink_stroke_line(void *user, pdf_fx x0, pdf_fx y0,
                             pdf_fx x1, pdf_fx y1,
                             pdf_fx width, uint32_t rgb) {
    (void)user;
    int ax = tf_x(&cur_tf, x0);
    int ay = tf_y(&cur_tf, y0);
    int bx = tf_x(&cur_tf, x1);
    int by = tf_y(&cur_tf, y1);
    int w = tf_len(&cur_tf, width);
    if (w < 1) w = 1;
    int top = view_top();
    int bottom = view_bottom();
    if ((ay < top && by < top) || (ay > bottom && by > bottom))
        return;
    if (w <= 1) {
        gui_line(ax, ay, bx, by, rgb);
        return;
    }
    /* 太線は円のスタンプで描く。 */
    int dx = bx - ax;
    int dy = by - ay;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    int steps = (adx > ady ? adx : ady) / (w / 2 + 1) + 1;
    if (steps > 512) steps = 512;
    for (int i = 0; i <= steps; i++) {
        int cx = ax + dx * i / steps;
        int cy = ay + dy * i / steps;
        if (cy + w < top || cy - w > bottom) continue;
        int px = cx - w / 2;
        int py = cy - w / 2;
        if (px < 0 || py < 0) continue;
        gui_fill_round((uint32_t)px, (uint32_t)py,
                       (uint32_t)w, (uint32_t)w,
                       (uint32_t)(w / 2), rgb);
    }
}

static void sink_text(void *user, pdf_fx x, pdf_fx y_base,
                      pdf_fx size, uint32_t rgb, int bold,
                      int italic, const char *utf8, int len) {
    (void)user;
    (void)italic; /* 斜体グリフは無い (通常体で代替) */
    int px = tf_x(&cur_tf, x);
    int py = tf_y(&cur_tf, y_base);
    int font_px = tf_len(&cur_tf, size);
    if (font_px < 5) font_px = 5;
    if (font_px > 96) font_px = 96;
    int top_y = py - font_px * 4 / 5;
    if (top_y + font_px < view_top() ||
        top_y > view_bottom())
        return;
    if (px < 0 || px > (int)g_theme.surf_w) return;
    char buf[512];
    int n = len < (int)sizeof(buf) - 1 ? len
                                       : (int)sizeof(buf) - 1;
    for (int i = 0; i < n; i++) buf[i] = utf8[i];
    buf[n] = '\0';
    gui_text_aa_b((uint32_t)px, (uint32_t)top_y, buf, rgb, -1,
                  (uint32_t)font_px, bold);
}

/* 画像は一時 BMP 経由でシェルに拡縮描画させる。 */
#define bmp_buf scratch.bmp

static void sink_image(void *user, pdf_fx x, pdf_fx y,
                       pdf_fx w, pdf_fx h, const uint8_t *rgb,
                       int iw, int ih) {
    (void)user;
    int px = tf_x(&cur_tf, x);
    int py = tf_y(&cur_tf, y);
    int pw = tf_len(&cur_tf, w);
    int ph = tf_len(&cur_tf, h);
    if (pw < 1 || ph < 1) return;
    if (py + ph < view_top() || py > view_bottom()) return;
    /* BMP が 256KB に収まるよう整数分の一に縮める。 */
    int step = 1;
    while ((iw / step) * (ih / step) * 3 + 54 >
           (int)sizeof(scratch.bmp)) {
        step++;
    }
    int bw = iw / step;
    int bh = ih / step;
    if (bw < 1 || bh < 1) return;
    int row = (bw * 3 + 3) & ~3;
    int img_size = row * bh;
    g_memset(bmp_buf, 0, 54);
    bmp_buf[0] = 'B';
    bmp_buf[1] = 'M';
    uint32_t total = (uint32_t)(54 + img_size);
    bmp_buf[2] = (uint8_t)total;
    bmp_buf[3] = (uint8_t)(total >> 8);
    bmp_buf[4] = (uint8_t)(total >> 16);
    bmp_buf[5] = (uint8_t)(total >> 24);
    bmp_buf[10] = 54;
    bmp_buf[14] = 40;
    bmp_buf[18] = (uint8_t)bw;
    bmp_buf[19] = (uint8_t)(bw >> 8);
    bmp_buf[22] = (uint8_t)bh;
    bmp_buf[23] = (uint8_t)(bh >> 8);
    bmp_buf[26] = 1;
    bmp_buf[28] = 24;
    bmp_buf[34] = (uint8_t)img_size;
    bmp_buf[35] = (uint8_t)(img_size >> 8);
    bmp_buf[36] = (uint8_t)(img_size >> 16);
    bmp_buf[37] = (uint8_t)(img_size >> 24);
    for (int yy = 0; yy < bh; yy++) {
        int sy = (bh - 1 - yy) * step;
        uint8_t *dst = bmp_buf + 54 + yy * row;
        for (int xx = 0; xx < bw; xx++) {
            const uint8_t *src = rgb + (sy * iw + xx * step) * 3;
            dst[xx * 3 + 0] = src[2];
            dst[xx * 3 + 1] = src[1];
            dst[xx * 3 + 2] = src[0];
        }
    }
    if (gui_file_write("pdfview-tmp.bmp", bmp_buf, total) != 0) {
        return;
    }
    gui_image req;
    g_memset(&req, 0, sizeof(req));
    g_strcpy(req.name, "pdfview-tmp.bmp");
    req.dx = px;
    req.dy = py;
    req.dw = (uint32_t)pw;
    req.dh = (uint32_t)ph;
    req.sw = (uint32_t)bw;
    req.sh = (uint32_t)bh;
    (void)gui_draw_image(&req);
}

static const pdf_sink sink = {
    sink_fill_rect, sink_fill_path, sink_stroke_line,
    sink_text, sink_image,
};

/* 警告を短い文にする。 */
static void warning_text(char *out, size_t cap, uint32_t warn) {
    out[0] = '\0';
    if (warn == 0) return;
    append_str(out, cap, L("Unsupported: ", "未対応要素: "));
    int first = 1;
    struct {
        uint32_t bit;
        const char *en;
        const char *ja;
    } items[] = {
        {PDF_WARN_IMAGE_FILTER, "image compression",
         "画像圧縮"},
        {PDF_WARN_TRANSPARENCY, "transparency", "透明度"},
        {PDF_WARN_SHADING, "shading", "シェーディング"},
        {PDF_WARN_PATTERN, "pattern fill", "パターン塗り"},
        {PDF_WARN_FONT, "some glyphs", "一部の文字"},
        {PDF_WARN_TYPE3, "Type3 font", "Type3 フォント"},
        {PDF_WARN_LIMIT, "size limit", "上限超過"},
        {PDF_WARN_XREF_REBUILT, "rebuilt xref",
         "xref 再構築"},
        {PDF_WARN_OPERATOR, "some operators", "一部の演算子"},
        {PDF_WARN_COLORSPACE, "color space", "色空間"},
        {PDF_WARN_CLIP, "complex clip", "複雑なクリップ"},
    };
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]);
         i++) {
        if ((warn & items[i].bit) == 0) continue;
        if (!first) append_str(out, cap, ", ");
        append_str(out, cap, L(items[i].en, items[i].ja));
        first = 0;
    }
}

/* ---- 画面描画 ---- */

static void draw_header(const char *title) {
    gui_fill(0, 0, g_theme.surf_w, 40, g_theme.title_bg);
    gui_text_aa(16, 10, title, g_theme.text, -1,
                g_theme.aa_body_px + 4);
}

static void draw_status(void) {
    int y = (int)g_theme.surf_h - 48;
    gui_fill(0, (uint32_t)y, g_theme.surf_w, 48,
             g_theme.card);
    gui_text_small(16, (uint32_t)(y + 6), status, g_theme.dim,
                   -1);
    char warn[192];
    warning_text(warn, sizeof(warn), page_warnings);
    if (warn[0] != '\0') {
        gui_text_small(16, (uint32_t)(y + 26), warn, 0xC05030,
                       -1);
    }
}

static void draw_list(void) {
    draw_header(L("PDF Viewer - choose a document",
                  "PDF ビューアー - 文書を選んでください"));
    int y = 56;
    if (file_count == 0) {
        gui_text_small(
            16, (uint32_t)y,
            L("No .pdf files found. Put a PDF in Files, "
              "or open sample.pdf after reinstalling.",
              ".pdf ファイルがありません。ファイルに PDF を"
              "置いてください。"),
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
        char info[64];
        info[0] = '\0';
        append_num(info, sizeof(info),
                   (int)(file_sizes[i] / 1024));
        append_str(info, sizeof(info), " KB");
        if (file_sizes[i] > FILE_CAP) {
            append_str(info, sizeof(info),
                       L(" (over 256KB, cannot open)",
                         " (256KB 超、開けません)"));
        }
        gui_text_small(320, (uint32_t)y, info, g_theme.dim,
                       -1);
        y += 34;
    }
    page_warnings = 0;
    draw_status();
}

static void draw_view(void) {
    char title[160];
    title[0] = '\0';
    append_str(title, sizeof(title), cur_name);
    if (doc.title[0] != '\0') {
        append_str(title, sizeof(title), " - ");
        append_str(title, sizeof(title), doc.title);
    }
    draw_header(title);
    /* ページ情報 (右上)。 */
    char info[96];
    info[0] = '\0';
    append_num(info, sizeof(info), page + 1);
    append_str(info, sizeof(info), " / ");
    append_num(info, sizeof(info), doc.page_count);
    append_str(info, sizeof(info), "  ");
    if (zoom_pct == 0) {
        append_str(info, sizeof(info),
                   L("fit page", "ページに合わせる"));
    } else {
        append_num(info, sizeof(info), zoom_pct);
        append_str(info, sizeof(info), "%");
    }
    int nn = notes_on_page(page);
    if (nn > 0) {
        append_str(info, sizeof(info),
                   L("  notes: ", "  注釈: "));
        append_num(info, sizeof(info), nn);
    }
    uint32_t iw = gui_text_aa_w(info, g_theme.aa_body_px);
    gui_text_aa(g_theme.surf_w - iw - 16, 12, info,
                g_theme.text, -1, g_theme.aa_body_px);

    pdf_fx pw = PDF_FX(612);
    pdf_fx ph = PDF_FX(792);
    pdf_page_size(&doc, page, &pw, &ph);
    int avail_w = (int)g_theme.surf_w - 32;
    int avail_h = view_bottom() - view_top() - 16;
    pdf_fx scale;
    if (zoom_pct == 0) {
        /* ページ全体が収まる倍率 (幅と高さの小さい方)。 */
        pdf_fx sw = (pdf_fx)(((int64_t)avail_w << 32) / pw);
        pdf_fx sh = (pdf_fx)(((int64_t)avail_h << 32) / ph);
        scale = sw < sh ? sw : sh;
    } else {
        /* 100% = 96dpi 相当 (1pt = 4/3 px)。 */
        scale = (pdf_fx)(zoom_pct * 4 * 65536 / 300);
    }
    int page_px_w = (int)(((int64_t)pw * scale) >> 32);
    int page_px_h = (int)(((int64_t)ph * scale) >> 32);
    if (scroll_y > page_px_h) scroll_y = page_px_h;
    if (scroll_y < 0) scroll_y = 0;
    if (scroll_x > page_px_w) scroll_x = page_px_w;
    if (scroll_x < -page_px_w) scroll_x = -page_px_w;
    cur_tf.scale = scale;
    cur_tf.ox = ((int)g_theme.surf_w - page_px_w) / 2 -
                scroll_x;
    cur_tf.oy = view_top() + 8 - scroll_y;
    /* ページの白地と影。 */
    gui_fill_round((uint32_t)(cur_tf.ox + 3),
                   (uint32_t)(cur_tf.oy + 3),
                   (uint32_t)page_px_w, (uint32_t)page_px_h, 2,
                   g_theme.border);
    gui_fill((uint32_t)cur_tf.ox, (uint32_t)cur_tf.oy,
             (uint32_t)page_px_w, (uint32_t)page_px_h,
             0xFFFFFF);
    int warn = pdf_render_page(&doc, page, &sink, NULL);
    page_warnings = warn < 0 ? 0 : (uint32_t)warn;

    /* 署名の状態。 */
    if (doc.sig.present) {
        char sig[256];
        sig[0] = '\0';
        if (doc.sig.prism_format && doc.sig.verified) {
            append_str(sig, sizeof(sig),
                       L("Signature verified (ML-DSA)",
                         "署名を検証しました (ML-DSA)"));
        } else if (doc.sig.prism_format) {
            append_str(sig, sizeof(sig),
                       L("Signature INVALID (ML-DSA)",
                         "署名が無効です (ML-DSA)"));
        } else {
            append_str(sig, sizeof(sig),
                       L("Signed document (verification of "
                         "this format is not supported)",
                         "署名付き文書 (この形式の検証には"
                         "未対応)"));
        }
        if (doc.sig.modified_after) {
            append_str(sig, sizeof(sig),
                       L(" - modified after signing",
                         " - 署名後に変更されています"));
        }
        if (doc.sig.name[0] != '\0') {
            append_str(sig, sizeof(sig), " : ");
            append_str(sig, sizeof(sig), doc.sig.name);
        }
        gui_fill(12, (uint32_t)(view_top() + 4),
                 gui_text_aa_w(sig, g_theme.aa_body_px) + 16,
                 26, g_theme.card);
        gui_text_aa(20, (uint32_t)(view_top() + 8), sig,
                    g_theme.accent, -1, g_theme.aa_body_px);
    }

    /* このページの注釈。 */
    int ny = view_bottom() - 8;
    for (int i = note_count - 1; i >= 0; i--) {
        if (notes[i].page != page) continue;
        ny -= 24;
        char line[NOTE_CAP + 16];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Note: ", "注釈: "));
        append_str(line, sizeof(line), notes[i].text);
        gui_fill(12, (uint32_t)(ny - 3),
                 gui_text_aa_w(line, g_theme.aa_body_px) + 16,
                 24, 0xFFF3B0);
        gui_text_aa(20, (uint32_t)ny, line, 0x333333, -1,
                    g_theme.aa_body_px);
        if (ny < view_top() + 40) break;
    }
    draw_status();
    if (editing_note) {
        int y = (int)g_theme.surf_h - 110;
        gui_fill(12, (uint32_t)y, g_theme.surf_w - 24, 56,
                 g_theme.card);
        gui_text_small(
            20, (uint32_t)(y + 6),
            L("Note for this page (Enter = save to .pdn "
              "sidecar, Ctrl+G = cancel, F9 = IME)",
              "このページへの注釈 (Enter = .pdn へ保存、"
              "Ctrl+G = 取消、F9 = IME)"),
            g_theme.dim, -1);
        char line[NOTE_CAP + 8];
        line[0] = '\0';
        append_str(line, sizeof(line), note_buf);
        append_str(line, sizeof(line), "_");
        gui_text_aa(20, (uint32_t)(y + 28), line, g_theme.text,
                    -1, g_theme.aa_body_px + 2);
        if (ime.display[0] != '\0') {
            gui_text_small(20, (uint32_t)(y + 28 + 22),
                           ime.display, g_theme.accent, -1);
        }
    }
    if (goto_editing) {
        int y = (int)g_theme.surf_h - 110;
        gui_fill(12, (uint32_t)y, 320, 56, g_theme.card);
        gui_text_small(20, (uint32_t)(y + 6),
                       L("Go to page (Enter = jump)",
                         "ページ番号 (Enter = 移動)"),
                       g_theme.dim, -1);
        char line[16];
        line[0] = '\0';
        append_str(line, sizeof(line), goto_buf);
        append_str(line, sizeof(line), "_");
        gui_text_aa(20, (uint32_t)(y + 28), line, g_theme.text,
                    -1, g_theme.aa_body_px + 2);
    }
}

static void draw_text_mode(void) {
    draw_header(L("Extracted text (c = copy all, t = back)",
                  "抽出テキスト (c = 全コピー、t = 戻る)"));
    int y = 52;
    int line_h = (int)g_theme.aa_body_px + 6;
    int skip = text_scroll;
    const char *p = extract_buf;
    while (*p != '\0' && y < view_bottom()) {
        const char *eol = p;
        while (*eol != '\0' && *eol != '\n') eol++;
        if (skip > 0) {
            skip--;
        } else {
            char line[256];
            size_t n = (size_t)(eol - p);
            if (n >= sizeof(line)) n = sizeof(line) - 1;
            for (size_t i = 0; i < n; i++) line[i] = p[i];
            line[n] = '\0';
            gui_text_aa(24, (uint32_t)y, line, g_theme.text,
                        -1, g_theme.aa_body_px);
            y += line_h;
        }
        p = *eol == '\n' ? eol + 1 : eol;
    }
    page_warnings = 0;
    draw_status();
}

static void draw_outline(void) {
    draw_header(L("Outline (Enter = jump, o = back)",
                  "しおり (Enter = 移動、o = 戻る)"));
    int y = 56;
    if (doc.outline_count == 0) {
        gui_text_small(16, (uint32_t)y,
                       L("This document has no outline.",
                         "この文書にしおりはありません。"),
                       g_theme.dim, -1);
    }
    for (int i = 0; i < doc.outline_count; i++) {
        if (y > (int)g_theme.surf_h - 80) break;
        if (i == outline_sel) {
            gui_fill_round(12, (uint32_t)(y - 4),
                           g_theme.surf_w - 24, 30, 6,
                           g_theme.hover);
        }
        int x = 24 + doc.outline[i].depth * 24;
        gui_text_small((uint32_t)x, (uint32_t)y,
                       doc.outline[i].title, g_theme.text, -1);
        if (doc.outline[i].page >= 0) {
            char info[32];
            info[0] = '\0';
            append_str(info, sizeof(info), "p. ");
            append_num(info, sizeof(info),
                       doc.outline[i].page + 1);
            gui_text_small(g_theme.surf_w - 80, (uint32_t)y,
                           info, g_theme.dim, -1);
        }
        y += 34;
    }
    page_warnings = 0;
    draw_status();
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    if (mode == MODE_LIST) {
        draw_list();
    } else if (mode == MODE_VIEW) {
        draw_view();
    } else if (mode == MODE_TEXT) {
        draw_text_mode();
    } else {
        draw_outline();
    }
}

/* ---- IME (注釈入力) ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) return 0;
    if (ime.commit[0] != '\0') {
        size_t cur = g_strlen(note_buf);
        size_t i = 0;
        while (ime.commit[i] != '\0' &&
               cur + 1 < sizeof(note_buf)) {
            if (ime.commit[i] != '|' &&
                (unsigned char)ime.commit[i] >= 0x20) {
                note_buf[cur++] = ime.commit[i];
            }
            i++;
        }
        note_buf[cur] = '\0';
    }
    return ime.consumed != 0;
}

/* ---- 入力 ---- */

static void goto_page(int pg) {
    if (pg < 0) pg = 0;
    if (pg >= doc.page_count) pg = doc.page_count - 1;
    if (pg != page) {
        page = pg;
        scroll_x = 0;
        scroll_y = 0;
        log_num("pdfview: page ", page + 1);
    }
}

static void on_key_list(int c) {
    if (c == KEY_DOWN) {
        if (file_sel + 1 < file_count) file_sel++;
    } else if (c == KEY_UP) {
        if (file_sel > 0) file_sel--;
    } else if (c == '\n' || c == '\r') {
        open_selected();
    } else if (c == 'r') {
        refresh_files();
        set_status("List refreshed", "一覧を更新しました");
    }
}

static void on_key_view(int c) {
    if (editing_note) {
        if (c == KEY_F9) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_TOGGLE;
            (void)gui_ime(&ime);
            ime_query();
            return;
        }
        if (c == 0xB6) { /* Ctrl+G */
            editing_note = 0;
            set_status("Note cancelled", "注釈を取り消しました");
            return;
        }
        if (ime_feed_key(c)) return;
        if (c == '\n' || c == '\r') {
            if (note_buf[0] != '\0' &&
                note_count < MAX_NOTES) {
                notes[note_count].page = page;
                g_strcpy(notes[note_count].text, note_buf);
                note_count++;
                save_notes();
            }
            editing_note = 0;
            return;
        }
        if (c == 8 || c == 127) {
            size_t n = g_strlen(note_buf);
            if (n > 0) {
                n--;
                while (n > 0 &&
                       ((unsigned char)note_buf[n] & 0xC0) ==
                           0x80)
                    n--;
                note_buf[n] = '\0';
            }
            return;
        }
        if (c >= 0x20 && c < 0x7F && c != '|') {
            size_t cur = g_strlen(note_buf);
            if (cur + 1 < sizeof(note_buf)) {
                note_buf[cur] = (char)c;
                note_buf[cur + 1] = '\0';
            }
        }
        return;
    }
    if (goto_editing) {
        if (c == '\n' || c == '\r') {
            int pg = 0;
            for (int i = 0; goto_buf[i] != '\0'; i++) {
                pg = pg * 10 + (goto_buf[i] - '0');
            }
            goto_editing = 0;
            goto_page(pg - 1);
        } else if (c == 0xB6 || c == 'b') {
            goto_editing = 0;
        } else if (c == 8 || c == 127) {
            size_t n = g_strlen(goto_buf);
            if (n > 0) goto_buf[n - 1] = '\0';
        } else if (c >= '0' && c <= '9') {
            size_t cur = g_strlen(goto_buf);
            if (cur + 1 < sizeof(goto_buf)) {
                goto_buf[cur] = (char)c;
                goto_buf[cur + 1] = '\0';
            }
        }
        return;
    }
    switch (c) {
    case 'n':
    case ' ':
    case KEY_RIGHT:
        goto_page(page + 1);
        break;
    case 'p':
    case KEY_LEFT:
        goto_page(page - 1);
        break;
    case KEY_DOWN:
        scroll_y += 60;
        break;
    case KEY_UP:
        scroll_y -= 60;
        if (scroll_y < 0) scroll_y = 0;
        break;
    case KEY_PGDN:
        scroll_y += view_bottom() - view_top() - 60;
        break;
    case KEY_PGUP:
        scroll_y -= view_bottom() - view_top() - 60;
        if (scroll_y < 0) scroll_y = 0;
        break;
    case '+':
    case '=':
        zoom_pct = zoom_pct == 0 ? 125
                   : zoom_pct >= 400 ? 400
                                     : zoom_pct + 25;
        log_num("pdfview: zoom ", zoom_pct);
        break;
    case '-':
        zoom_pct = zoom_pct <= 50 ? 0 : zoom_pct - 25;
        log_num("pdfview: zoom ", zoom_pct);
        break;
    case '0':
        zoom_pct = 0;
        scroll_x = 0;
        scroll_y = 0;
        break;
    case 'g':
        goto_editing = 1;
        goto_buf[0] = '\0';
        break;
    case 't': {
        int n = pdf_extract_text(&doc, page, extract_buf,
                                 sizeof(extract_buf));
        text_scroll = 0;
        mode = MODE_TEXT;
        log_num("pdfview: extracted chars ", n < 0 ? 0 : n);
        set_status("Extracted text of this page",
                   "このページの抽出テキスト");
        break;
    }
    case 'o':
        outline_sel = 0;
        mode = MODE_OUTLINE;
        break;
    case 'a':
        editing_note = 1;
        note_buf[0] = '\0';
        ime_query();
        break;
    case 'b':
    case 8:
        mode = MODE_LIST;
        refresh_files();
        break;
    default:
        break;
    }
}

static void on_key_text(int c) {
    if (c == 't' || c == 'b' || c == 8) {
        mode = MODE_VIEW;
    } else if (c == 'c') {
        size_t copy_len = g_strlen(extract_buf);
        if (copy_len > 1000) copy_len = 1000;
        while (copy_len > 0 &&
               ((unsigned char)extract_buf[copy_len] & 0xC0) ==
                   0x80)
            copy_len--;
        if (gui_textclip_set(extract_buf, copy_len, 1) == 0) {
            set_status("Copied to clipboard",
                       "クリップボードへコピーしました");
            gui_log("pdfview: copied text to clipboard");
        } else {
            set_status("Copy failed", "コピーできませんでした");
        }
    } else if (c == KEY_DOWN) {
        text_scroll++;
    } else if (c == KEY_UP) {
        if (text_scroll > 0) text_scroll--;
    } else if (c == KEY_PGDN) {
        text_scroll += 20;
    } else if (c == KEY_PGUP) {
        text_scroll -= 20;
        if (text_scroll < 0) text_scroll = 0;
    }
}

static void on_key_outline(int c) {
    if (c == 'o' || c == 'b' || c == 8) {
        mode = MODE_VIEW;
    } else if (c == KEY_DOWN) {
        if (outline_sel + 1 < doc.outline_count)
            outline_sel++;
    } else if (c == KEY_UP) {
        if (outline_sel > 0) outline_sel--;
    } else if (c == '\n' || c == '\r') {
        if (outline_sel < doc.outline_count &&
            doc.outline[outline_sel].page >= 0) {
            goto_page(doc.outline[outline_sel].page);
            mode = MODE_VIEW;
        }
    }
}

static void on_click(int x, int y) {
    (void)x;
    if (mode == MODE_LIST) {
        int idx = (y - 52) / 34;
        if (idx >= 0 && idx < file_count) {
            if (idx == file_sel) {
                open_selected();
            } else {
                file_sel = idx;
            }
        }
    } else if (mode == MODE_OUTLINE) {
        int idx = (y - 52) / 34;
        if (idx >= 0 && idx < doc.outline_count) {
            outline_sel = idx;
            if (doc.outline[idx].page >= 0) {
                goto_page(doc.outline[idx].page);
                mode = MODE_VIEW;
            }
        }
    }
}

void app_main(void) {
    gui_log("pdfview: isolated app started");
    refresh_files();
    set_status("Enter = open, r = refresh list",
               "Enter = 開く、r = 一覧を更新");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("pdfview: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("pdfview: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (mode == MODE_LIST) {
                on_key_list(c);
            } else if (mode == MODE_VIEW) {
                on_key_view(c);
            } else if (mode == MODE_TEXT) {
                on_key_text(c);
            } else {
                on_key_outline(c);
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
