/* PrismOS — 辞書 (分離ゲスト)
 *
 * 110 本プログラム第 49 弾 (81/110)。内蔵の基本
 * 語彙 306 語 (自前データ、外部辞書は使っていない)
 * を英和・和英で前方一致・部分一致検索する。
 * お気に入りと履歴は dict-user.txt へ保存する。
 * 日本語入力は F9 で IME を切り替える。
 *
 * 操作: 文字入力=検索、上下=選択、Enter=履歴へ記録、
 * Tab=検索対象切替 (両方/英語/日本語)、
 * F6=お気に入り切替、PgUp/PgDn=ページ移動。
 */
#include "imecommon.h"
#include "../kernel/dictcore.h"
#include "../kernel/dictcore.c"

#define MAX_FAV 32
#define MAX_HIST 20

static char query[64];
static int mode; /* DICT_SEARCH_* */
static int results[512];
static int result_total;
static int sel;
static char fav[MAX_FAV][DICT_WORD_MAX];
static int fav_n;
static char hist[MAX_HIST][DICT_WORD_MAX];
static int hist_n;
static char status[192];
static int status_err;
static char filebuf[4096];

static void cat(char *buf, size_t cap, const char *s) {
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
static void set_status(const char *en, const char *ja,
                       int err) {
    const char *s = L(en, ja);
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = s[i];
        i++;
    }
    status[i] = '\0';
    status_err = err;
}

static int word_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}
static int is_fav(const char *w) {
    for (int i = 0; i < fav_n; i++) {
        if (word_eq(fav[i], w)) {
            return 1;
        }
    }
    return 0;
}

static void save_user(void) {
    int n = dict_user_write(fav, fav_n, hist, hist_n, filebuf,
                            sizeof(filebuf));
    if (n >= 0) {
        gui_file_write("dict-user.txt", filebuf, (size_t)n);
    }
}
static void load_user(void) {
    long len = gui_file_read("dict-user.txt", filebuf,
                             sizeof(filebuf) - 1);
    if (len > 0) {
        dict_user_parse(filebuf, (size_t)len, fav, MAX_FAV,
                        &fav_n, hist, MAX_HIST, &hist_n);
    }
}

static void research(void) {
    result_total =
        dict_search(query, mode, results, 512);
    if (sel >= result_total) {
        sel = result_total > 0 ? result_total - 1 : 0;
    }
    if (sel < 0) {
        sel = 0;
    }
}

static void log_state(const char *what) {
    char buf[256];
    buf[0] = '\0';
    cat(buf, sizeof(buf), "dict: ");
    cat(buf, sizeof(buf), what);
    cat(buf, sizeof(buf), " query ");
    cat(buf, sizeof(buf), query[0] ? query : "-");
    cat(buf, sizeof(buf), " mode ");
    cat_num(buf, sizeof(buf), mode);
    cat(buf, sizeof(buf), " results ");
    cat_num(buf, sizeof(buf), result_total);
    cat(buf, sizeof(buf), " first ");
    cat(buf, sizeof(buf),
        result_total > 0 ? dict_en(results[0]) : "-");
    cat(buf, sizeof(buf), " sel ");
    cat(buf, sizeof(buf),
        result_total > 0 ? dict_en(results[sel]) : "-");
    cat(buf, sizeof(buf), " fav ");
    cat_num(buf, sizeof(buf), fav_n);
    cat(buf, sizeof(buf), " hist ");
    cat_num(buf, sizeof(buf), hist_n);
    gui_log(buf);
}

static void record_hist(const char *w) {
    for (int i = 0; i < hist_n; i++) {
        if (word_eq(hist[i], w)) {
            for (int j = i; j > 0; j--) {
                g_strcpy(hist[j], hist[j - 1]);
            }
            g_strcpy(hist[0], w);
            return;
        }
    }
    int top = hist_n < MAX_HIST ? hist_n : MAX_HIST - 1;
    for (int j = top; j > 0; j--) {
        g_strcpy(hist[j], hist[j - 1]);
    }
    size_t i = 0;
    while (w[i] != '\0' && i + 1 < DICT_WORD_MAX) {
        hist[0][i] = w[i];
        i++;
    }
    hist[0][i] = '\0';
    if (hist_n < MAX_HIST) {
        hist_n++;
    }
}

