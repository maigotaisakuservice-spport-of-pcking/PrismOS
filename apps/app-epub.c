/* PrismOS — EPUB リーダー (分離ゲスト)
 *
 * 110 本プログラム第 56 弾 (109/110)。EPUB (ZIP +
 * XHTML) を読み、章移動・ページ送り・しおり・
 * 文字サイズ調整ができる。CSS・画像・スクリプトは
 * 扱わず本文テキストだけを表示する (画面に明記)。
 * ファイル上限 256KB。読書位置は epub-pos.txt に
 * 保存し、次回開いたときに復元する。
 *
 * 操作: 上下=選択、Enter=開く、PgUp/PgDn=ページ、
 * 左右=章、+/-=文字サイズ、b=しおり、q=一覧へ。
 */
#undef _FORTIFY_SOURCE
#define _FORTIFY_SOURCE 0
#include "guilib.h"

/* zip.c が使う libc 小物。 */
int strcmp(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

#include "../kernel/epubcore.h"
#include "../kernel/epubcore.c"
#include "../shell/deflate.c"
/* inflate.c は deflate.c と同名の静的表を持つため改名。 */
#define LENGTH_BASE INF_LENGTH_BASE
#define LENGTH_EXTRA INF_LENGTH_EXTRA
#define DIST_BASE INF_DIST_BASE
#define DIST_EXTRA INF_DIST_EXTRA
#include "../shell/inflate.c"
#undef LENGTH_BASE
#undef LENGTH_EXTRA
#undef DIST_BASE
#undef DIST_EXTRA
#include "../shell/zip.h"
#include "../shell/zip.c"

#define EPUB_FILE_MAX (256 * 1024)
#define EPUB_TEXT_MAX (64 * 1024)
#define EPUB_MAX_FILES 16

static uint8_t epub_data[EPUB_FILE_MAX];
static char chapter_text[EPUB_TEXT_MAX];
static epub_book book;
static char files[EPUB_MAX_FILES][64];
static int file_count;
static int file_sel;
static int reading;
static char cur_file[64];
static int chapter;
static int page;
static int font_px;
static int bookmark_chapter;
static int bookmark_page;

static void cat_str(char *b, size_t cap, const char *s) {
    size_t p = g_strlen(b);
    while (*s != '\0' && p + 1 < cap) b[p++] = *s++;
    b[p] = '\0';
}
static void cat_num(char *b, size_t cap, int v) {
    size_t p = g_strlen(b);
    if (p + 12 < cap) {
        char *e = g_append_u32(b + p, (uint32_t)v);
        *e = '\0';
    }
}
static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void log_state(const char *what) {
    char b[320];
    b[0] = '\0';
    cat_str(b, sizeof(b), "epub: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " files ");
    cat_num(b, sizeof(b), file_count);
    cat_str(b, sizeof(b), " title ");
    cat_str(b, sizeof(b),
            book.title[0] != '\0' ? book.title : "-");
    cat_str(b, sizeof(b), " chapters ");
    cat_num(b, sizeof(b), book.chapter_count);
    cat_str(b, sizeof(b), " chapter ");
    cat_num(b, sizeof(b), chapter);
    cat_str(b, sizeof(b), " page ");
    cat_num(b, sizeof(b), page);
    cat_str(b, sizeof(b), " font ");
    cat_num(b, sizeof(b), font_px);
    gui_log(b);
}

static void save_pos(void) {
    char buf[160];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), cur_file);
    cat_str(buf, sizeof(buf), " ");
    cat_num(buf, sizeof(buf), chapter);
    cat_str(buf, sizeof(buf), " ");
    cat_num(buf, sizeof(buf), page);
    cat_str(buf, sizeof(buf), " ");
    cat_num(buf, sizeof(buf), font_px);
    cat_str(buf, sizeof(buf), " ");
    cat_num(buf, sizeof(buf), bookmark_chapter);
    cat_str(buf, sizeof(buf), " ");
    cat_num(buf, sizeof(buf), bookmark_page);
    cat_str(buf, sizeof(buf), "\n");
    (void)gui_file_write("epub-pos.txt", buf, g_strlen(buf));
}

