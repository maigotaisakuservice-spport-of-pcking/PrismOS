/* PrismOS — ポッドキャストプレイヤー (分離ゲスト)
 *
 * 110 本プログラム第 46 弾 (69/110)。RSS フィードの
 * URL を購読し、エピソード一覧・ダウンロード・再生・
 * 再生位置の保存/復元を行う。取得はダウンロード
 * マネージャーの委譲、再生は音声委譲 (位置指定再生)
 * を使う。再生できるのは 8 ビットモノラル WAV の
 * エピソードだけ (MP3 デコーダが無いため画面に明記)。
 * 購読 URL と再生位置は podcast.txt に保存する。
 * 操作: Enter=取得/ダウンロード/再生、上下=選択、
 * Space=一時停止/再開、Tab=URL欄へ、Esc=戻る。
 */
#include "guilib.h"

#include "../kernel/podcastcore.h"
#include "../kernel/podcastcore.c"

#define FEED_CAP (64 * 1024)

static char url[256];
static char feed_title[96];
static pod_episode eps[POD_MAX_EPISODES];
static int ep_count;
static int sel;
static int focus_list;
static int pending; /* 0なし 1フィード 2エピソード */
static int pending_ep;
static uint32_t saved_pos; /* サンプル数 */
static int saved_ep;
static char status[192];
static char feedbuf[FEED_CAP];
static gui_download_io dio;

static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}
static void set_status(const char *en, const char *ja) {
    status[0] = '\0';
    append(status, sizeof(status), L(en, ja));
}
static void log_state(void) {
    char buf[256];
    buf[0] = '\0';
    append(buf, sizeof(buf), "podcast: state episodes ");
    char *ep = g_append_u32(buf + g_strlen(buf),
                            (uint32_t)ep_count);
    *ep = '\0';
    append(buf, sizeof(buf), " feed ");
    append(buf, sizeof(buf), feed_title);
    append(buf, sizeof(buf), " pos ");
    ep = g_append_u32(buf + g_strlen(buf), saved_pos);
    *ep = '\0';
    gui_log(buf);
}

static void save_state(void) {
    char buf[512];
    buf[0] = '\0';
    append(buf, sizeof(buf), url);
    append(buf, sizeof(buf), "\n");
    char *ep = g_append_u32(buf + g_strlen(buf),
                            (uint32_t)saved_ep);
    *ep = '\0';
    append(buf, sizeof(buf), " ");
    ep = g_append_u32(buf + g_strlen(buf), saved_pos);
    *ep = '\0';
    append(buf, sizeof(buf), "\n");
    (void)gui_file_write("podcast.txt", buf, g_strlen(buf));
}

static void load_state(void) {
    static char buf[512];
    long n = gui_file_read("podcast.txt", buf, sizeof(buf) - 1);
    if (n <= 0) return;
    buf[n] = '\0';
    size_t i = 0;
    while (buf[i] && buf[i] != '\n' && i + 1 < sizeof(url)) {
        url[i] = buf[i];
        i++;
    }
    url[i] = '\0';
    while (buf[i] && buf[i] != '\n') i++;
    if (buf[i] == '\n') i++;
    uint32_t v = 0;
    int any = 0;
    while (buf[i] >= '0' && buf[i] <= '9') {
        v = v * 10 + (uint32_t)(buf[i++] - '0');
        any = 1;
    }
    if (any) saved_ep = (int)v;
    if (buf[i] == ' ') i++;
    v = 0; any = 0;
    while (buf[i] >= '0' && buf[i] <= '9') {
        v = v * 10 + (uint32_t)(buf[i++] - '0');
        any = 1;
    }
    if (any) saved_pos = v;
}

static int file_exists(const char *name, const char *suffix) {
    for (int i = 0; i < 256; i++) {
        gui_file_ent ent;
        if (gui_file_list(suffix, (uint32_t)i, &ent) != 0) {
            break;
        }
        size_t a = g_strlen(ent.name), b = g_strlen(name);
        if (a == b) {
            int same = 1;
            for (size_t k = 0; k < a; k++) {
                if (ent.name[k] != name[k]) same = 0;
            }
            if (same && ent.size > 0) return 1;
        }
    }
    return 0;
}

