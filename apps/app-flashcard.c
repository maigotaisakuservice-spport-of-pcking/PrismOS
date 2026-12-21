/* PrismOS — フラッシュカード学習 (分離ゲスト)
 *
 * 110 本プログラム第 49 弾 (82/110)。カードを
 * めくって正解/不正解を記録する学習と、カードの
 * 追加・削除ができる。デッキは flashcards.txt
 * (タブ区切り、最大 128 枚) へ保存し、無ければ
 * 英単語の見本デッキで始まる。日本語入力は F9 で
 * IME を切り替える。
 *
 * 操作: Space=めくる、1/Y=正解、2/N=不正解、
 * 左右=前後のカード、S=シャッフル、E=カード追加
 * (表を入力し Tab、裏を入力し Enter)、D=削除、
 * F6=保存、O=読込。
 */
#include "imecommon.h"
#include "../kernel/flashcore.h"
#include "../kernel/flashcore.c"

static flash_card cards[FLASH_MAX_CARDS];
static int ncards;
static int order[FLASH_MAX_CARDS];
static int pos; /* order 上の位置 */
static int flipped;
static int editing; /* 0=学習 1=表入力 2=裏入力 */
static char edit_front[FLASH_TEXT_MAX];
static char edit_back[FLASH_TEXT_MAX];
static uint32_t shuffle_seed = 1;
static char status[192];
static int status_err;
static char filebuf[32768];

static const char *SAMPLE =
    "apple\tりんご\t0\t0\n"
    "cat\tねこ\t0\t0\n"
    "dog\tいぬ\t0\t0\n"
    "book\tほん\t0\t0\n"
    "school\tがっこう\t0\t0\n"
    "water\tみず\t0\t0\n"
    "friend\tともだち\t0\t0\n"
    "morning\tあさ\t0\t0\n";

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

static flash_card *cur(void) {
    return ncards > 0 ? &cards[order[pos]] : NULL;
}
static void totals(int *ok, int *ng) {
    *ok = 0;
    *ng = 0;
    for (int i = 0; i < ncards; i++) {
        *ok += cards[i].correct;
        *ng += cards[i].wrong;
    }
}
static void log_state(const char *what) {
    int ok, ng;
    totals(&ok, &ng);
    char buf[320];
    buf[0] = '\0';
    cat(buf, sizeof(buf), "flashcard: ");
    cat(buf, sizeof(buf), what);
    cat(buf, sizeof(buf), " cards ");
    cat_num(buf, sizeof(buf), ncards);
    cat(buf, sizeof(buf), " pos ");
    cat_num(buf, sizeof(buf), ncards ? pos + 1 : 0);
    cat(buf, sizeof(buf), " front ");
    cat(buf, sizeof(buf), cur() ? cur()->front : "-");
    cat(buf, sizeof(buf), " flipped ");
    cat_num(buf, sizeof(buf), flipped);
    cat(buf, sizeof(buf), " correct ");
    cat_num(buf, sizeof(buf), ok);
    cat(buf, sizeof(buf), " wrong ");
    cat_num(buf, sizeof(buf), ng);
    gui_log(buf);
}

static void reset_order(void) {
    for (int i = 0; i < ncards; i++) {
        order[i] = i;
    }
    pos = 0;
    flipped = 0;
}
static void save_deck(void) {
    int n = flash_write(cards, ncards, filebuf,
                        sizeof(filebuf));
    if (n < 0 ||
        gui_file_write("flashcards.txt", filebuf,
                       (size_t)n) != 0) {
        set_status("Could not save flashcards.txt.",
                   "flashcards.txt に保存できませんでした", 1);
        return;
    }
    set_status("Saved flashcards.txt.",
               "flashcards.txt に保存しました", 0);
    log_state("saved");
}
static int load_deck(void) {
    long len = gui_file_read("flashcards.txt", filebuf,
                             sizeof(filebuf) - 1);
    if (len <= 0) {
        return 0;
    }
    int n = flash_parse(filebuf, (size_t)len, cards,
                        FLASH_MAX_CARDS);
    if (n <= 0) {
        return 0;
    }
    ncards = n;
    reset_order();
    return 1;
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Flashcards (max 128 cards)",
                     "フラッシュカード (最大128枚)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    int ok, ng;
    totals(&ok, &ng);
    char line[320];
    line[0] = '\0';
    cat(line, sizeof(line), L("Card ", "カード "));
    cat_num(line, sizeof(line), ncards ? pos + 1 : 0);
    cat(line, sizeof(line), "/");
    cat_num(line, sizeof(line), ncards);
    cat(line, sizeof(line), L("  Correct ", "  正解 "));
    cat_num(line, sizeof(line), ok);
    cat(line, sizeof(line), L("  Wrong ", "  不正解 "));
    cat_num(line, sizeof(line), ng);
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 10;
    /* カード本体。 */
    int cw = (int)th->surf_w - 2 * x;
    if (cw > 720) cw = 720;
    int ch = (int)th->surf_h - y - 4 * cell_h - 24;
    if (ch < 80) ch = 80;
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)cw,
                   (uint32_t)ch, 12, th->title_bg);
    flash_card *c = cur();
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
                : L("Enter adds the card.",
                    "Enterでカードを追加"),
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
            flipped ? L("Back", "裏") : L("Front", "表"));
        cat(line, sizeof(line), L("  this card: ", "  このカード: "));
        cat_num(line, sizeof(line), c->correct);
        cat(line, sizeof(line), "/");
        cat_num(line, sizeof(line), c->wrong);
        gui_text_small((uint32_t)(x + 16),
                       (uint32_t)(y + ch - cell_h - 10), line,
                       0xFFFFFF, -1);
    } else {
        gui_text_small((uint32_t)(x + 16), (uint32_t)(y + 16),
                       L("No cards. Press E to add one.",
                         "カードがありません。Eで追加"),
                       0xFFFFFF, -1);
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
        L("Space flip, 1 correct, 2 wrong, Left/Right move, "
          "S shuffle, E add, D delete, F6 save, O load",
          "Spaceめくる、1正解、2不正解、左右移動、"
          "Sシャッフル、E追加、D削除、F6保存、O読込"),
        th->dim, (int32_t)th->window_bg);
    ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
}

