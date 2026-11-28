/* PrismOS — 音楽アプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_music とキー/クリック
 * 処理) と同じ一覧・再生・一時停止・音量・進み具合の表示
 * を、自分のアドレス空間で動くゲストとして実装し直した
 * もの。音声デバイスと再生状態はシェル側にあり、
 * GUI_AUDIO で操作と取得だけをする (再生終了の検知も
 * シェル側が続ける)。一覧は GUI_FILE_LIST で .wav を
 * 数える。描画のたびに状態を取り直すので、曲が終われば
 * 表示も追いつく。
 */
#include "guilib.h"

#define MAX_TRACKS 128

static int selected;
static char names[MAX_TRACKS][64];
static uint32_t sizes[MAX_TRACKS];
static int name_count;
static int btn_x[3];
static int btn_w[3];
static int vol_minus_x;
static int vol_plus_x;

static void load_names(void) {
    name_count = 0;
    for (int i = 0; i < MAX_TRACKS; i++) {
        gui_file_ent ent;
        if (gui_file_list(".wav", (uint32_t)i, &ent) != 0) {
            break;
        }
        g_strcpy(names[name_count], ent.name);
        sizes[name_count] = ent.size;
        name_count++;
    }
}

static void audio(gui_audio_io *a, uint32_t op) {
    g_memset(a, 0, sizeof(*a));
    a->op = op;
    gui_audio(a);
}

