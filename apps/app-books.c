/* PrismOS — 読書管理 (分離ゲスト)
 *
 * 110 本プログラム第 51 弾 (90/110)。本の登録・進捗・
 * 評価・メモ、検索・並び替え。books.txt (TSV) に保存。
 *
 * 操作: a=登録、/=検索、s=並び替え、d=削除、
 * +/-=進捗 10 ページ、1..5=評価、矢印=選択。
 * 登録中は Tab=項目移動、Enter=保存。F9=日本語入力。
 */
#include "guilib.h"
#include "imecommon.h"
#include "../kernel/bookcore.h"
#include "../kernel/bookcore.c"

static book_list list;
static int selected;
static int sort_mode;
static int mode; /* 0 一覧 1 登録 2 検索 */
static int field; /* 登録中の項目 0題名 1著者 2ページ 3メモ */
static char f_title[BOOK_TITLE_MAX];
static char f_author[BOOK_AUTHOR_MAX];
static char f_pages[8];
static char f_memo[BOOK_MEMO_MAX];
static char query[48];

static void cat_str(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}

static void save_books(void) {
    static char buf[16384];
    int n = book_serialize(&list, buf, sizeof(buf));
    (void)gui_file_write("books.txt", buf, (size_t)n);
}

static void load_books(void) {
    static char buf[16384];
    book_init(&list);
    long n = gui_file_read("books.txt", buf, sizeof(buf) - 1);
    if (n > 0) {
        book_parse(&list, buf, (size_t)n);
    }
    if (list.count == 0) {
        book_add(&list, "Kokoro", "Natsume Soseki", 300);
        book_add(&list, "Botchan", "Natsume Soseki", 200);
        save_books();
    }
}

static void log_state(const char *what) {
    char buf[256];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "books: ");
    cat_str(buf, sizeof(buf), what);
    cat_str(buf, sizeof(buf), " count ");
    cat_num(buf, sizeof(buf), list.count);
    if (selected >= 0 && selected < list.count) {
        const book_entry *b = &list.books[selected];
        cat_str(buf, sizeof(buf), " selected ");
        cat_str(buf, sizeof(buf), b->title);
        cat_str(buf, sizeof(buf), " read ");
        cat_num(buf, sizeof(buf), b->read);
        cat_str(buf, sizeof(buf), "/");
        cat_num(buf, sizeof(buf), b->pages);
        cat_str(buf, sizeof(buf), " rating ");
        cat_num(buf, sizeof(buf), b->rating);
    }
    gui_log(buf);
}

