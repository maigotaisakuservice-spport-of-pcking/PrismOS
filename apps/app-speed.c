/* PrismOS - ネットワーク速度測定 (分離版、第41弾 53/110)
 * 委譲型ゲスト (GUI_SPEED = 84)。測定はシェル側が
 * 既存の TCP スタックで行い、ここでは実測できた値
 * だけを表示する (測れない項目は表示しない)。
 * 速度は実測のバイト数と時間から算出する。 */
#include "guilib.h"

static gui_speed_io sio;
static char target[96];
static char path[96];
static int focus; /* 0=接続先 1=パス */
static int measured;

static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}
static void append_u32(char *d, size_t cap, uint32_t v) {
    char rev[12]; int n = 0;
    if (!v) { append(d, cap, "0"); return; }
    while (v) { rev[n++] = (char)('0' + v % 10u); v /= 10u; }
    char t[12]; int p = 0;
    while (n) t[p++] = rev[--n];
    t[p] = '\0'; append(d, cap, t);
}
static void append_i32(char *d, size_t cap, int32_t v) {
    if (v < 0) {
        append(d, cap, "-");
        append_u32(d, cap, (uint32_t)(-v));
    } else {
        append_u32(d, cap, (uint32_t)v);
    }
}

static void append_rate(char *d, size_t cap, uint32_t bytes,
                        uint32_t ms) {
    if (ms == 0) return;
    uint64_t bits = (uint64_t)bytes * 8u;
    uint64_t bps = (bits / ms) * 1000u +
                   (bits % ms) * 1000u / ms;
    static const char *const units[4] = {"bps", "Kbps",
                                         "Mbps", "Gbps"};
    int unit = 0;
    uint64_t scaled = bps;
    while (unit < 3 && scaled >= 1000u) {
        scaled /= 1000u;
        unit++;
    }
    if (unit == 0) {
        append_u32(d, cap, (uint32_t)bps);
    } else {
        uint64_t div = 1;
        for (int i = 0; i < unit; i++) div *= 1000u;
        append_u32(d, cap, (uint32_t)(bps / div));
        append(d, cap, ".");
        append_u32(d, cap,
                   (uint32_t)((bps % div) * 10u / div));
    }
    append(d, cap, " ");
    append(d, cap, units[unit]);
}

static void do_run(void) {
    g_memset(&sio, 0, sizeof(sio));
    sio.op = GUI_SPEED_RUN;
    append(sio.target, sizeof(sio.target), target);
    append(sio.name, sizeof(sio.name), path);
    if (gui_speed(&sio) != 0) {
        sio.status[0] = '\0';
        append(sio.status, sizeof(sio.status),
               L("Delegation failed.", "委譲に失敗しました"));
        measured = 0;
        return;
    }
    measured = sio.result == 0;
    if (measured) {
        char log[192];
        log[0] = '\0';
        append(log, sizeof(log), "speed: guest down=");
        append_u32(log, sizeof(log), sio.down_bytes);
        append(log, sizeof(log), "B/");
        append_u32(log, sizeof(log), sio.down_ms);
        append(log, sizeof(log), "ms up=");
        append_u32(log, sizeof(log), sio.up_bytes);
        append(log, sizeof(log), "B/");
        append_u32(log, sizeof(log), sio.up_ms);
        append(log, sizeof(log), "ms ping=");
        append_i32(log, sizeof(log), sio.ping_ms);
        append(log, sizeof(log), "ms");
        gui_log(log);
    }
}

