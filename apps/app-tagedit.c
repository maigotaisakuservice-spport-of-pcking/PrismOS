/* PrismOS — 音楽タグ編集 (分離ゲスト)
 *
 * 110 本プログラム第 46 弾 (68/110)。WAV の LIST/INFO
 * と MP3 の ID3v2.3/2.4 の題名・アーティスト・
 * アルバム・年・ジャンル・コメントを読み書きする。
 * 文字列は UTF-8 で保存する (WAV INFO は本来 ANSI の
 * ため、他ソフトでは文字化けする場合がある旨を画面に
 * 明記)。上限 256KB。MP3 の再生デコーダは無いため
 * 再生確認は WAV のみ。保護ファイルは一覧に出ない。
 * 操作: Tab=欄切替、上下=選択、Enter=開く、
 * F6=保存、F5=WAV再生、F9=IME。
 */
#include "guilib.h"

#include "../kernel/tageditcore.h"
#include "../kernel/tageditcore.c"

#define MAX_FILES 64
#define FILE_CAP (256 * 1024)

static char names[MAX_FILES][64];
static uint32_t sizes[MAX_FILES];
static int count;
static int sel;
static int focus; /* 0=一覧 1..6=項目 */
static char cur[64];
static int cur_fmt;
static music_tags tags;
static uint8_t inbuf[FILE_CAP];
static uint8_t outbuf[FILE_CAP + 4096];
static size_t inlen;
static char status[192];
static gui_ime_io ime;

static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}
static void set_status(const char *en, const char *ja) {
    status[0] = '\0';
    append(status, sizeof(status), L(en, ja));
}
static char *field(int i) {
    switch (i) {
    case 0: return tags.title;
    case 1: return tags.artist;
    case 2: return tags.album;
    case 3: return tags.year;
    case 4: return tags.genre;
    default: return tags.comment;
    }
}
static const char *field_name(int i) {
    static const char *const en[6] = {"Title", "Artist",
                                      "Album", "Year",
                                      "Genre", "Comment"};
    static const char *const ja[6] = {"題名", "アーティスト",
                                      "アルバム", "年",
                                      "ジャンル", "コメント"};
    return LANG_JA ? ja[i] : en[i];
}

static void scan(void) {
    count = 0;
    static const char *const exts[2] = {".wav", ".mp3"};
    for (int e = 0; e < 2; e++) {
        for (int i = 0; count < MAX_FILES; i++) {
            gui_file_ent ent;
            if (gui_file_list(exts[e], (uint32_t)i, &ent) != 0) {
                break;
            }
            g_strcpy(names[count], ent.name);
            sizes[count] = ent.size;
            count++;
        }
    }
    if (sel >= count) sel = count > 0 ? count - 1 : 0;
}

static void log_state(void) {
    char buf[256];
    buf[0] = '\0';
    append(buf, sizeof(buf), "tagedit: state file ");
    append(buf, sizeof(buf), cur[0] ? cur : "-");
    append(buf, sizeof(buf), " title ");
    append(buf, sizeof(buf), tags.title);
    append(buf, sizeof(buf), " artist ");
    append(buf, sizeof(buf), tags.artist);
    gui_log(buf);
}

static int open_selected(void) {
    if (count == 0) return -1;
    long n = gui_file_read(names[sel], inbuf, FILE_CAP);
    if (n < 0) {
        set_status("Could not read the file (over 256KB?).",
                   "読めませんでした (256KB超?)");
        return -1;
    }
    if (sizes[sel] > FILE_CAP) {
        set_status("File is over the 256KB limit.",
                   "256KBの上限を超えています");
        return -1;
    }
    inlen = (size_t)n;
    cur_fmt = tag_fmt_from_name(names[sel]);
    if (tag_read(inbuf, inlen, cur_fmt, &tags) != TAG_OK) {
        set_status("Tags are broken or unsupported.",
                   "タグが壊れているか未対応形式です");
        return -1;
    }
    g_strcpy(cur, names[sel]);
    set_status("Opened. Tab to edit, F6 to save.",
               "開きました。Tabで編集、F6で保存します");
    gui_log("tagedit: opened file");
    log_state();
    return 0;
}

