/* PrismOS — メディアライブラリ管理 (分離ゲスト)
 *
 * 110 本プログラム第 46 弾 (70/110)。VFS 上の画像
 * (BMP/PNG/PPM)・音声 (WAV/MP3)・動画 (PV1) を走査
 * して分類・検索・容量表示し、Enter で開く: WAV は
 * 音声委譲で再生、画像は画像描画委譲でプレビュー、
 * PV1 は動画委譲で現在フレームを表示する。MP3 は
 * デコーダが無いため一覧のみ (画面に明記)。
 * 保護ファイルは一覧に出ない。
 * 操作: Tab=検索欄/一覧、F2=分類切替、上下=選択、
 * Enter=開く、Space=音声一時停止、Esc=戻る。
 */
#include "guilib.h"

#include "../kernel/medialibcore.h"
#include "../kernel/medialibcore.c"

#define MAX_MEDIA 192

static char names[MAX_MEDIA][64];
static uint32_t sizes[MAX_MEDIA];
static int kinds[MAX_MEDIA];
static int count;
static int sel;
static int filter; /* 0全部 1画像 2音声 3動画 */
static int focus_search;
static char query[64];
static char status[192];
static char preview[64];

static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}
static void set_status(const char *en, const char *ja) {
    status[0] = '\0';
    append(status, sizeof(status), L(en, ja));
}
static int visible(int i) {
    if (filter != 0 && kinds[i] != filter) return 0;
    return media_name_matches(names[i], query);
}
static int visible_count(void) {
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (visible(i)) n++;
    }
    return n;
}
static int visible_at(int idx) {
    for (int i = 0; i < count; i++) {
        if (visible(i) && idx-- == 0) return i;
    }
    return -1;
}
static void log_state(void) {
    int img = 0, aud = 0, vid = 0;
    uint32_t total = 0;
    for (int i = 0; i < count; i++) {
        total += sizes[i];
        if (kinds[i] == MEDIA_IMAGE) img++;
        else if (kinds[i] == MEDIA_AUDIO) aud++;
        else if (kinds[i] == MEDIA_VIDEO) vid++;
    }
    char buf[192];
    buf[0] = '\0';
    append(buf, sizeof(buf), "medialib: state total ");
    char *ep = g_append_u32(buf + g_strlen(buf),
                            (uint32_t)count);
    *ep = '\0';
    append(buf, sizeof(buf), " image ");
    ep = g_append_u32(buf + g_strlen(buf), (uint32_t)img);
    *ep = '\0';
    append(buf, sizeof(buf), " audio ");
    ep = g_append_u32(buf + g_strlen(buf), (uint32_t)aud);
    *ep = '\0';
    append(buf, sizeof(buf), " video ");
    ep = g_append_u32(buf + g_strlen(buf), (uint32_t)vid);
    *ep = '\0';
    append(buf, sizeof(buf), " bytes ");
    ep = g_append_u32(buf + g_strlen(buf), total);
    *ep = '\0';
    gui_log(buf);
}

static void scan(void) {
    count = 0;
    static const char *const exts[] = {".bmp", ".png", ".ppm",
                                       ".wav", ".mp3", ".pv1"};
    for (int e = 0; e < 6; e++) {
        for (int i = 0; count < MAX_MEDIA; i++) {
            gui_file_ent ent;
            if (gui_file_list(exts[e], (uint32_t)i, &ent) != 0) {
                break;
            }
            g_strcpy(names[count], ent.name);
            sizes[count] = ent.size;
            kinds[count] = media_classify(ent.name);
            count++;
        }
    }
    if (sel >= visible_count()) {
        sel = visible_count() > 0 ? visible_count() - 1 : 0;
    }
}

static const char *kind_name(int k) {
    if (k == MEDIA_IMAGE) return L("image", "画像");
    if (k == MEDIA_AUDIO) return L("audio", "音声");
    return L("video", "動画");
}