static int parse_ints_after(const char *buf, int *vals, int n) {
    int got = 0;
    size_t i = 0;
    while (buf[i] != '\0' && got < n) {
        while (buf[i] == ' ' || buf[i] == '\t') i++;
        if (buf[i] < '0' || buf[i] > '9') break;
        int v = 0;
        while (buf[i] >= '0' && buf[i] <= '9') {
            v = v * 10 + (buf[i] - '0');
            i++;
        }
        vals[got++] = v;
    }
    return got;
}

static void load_pos(void) {
    static char buf[160];
    long n = gui_file_read("epub-pos.txt", buf,
                           sizeof(buf) - 1);
    if (n <= 0) return;
    buf[n] = '\0';
    /* 先頭はファイル名 (空白なし)。 */
    char name[64];
    size_t i = 0;
    while (buf[i] != '\0' && buf[i] != ' ' &&
           i + 1 < sizeof(name)) {
        name[i] = buf[i];
        i++;
    }
    name[i] = '\0';
    if (name[0] == '\0') return;
    copy_str(cur_file, sizeof(cur_file), name);
    int vals[5] = {0, 0, 18, -1, 0};
    (void)parse_ints_after(buf + i, vals, 5);
    chapter = vals[0];
    page = vals[1];
    font_px = vals[2];
    if (font_px < 12) font_px = 12;
    if (font_px > 30) font_px = 30;
    bookmark_chapter = vals[3];
    bookmark_page = vals[4];
}

static void list_files(void) {
    file_count = 0;
    for (int i = 0; i < 64 && file_count < EPUB_MAX_FILES;
         i++) {
        gui_file_ent ent;
        if (gui_file_list(".epub", (uint32_t)i, &ent) != 0) {
            break;
        }
        copy_str(files[file_count], 64, ent.name);
        file_count++;
    }
    if (file_sel >= file_count) {
        file_sel = file_count > 0 ? file_count - 1 : 0;
    }
}

static int load_chapter(int idx) {
    static zip_entry entries[ZIP_MAX_ENTRIES];
    static char xhtml[EPUB_TEXT_MAX];
    long total = gui_file_read(cur_file, epub_data,
                               EPUB_FILE_MAX);
    if (total <= 0) return -1;
    int count = zip_read_entries(epub_data, (size_t)total,
                                 entries, ZIP_MAX_ENTRIES);
    if (count < 0) return -1;
    const zip_entry *e = zip_find_entry(
        entries, count, book.chapters[idx]);
    if (e == NULL) return -1;
    int n = zip_read_entry(epub_data, (size_t)total, e,
                           (uint8_t *)xhtml, sizeof(xhtml) - 1);
    if (n < 0) return -1;
    xhtml[n] = '\0';
    epub_xhtml_text(xhtml, (size_t)n, chapter_text,
                    EPUB_TEXT_MAX);
    return 0;
}

static int open_book(const char *name) {
    static zip_entry entries[ZIP_MAX_ENTRIES];
    static char xml[EPUB_TEXT_MAX];
    long total = gui_file_read(name, epub_data, EPUB_FILE_MAX);
    if (total <= 0) return -1;
    int count = zip_read_entries(epub_data, (size_t)total,
                                 entries, ZIP_MAX_ENTRIES);
    if (count < 0) return -1;
    const zip_entry *cont = zip_find_entry(
        entries, count, "META-INF/container.xml");
    if (cont == NULL) return -1;
    int n = zip_read_entry(epub_data, (size_t)total, cont,
                           (uint8_t *)xml, sizeof(xml) - 1);
    if (n < 0) return -1;
    xml[n] = '\0';
    char opf_path[EPUB_PATH_MAX];
    if (epub_find_opf(xml, (size_t)n, opf_path,
                      sizeof(opf_path)) != 0) {
        return -1;
    }
    const zip_entry *opf_e =
        zip_find_entry(entries, count, opf_path);
    if (opf_e == NULL) return -1;
    n = zip_read_entry(epub_data, (size_t)total, opf_e,
                       (uint8_t *)xml, sizeof(xml) - 1);
    if (n < 0) return -1;
    xml[n] = '\0';
    if (epub_parse_opf(xml, (size_t)n, opf_path, &book) != 0) {
        return -1;
    }
    copy_str(cur_file, sizeof(cur_file), name);
    if (chapter < 0 || chapter >= book.chapter_count) {
        chapter = 0;
        page = 0;
    }
    if (load_chapter(chapter) != 0) return -1;
    reading = 1;
    return 0;
}