static void fmt_time(char *out, uint32_t es) {
    /* 内蔵版と同じ組み立て (分は 1 桁まで)。 */
    char nb[32];
    char *np = nb;
    if (es >= 60) {
        *np++ = (char)('0' + (es / 60) % 10);
        *np++ = ':';
        *np++ = (char)('0' + (es % 60) / 10);
        *np++ = (char)('0' + es % 10);
    } else {
        *np++ = '0';
        *np++ = ':';
        *np++ = (char)('0' + es / 10);
        *np++ = (char)('0' + es % 10);
    }
    *np = '\0';
    size_t p = 0;
    while (nb[p] != '\0') {
        out[p] = nb[p];
        p++;
    }
    out[p] = '\0';
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = (int)((th->surf_h - 16) / (uint32_t)cell_h);
    load_names();
    if (selected >= name_count) {
        selected = name_count > 0 ? name_count - 1 : 0;
    }
    gui_audio_io st;
    audio(&st, GUI_AUDIO_GET_STATE);
    gui_clear(bg);
    gui_text_small((uint32_t)x0, (uint32_t)y0,
                   L("Music - Up/Down to move, Enter to play, "
                     "Space to pause, +/- volume",
                     "音楽 - 上下で移動、Enterで再生、"
                     "スペースで一時停止、+/-で音量"),
                   th->dim, (int32_t)bg);
    if (st.checked) {
        gui_text_small((uint32_t)x0, (uint32_t)(y0 + cell_h),
                       st.has_device
                           ? L("Audio: SB16 ready",
                               "音声: SB16 準備完了")
                           : L("Audio: no device (SB16 not found)",
                               "音声: デバイスなし (SB16 が"
                               "見つかりません)"),
                       st.has_device ? acc : fg, (int32_t)bg);
    }
    for (int i = 0; i < name_count && i + 3 < rows; i++) {
        char line[96];
        size_t p = 0;
        const char *nm = names[i];
        while (*nm != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *nm++;
        }
        const char *mid = "  (";
        while (*mid != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *mid++;
        }
        char *ep = g_append_u32(line + p, sizes[i]);
        p = (size_t)(ep - line);
        const char *tail = L(" bytes)", " バイト)");
        while (*tail != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *tail++;
        }
        line[p] = '\0';
        uint32_t py = (uint32_t)(y0 + (i + 3) * cell_h);
        if (i == selected) {
            gui_fill((uint32_t)x0, py, th->surf_w - 16,
                     (uint32_t)cell_h, acc);
            gui_text_small((uint32_t)(x0 + 4), py, line, 0xFFFFFF,
                           (int32_t)acc);
        } else {
            uint32_t face = bg;
            if (gui_hover(x0, (int)py, (int)th->surf_w - 16,
                          cell_h)) {
                face = th->hover;
                gui_fill((uint32_t)x0, py, th->surf_w - 16,
                         (uint32_t)cell_h, face);
            }
            gui_text_small((uint32_t)(x0 + 4), py, line, fg,
                           (int32_t)face);
        }
    }
    if (name_count == 0) {
        gui_text_small((uint32_t)x0, (uint32_t)(y0 + 3 * cell_h),
                       L("(no music)", "(音楽なし)"), th->dim,
                       (int32_t)bg);
    }
    /* 曲名の左に再生/一時停止/停止ボタン。 */
    int64_t by = y0 + (rows - 4) * cell_h;
    {
        const char *labels[3];
        labels[0] = L("Play", "再生");
        labels[1] = st.play_state == 2 ? L("Resume", "再開")
                                       : L("Pause", "一時停止");
        labels[2] = L("Stop", "停止");
        uint32_t bx = (uint32_t)x0;
        for (int i = 0; i < 3; i++) {
            uint32_t bw = gui_text_aa_w(labels[i], th->aa_body_px) +
                          18;
            btn_x[i] = (int)bx;
            btn_w[i] = (int)bw;
            uint32_t face =
                gui_hover((int)bx, (int)by, (int)bw, cell_h - 2)
                    ? th->hover
                    : th->title_bg;
            gui_fill(bx, (uint32_t)by, bw, (uint32_t)(cell_h - 2),
                     face);
            gui_text_small(bx + 9, (uint32_t)(by - 1), labels[i],
                           fg, (int32_t)face);
            bx += bw + 8;
        }
        if (st.play_state != 0) {
            uint32_t pw = th->surf_w - 32;
            gui_fill((uint32_t)x0, (uint32_t)(by + cell_h + 4),
                     pw, 8, th->title_bg);
            if (st.total > 0) {
                uint32_t done = (uint32_t)((uint64_t)pw *
                                           st.played / st.total);
                if (done > 0) {
                    gui_fill((uint32_t)x0,
                             (uint32_t)(by + cell_h + 4), done, 8,
                             acc);
                }
            }
            char line[128];
            size_t p = 0;
            const char *tk = st.track;
            while (*tk != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *tk++;
            }
            if (p + 1 < sizeof(line)) {
                line[p++] = ' ';
            }
            if (p + 1 < sizeof(line)) {
                line[p++] = ' ';
            }
            uint32_t es = st.rate > 0 ? st.played / st.rate : 0;
            uint32_t ts = st.rate > 0 ? st.total / st.rate : 0;
            char tb[16];
            fmt_time(tb, es);
            const char *q = tb;
            while (*q != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *q++;
            }
            const char *sep = " / ";
            while (*sep != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *sep++;
            }
            fmt_time(tb, ts);
            q = tb;
            while (*q != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *q++;
            }
            line[p] = '\0';
            gui_text_small(bx + 8, (uint32_t)(by - 1), line, acc,
                           (int32_t)bg);
        }
    }
    /* 右端の音量コントロール。 */
    {
        int64_t vx = x0 + (int)th->surf_w - 16 - 268;
        gui_text_small((uint32_t)vx, (uint32_t)(by - 1),
                       L("Volume", "音量"), th->dim, (int32_t)bg);
        int64_t cx = vx + 44;
        static const char *const vs[2] = {"-", "+"};
        for (int i = 0; i < 2; i++) {
            uint32_t face =
                gui_hover((int)cx, (int)by, 30, cell_h - 2)
                    ? th->hover
                    : th->title_bg;
            gui_fill((uint32_t)cx, (uint32_t)by, 30,
                     (uint32_t)(cell_h - 2), face);
            gui_text_small((uint32_t)(cx + 11), (uint32_t)(by - 1),
                           vs[i], fg, (int32_t)face);
            if (i == 0) {
                vol_minus_x = (int)cx;
                gui_fill((uint32_t)(cx + 30 + 8),
                         (uint32_t)(by + 5), 96, 8, th->title_bg);
                uint32_t filled = 96 * st.volume / 100;
                if (filled > 0) {
                    gui_fill((uint32_t)(cx + 30 + 8),
                             (uint32_t)(by + 5), filled, 8, acc);
                }
                char pct[16];
                char *ep = g_append_u32(pct, st.volume);
                *ep++ = '%';
                *ep = '\0';
                gui_text_small((uint32_t)(cx + 30 + 8 + 96 + 8),
                               (uint32_t)(by - 1), pct, fg,
                               (int32_t)bg);
                cx += 182; /* 内蔵版と同じ間隔 */
            } else {
                vol_plus_x = (int)cx;
            }
        }
    }
    if (st.state == 1) {
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (rows - 2) * cell_h),
                       L("Played.", "再生しました"), acc,
                       (int32_t)bg);
    } else if (st.state == -1) {
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (rows - 2) * cell_h),
                       L("Could not play this file.",
                         "このファイルを再生できませんでした"),
                       acc, (int32_t)bg);
    } else if (st.state == -2) {
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (rows - 2) * cell_h),
                       L("No audio device.", "音声デバイスが"
                                             "ありません"),
                       acc, (int32_t)bg);
    }
    gui_text_small((uint32_t)x0,
                   (uint32_t)(y0 + (rows - 1) * cell_h),
                   L("Esc = back to Terminal",
                     "Esc = ターミナルへ戻る"),
                   th->dim, (int32_t)bg);
}