static void toggle_fav(void) {
    if (result_total == 0) {
        return;
    }
    const char *w = dict_en(results[sel]);
    for (int i = 0; i < fav_n; i++) {
        if (word_eq(fav[i], w)) {
            for (int j = i; j + 1 < fav_n; j++) {
                g_strcpy(fav[j], fav[j + 1]);
            }
            fav_n--;
            save_user();
            set_status("Removed from favorites.",
                       "お気に入りから外しました", 0);
            log_state("fav-off");
            return;
        }
    }
    if (fav_n >= MAX_FAV) {
        set_status("Favorites full (32).",
                   "お気に入りは最大32件です", 1);
        return;
    }
    size_t i = 0;
    while (w[i] != '\0' && i + 1 < DICT_WORD_MAX) {
        fav[fav_n][i] = w[i];
        i++;
    }
    fav[fav_n][i] = '\0';
    fav_n++;
    save_user();
    set_status("Added to favorites.",
               "お気に入りに追加しました", 0);
    log_state("fav-on");
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    char line[384];
    line[0] = '\0';
    cat(line, sizeof(line),
        L("Dictionary (306 built-in words)",
          "辞書 (内蔵306語)"));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->accent,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    line[0] = '\0';
    cat(line, sizeof(line), L("Search: ", "検索: "));
    cat(line, sizeof(line), query);
    cat(line, sizeof(line), "_  [");
    cat(line, sizeof(line),
        mode == DICT_SEARCH_BOTH
            ? L("both", "両方")
            : mode == DICT_SEARCH_EN ? L("English", "英語")
                                     : L("Japanese", "日本語"));
    cat(line, sizeof(line), "]  ");
    cat_num(line, sizeof(line), result_total);
    cat(line, sizeof(line), L(" matches", " 件"));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 6;
    int rows = ((int)th->surf_h - y - 3 * cell_h - 16) / cell_h;
    if (rows < 4) rows = 4;
    int start = 0;
    if (sel >= rows) {
        start = sel - rows + 1;
    }
    int shown = result_total < 512 ? result_total : 512;
    for (int r = 0; r < rows && start + r < shown; r++) {
        int idx = results[start + r];
        line[0] = '\0';
        cat(line, sizeof(line),
            start + r == sel ? "> " : "  ");
        cat(line, sizeof(line),
            is_fav(dict_en(idx)) ? "* " : "  ");
        cat(line, sizeof(line), dict_en(idx));
        cat(line, sizeof(line), "  ");
        cat(line, sizeof(line), dict_ja(idx));
        gui_text_small(
            (uint32_t)x, (uint32_t)(y + r * cell_h), line,
            start + r == sel ? th->accent : th->text,
            (int32_t)th->window_bg);
    }
    if (result_total == 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("No matches.", "一致する語がありません"),
                       th->dim, (int32_t)th->window_bg);
    }
    /* お気に入りと履歴 (右側)。 */
    int rx = (int)th->surf_w - 260;
    if (rx > x + 420) {
        int ry = y;
        gui_text_small((uint32_t)rx, (uint32_t)ry,
                       L("Favorites", "お気に入り"), th->accent,
                       (int32_t)th->window_bg);
        ry += cell_h;
        for (int i = 0; i < fav_n && i < 8; i++) {
            gui_text_small((uint32_t)rx, (uint32_t)ry, fav[i],
                           th->text, (int32_t)th->window_bg);
            ry += cell_h;
        }
        ry += cell_h;
        gui_text_small((uint32_t)rx, (uint32_t)ry,
                       L("History", "履歴"), th->accent,
                       (int32_t)th->window_bg);
        ry += cell_h;
        for (int i = 0; i < hist_n && i < 8; i++) {
            gui_text_small((uint32_t)rx, (uint32_t)ry, hist[i],
                           th->dim, (int32_t)th->window_bg);
            ry += cell_h;
        }
    }
    if (status[0] != '\0') {
        gui_text_small(12,
                       (uint32_t)((int)th->surf_h - 2 * cell_h - 6),
                       status,
                       status_err ? 0xE5484D : th->accent,
                       (int32_t)th->window_bg);
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Type to search, Up/Down select, Enter record, "
          "Tab target, F6 favorite, F9 IME",
          "入力で検索、上下で選択、Enterで履歴、"
          "Tabで対象、F6お気に入り、F9でIME"),
        th->dim, (int32_t)th->window_bg);
    ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
}

static void on_key(int c) {
    if (ime_feed_into(c, query, sizeof(query))) {
        sel = 0;
        research();
        log_state("search");
        return;
    }
    if (c == '\t') {
        mode = (mode + 1) % 3;
        sel = 0;
        research();
        log_state("mode");
    } else if (c == KEY_DOWN) {
        if (sel + 1 < result_total && sel + 1 < 512) sel++;
        log_state("select");
    } else if (c == KEY_UP) {
        if (sel > 0) sel--;
        log_state("select");
    } else if (c == KEY_PGDN) {
        sel += 10;
        if (sel >= result_total) {
            sel = result_total > 0 ? result_total - 1 : 0;
        }
        log_state("select");
    } else if (c == KEY_PGUP) {
        sel -= 10;
        if (sel < 0) sel = 0;
        log_state("select");
    } else if (c == '\n' || c == '\r') {
        if (result_total > 0) {
            record_hist(dict_en(results[sel]));
            save_user();
            set_status("Recorded in history.",
                       "履歴に記録しました", 0);
            log_state("recorded");
        }
    } else if (c == KEY_F6) {
        toggle_fav();
    } else if (c == 0x08 || c == 0x7F) {
        ime_backspace(query);
        sel = 0;
        research();
        log_state("search");
    } else if (c >= 0x20 && c < 0x7F) {
        char tmp[2] = {(char)c, '\0'};
        ime_append(query, sizeof(query), tmp);
        sel = 0;
        research();
        log_state("search");
    }
}

void app_main(void) {
    gui_log("dict: isolated app started");
    load_user();
    research();
    set_status("Type to search 306 words. F9 toggles IME "
               "for Japanese.",
               "306語を検索できます。日本語入力はF9でIME",
               0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("dict: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
