/* PrismOS — 間隔反復学習 (分離ゲスト)
 *
 * 110 本プログラム第 50 弾 (83/110)。SM-2 系の
 * スケジューリングで、忘れかけた頃にカードを
 * 再出題する。今日が期日のカードだけが出題され、
 * 評価 (Again/Hard/Good/Easy) で次の間隔が決まる。
 * デッキは srs.txt (タブ区切り、最大 128 枚) へ
 * 保存し、無ければ英単語の見本デッキで始まる。
 * 今日の日付は RTC から取る。日本語入力は F9 で
 * IME を切り替える。
 *
 * 操作: Space=めくる、1=Again、2=Hard、3=Good、
 * 4=Easy、E=カード追加 (表を入力し Tab、裏を入力し
 * Enter)、D=削除、F6=保存、O=読込。
 */
#include "imecommon.h"
#include "../kernel/srscore.h"
#include "../kernel/srscore.c"

static srs_card cards[SRS_MAX_CARDS];
static int ncards;
static int cur_idx = -1; /* 出題中のカード番号 */
static int flipped;
static int editing; /* 0=学習 1=表入力 2=裏入力 */
static char edit_front[SRS_TEXT_MAX];
static char edit_back[SRS_TEXT_MAX];
static char status[192];
static int status_err;
static char filebuf[32768];
static int today;
static uint32_t today_ymd;

static const char *SAMPLE =
    "apple\tりんご\t0\t0\t250\t0\t0\n"
    "cat\tねこ\t0\t0\t250\t0\t0\n"
    "dog\tいぬ\t0\t0\t250\t0\t0\n"
    "book\tほん\t0\t0\t250\t0\t0\n"
    "school\tがっこう\t0\t0\t250\t0\t0\n"
    "water\tみず\t0\t0\t250\t0\t0\n"
    "friend\tともだち\t0\t0\t250\t0\t0\n"
    "morning\tあさ\t0\t0\t250\t0\t0\n";