static int visible_indices(int *out) {
    if (mode == 2 || query[0] != '\0') {
        return book_search(&list, query, out, BOOK_MAX);
    }
    for (int i = 0; i < list.count; i++) out[i] = i;
    return list.count;
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8,
                   L("Reading Log", "読書管理"), th->accent,
                   (int32_t)th->window_bg);
    if (mode == 1) {
        const char *labels[4] = {
            L("Title", "題名"), L("Author", "著者"),
            L("Pages", "ページ数"), L("Memo", "メモ")};
        const char *values[4] = {f_title, f_author, f_pages, f_memo};
        int y = 60;
        for (int i = 0; i < 4; i++) {
            char line[192];
            line[0] = '\0';
            cat_str(line, sizeof(line), i == field ? "> " : "  ");
            cat_str(line, sizeof(line), labels[i]);
            cat_str(line, sizeof(line), ": ");
            cat_str(line, sizeof(line), values[i]);
            if (i == field) cat_str(line, sizeof(line), "_");
            gui_text_aa(24, (uint32_t)y, line,
                        i == field ? th->text : th->dim,
                        (int32_t)th->window_bg, 22);
            y += 36;
        }
        gui_text_small(12,
                       (uint32_t)((int)th->surf_h - cell_h - 4),
                       L("Tab: next field, Enter: save, Esc: cancel (F9: Japanese)",
                         "Tab=項目移動、Enter=保存、Esc=取消 (F9=日本語入力)"),
                       th->dim, (int32_t)th->window_bg);
        ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
        return;
    }
    int idx[BOOK_MAX];
    int n = visible_indices(idx);
    int y = 40;
    if (mode == 2 || query[0] != '\0') {
        char line[96];
        line[0] = '\0';
        cat_str(line, sizeof(line), L("Search: ", "検索: "));
        cat_str(line, sizeof(line), query);
        cat_str(line, sizeof(line), "_");
        gui_text_small(12, (uint32_t)y, line, th->text,
                       (int32_t)th->window_bg);
        y += cell_h + 6;
    }
    for (int r = 0; r < n && y < (int)th->surf_h - 3 * cell_h;
         r++) {
        const book_entry *b = &list.books[idx[r]];
        int sel = idx[r] == selected;
        if (sel) {
            gui_fill_round(8, (uint32_t)(y - 2), 764,
                           (uint32_t)(cell_h + 6), 5, th->card);
        }
        char line[256];
        line[0] = '\0';
        cat_str(line, sizeof(line), b->title);
        cat_str(line, sizeof(line), "  ");
        cat_str(line, sizeof(line), b->author);
        cat_str(line, sizeof(line), "  ");
        cat_num(line, sizeof(line), b->read);
        cat_str(line, sizeof(line), "/");
        cat_num(line, sizeof(line), b->pages);
        cat_str(line, sizeof(line), " (");
        cat_num(line, sizeof(line),
                book_progress_permille(b) / 10);
        cat_str(line, sizeof(line), "%)");
        if (b->rating > 0) {
            cat_str(line, sizeof(line), "  *");
            cat_num(line, sizeof(line), b->rating);
        }
        gui_text_small(16, (uint32_t)y, line,
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        /* 進捗バー。 */
        gui_fill(560, (uint32_t)(y + 4), 200, 8, th->card);
        int w = book_progress_permille(b) * 200 / 1000;
        if (w > 0) {
            gui_fill(560, (uint32_t)(y + 4), (uint32_t)w, 8,
                     th->accent);
        }
        y += cell_h + 10;
    }
    if (selected >= 0 && selected < list.count &&
        list.books[selected].memo[0] != '\0') {
        char line[160];
        line[0] = '\0';
        cat_str(line, sizeof(line), L("Memo: ", "メモ: "));
        cat_str(line, sizeof(line), list.books[selected].memo);
        gui_text_small(12,
                       (uint32_t)((int)th->surf_h - 2 * cell_h - 10),
                       line, th->dim, (int32_t)th->window_bg);
    }
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - cell_h - 4),
                   mode == 2
                       ? L("Type to search, Enter: done",
                           "入力で検索、Enter=確定")
                       : L("a add, / search, s sort, d delete, +/- progress, 1-5 rating",
                           "a=登録、/=検索、s=並び替え、d=削除、+/-=進捗、1-5=評価"),
                   th->dim, (int32_t)th->window_bg);
    ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
}

static int atoi_small(const char *s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v;
}

static void move_selection(int delta) {
    int idx[BOOK_MAX];
    int n = visible_indices(idx);
    if (n == 0) return;
    int pos = 0;
    for (int i = 0; i < n; i++) {
        if (idx[i] == selected) pos = i;
    }
    pos += delta;
    if (pos < 0) pos = 0;
    if (pos >= n) pos = n - 1;
    selected = idx[pos];
    log_state("selected");
}