static void save(void) {
    if (cur[0] == '\0') {
        set_status("Open a file first (Enter).",
                   "先にファイルを開いてください (Enter)");
        return;
    }
    int n = tag_write(inbuf, inlen, cur_fmt, &tags, outbuf,
                      sizeof(outbuf));
    if (n < 0) {
        set_status("Could not build the tagged file.",
                   "タグ付きファイルを作れませんでした");
        return;
    }
    if (gui_file_write(cur, outbuf, (size_t)n) != 0) {
        set_status("Save failed.", "保存に失敗しました");
        return;
    }
    /* 保存結果を読み直して表示と一致させる。 */
    g_memcpy(inbuf, outbuf, (size_t)n);
    inlen = (size_t)n;
    (void)tag_read(inbuf, inlen, cur_fmt, &tags);
    set_status("Saved. F5 plays WAV files.",
               "保存しました。F5でWAVを再生できます");
    gui_log("tagedit: saved");
    log_state();
    scan();
}

static void play(void) {
    if (cur[0] == '\0' || cur_fmt != 0) {
        set_status("Only WAV can be played here.",
                   "ここで再生できるのはWAVだけです");
        return;
    }
    gui_audio_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = GUI_AUDIO_PLAY;
    g_strcpy(a.name, cur);
    if (gui_audio(&a) == 0 && a.play_state == 1) {
        set_status("Playing.", "再生中です");
        gui_log("tagedit: playing");
    } else {
        set_status("Could not play (no device?).",
                   "再生できませんでした (デバイスなし?)");
    }
}

static void draw(void) {
    gui_theme_refresh();
    uint32_t bg = g_theme.window_bg;
    uint32_t fg = g_theme.text;
    uint32_t dim = g_theme.dim;
    uint32_t acc = g_theme.accent;
    int ch = (int)g_theme.cell_h;
    int sh = (int)g_theme.surf_h;
    gui_clear(bg);
    gui_text_small(8, 8,
                   L("Music Tag Editor (WAV LIST/INFO, "
                     "MP3 ID3v2, max 256KB)",
                     "音楽タグ編集 (WAV LIST/INFO、"
                     "MP3 ID3v2、上限256KB)"),
                   acc, (int32_t)bg);
    gui_text_small(
        8, (uint32_t)(8 + ch),
        L("Tags are stored as UTF-8. WAV INFO is "
          "normally ANSI, so other software may show "
          "garbled text.",
          "タグはUTF-8で保存します。WAV INFOは本来"
          "ANSIのため、他ソフトでは文字化けする場合が"
          "あります"),
        dim, (int32_t)bg);
    gui_text_small(
        8, (uint32_t)(8 + 2 * ch),
        L("Tab = field, Up/Down + Enter = open, "
          "F6 = save, F5 = play WAV, F9 = IME, "
          "Esc = back",
          "Tab=欄切替、上下+Enter=開く、F6=保存、"
          "F5=WAV再生、F9=IME、Esc=戻る"),
        dim, (int32_t)bg);
    int y = 8 + 4 * ch;
    for (int i = 0; i < count && i < 8; i++) {
        char line[128];
        line[0] = '\0';
        append(line, sizeof(line),
               (focus == 0 && i == sel) ? "> " : "  ");
        append(line, sizeof(line), names[i]);
        append(line, sizeof(line), " (");
        char *ep = g_append_u32(line + g_strlen(line),
                                sizes[i]);
        *ep = '\0';
        append(line, sizeof(line), " B)");
        gui_text_small(8, (uint32_t)y, line,
                       (focus == 0 && i == sel) ? acc : fg,
                       (int32_t)bg);
        y += ch;
    }
    if (count == 0) {
        gui_text_small(8, (uint32_t)y,
                       L("(no .wav / .mp3 files)",
                         "(.wav / .mp3 ファイルなし)"),
                       dim, (int32_t)bg);
        y += ch;
    }
    y += ch;
    char head[128];
    head[0] = '\0';
    append(head, sizeof(head), L("File: ", "ファイル: "));
    append(head, sizeof(head), cur[0] ? cur : "-");
    gui_text_small(8, (uint32_t)y, head, fg, (int32_t)bg);
    y += ch + 4;
    for (int i = 0; i < 6; i++) {
        char line[256];
        line[0] = '\0';
        append(line, sizeof(line),
               focus == i + 1 ? "> " : "  ");
        append(line, sizeof(line), field_name(i));
        append(line, sizeof(line), ": ");
        append(line, sizeof(line), field(i));
        if (focus == i + 1) append(line, sizeof(line), "_");
        gui_text_small(8, (uint32_t)y, line,
                       focus == i + 1 ? acc : fg, (int32_t)bg);
        y += ch;
    }
    if (ime.display[0]) {
        gui_text_small(8, (uint32_t)(sh - 2 * ch), ime.display,
                       acc, (int32_t)bg);
    }
    gui_text_small(8, (uint32_t)(sh - ch), status, acc,
                   (int32_t)bg);
}