static void open_selected(void) {
    int i = visible_at(sel);
    if (i < 0) return;
    preview[0] = '\0';
    if (kinds[i] == MEDIA_AUDIO) {
        /* MP3 は再生できない。 */
        size_t n = g_strlen(names[i]);
        if (n >= 4 && names[i][n - 1] == '3') {
            set_status("MP3 cannot be played (no decoder).",
                       "MP3は再生できません (デコーダなし)");
            return;
        }
        gui_audio_io a;
        g_memset(&a, 0, sizeof(a));
        a.op = GUI_AUDIO_PLAY;
        g_strcpy(a.name, names[i]);
        if (gui_audio(&a) == 0 && a.play_state == 1) {
            set_status("Playing audio.", "音声を再生中です");
            gui_log("medialib: playing audio");
        } else {
            set_status("Could not play (no device?).",
                       "再生できませんでした (デバイスなし?)");
        }
    } else if (kinds[i] == MEDIA_IMAGE) {
        g_strcpy(preview, names[i]);
        set_status("Previewing image.", "画像を表示中です");
        gui_log("medialib: preview image");
    } else {
        gui_video_io v;
        g_memset(&v, 0, sizeof(v));
        v.op = GUI_VIDEO_LOAD_CLIP;
        g_strcpy(v.name, names[i]);
        (void)gui_video(&v);
        g_memset(&v, 0, sizeof(v));
        v.op = GUI_VIDEO_GET_STATE;
        if (gui_video(&v) == 0 && v.frame_count > 0) {
            g_strcpy(preview, names[i]);
            set_status("Showing video frame.",
                       "動画フレームを表示中です");
            gui_log("medialib: preview video");
        } else {
            set_status("Video could not be opened.",
                       "動画を開けませんでした");
        }
    }
    log_state();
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
    gui_text_small(8, 8, L("Media Library",
                           "メディアライブラリ"),
                   acc, (int32_t)bg);
    gui_text_small(
        8, (uint32_t)(8 + ch),
        L("Images BMP/PNG/PPM, audio WAV/MP3 (MP3 "
          "listed only), video PV1.",
          "画像BMP/PNG/PPM、音声WAV/MP3 (MP3は一覧"
          "のみ)、動画PV1"),
        dim, (int32_t)bg);
    char line[192];
    line[0] = '\0';
    append(line, sizeof(line), focus_search ? "> " : "  ");
    append(line, sizeof(line), L("Search: ", "検索: "));
    append(line, sizeof(line), query);
    if (focus_search) append(line, sizeof(line), "_");
    append(line, sizeof(line), "   ");
    append(line, sizeof(line), L("Filter: ", "分類: "));
    append(line, sizeof(line),
           filter == 0 ? L("all", "全部")
                       : kind_name(filter));
    gui_text_small(8, (uint32_t)(8 + 3 * ch), line,
                   focus_search ? acc : fg, (int32_t)bg);
    int y = 8 + 5 * ch;
    int shown = 0;
    for (int i = 0; i < count && y < sh - 12 * ch; i++) {
        if (!visible(i)) continue;
        char row[160];
        row[0] = '\0';
        append(row, sizeof(row), shown == sel ? "> " : "  ");
        append(row, sizeof(row), names[i]);
        append(row, sizeof(row), " [");
        append(row, sizeof(row), kind_name(kinds[i]));
        append(row, sizeof(row), "] (");
        char *ep = g_append_u32(row + g_strlen(row),
                                sizes[i]);
        *ep = '\0';
        append(row, sizeof(row), " B)");
        gui_text_small(8, (uint32_t)y, row,
                       shown == sel ? acc : fg, (int32_t)bg);
        y += ch;
        shown++;
    }
    if (visible_count() == 0) {
        gui_text_small(8, (uint32_t)y,
                       L("(no media matches)",
                         "(該当するメディアなし)"),
                       dim, (int32_t)bg);
    }
    if (preview[0]) {
        int idx = -1;
        for (int i = 0; i < count; i++) {
            size_t a = g_strlen(names[i]);
            size_t b = g_strlen(preview);
            if (a == b) {
                int same = 1;
                for (size_t k = 0; k < a; k++) {
                    if (names[i][k] != preview[k]) same = 0;
                }
                if (same) idx = i;
            }
        }
        if (idx >= 0 && kinds[idx] == MEDIA_IMAGE) {
            gui_image req;
            g_memset(&req, 0, sizeof(req));
            g_strcpy(req.name, preview);
            req.dx = 8;
            req.dy = sh - 11 * ch;
            req.dw = 320;
            req.dh = (uint32_t)(9 * ch);
            (void)gui_draw_image(&req);
        } else if (idx >= 0 && kinds[idx] == MEDIA_VIDEO) {
            gui_video_io v;
            g_memset(&v, 0, sizeof(v));
            v.op = GUI_VIDEO_DRAW_FRAME;
            v.dx = 8;
            v.dy = sh - 11 * ch;
            v.dw = 320;
            v.dh = (uint32_t)(9 * ch);
            (void)gui_video(&v);
        }
    }
    gui_text_small(
        8, (uint32_t)(sh - 2 * ch),
        L("Tab = search/list, F2 = filter, Up/Down, "
          "Enter = open, Space = pause, Esc = back",
          "Tab=検索/一覧、F2=分類、上下、Enter=開く、"
          "Space=一時停止、Esc=戻る"),
        dim, (int32_t)bg);
    gui_text_small(8, (uint32_t)(sh - ch), status, acc,
                   (int32_t)bg);
}

void app_main(void) {
    gui_log("medialib: isolated app started");
    scan();
    log_state();
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("medialib: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_REDRAW) {
            scan();
            log_state();
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == '\t') {
                focus_search = !focus_search;
            } else if (c == KEY_F2) {
                filter = (filter + 1) % 4;
                sel = 0;
                log_state();
            } else if (c == KEY_UP && sel > 0) {
                sel--;
            } else if (c == KEY_DOWN &&
                       sel + 1 < visible_count()) {
                sel++;
            } else if (c == '\n' || c == '\r') {
                open_selected();
            } else if (!focus_search && c == ' ') {
                gui_audio_io a;
                g_memset(&a, 0, sizeof(a));
                a.op = GUI_AUDIO_PAUSE;
                (void)gui_audio(&a);
            } else if (focus_search &&
                       (c == '\b' || c == 0x7F)) {
                size_t n = g_strlen(query);
                if (n) query[n - 1] = '\0';
                sel = 0;
            } else if (focus_search && c >= 32 && c <= 126) {
                char s[2] = {(char)c, '\0'};
                append(query, sizeof(query), s);
                sel = 0;
            }
        }
        draw();
    }
}