static void on_key(int c) {
    if (mode == 1) {
        char *dst = field == 0   ? f_title
                    : field == 1 ? f_author
                    : field == 2 ? f_pages
                                 : f_memo;
        size_t cap = field == 0   ? sizeof(f_title)
                     : field == 1 ? sizeof(f_author)
                     : field == 2 ? sizeof(f_pages)
                                  : sizeof(f_memo);
        if (c == '\t') {
            field = (field + 1) % 4;
            return;
        }
        if (c == '\r' || c == '\n') {
            int i = book_add(&list, f_title, f_author,
                             atoi_small(f_pages));
            if (i >= 0) {
                size_t m = g_strlen(f_memo);
                if (m >= sizeof(list.books[i].memo)) {
                    m = sizeof(list.books[i].memo) - 1;
                }
                g_memcpy(list.books[i].memo, f_memo, m);
                list.books[i].memo[m] = '\0';
                selected = i;
                save_books();
                log_state("added");
            } else {
                gui_log("books: add failed");
            }
            mode = 0;
            return;
        }
        if (c == 0x1B) {
            mode = 0;
            return;
        }
        if (c == 0x08 || c == 0x7F) {
            ime_backspace(dst);
            return;
        }
        if (field == 2) {
            if (c >= '0' && c <= '9') {
                size_t n = g_strlen(dst);
                if (n + 1 < cap) {
                    dst[n] = (char)c;
                    dst[n + 1] = '\0';
                }
            }
            return;
        }
        if (ime_feed_into(c, dst, cap)) {
            return;
        }
        if (c >= 0x20 && c <= 0x7E) {
            char tmp[2] = {(char)c, '\0'};
            ime_append(dst, cap, tmp);
        }
        return;
    }
    if (mode == 2) {
        if (c == '\r' || c == '\n' || c == 0x1B) {
            mode = 0;
            int idx[BOOK_MAX];
            int n = visible_indices(idx);
            if (n > 0) selected = idx[0];
            log_state("search");
            return;
        }
        if (c == 0x08 || c == 0x7F) {
            ime_backspace(query);
            return;
        }
        if (ime_feed_into(c, query, sizeof(query))) {
            return;
        }
        if (c >= 0x20 && c <= 0x7E) {
            char tmp[2] = {(char)c, '\0'};
            ime_append(query, sizeof(query), tmp);
        }
        return;
    }
    /* 一覧モード。Esc はシェル側で戻る。 */
    if (c == KEY_DOWN) {
        move_selection(1);
    } else if (c == KEY_UP) {
        move_selection(-1);
    } else if (c == 'a' || c == 'A') {
        mode = 1;
        field = 0;
        f_title[0] = f_author[0] = f_pages[0] = f_memo[0] = '\0';
        gui_log("books: add mode");
    } else if (c == '/') {
        mode = 2;
        query[0] = '\0';
        gui_log("books: search mode");
    } else if (c == 's' || c == 'S') {
        sort_mode = (sort_mode + 1) % 3;
        book_sort(&list, sort_mode);
        selected = list.count > 0 ? 0 : -1;
        save_books();
        log_state("sorted");
    } else if (c == 'd' || c == 'D') {
        if (book_remove(&list, selected) == 0) {
            if (selected >= list.count) {
                selected = list.count - 1;
            }
            save_books();
            log_state("deleted");
        }
    } else if ((c == '+' || c == '=') && selected >= 0) {
        book_set_read(&list, selected,
                      list.books[selected].read + 10);
        save_books();
        log_state("progress");
    } else if (c == '-' && selected >= 0) {
        book_set_read(&list, selected,
                      list.books[selected].read - 10);
        save_books();
        log_state("progress");
    } else if (c >= '1' && c <= '5' && selected >= 0) {
        book_set_rating(&list, selected, c - '0');
        save_books();
        log_state("rated");
    }
}

void app_main(void) {
    gui_log("books: isolated app started");
    mode = 0;
    sort_mode = 0;
    query[0] = '\0';
    load_books();
    selected = list.count > 0 ? 0 : -1;
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("books: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            /* 登録/検索中の Esc はアプリ内で処理する。 */
            if (mode != 0 && (int)ev.code == 0x1B) {
                on_key(0x1B);
                draw();
                continue;
            }
            on_key((int)ev.code);
        }
        draw();
    }
}