static void field_append(const char *s) {
    if (focus == 0) return;
    append(field(focus - 1), TAG_FIELD_MAX, s);
}
static void field_backspace(void) {
    if (focus == 0) return;
    char *f = field(focus - 1);
    size_t n = g_strlen(f);
    if (n == 0) return;
    n--;
    while (n > 0 && ((uint8_t)f[n] & 0xC0) == 0x80) n--;
    f[n] = '\0';
}

void app_main(void) {
    gui_log("tagedit: isolated app started");
    scan();
    if (count > 0) {
        sel = 0;
        (void)open_selected();
    }
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("tagedit: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_REDRAW && cur[0]) {
            /* 再表示時に読み直す (他アプリの変更を拾う)。 */
            scan();
            for (int i = 0; i < count; i++) {
                if (g_strlen(names[i]) == g_strlen(cur)) {
                    int same = 1;
                    for (size_t k = 0; cur[k]; k++) {
                        if (names[i][k] != cur[k]) same = 0;
                    }
                    if (same) sel = i;
                }
            }
            (void)open_selected();
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_QUERY;
            (void)gui_ime(&ime);
            if (c == KEY_F9) {
                g_memset(&ime, 0, sizeof(ime));
                ime.op = GUI_IME_TOGGLE;
                (void)gui_ime(&ime);
            } else if (ime.on && focus > 0 &&
                       (ime.active ||
                        (c >= 32 && c <= 126) || c == '\b' ||
                        c == 0x7F)) {
                g_memset(&ime, 0, sizeof(ime));
                ime.op = GUI_IME_FEED;
                ime.c = c;
                if (gui_ime(&ime) == 0 && ime.consumed) {
                    if (ime.commit[0]) {
                        field_append(ime.commit);
                    }
                    draw();
                    continue;
                }
            } else if (c == '\t') {
                focus = (focus + 1) % 7;
            } else if (c == KEY_F6) {
                save();
            } else if (c == KEY_F5) {
                play();
            } else if (focus == 0) {
                if (c == KEY_UP && sel > 0) sel--;
                else if (c == KEY_DOWN && sel + 1 < count) sel++;
                else if (c == '\n' || c == '\r') {
                    (void)open_selected();
                }
            } else if (c == KEY_UP) {
                focus--;
            } else if (c == KEY_DOWN) {
                focus = focus < 6 ? focus + 1 : 0;
            } else if (c == '\b' || c == 0x7F) {
                field_backspace();
            } else if (c >= 32 && c <= 126) {
                char s[2] = {(char)c, '\0'};
                field_append(s);
            }
        }
        draw();
    }
}
