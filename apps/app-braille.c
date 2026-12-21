/* PrismOS — 点字変換 (分離ゲスト)
 *
 * 110 本プログラム第 53 弾 (98/110)。テキストを
 * 6 点点字セル列へ変換して大きなドットで表示し、
 * セル列から逆変換したテキストも並べて見せる。
 * 対応はひらがな (濁音・半濁音・拗音・促音・長音)、
 * カタカナ (同等)、英字 (外字符+大字符)、数字
 * (数符)、基本記号と空白。漢字は読みが分からない
 * ため変換できず「？」セル+未対応数で示すことを
 * 画面に明記する。結果は braille.txt へ保存する
 * (保護ファイルへの書き込みは委譲側で拒否)。
 *
 * 操作: 文字入力 (F9=日本語入力)、Backspace=削除、
 * F2=サンプル文、F3=消去、F6/Enter=保存。
 */
#include "guilib.h"
#include "imecommon.h"
#include "../kernel/braillecore.h"
#include "../kernel/braillecore.c"

#define TEXT_CAP 192
#define CELL_CAP 256

static char text_buf[TEXT_CAP];
static uint8_t cells[CELL_CAP];
static int cell_count;
static int unsupported;
static char back_buf[512];
static int back_unknown;
static char status[96];

static const char *const SAMPLE =
    "きょうは てんきです。";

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

static int text_matches_back(void) {
    size_t i = 0;
    while (text_buf[i] != '\0' && back_buf[i] != '\0') {
        if (text_buf[i] != back_buf[i]) {
            return 0;
        }
        i++;
    }
    return text_buf[i] == back_buf[i];
}

static void recompute(void) {
    unsupported = 0;
    cell_count = braille_from_text(text_buf, cells,
                                   CELL_CAP,
                                   &unsupported);
    if (cell_count < 0) {
        cell_count = 0;
    }
    back_unknown = 0;
    if (braille_to_text(cells, cell_count, back_buf,
                        (int)sizeof(back_buf),
                        &back_unknown) < 0) {
        back_buf[0] = '\0';
    }
}

static void log_state(const char *what) {
    char b[640];
    b[0] = '\0';
    cat_str(b, sizeof(b), "braille: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " cells ");
    cat_num(b, sizeof(b), cell_count);
    cat_str(b, sizeof(b), " masks");
    int show = cell_count < 24 ? cell_count : 24;
    for (int i = 0; i < show; i++) {
        cat_str(b, sizeof(b), i == 0 ? " " : ",");
        cat_num(b, sizeof(b), cells[i]);
    }
    cat_str(b, sizeof(b), " unsupported ");
    cat_num(b, sizeof(b), unsupported);
    cat_str(b, sizeof(b), " match ");
    cat_num(b, sizeof(b), text_matches_back());
    cat_str(b, sizeof(b), " back ");
    cat_str(b, sizeof(b), back_buf);
    gui_log(b);
}

static void set_text(const char *s) {
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(text_buf)) {
        text_buf[i] = s[i];
        i++;
    }
    text_buf[i] = '\0';
    recompute();
}

static void save_file(void) {
    static char buf[8192];
    buf[0] = '\0';
    cat_str(buf, sizeof(buf), "原文:\n");
    cat_str(buf, sizeof(buf), text_buf);
    cat_str(buf, sizeof(buf), "\n点字:\n");
    for (int i = 0; i < cell_count; i++) {
        char uni[4];
        braille_cell_unicode(cells[i], uni);
        cat_str(buf, sizeof(buf), uni);
    }
    cat_str(buf, sizeof(buf), "\n点番号:\n");
    for (int i = 0; i < cell_count; i++) {
        char dots[16];
        (void)braille_cell_dots(cells[i], dots,
                                (int)sizeof(dots));
        cat_num(buf, sizeof(buf), i + 1);
        cat_str(buf, sizeof(buf), ": ");
        cat_str(buf, sizeof(buf), dots);
        cat_str(buf, sizeof(buf), "\n");
    }
    cat_str(buf, sizeof(buf), "逆変換:\n");
    cat_str(buf, sizeof(buf), back_buf);
    cat_str(buf, sizeof(buf), "\n未対応文字数: ");
    cat_num(buf, sizeof(buf), unsupported);
    cat_str(buf, sizeof(buf), "\n");
    int rc = gui_file_write("braille.txt", buf,
                            g_strlen(buf));
    status[0] = '\0';
    cat_str(status, sizeof(status),
            rc == 0 ? L("Saved to braille.txt",
                        "braille.txt に保存しました")
                    : L("Save failed (protected?)",
                        "保存に失敗しました"));
    log_state(rc == 0 ? "saved" : "save-failed");
}