static void next_card(int dir) {
    if (ncards == 0) {
        return;
    }
    pos = (pos + dir + ncards) % ncards;
    flipped = 0;
}

static void on_key_edit(int c) {
    char *dst = editing == 1 ? edit_front : edit_back;
    if (ime_feed_into(c, dst, FLASH_TEXT_MAX)) {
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
        if (ncards >= FLASH_MAX_CARDS) {
            set_status("Deck full (128).",
                       "デッキは最大128枚です", 1);
            editing = 0;
            return;
        }
        g_strcpy(cards[ncards].front, edit_front);
        g_strcpy(cards[ncards].back, edit_back);
        cards[ncards].correct = 0;
        cards[ncards].wrong = 0;
        ncards++;
        order[ncards - 1] = ncards - 1;
        pos = ncards - 1;
        flipped = 0;
        editing = 0;
        set_status("Card added.", "カードを追加しました", 0);
        log_state("added");
    } else if (c == 0x08 || c == 0x7F) {
        ime_backspace(dst);
    } else if (c >= 0x20 && c < 0x7F && c != '\t') {
        char tmp[2] = {(char)c, '\0'};
        ime_append(dst, FLASH_TEXT_MAX, tmp);
    }
}

static void on_key(int c) {
    if (editing) {
        on_key_edit(c);
        return;
    }
    if (c == ' ') {
        flipped = !flipped;
        log_state("flip");
    } else if (c == '1' || c == 'y' || c == 'Y') {
        if (cur() != NULL) {
            cur()->correct++;
            log_state("correct");
            next_card(1);
        }
    } else if (c == '2' || c == 'n' || c == 'N') {
        if (cur() != NULL) {
            cur()->wrong++;
            log_state("wrong");
            next_card(1);
        }
    } else if (c == KEY_RIGHT) {
        next_card(1);
        log_state("next");
    } else if (c == KEY_LEFT) {
        next_card(-1);
        log_state("prev");
    } else if (c == 's' || c == 'S') {
        shuffle_seed = shuffle_seed * 31 + 7;
        flash_shuffle(order, ncards, shuffle_seed);
        pos = 0;
        flipped = 0;
        set_status("Shuffled.", "シャッフルしました", 0);
        log_state("shuffled");
    } else if (c == 'e' || c == 'E') {
        editing = 1;
        edit_front[0] = '\0';
        edit_back[0] = '\0';
        log_state("edit-front");
    } else if (c == 'd' || c == 'D') {
        if (cur() != NULL) {
            int idx = order[pos];
            for (int i = idx; i + 1 < ncards; i++) {
                cards[i] = cards[i + 1];
            }
            ncards--;
            reset_order();
            set_status("Card deleted.",
                       "カードを削除しました", 0);
            log_state("deleted");
        }
    } else if (c == KEY_F6) {
        save_deck();
    } else if (c == 'o' || c == 'O') {
        if (load_deck()) {
            set_status("Loaded flashcards.txt.",
                       "flashcards.txt を読み込みました", 0);
            log_state("loaded");
        } else {
            set_status("flashcards.txt not found.",
                       "flashcards.txt がありません", 1);
        }
    }
}

void app_main(void) {
    gui_log("flashcard: isolated app started");
    if (!load_deck()) {
        ncards = flash_parse(SAMPLE, g_strlen(SAMPLE), cards,
                             FLASH_MAX_CARDS);
        reset_order();
        set_status("Sample deck. F6 saves flashcards.txt.",
                   "見本デッキです。F6でflashcards.txt保存",
                   0);
    } else {
        set_status("Loaded flashcards.txt.",
                   "flashcards.txt を読み込みました", 0);
    }
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("flashcard: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