static void draw(void) {
    gui_theme_refresh();
    uint32_t bg = g_theme.window_bg;
    uint32_t fg = g_theme.text;
    uint32_t dim = g_theme.dim;
    uint32_t accent = g_theme.accent;
    int ch = (int)g_theme.cell_h;
    int sh = (int)g_theme.surf_h;
    gui_clear(bg);
    gui_text_small(8, 8, L("Network Speed Test",
                           "ネットワーク速度測定"),
                   fg, (int32_t)bg);
    gui_text_small(8, (uint32_t)(8 + ch),
                   L("Measures with real HTTP transfers "
                     "(download up to 1MB, upload 256KB).",
                     "実際のHTTP転送で測定します"
                     " (受信最大1MB、送信256KB)"),
                   dim, (int32_t)bg);
    char line[256];
    line[0] = '\0';
    append(line, sizeof(line), focus == 0 ? "> " : "  ");
    append(line, sizeof(line), L("Target: ", "接続先: "));
    append(line, sizeof(line), target);
    if (focus == 0) append(line, sizeof(line), "_");
    append(line, sizeof(line),
           L("   (host[:port], default 80)",
             "   (host[:port]、既定80)"));
    gui_text_small(8, (uint32_t)(8 + 3 * ch), line,
                   focus == 0 ? accent : fg, (int32_t)bg);
    line[0] = '\0';
    append(line, sizeof(line), focus == 1 ? "> " : "  ");
    append(line, sizeof(line), L("Path: ", "パス: "));
    append(line, sizeof(line), path);
    if (focus == 1) append(line, sizeof(line), "_");
    gui_text_small(8, (uint32_t)(8 + 4 * ch), line,
                   focus == 1 ? accent : fg, (int32_t)bg);
    gui_text_small(8, (uint32_t)(8 + 6 * ch),
                   L("Tab = switch field, Enter = measure, "
                     "Esc = back to Terminal.",
                     "Tab = 欄の切替、Enter = 測定、"
                     "Esc = ターミナルへ戻る"),
                   dim, (int32_t)bg);
    int y = 8 + 8 * ch;
    if (measured) {
        if (sio.ping_ms >= 0) {
            line[0] = '\0';
            append(line, sizeof(line),
                   L("Latency (ICMP avg): ",
                     "遅延 (ICMP平均): "));
            append_i32(line, sizeof(line), sio.ping_ms);
            append(line, sizeof(line), " ms");
            gui_text_small(8, (uint32_t)y, line, fg,
                           (int32_t)bg);
            y += ch;
        }
        if (sio.connect_ms >= 0) {
            line[0] = '\0';
            append(line, sizeof(line),
                   L("Connect time: ", "接続時間: "));
            append_i32(line, sizeof(line), sio.connect_ms);
            append(line, sizeof(line), " ms");
            gui_text_small(8, (uint32_t)y, line, fg,
                           (int32_t)bg);
            y += ch;
        }
        if (sio.down_bytes > 0 && sio.down_ms > 0) {
            line[0] = '\0';
            append(line, sizeof(line),
                   L("Download: ", "ダウンロード: "));
            append_rate(line, sizeof(line), sio.down_bytes,
                        sio.down_ms);
            append(line, sizeof(line), "  (");
            append_u32(line, sizeof(line), sio.down_bytes);
            append(line, sizeof(line),
                       L(" bytes in ", " バイト / "));
            append_u32(line, sizeof(line), sio.down_ms);
            append(line, sizeof(line), " ms)");
            gui_text_small(8, (uint32_t)y, line, accent,
                           (int32_t)bg);
            y += ch;
        }
        if (sio.up_bytes > 0 && sio.up_ms > 0) {
            line[0] = '\0';
            append(line, sizeof(line),
                   L("Upload: ", "アップロード: "));
            append_rate(line, sizeof(line), sio.up_bytes,
                        sio.up_ms);
            append(line, sizeof(line), "  (");
            append_u32(line, sizeof(line), sio.up_bytes);
            append(line, sizeof(line),
                       L(" bytes in ", " バイト / "));
            append_u32(line, sizeof(line), sio.up_ms);
            append(line, sizeof(line), " ms)");
            gui_text_small(8, (uint32_t)y, line, accent,
                           (int32_t)bg);
            y += ch;
        }
    }
    gui_text_small(8, (uint32_t)(sh - ch), sio.status,
                   accent, (int32_t)bg);
}

static void edit_field(char *buf, size_t cap, int c) {
    size_t n = g_strlen(buf);
    if (c == 0x08 || c == 0x7F) {
        if (n > 0) buf[n - 1] = '\0';
    } else if (c >= 0x20 && c < 0x7F && n + 1 < cap) {
        buf[n] = (char)c;
        buf[n + 1] = '\0';
    }
}

void app_main(void) {
    gui_log("speed: isolated app started");
    target[0] = '\0';
    path[0] = '\0';
    append(path, sizeof(path), "/");
    focus = 0;
    measured = 0;
    g_memset(&sio, 0, sizeof(sio));
    sio.op = GUI_SPEED_STATUS;
    (void)gui_speed(&sio);
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("speed: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == '\t') {
                focus = (focus + 1) % 2;
            } else if (c == '\n' || c == '\r') {
                do_run();
            } else if (focus == 0) {
                edit_field(target, sizeof(target), c);
            } else {
                edit_field(path, sizeof(path), c);
            }
        }
        draw();
    }
}