static void draw_cell(int x, int y, uint8_t mask) {
    const gui_theme *th = &g_theme;
    gui_fill_round((uint32_t)x, (uint32_t)y, 42, 66, 6,
                   th->card);
    /* 点の並び: 左列 1・2・3、右列 4・5・6。 */
    for (int dot = 1; dot <= 6; dot++) {
        int col = dot <= 3 ? 0 : 1;
        int row = (dot - 1) % 3;
        int dx = x + 7 + col * 18;
        int dy = y + 6 + row * 18;
        int on = (mask & (1 << (dot - 1))) != 0;
        gui_fill_round((uint32_t)dx, (uint32_t)dy, 13, 13,
                       6, on ? th->accent : th->window_bg);
        if (!on) {
            gui_stroke_round((uint32_t)dx, (uint32_t)dy,
                             13, 13, 6, th->dim);
        }
    }
    char dots[16];
    (void)braille_cell_dots(mask, dots, (int)sizeof(dots));
    gui_text_small((uint32_t)x, (uint32_t)(y + 68), dots,
                   th->dim, (int32_t)th->window_bg);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int surf_w = (int)th->surf_w;
    int surf_h = (int)th->surf_h;
    gui_text_small(12, 8,
                   L("Braille Converter", "点字変換"),
                   th->accent, (int32_t)th->window_bg);
    /* 入力文。 */
    gui_fill_round(8, 32, (uint32_t)(surf_w - 16), 40, 8,
                   th->card);
    char line[TEXT_CAP + 8];
    line[0] = '\0';
    cat_str(line, sizeof(line), text_buf);
    cat_str(line, sizeof(line), "_");
    gui_text_aa(16, 40, line, th->text,
                (int32_t)th->card, 22);
    /* 点字セル (最大 3 行まで表示)。 */
    int per_row = (surf_w - 16) / 48;
    if (per_row < 1) per_row = 1;
    int max_show = per_row * 3;
    int show = cell_count < max_show ? cell_count
                                     : max_show;
    for (int i = 0; i < show; i++) {
        int x = 12 + (i % per_row) * 48;
        int y = 84 + (i / per_row) * 92;
        draw_cell(x, y, cells[i]);
    }
    int y = 84 + 3 * 92 + 4;
    if (cell_count > show) {
        char note[96];
        note[0] = '\0';
        cat_str(note, sizeof(note),
                L("Showing first ", "先頭 "));
        cat_num(note, sizeof(note), show);
        cat_str(note, sizeof(note),
                L(" of ", " / 全 "));
        cat_num(note, sizeof(note), cell_count);
        cat_str(note, sizeof(note),
                L(" cells", " マスを表示"));
        gui_text_small(12, (uint32_t)(y - 92), note,
                       th->dim, (int32_t)th->window_bg);
    }
    /* 逆変換と状態。 */
    char back_line[560];
    back_line[0] = '\0';
    cat_str(back_line, sizeof(back_line),
            L("Back: ", "逆変換: "));
    cat_str(back_line, sizeof(back_line), back_buf);
    gui_text_aa(12, (uint32_t)y, back_line, th->text,
                (int32_t)th->window_bg, 20);
    y += 28;
    char info[256];
    info[0] = '\0';
    cat_num(info, sizeof(info), cell_count);
    cat_str(info, sizeof(info),
            L(" cells, unsupported ", " マス、未対応 "));
    cat_num(info, sizeof(info), unsupported);
    cat_str(info, sizeof(info),
            text_matches_back()
                ? L(" (round trip matches)",
                    " (往復一致)")
                : L(" (round trip differs)",
                    " (往復は原文と異なります)"));
    if (status[0] != '\0') {
        cat_str(info, sizeof(info), "  ");
        cat_str(info, sizeof(info), status);
    }
    gui_text_small(12, (uint32_t)y, info, th->dim,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    gui_text_small(
        12, (uint32_t)y,
        L("Kana, letters, digits, basic symbols. Kanji cannot be converted (no reading).",
          "かな・英字・数字・基本記号に対応。漢字は読みが分からないため変換できません。"),
        th->dim, (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)(surf_h - cell_h - 4),
        L("Type to edit (F9 Japanese input), F2 sample, F3 clear, F6/Enter save to braille.txt",
          "入力で編集 (F9=日本語入力)、F2=サンプル、F3=消去、F6/Enter=braille.txt へ保存"),
        th->dim, (int32_t)th->window_bg);
    ime_draw_panel(surf_h - 2 * cell_h - 8);
}

static void on_key(int c) {
    if (c == KEY_F2) {
        set_text(SAMPLE);
        status[0] = '\0';
        log_state("sample");
        return;
    }
    if (c == KEY_F3) {
        set_text("");
        status[0] = '\0';
        log_state("cleared");
        return;
    }
    if (c == KEY_F6) {
        save_file();
        return;
    }
    /* IME 変換中の Enter・Backspace は IME 側が
     * 消費する (確定・変換中の削除)。 */
    if (ime_feed_into(c, text_buf, sizeof(text_buf))) {
        recompute();
        log_state("edited");
        return;
    }
    if (c == '\r' || c == '\n') {
        save_file();
        return;
    }
    if (c == 0x08 || c == 0x7F) {
        ime_backspace(text_buf);
        recompute();
        log_state("edited");
        return;
    }
    if (c >= 0x20 && c <= 0x7E) {
        char tmp[2] = {(char)c, '\0'};
        ime_append(text_buf, sizeof(text_buf), tmp);
        recompute();
        log_state("edited");
    }
}

void app_main(void) {
    gui_log("braille: isolated app started");
    status[0] = '\0';
    set_text(SAMPLE);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("braille: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