static void cat(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    size_t p = g_strlen(buf);
    if (v < 0) {
        cat(buf, cap, "-");
        v = -v;
        p = g_strlen(buf);
    }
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

static void refresh_today(void) {
    gui_time t;
    g_memset(&t, 0, sizeof(t));
    gui_now(&t);
    if (t.year < 1970 || t.year > 2200 || t.month < 1 ||
        t.month > 12 || t.day < 1 || t.day > 31) {
        t.year = 2026;
        t.month = 1;
        t.day = 1;
    }
    today = srs_days_from_ymd((int)t.year, (int)t.month,
                              (int)t.day);
    today_ymd = t.year * 10000 + t.month * 100 + t.day;
}

static srs_card *cur(void) {
    return cur_idx >= 0 && cur_idx < ncards
               ? &cards[cur_idx]
               : NULL;
}
static void pick_next(void) {
    cur_idx = srs_next_due(cards, ncards, today);
    flipped = 0;
}
static void log_state(const char *what) {
    char buf[384];
    buf[0] = '\0';
    cat(buf, sizeof(buf), "srs: ");
    cat(buf, sizeof(buf), what);
    cat(buf, sizeof(buf), " cards ");
    cat_num(buf, sizeof(buf), ncards);
    cat(buf, sizeof(buf), " due ");
    cat_num(buf, sizeof(buf),
            srs_due_count(cards, ncards, today));
    cat(buf, sizeof(buf), " today ");
    cat_num(buf, sizeof(buf), (int)today_ymd);
    cat(buf, sizeof(buf), " front ");
    cat(buf, sizeof(buf), cur() ? cur()->front : "-");
    cat(buf, sizeof(buf), " flipped ");
    cat_num(buf, sizeof(buf), flipped);
    gui_log(buf);
}

static void save_deck(void) {
    int n = srs_write(cards, ncards, filebuf,
                      sizeof(filebuf));
    if (n < 0 ||
        gui_file_write("srs.txt", filebuf, (size_t)n) != 0) {
        set_status("Could not save srs.txt.",
                   "srs.txt に保存できませんでした", 1);
        return;
    }
    set_status("Saved srs.txt.", "srs.txt に保存しました",
               0);
    log_state("saved");
}
static int load_deck(void) {
    long len = gui_file_read("srs.txt", filebuf,
                             sizeof(filebuf) - 1);
    if (len <= 0) {
        return 0;
    }
    int n = srs_parse(filebuf, (size_t)len, cards,
                      SRS_MAX_CARDS);
    if (n <= 0) {
        return 0;
    }
    ncards = n;
    pick_next();
    return 1;
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Spaced Repetition (SM-2, max 128 cards)",
                     "間隔反復学習 (SM-2、最大128枚)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    char line[384];
    line[0] = '\0';
    cat(line, sizeof(line), L("Today ", "今日 "));
    cat_num(line, sizeof(line), (int)(today_ymd / 10000));
    cat(line, sizeof(line), "-");
    cat_num(line, sizeof(line),
            (int)(today_ymd / 100 % 100));
    cat(line, sizeof(line), "-");
    cat_num(line, sizeof(line), (int)(today_ymd % 100));
    cat(line, sizeof(line), L("  Due today ", "  今日の復習 "));
    cat_num(line, sizeof(line),
            srs_due_count(cards, ncards, today));
    cat(line, sizeof(line), L(" / ", " / 全"));
    cat_num(line, sizeof(line), ncards);
    cat(line, sizeof(line), L(" cards", "枚"));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 10;
    int cw = (int)th->surf_w - 2 * x;
    if (cw > 720) cw = 720;
    int ch = (int)th->surf_h - y - 4 * cell_h - 24;
    if (ch < 80) ch = 80;
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)cw,
                   (uint32_t)ch, 12, th->title_bg);
    srs_card *c = cur();
    if (editing) {
        line[0] = '\0';
        cat(line, sizeof(line),
            editing == 1 ? L("Front: ", "表: ")
                         : L("Back: ", "裏: "));
        cat(line, sizeof(line),
            editing == 1 ? edit_front : edit_back);
        cat(line, sizeof(line), "_");
        gui_text_small((uint32_t)(x + 16), (uint32_t)(y + 16),
                       line, 0xFFFFFF, -1);
        gui_text_small(
            (uint32_t)(x + 16), (uint32_t)(y + 16 + cell_h),
            editing == 1
                ? L("Tab goes to the back side.",
                    "Tabで裏面の入力へ")
                : L("Enter adds the card (due today).",
                    "Enterでカードを追加 (期日は今日)"),
            0xFFFFFF, -1);
    } else if (c != NULL) {
        const char *text = flipped ? c->back : c->front;
        uint32_t px = 40;
        uint32_t tw = gui_text_aa_w(text, px);
        while (tw > (uint32_t)(cw - 32) && px > 16) {
            px -= 4;
            tw = gui_text_aa_w(text, px);
        }
        gui_text_aa((uint32_t)(x + (cw - (int)tw) / 2),
                    (uint32_t)(y + ch / 2 - (int)px / 2), text,
                    0xFFFFFF, -1, px);
        line[0] = '\0';
        cat(line, sizeof(line),
            flipped ? L("Back  ", "裏  ") : L("Front  ", "表  "));
        cat(line, sizeof(line), L("reps ", "連続 "));
        cat_num(line, sizeof(line), c->reps);
        cat(line, sizeof(line), L("  lapses ", "  忘却 "));
        cat_num(line, sizeof(line), c->lapses);
        cat(line, sizeof(line), "  ease ");
        cat_num(line, sizeof(line), c->ease / 100);
        cat(line, sizeof(line), ".");
        cat_num(line, sizeof(line), c->ease % 100 / 10);
        cat_num(line, sizeof(line), c->ease % 10);
        cat(line, sizeof(line), L("  interval ", "  間隔 "));
        cat_num(line, sizeof(line), c->interval);
        cat(line, sizeof(line), L("d", "日"));
        gui_text_small((uint32_t)(x + 16),
                       (uint32_t)(y + ch - cell_h - 10), line,
                       0xFFFFFF, -1);
    } else {
        int earliest = srs_earliest_due(cards, ncards);
        line[0] = '\0';
        if (ncards == 0) {
            cat(line, sizeof(line),
                L("No cards. Press E to add one.",
                  "カードがありません。Eで追加"));
        } else {
            cat(line, sizeof(line),
                L("All done for today. Next review in ",
                  "今日の復習は終わりです。次は"));
            cat_num(line, sizeof(line), earliest - today);
            cat(line, sizeof(line), L(" day(s).", "日後です"));
        }
        gui_text_small((uint32_t)(x + 16), (uint32_t)(y + 16),
                       line, 0xFFFFFF, -1);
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
        L("Space flip, 1 Again, 2 Hard, 3 Good, 4 Easy, "
          "E add, D delete, F6 save, O load",
          "Spaceめくる、1 Again、2 Hard、3 Good、4 Easy、"
          "E追加、D削除、F6保存、O読込"),
        th->dim, (int32_t)th->window_bg);
    ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
}