static void play_selected(void) {
    if (name_count <= 0) {
        return;
    }
    gui_audio_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = GUI_AUDIO_PLAY;
    g_strcpy(a.name, names[selected]);
    gui_audio(&a);
}

static void on_key(int c) {
    load_names();
    if (c == KEY_UP) {
        if (selected > 0) {
            selected--;
        }
    } else if (c == KEY_DOWN) {
        if (selected + 1 < name_count) {
            selected++;
        }
    } else if (c == '\n' || c == '\r') {
        play_selected();
    } else if (c == '+' || c == '-') {
        gui_audio_io a;
        g_memset(&a, 0, sizeof(a));
        a.op = GUI_AUDIO_VOLUME;
        a.delta = c == '+' ? 10 : -10;
        gui_audio(&a);
    } else if (c == ' ') {
        gui_audio_io a;
        audio(&a, GUI_AUDIO_PAUSE);
    } else if (c == 's' || c == 'S') {
        gui_audio_io a;
        audio(&a, GUI_AUDIO_STOP);
    }
}

static void on_click(int x, int y) {
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    int rows = (int)((g_theme.surf_h - 16) / (uint32_t)cell_h);
    int by = 8 + (rows - 4) * cell_h;
    if (y >= by && y < by + cell_h) {
        if (x >= btn_x[0] && x < btn_x[0] + btn_w[0]) {
            load_names();
            play_selected();
            return;
        }
        if (x >= btn_x[1] && x < btn_x[1] + btn_w[1]) {
            gui_audio_io a;
            audio(&a, GUI_AUDIO_PAUSE);
            return;
        }
        if (x >= btn_x[2] && x < btn_x[2] + btn_w[2]) {
            gui_audio_io a;
            audio(&a, GUI_AUDIO_STOP);
            return;
        }
        if (x >= vol_minus_x && x < vol_minus_x + 30) {
            gui_audio_io a;
            g_memset(&a, 0, sizeof(a));
            a.op = GUI_AUDIO_VOLUME;
            a.delta = -10;
            gui_audio(&a);
            return;
        }
        if (x >= vol_plus_x && x < vol_plus_x + 30) {
            gui_audio_io a;
            g_memset(&a, 0, sizeof(a));
            a.op = GUI_AUDIO_VOLUME;
            a.delta = 10;
            gui_audio(&a);
            return;
        }
    }
}

void app_main(void) {
    gui_log("music: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        switch (ev.type) {
        case GUI_EV_KEY:
            on_key((int)ev.code);
            break;
        case GUI_EV_CLICK:
            on_click(ev.x, ev.y);
            break;
        default:
            break;
        }
        draw();
    }
}
