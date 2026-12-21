/* PrismOS — 字幕生成 (分離ゲスト)
 *
 * 110 本プログラム第 54 弾 (99/110)。動画/音声への
 * 字幕付け: タイムスタンプ付き字幕を手で付け、SRT
 * 形式で保存・読み込みし、再生位置と同期して表示
 * する。自動音声認識は無いことを画面に明記する。
 * 同期表示は 1 秒ごとの時計で進む。
 *
 * 操作: Space/p=再生/一時停止、+/-=1 秒移動、
 * a=現在位置に字幕追加、d=削除、上下=字幕選択、
 * s=SRT 保存、l=SRT 読込、[/]=全体を 0.5 秒ずらす、
 * r=先頭へ。字幕入力中は Enter=保存 (F9=日本語入力)。
 */
#include "guilib.h"
#include "imecommon.h"
#include "../kernel/captioncore.h"
#include "../kernel/captioncore.c"

static caption_list list;
static int selected;
static int pos_ms;
static int playing;
static int shown; /* 表示中の字幕番号 (-1 なし) */
static char media_name[64];
static int input_mode;
static char input_buf[CAPTION_TEXT_MAX];
static gui_recorder_io rec;

static void cat_str(char *b, size_t cap, const char *s) {
    size_t p = g_strlen(b);
    while (*s != '\0' && p + 1 < cap) b[p++] = *s++;
    b[p] = '\0';
}
static void cat_num(char *b, size_t cap, int v) {
    size_t p = g_strlen(b);
    if (v < 0 && p + 13 < cap) {
        b[p++] = '-';
        b[p] = '\0';
        v = -v;
    }
    if (p + 12 < cap) {
        char *e = g_append_u32(b + p, (uint32_t)v);
        *e = '\0';
    }
}

static void log_state(const char *what) {
    char b[384];
    b[0] = '\0';
    cat_str(b, sizeof(b), "captions: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " cues ");
    cat_num(b, sizeof(b), list.count);
    cat_str(b, sizeof(b), " pos ");
    cat_num(b, sizeof(b), pos_ms);
    cat_str(b, sizeof(b), " playing ");
    cat_num(b, sizeof(b), playing);
    cat_str(b, sizeof(b), " current ");
    cat_num(b, sizeof(b), shown);
    if (shown >= 0 && shown < list.count) {
        cat_str(b, sizeof(b), " text ");
        cat_str(b, sizeof(b), list.cues[shown].text);
    }
    gui_log(b);
}

static int duration_ms(void) {
    int d = 0;
    for (int i = 0; i < list.count; i++) {
        if (list.cues[i].end_ms > d) d = list.cues[i].end_ms;
    }
    return d;
}

static void save_srt(void) {
    static char buf[16384];
    int n = caption_serialize_srt(&list, buf, sizeof(buf));
    if (n >= 0) {
        (void)gui_file_write("captions.srt", buf, (size_t)n);
    }
}

static void load_srt(void) {
    static char buf[16384];
    caption_init(&list);
    long n = gui_file_read("captions.srt", buf,
                           sizeof(buf) - 1);
    if (n > 0) {
        caption_parse_srt(&list, buf, (size_t)n);
    }
    if (list.count == 0) {
        caption_add(&list, 0, 2000, "Welcome to PrismOS");
        caption_add(&list, 2000, 4000,
                    "Captions are typed by hand");
        caption_add(&list, 4000, 6000,
                    "No speech recognition");
    }
    selected = list.count > 0 ? 0 : -1;
    pos_ms = 0;
    playing = 0;
    shown = caption_at(&list, pos_ms);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Caption Maker", "字幕生成"),
                   th->accent, (int32_t)th->window_bg);
    /* 同期表示の大きな字幕。 */
    gui_fill_round(8, 36, 780, 110, 8, th->card);
    if (shown >= 0 && shown < list.count) {
        gui_text_aa(24, 76, list.cues[shown].text, th->text,
                    (int32_t)th->card, 30);
    } else {
        gui_text_small(24, 84,
                       L("(no caption at this position)",
                         "(この位置に字幕はありません)"),
                       th->dim, (int32_t)th->card);
    }
    /* 位置バー。 */
    int dur = duration_ms();
    gui_fill(16, 156, 768, 8, th->card);
    if (dur > 0) {
        int x = pos_ms * 768 / dur;
        if (x > 768) x = 768;
        gui_fill(16, 156, (uint32_t)x, 8, th->accent);
    }
    char status[224];
    status[0] = '\0';
    cat_str(status, sizeof(status),
            media_name[0] != '\0' ? media_name
                                  : L("(no media file)",
                                      "(メディアなし)"));
    cat_str(status, sizeof(status), "  ");
    cat_num(status, sizeof(status), pos_ms / 1000);
    cat_str(status, sizeof(status), ".");
    cat_num(status, sizeof(status), (pos_ms % 1000) / 100);
    cat_str(status, sizeof(status), "s / ");
    cat_num(status, sizeof(status), dur / 1000);
    cat_str(status, sizeof(status), ".");
    cat_num(status, sizeof(status), (dur % 1000) / 100);
    cat_str(status, sizeof(status),
            playing ? L("s  playing", "s  再生中")
                    : L("s  paused", "s  一時停止"));
    gui_text_small(12, 172, status, th->dim,
                   (int32_t)th->window_bg);
    int y = 200;
    for (int i = 0; i < list.count &&
                    y < (int)th->surf_h - 4 * cell_h; i++) {
        char line[224];
        char t1[16];
        caption_format_time(list.cues[i].start_ms, t1);
        line[0] = '\0';
        cat_str(line, sizeof(line),
                i == selected ? "> " : "  ");
        cat_str(line, sizeof(line), t1);
        cat_str(line, sizeof(line), "  ");
        cat_str(line, sizeof(line), list.cues[i].text);
        gui_text_small(16, (uint32_t)y, line,
                       i == shown ? th->accent
                       : i == selected ? th->text
                                       : th->dim,
                       (int32_t)th->window_bg);
        y += cell_h + 4;
    }
    if (input_mode) {
        char line[224];
        line[0] = '\0';
        cat_str(line, sizeof(line), L("Caption: ", "字幕: "));
        cat_str(line, sizeof(line), input_buf);
        cat_str(line, sizeof(line), "_");
        gui_text_aa(16,
                    (uint32_t)((int)th->surf_h - 3 * cell_h),
                    line, th->text, (int32_t)th->window_bg, 22);
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Space play/pause, +/- seek, a add, d delete, s save SRT, l load. Manual captions: no speech recognition.",
          "Space=再生/停止、+/-=移動、a=追加、d=削除、s=SRT保存、l=読込。自動認識は無く手動字幕です。"),
        th->dim, (int32_t)th->window_bg);
    ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
}