static void ep_name(int idx, char *out, size_t cap) {
    out[0] = '\0';
    append(out, cap, "pod-ep");
    char *ep = g_append_u32(out + g_strlen(out),
                            (uint32_t)(idx + 1));
    *ep = '\0';
    append(out, cap, ".wav");
}

static void start_download(const char *dl_url,
                           const char *name, int kind) {
    g_memset(&dio, 0, sizeof(dio));
    dio.op = GUI_DOWNLOAD_ADD;
    dio.overwrite = 1;
    append(dio.url, sizeof(dio.url), dl_url);
    append(dio.name, sizeof(dio.name), name);
    if (gui_download(&dio) != 0 ||
        dio.result != GUI_DOWNLOAD_OK) {
        set_status("Download could not start.",
                   "ダウンロードを開始できませんでした");
        gui_log("podcast: download failed to start");
        return;
    }
    pending = kind;
    g_memset(&dio, 0, sizeof(dio));
    dio.op = GUI_DOWNLOAD_STEP;
    (void)gui_download(&dio);
    set_status("Downloading...", "ダウンロード中です");
}

static void parse_feed(void) {
    long n = gui_file_read("podfeed.xml", feedbuf,
                           FEED_CAP - 1);
    if (n <= 0) {
        set_status("Feed file could not be read.",
                   "フィードを読めませんでした");
        return;
    }
    feedbuf[n] = '\0';
    ep_count = pod_parse_feed(feedbuf, (size_t)n, feed_title,
                              sizeof(feed_title), eps,
                              POD_MAX_EPISODES);
    if (sel >= ep_count) sel = ep_count > 0 ? ep_count - 1 : 0;
    focus_list = 1;
    set_status("Feed loaded. Enter downloads/plays.",
               "フィード取得済み。Enterで取得/再生します");
    gui_log("podcast: feed loaded");
    log_state();
    save_state();
}

static void check_pending(void) {
    if (!pending) return;
    g_memset(&dio, 0, sizeof(dio));
    dio.op = GUI_DOWNLOAD_STEP;
    if (gui_download(&dio) != 0) return;
    if (dio.active != -1) return;
    if (pending == 1 && file_exists("podfeed.xml", ".xml")) {
        pending = 0;
        parse_feed();
    } else if (pending == 2) {
        char name[32];
        ep_name(pending_ep, name, sizeof(name));
        if (file_exists(name, ".wav")) {
            pending = 0;
            set_status("Episode downloaded. Enter plays.",
                       "取得済み。Enterで再生します");
            gui_log("podcast: episode downloaded");
            log_state();
        }
    }
}

static void play_episode(int idx) {
    char name[32];
    ep_name(idx, name, sizeof(name));
    gui_audio_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = GUI_AUDIO_PLAY_AT;
    a.delta = (saved_ep == idx) ? (int32_t)saved_pos : 0;
    g_strcpy(a.name, name);
    if (gui_audio(&a) == 0 && a.play_state == 1) {
        saved_ep = idx;
        set_status("Playing.", "再生中です");
        char buf[128];
        buf[0] = '\0';
        append(buf, sizeof(buf), "podcast: playing from ");
        char *ep = g_append_u32(buf + g_strlen(buf),
                                a.played);
        *ep = '\0';
        gui_log(buf);
        save_state();
    } else {
        set_status("Could not play (no device?).",
                   "再生できませんでした (デバイスなし?)");
    }
}

static void on_enter(void) {
    if (!focus_list) {
        if (url[0] == '\0') return;
        saved_pos = 0;
        saved_ep = 0;
        start_download(url, "podfeed.xml", 1);
        return;
    }
    if (ep_count == 0) return;
    if (!pod_url_playable(eps[sel].url)) {
        set_status("Only WAV episodes can be played.",
                   "再生できるのはWAV形式だけです");
        return;
    }
    char name[32];
    ep_name(sel, name, sizeof(name));
    if (!file_exists(name, ".wav")) {
        pending_ep = sel;
        start_download(eps[sel].url, name, 2);
    } else {
        play_episode(sel);
    }
}