/* 1 ページ分の行数と、page ページ目の開始位置。 */
static int lines_per_page(void) {
    const gui_theme *th = &g_theme;
    int avail = (int)th->surf_h - 150;
    int lh = font_px + 6;
    int lines = avail / lh;
    return lines < 4 ? 4 : lines;
}
static int chars_per_line(void) {
    const gui_theme *th = &g_theme;
    int w = (int)th->surf_w - 60;
    int c = w / (font_px * 55 / 100 + 1);
    return c < 20 ? 20 : c;
}

/* text の pos から 1 行分進んだ位置を返す。 */
static size_t next_line(const char *text, size_t pos,
                        int max_chars) {
    int chars = 0;
    size_t i = pos;
    size_t last_space = 0;
    while (text[i] != '\0') {
        unsigned char c = (unsigned char)text[i];
        if (c == '\n') return i + 1;
        if (c == ' ') last_space = i;
        size_t step = c < 0x80 ? 1
                      : (c & 0xE0) == 0xC0 ? 2
                      : (c & 0xF0) == 0xE0 ? 3
                                           : 4;
        /* 全角は 2 文字分として数える。 */
        chars += step >= 3 ? 2 : 1;
        i += step;
        if (chars >= max_chars) {
            if (last_space > pos &&
                text[last_space] == ' ') {
                return last_space + 1;
            }
            return i;
        }
    }
    return i;
}

static size_t page_start(int pg) {
    size_t pos = 0;
    int lines = lines_per_page() * pg;
    for (int i = 0; i < lines; i++) {
        size_t np = next_line(chapter_text, pos,
                              chars_per_line());
        if (np == pos) break;
        pos = np;
        if (chapter_text[pos] == '\0') break;
    }
    return pos;
}
static int page_count(void) {
    size_t pos = 0;
    int lines = 0;
    while (chapter_text[pos] != '\0') {
        size_t np = next_line(chapter_text, pos,
                              chars_per_line());
        if (np == pos) break;
        pos = np;
        lines++;
    }
    int lpp = lines_per_page();
    int pages = (lines + lpp - 1) / lpp;
    return pages < 1 ? 1 : pages;
}