static void grade_cur(int grade) {
    srs_card *c = cur();
    if (c == NULL) {
        return;
    }
    char front[SRS_TEXT_MAX];
    g_strcpy(front, c->front);
    int interval = srs_grade(c, grade, today);
    char buf[384];
    buf[0] = '\0';
    cat(buf, sizeof(buf), "srs: graded grade ");
    cat_num(buf, sizeof(buf), grade);
    cat(buf, sizeof(buf), " front ");
    cat(buf, sizeof(buf), front);
    cat(buf, sizeof(buf), " interval ");
    cat_num(buf, sizeof(buf), interval);
    cat(buf, sizeof(buf), " ease ");
    cat_num(buf, sizeof(buf), c->ease);
    cat(buf, sizeof(buf), " reps ");
    cat_num(buf, sizeof(buf), c->reps);
    cat(buf, sizeof(buf), " due_in ");
    cat_num(buf, sizeof(buf), c->due - today);
    gui_log(buf);
    pick_next();
    log_state("next");
}

static void on_key_edit(int c) {
    char *dst = editing == 1 ? edit_front : edit_back;
    if (ime_feed_into(c, dst, SRS_TEXT_MAX)) {
        return;
    }
    if (c == '\t' && editing == 1) {
        editing = 2;
        log_state("edit-back");
    } else if ((c == '\n' || c == '\r') && editing == 2) {
        if (edit_front[0] == '\0' || edit_back[0] == '\0') {
            set_status("Both sides need text.",
                       "表と裏の両方を入力してください", 1);
            return;
        }
        if (ncards >= SRS_MAX_CARDS) {
            set_status("Deck full (128).",
                       "デッキは最大128枚です", 1);
            editing = 0;
            return;
        }
        g_strcpy(cards[ncards].front, edit_front);
        g_strcpy(cards[ncards].back, edit_back);
        srs_card_init(&cards[ncards], today);
        ncards++;
        editing = 0;
        pick_next();
        set_status("Card added (due today).",
                   "カードを追加しました (期日は今日)", 0);
        log_state("added");
    } else if (c == 0x08 || c == 0x7F) {
        ime_backspace(dst);
    } else if (c >= 0x20 && c < 0x7F && c != '\t') {
        char tmp[2] = {(char)c, '\0'};
        ime_append(dst, SRS_TEXT_MAX, tmp);
    }
}

static void on_key(int c) {
    if (editing) {
        on_key_edit(c);
        return;
    }
    if (c == ' ') {
        if (cur() != NULL) {
            flipped = !flipped;
            log_state("flip");
        }
    } else if (c >= '1' && c <= '4') {
        grade_cur(c - '1');
    } else if (c == 'e' || c == 'E') {
        editing = 1;
        edit_front[0] = '\0';
        edit_back[0] = '\0';
        log_state("edit-front");
    } else if (c == 'd' || c == 'D') {
        if (cur() != NULL) {
            for (int i = cur_idx; i + 1 < ncards; i++) {
                cards[i] = cards[i + 1];
            }
            ncards--;
            pick_next();
            set_status("Card deleted.",
                       "カードを削除しました", 0);
            log_state("deleted");
        }
    } else if (c == KEY_F6) {
        save_deck();
    } else if (c == 'o' || c == 'O') {
        refresh_today();
        if (load_deck()) {
            set_status("Loaded srs.txt.",
                       "srs.txt を読み込みました", 0);
            log_state("loaded");
        } else {
            set_status("srs.txt not found.",
                       "srs.txt がありません", 1);
        }
    }
}

void app_main(void) {
    gui_log("srs: isolated app started");
    refresh_today();
    if (!load_deck()) {
        ncards = srs_parse(SAMPLE, g_strlen(SAMPLE), cards,
                           SRS_MAX_CARDS);
        for (int i = 0; i < ncards; i++) {
            cards[i].due = today;
        }
        pick_next();
        set_status("Sample deck. F6 saves srs.txt.",
                   "見本デッキです。F6でsrs.txt保存", 0);
    } else {
        set_status("Loaded srs.txt.",
                   "srs.txt を読み込みました", 0);
    }
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("srs: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