static void on_space(void) {
    gui_audio_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = GUI_AUDIO_PAUSE;
    if (gui_audio(&a) != 0) return;
    if (a.play_state == 2) {
        saved_pos = a.played;
        save_state();
        set_status("Paused; position saved.",
                   "一時停止し、位置を保存しました");
        char buf[128];
        buf[0] = '\0';
        append(buf, sizeof(buf), "podcast: paused at ");
        char *ep = g_append_u32(buf + g_strlen(buf),
                                saved_pos);
        *ep = '\0';
        gui_log(buf);
        log_state();
    } else if (a.play_state == 1) {
        set_status("Playing.", "再生中です");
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
    gui_text_small(8, 8, L("Podcast Player",
                           "ポッドキャストプレイヤー"),
                   acc, (int32_t)bg);
    gui_text_small(
        8, (uint32_t)(8 + ch),
        L("RSS feeds over HTTP/HTTPS. Only 8-bit mono "
          "8-bit mono WAV only, up to 4096 samples.",
          "RSSフィード (HTTP/HTTPS)。再生できるのは"
          "8ビットモノラルWAV、4096サンプルまで"),
        dim, (int32_t)bg);
    char line[320];
    line[0] = '\0';
    append(line, sizeof(line), focus_list ? "  " : "> ");
    append(line, sizeof(line), L("Feed URL: ", "フィードURL: "));
    append(line, sizeof(line), url);
    if (!focus_list) append(line, sizeof(line), "_");
    gui_text_small(8, (uint32_t)(8 + 3 * ch), line,
                   focus_list ? fg : acc, (int32_t)bg);
    if (feed_title[0]) {
        gui_text_small(8, (uint32_t)(8 + 4 * ch), feed_title,
                       fg, (int32_t)bg);
    }
    int y = 8 + 6 * ch;
    for (int i = 0; i < ep_count && y < sh - 3 * ch; i++) {
        char row[256];
        row[0] = '\0';
        append(row, sizeof(row),
               (focus_list && i == sel) ? "> " : "  ");
        append(row, sizeof(row), eps[i].title);
        char name[32];
        ep_name(i, name, sizeof(name));
        if (file_exists(name, ".wav")) {
            append(row, sizeof(row),
                   L(" [downloaded]", " [取得済み]"));
        }
        if (!pod_url_playable(eps[i].url)) {
            append(row, sizeof(row),
                   L(" [unsupported]", " [未対応形式]"));
        }
        gui_text_small(8, (uint32_t)y, row,
                       (focus_list && i == sel) ? acc : fg,
                       (int32_t)bg);
        y += ch;
    }
    if (ep_count == 0) {
        gui_text_small(8, (uint32_t)y,
                       L("(no episodes; enter a feed URL)",
                         "(エピソードなし。URLを入れてください)"),
                       dim, (int32_t)bg);
    }
    gui_text_small(
        8, (uint32_t)(sh - 2 * ch),
        L("Enter = fetch/download/play, Space = "
          "pause/resume, Tab = URL, Esc = back",
          "Enter=取得/ダウンロード/再生、Space=一時"
          "停止/再開、Tab=URL欄、Esc=戻る"),
        dim, (int32_t)bg);
    gui_text_small(8, (uint32_t)(sh - ch), status, acc,
                   (int32_t)bg);
}

void app_main(void) {
    gui_log("podcast: isolated app started");
    load_state();
    if (file_exists("podfeed.xml", ".xml")) {
        parse_feed();
        sel = saved_ep < ep_count ? saved_ep : 0;
    }
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("podcast: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_TICK) {
            check_pending();
            draw();
            continue;
        }
        if (ev.type == GUI_EV_REDRAW) {
            log_state();
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == '\t') {
                focus_list = !focus_list;
            } else if (c == '\n' || c == '\r') {
                on_enter();
            } else if (focus_list && c == KEY_UP && sel > 0) {
                sel--;
            } else if (focus_list && c == KEY_DOWN &&
                       sel + 1 < ep_count) {
                sel++;
            } else if (focus_list && c == ' ') {
                on_space();
            } else if (!focus_list &&
                       (c == '\b' || c == 0x7F)) {
                size_t n = g_strlen(url);
                if (n) url[n - 1] = '\0';
            } else if (!focus_list && c >= 32 && c <= 126) {
                char s[2] = {(char)c, '\0'};
                append(url, sizeof(url), s);
            }
        }
        draw();
    }
}