static void draw_list(void) {
    const gui_theme *th = &g_theme;
    int cell_h = (int)th->cell_h;
    int y = 90;
    if (file_count == 0) {
        gui_text_small(
            16, (uint32_t)y,
            L("No .epub files found.",
              ".epub ファイルがありません。"),
            th->dim, (int32_t)th->window_bg);
    }
    for (int i = 0; i < file_count; i++) {
        int sel = i == file_sel;
        if (sel) {
            gui_fill_round(12, (uint32_t)(y - 2), 520,
                           (uint32_t)(cell_h + 6), 5, th->card);
        }
        gui_text_small(16, (uint32_t)y, files[i],
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        y += cell_h + 8;
    }
}

static void draw_reading(void) {
    const gui_theme *th = &g_theme;
    char head[256];
    head[0] = '\0';
    cat_str(head, sizeof(head),
            book.title[0] != '\0' ? book.title : cur_file);
    cat_str(head, sizeof(head), "  ");
    cat_num(head, sizeof(head), chapter + 1);
    cat_str(head, sizeof(head), "/");
    cat_num(head, sizeof(head), book.chapter_count);
    cat_str(head, sizeof(head), "  p.");
    cat_num(head, sizeof(head), page + 1);
    cat_str(head, sizeof(head), "/");
    cat_num(head, sizeof(head), page_count());
    if (bookmark_chapter == chapter &&
        bookmark_page == page) {
        cat_str(head, sizeof(head),
                L("  [bookmark]", "  [しおり]"));
    }
    gui_text_small(12, 64, head, th->text,
                   (int32_t)th->window_bg);
    size_t pos = page_start(page);
    int y = 100;
    int lh = font_px + 6;
    for (int i = 0; i < lines_per_page(); i++) {
        if (chapter_text[pos] == '\0') break;
        size_t np = next_line(chapter_text, pos,
                              chars_per_line());
        char line[512];
        size_t n = np - pos;
        if (n > 0 && chapter_text[pos + n - 1] == '\n') n--;
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        for (size_t k = 0; k < n; k++) {
            line[k] = chapter_text[pos + k];
        }
        line[n] = '\0';
        gui_text_aa(30, (uint32_t)y, line, th->text, -1,
                    (uint32_t)font_px);
        y += lh;
        pos = np;
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("EPUB Reader", "EPUBリーダー"),
                   th->accent, (int32_t)th->window_bg);
    gui_text_small(
        12, 36,
        L("Text only: CSS, images and scripts are ignored. "
          "Files up to 256KB.",
          "本文テキストのみ表示 (CSS・画像・"
          "スクリプトは無視)。256KBまで。"),
        th->dim, (int32_t)th->window_bg);
    if (reading) {
        draw_reading();
    } else {
        draw_list();
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        reading
            ? L("PgUp/PgDn page, Left/Right chapter, "
                "+/- font, b bookmark, q list",
                "PgUp/PgDn=ページ、左右=章、+/-=文字、"
                "b=しおり、q=一覧")
            : L("Up/Down select, Enter open",
                "上下=選択、Enter=開く"),
        th->dim, (int32_t)th->window_bg);
}

static void goto_chapter(int idx) {
    if (idx < 0 || idx >= book.chapter_count) return;
    chapter = idx;
    page = 0;
    if (load_chapter(chapter) == 0) {
        save_pos();
        log_state("chapter");
    }
}

static void on_key(int c) {
    if (!reading) {
        if (c == KEY_DOWN) {
            if (file_sel + 1 < file_count) file_sel++;
        } else if (c == KEY_UP) {
            if (file_sel > 0) file_sel--;
        } else if ((c == '\r' || c == '\n') &&
                   file_count > 0) {
            /* 位置保存が別ファイルなら最初から。 */
            if (g_strlen(cur_file) == 0 ||
                cur_file[0] != files[file_sel][0]) {
                /* 名前全体の比較は下で行う。 */
            }
            int same = 1;
            for (int i = 0;; i++) {
                if (cur_file[i] != files[file_sel][i]) {
                    same = 0;
                    break;
                }
                if (cur_file[i] == '\0') break;
            }
            if (!same) {
                chapter = 0;
                page = 0;
                bookmark_chapter = -1;
                bookmark_page = 0;
            }
            if (open_book(files[file_sel]) == 0) {
                save_pos();
                log_state("opened-book");
            } else {
                gui_log("epub: open failed");
            }
        }
        return;
    }
    if (c == KEY_PGDN || c == ' ') {
        if (page + 1 < page_count()) {
            page++;
            save_pos();
            log_state("page");
        } else if (chapter + 1 < book.chapter_count) {
            goto_chapter(chapter + 1);
        }
    } else if (c == KEY_PGUP) {
        if (page > 0) {
            page--;
            save_pos();
            log_state("page");
        } else if (chapter > 0) {
            goto_chapter(chapter - 1);
            page = page_count() - 1;
            save_pos();
            log_state("page");
        }
    } else if (c == KEY_RIGHT) {
        goto_chapter(chapter + 1);
    } else if (c == KEY_LEFT) {
        goto_chapter(chapter - 1);
    } else if (c == '+' || c == '=') {
        if (font_px < 30) font_px += 2;
        save_pos();
        log_state("font");
    } else if (c == '-') {
        if (font_px > 12) font_px -= 2;
        save_pos();
        log_state("font");
    } else if (c == 'b' || c == 'B') {
        bookmark_chapter = chapter;
        bookmark_page = page;
        save_pos();
        log_state("bookmark");
    } else if (c == 'q' || c == 'Q') {
        reading = 0;
        list_files();
        log_state("list");
    }
}

void app_main(void) {
    gui_log("epub: isolated app started");
    reading = 0;
    file_sel = 0;
    chapter = 0;
    page = 0;
    font_px = 18;
    bookmark_chapter = -1;
    bookmark_page = 0;
    cur_file[0] = '\0';
    book.title[0] = '\0';
    book.chapter_count = 0;
    load_pos();
    list_files();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("epub: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