static void refresh_shown(const char *what) {
    int now = caption_at(&list, pos_ms);
    if (now != shown) {
        shown = now;
        log_state("showing");
    } else if (what != NULL) {
        log_state(what);
    }
}

static void play_media(void) {
    if (media_name[0] == '\0') {
        return;
    }
    g_memset(&rec, 0, sizeof(rec));
    rec.op = GUI_RECORDER_PLAY;
    size_t i = 0;
    while (media_name[i] != '\0' &&
           i + 1 < sizeof(rec.name)) {
        rec.name[i] = media_name[i];
        i++;
    }
    rec.name[i] = '\0';
    (void)gui_recorder(&rec);
}

static void on_key(int c) {
    if (input_mode) {
        if (c == '\r' || c == '\n') {
            int i = caption_add(&list, pos_ms, pos_ms + 2000,
                                input_buf);
            if (i >= 0) selected = i;
            save_srt();
            input_mode = 0;
            refresh_shown(NULL);
            log_state("cue-added");
        } else if (c == 0x1B) {
            input_mode = 0;
            log_state("cue-cancelled");
        } else if (c == '\b' || c == 0x7F) {
            ime_backspace(input_buf);
        } else if (ime_feed_into(c, input_buf,
                                 sizeof(input_buf))) {
            return;
        } else if (c >= 0x20 && c < 0x7F) {
            char tmp[2] = {(char)c, '\0'};
            ime_append(input_buf, sizeof(input_buf), tmp);
        }
        return;
    }
    if (c == ' ' || c == 'p' || c == 'P') {
        playing = !playing;
        if (playing) {
            if (pos_ms >= duration_ms()) pos_ms = 0;
            play_media();
        }
        refresh_shown(NULL);
        log_state(playing ? "playing" : "paused");
    } else if (c == '+' || c == '=') {
        pos_ms += 1000;
        if (pos_ms > duration_ms()) pos_ms = duration_ms();
        refresh_shown("position");
    } else if (c == '-') {
        pos_ms -= 1000;
        if (pos_ms < 0) pos_ms = 0;
        refresh_shown("position");
    } else if (c == 'r' || c == 'R') {
        pos_ms = 0;
        refresh_shown("position");
    } else if (c == 'a' || c == 'A') {
        input_mode = 1;
        input_buf[0] = '\0';
        log_state("cue-input");
    } else if (c == 'd' || c == 'D') {
        if (caption_remove(&list, selected) == 0) {
            if (selected >= list.count) {
                selected = list.count - 1;
            }
            save_srt();
            refresh_shown(NULL);
            log_state("cue-deleted");
        }
    } else if (c == 's' || c == 'S') {
        save_srt();
        log_state("saved");
    } else if (c == 'l' || c == 'L') {
        load_srt();
        log_state("loaded");
    } else if (c == '[') {
        caption_shift(&list, -500);
        save_srt();
        refresh_shown(NULL);
        log_state("shifted");
    } else if (c == ']') {
        caption_shift(&list, 500);
        save_srt();
        refresh_shown(NULL);
        log_state("shifted");
    } else if (c == KEY_DOWN) {
        if (selected + 1 < list.count) selected++;
        if (selected >= 0) {
            pos_ms = list.cues[selected].start_ms;
        }
        refresh_shown("selected");
    } else if (c == KEY_UP) {
        if (selected > 0) selected--;
        if (selected >= 0) {
            pos_ms = list.cues[selected].start_ms;
        }
        refresh_shown("selected");
    }
}

void app_main(void) {
    gui_log("captions: isolated app started");
    input_mode = 0;
    media_name[0] = '\0';
    gui_file_ent ent;
    if (gui_file_list(".wav", 0, &ent) == 0) {
        size_t i = 0;
        while (ent.name[i] != '\0' &&
               i + 1 < sizeof(media_name)) {
            media_name[i] = ent.name[i];
            i++;
        }
        media_name[i] = '\0';
    }
    load_srt();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            if (playing) {
                pos_ms += 1000;
                if (pos_ms >= duration_ms()) {
                    pos_ms = duration_ms();
                    playing = 0;
                    refresh_shown(NULL);
                    log_state("ended");
                } else {
                    refresh_shown("tick");
                }
                draw();
            }
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("captions: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
