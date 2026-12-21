/* PrismOS — 音声文字起こし (分離ゲスト)
 *
 * 110 本プログラム第 52 弾 (94/110)。自動音声認識
 * は無いため、録音 (最大 3 秒) の波形を見ながら
 * タイムスタンプ付き字幕を手で付ける方式である
 * ことを画面に明記する。字幕は transcript.txt に
 * 保存する。
 *
 * 操作: r=録音、p=再生、a=字幕追加 (現在位置)、
 * +/-=位置 0.5 秒、d=字幕削除、上下=字幕選択。
 * 字幕入力中は Enter=保存 (F9=日本語入力)。
 */
#include "guilib.h"
#include "imecommon.h"
#include "../kernel/transcore.h"
#include "../kernel/transcore.c"

static trans_list list;
static int selected;
static int pos_ms;
static int duration_ms;
static int peaks[96];
static int has_wave;
static char wav_name[64];
static int input_mode;
static char input_buf[TRANS_TEXT_MAX];
static gui_recorder_io rec;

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

static void log_state(const char *what) {
    char b[320];
    b[0] = '\0';
    cat_str(b, sizeof(b), "transcribe: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " captions ");
    cat_num(b, sizeof(b), list.count);
    cat_str(b, sizeof(b), " pos ");
    cat_num(b, sizeof(b), pos_ms);
    cat_str(b, sizeof(b), " dur ");
    cat_num(b, sizeof(b), duration_ms);
    cat_str(b, sizeof(b), " file ");
    cat_str(b, sizeof(b), wav_name);
    if (selected >= 0 && selected < list.count) {
        cat_str(b, sizeof(b), " selected ");
        cat_num(b, sizeof(b), list.items[selected].start_ms);
        cat_str(b, sizeof(b), " ");
        cat_str(b, sizeof(b), list.items[selected].text);
    }
    gui_log(b);
}

static void save_transcript(void) {
    static char buf[8192];
    int n = trans_serialize(&list, buf, sizeof(buf));
    (void)gui_file_write("transcript.txt", buf, (size_t)n);
}

static void load_wave(const char *name) {
    static uint8_t data[262144];
    long len = gui_file_read(name, data, sizeof(data));
    has_wave = 0;
    duration_ms = 0;
    if (len <= 0) return;
    size_t off, dlen;
    int rate;
    if (trans_wav_info(data, (size_t)len, &off, &dlen,
                       &rate) != 0) {
        return;
    }
    trans_peaks(data + off, dlen, peaks, 96);
    has_wave = 1;
    duration_ms = rate > 0
                      ? (int)(dlen * 1000u / (uint32_t)rate)
                      : 0;
    size_t i = 0;
    while (name[i] != '\0' && i + 1 < sizeof(wav_name)) {
        wav_name[i] = name[i];
        i++;
    }
    wav_name[i] = '\0';
}

static void load_all(void) {
    trans_init(&list);
    static char buf[8192];
    long n = gui_file_read("transcript.txt", buf,
                           sizeof(buf) - 1);
    if (n > 0) trans_parse(&list, buf, (size_t)n);
    wav_name[0] = '\0';
    /* 既存の WAV があれば最初のものを開く。 */
    gui_file_ent ent;
    if (gui_file_list(".wav", 0, &ent) == 0) {
        load_wave(ent.name);
    }
    selected = list.count > 0 ? 0 : -1;
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8,
                   L("Transcription", "音声文字起こし"),
                   th->accent, (int32_t)th->window_bg);
    /* 波形。 */
    gui_fill_round(8, 36, 780, 120, 8, th->card);
    if (has_wave) {
        for (int i = 0; i < 96; i++) {
            int hgt = peaks[i] * 52 / 127;
            if (hgt < 1) hgt = 1;
            gui_fill((uint32_t)(16 + i * 8),
                     (uint32_t)(96 - hgt), 6,
                     (uint32_t)(hgt * 2), th->accent);
        }
        if (duration_ms > 0) {
            int x = 16 + pos_ms * 768 / duration_ms;
            if (x > 784) x = 784;
            gui_fill((uint32_t)x, 40, 2, 112, th->text);
        }
    } else {
        gui_text_small(20, 84,
                       L("No recording yet. Press r to record (max 3 sec).",
                         "録音がありません。r=録音 (最大3秒)"),
                       th->dim, (int32_t)th->card);
    }
    char status[192];
    status[0] = '\0';
    cat_str(status, sizeof(status), wav_name);
    cat_str(status, sizeof(status), "  ");
    cat_num(status, sizeof(status), pos_ms / 1000);
    cat_str(status, sizeof(status), ".");
    cat_num(status, sizeof(status), (pos_ms % 1000) / 100);
    cat_str(status, sizeof(status), "s / ");
    cat_num(status, sizeof(status), duration_ms / 1000);
    cat_str(status, sizeof(status), ".");
    cat_num(status, sizeof(status),
            (duration_ms % 1000) / 100);
    cat_str(status, sizeof(status), "s");
    gui_text_small(12, 164, status, th->dim,
                   (int32_t)th->window_bg);
    int y = 192;
    for (int i = 0; i < list.count &&
                    y < (int)th->surf_h - 4 * cell_h; i++) {
        char line[192];
        line[0] = '\0';
        cat_str(line, sizeof(line),
                i == selected ? "> " : "  ");
        cat_num(line, sizeof(line),
                list.items[i].start_ms / 1000);
        cat_str(line, sizeof(line), ".");
        cat_num(line, sizeof(line),
                (list.items[i].start_ms % 1000) / 100);
        cat_str(line, sizeof(line), "s  ");
        cat_str(line, sizeof(line), list.items[i].text);
        gui_text_small(16, (uint32_t)y, line,
                       i == selected ? th->text : th->dim,
                       (int32_t)th->window_bg);
        y += cell_h + 4;
    }
    if (input_mode) {
        char line[192];
        line[0] = '\0';
        cat_str(line, sizeof(line),
                L("Caption: ", "字幕: "));
        cat_str(line, sizeof(line), input_buf);
        cat_str(line, sizeof(line), "_");
        gui_text_aa(16,
                    (uint32_t)((int)th->surf_h - 3 * cell_h),
                    line, th->text,
                    (int32_t)th->window_bg, 22);
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("r record, p play, a add caption, +/- position, d delete. Manual captions: no speech recognition.",
          "r=録音、p=再生、a=字幕追加、+/-=位置、d=削除。自動認識は無く手動字幕です。"),
        th->dim, (int32_t)th->window_bg);
    ime_draw_panel((int)th->surf_h - 2 * cell_h - 8);
}

