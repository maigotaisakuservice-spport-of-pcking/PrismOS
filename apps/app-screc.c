/* PrismOS — 画面録画 (分離ゲスト、委譲型)
 *
 * 110 本プログラム第 44 弾 (63/110)。フレームバッファの
 * 取り込み・320x200 への縮小・PV1 符号化・rec-NN.pv1
 * 保存はシェル側が行い、ここでは開始/停止と状態表示
 * だけを行う。4 fps、上限 32 フレーム (8 秒)。音声は
 * 録らない。保存した録画は動画アプリで Tab キーで
 * rec クリップに切り替えて再生できる。
 */
#include "guilib.h"

static gui_screc_io io;
static int have_result;

static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) {
        d[p++] = s[i++];
    }
    d[p] = '\0';
}

static void append_num(char *d, size_t cap, uint32_t v) {
    char *e = g_append_u32(d + g_strlen(d), v);
    *e = '\0';
    (void)cap;
}

static void sample(uint32_t op) {
    g_memset(&io, 0, sizeof(io));
    io.op = op;
    if (gui_screc(&io) == 0) {
        have_result = 1;
    }
}

static void log_state(const char *prefix) {
    char log[128];
    log[0] = '\0';
    append(log, sizeof(log), prefix);
    append(log, sizeof(log), " recording ");
    append_num(log, sizeof(log), io.recording);
    append(log, sizeof(log), " frames ");
    append_num(log, sizeof(log), io.frames);
    gui_log(log);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12;
    int y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Screen Recorder", "画面録画"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 8;
    if (!have_result) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("(no state yet)", "(状態未取得)"),
                       th->dim, (int32_t)th->window_bg);
        return;
    }
    /* 録画中は大きな赤丸と REC。 */
    if (io.recording) {
        gui_fill((uint32_t)x, (uint32_t)y, 28, 28, 0xE5484D);
        gui_text_small((uint32_t)(x + 40), (uint32_t)(y + 4),
                       L("REC - recording", "REC - 録画中"),
                       0xE5484D, (int32_t)th->window_bg);
    } else {
        gui_fill((uint32_t)x, (uint32_t)y, 28, 28, th->card);
        gui_text_small((uint32_t)(x + 40), (uint32_t)(y + 4),
                       L("Stopped", "停止中"), th->text,
                       (int32_t)th->window_bg);
    }
    y += 40;
    char line[224];
    line[0] = '\0';
    append(line, sizeof(line),
           L("Frames: ", "フレーム: "));
    append_num(line, sizeof(line), io.frames);
    append(line, sizeof(line), " / ");
    append_num(line, sizeof(line), io.max_frames);
    append(line, sizeof(line), "  (");
    append_num(line, sizeof(line), io.width);
    append(line, sizeof(line), "x");
    append_num(line, sizeof(line), io.height);
    append(line, sizeof(line), ", ");
    append_num(line, sizeof(line), io.fps);
    append(line, sizeof(line),
           L(" fps, max 8 seconds, no audio)",
             " fps、上限8秒、音声なし)"));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h;
    /* フレーム数のバー。 */
    {
        int bw = (int)th->surf_w - 24;
        gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)bw, 10,
                 th->card);
        if (io.max_frames > 0 && io.frames > 0) {
            int fw = bw * (int)io.frames / (int)io.max_frames;
            gui_fill((uint32_t)x, (uint32_t)y,
                     (uint32_t)(fw > 0 ? fw : 1), 10,
                     0xE5484D);
        }
    }
    y += 18;
    gui_text_small(
        (uint32_t)x, (uint32_t)y,
        L("Saves rec-01.pv1 ... (previous recording is "
          "erased). Play in the Video app with Tab.",
          "rec-01.pv1 ... に保存します (前回の録画は消えます)。"
          "再生は動画アプリでTabキー"),
        th->dim, (int32_t)th->window_bg);
    y += cell_h;
    if (io.status[0] != '\0') {
        gui_text_small((uint32_t)x, (uint32_t)y, io.status,
                       io.recording ? 0xE5484D : th->accent,
                       (int32_t)th->window_bg);
    }
    gui_text_small(
        (uint32_t)x, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Space start/stop, R refresh. You can switch apps "
          "while recording; the red REC mark stays on screen.",
          "Space=開始/停止、R=更新。録画中もアプリを切り替え"
          "られます。画面右上に赤いREC表示が出ます"),
        th->dim, (int32_t)th->window_bg);
}

void app_main(void) {
    gui_log("screc: isolated app started");
    sample(GUI_SCREC_SAMPLE);
    log_state("screc: state");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("screc: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == ' ') {
                sample(io.recording ? GUI_SCREC_STOP
                                    : GUI_SCREC_START);
                log_state("screc: state");
            } else if (c == 'r' || c == 'R') {
                sample(GUI_SCREC_SAMPLE);
                log_state("screc: state");
            }
        } else if (ev.type == GUI_EV_TICK) {
            sample(GUI_SCREC_SAMPLE);
        }
        draw();
    }
}