static void recorder_op(uint32_t op, uint32_t secs) {
    g_memset(&rec, 0, sizeof(rec));
    rec.op = op;
    rec.secs = secs;
    size_t i = 0;
    while (wav_name[i] != '\0' && i + 1 < sizeof(rec.name)) {
        rec.name[i] = wav_name[i];
        i++;
    }
    rec.name[i] = '\0';
    (void)gui_recorder(&rec);
}

static void on_key(int c) {
    if (input_mode) {
        if (c == '\r' || c == '\n') {
            int i = trans_add(&list, pos_ms, input_buf);
            if (i >= 0) selected = i;
            save_transcript();
            input_mode = 0;
            log_state("caption-added");
        } else if (c == 0x1B) {
            input_mode = 0;
            log_state("caption-cancelled");
        } else if (c == '\b' || c == 0x7F) {
            size_t n = g_strlen(input_buf);
            if (n > 0) input_buf[n - 1] = '\0';
        } else if (c >= 0x20 && c < 0x7F) {
            size_t n = g_strlen(input_buf);
            if (n + 1 < sizeof(input_buf)) {
                input_buf[n] = (char)c;
                input_buf[n + 1] = '\0';
            }
        }
        return;
    }
    if (c == 'r' || c == 'R') {
        recorder_op(GUI_RECORDER_RECORD, 3);
        if (rec.result == 0 && rec.name[0] != '\0') {
            load_wave(rec.name);
            pos_ms = 0;
        }
        log_state("recorded");
    } else if (c == 'p' || c == 'P') {
        recorder_op(GUI_RECORDER_PLAY, 0);
        log_state("playing");
    } else if (c == 'a' || c == 'A') {
        input_mode = 1;
        input_buf[0] = '\0';
        log_state("caption-input");
    } else if (c == '+' || c == '=') {
        pos_ms += 500;
        if (duration_ms > 0 && pos_ms > duration_ms) {
            pos_ms = duration_ms;
        }
        log_state("position");
    } else if (c == '-') {
        pos_ms -= 500;
        if (pos_ms < 0) pos_ms = 0;
        log_state("position");
    } else if (c == 'd' || c == 'D') {
        if (trans_remove(&list, selected) == 0) {
            if (selected >= list.count) {
                selected = list.count - 1;
            }
            save_transcript();
            log_state("caption-deleted");
        }
    } else if (c == KEY_DOWN) {
        if (selected + 1 < list.count) selected++;
        log_state("selected");
    } else if (c == KEY_UP) {
        if (selected > 0) selected--;
        log_state("selected");
    }
}

void app_main(void) {
    gui_log("transcribe: isolated app started");
    input_mode = 0;
    pos_ms = 0;
    load_all();
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("transcribe: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
