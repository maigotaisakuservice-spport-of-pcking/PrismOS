/* PrismOS - 通信量モニター (分離版、第43弾 58/110)
 * 委譲型ゲスト。カウンタはシェル側が NIC 送受信の
 * 実経路で数えた実測値で、ここでは 1 秒ごとの TICK
 * で取得して現在速度・累計・内訳・履歴グラフを表示
 * するだけ。通信そのものは行わない。 */
#include "guilib.h"

#define HIST_N 48

static gui_traffic_io tio;
static int have_result;
static uint64_t hist_rx[HIST_N];
static uint64_t hist_tx[HIST_N];
static int hist_len; /* 有効サンプル数 (古い順) */

static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}
static void append_u64(char *d, size_t cap, uint64_t v) {
    char rev[24]; int n = 0;
    if (!v) { append(d, cap, "0"); return; }
    while (v) { rev[n++] = (char)('0' + v % 10u); v /= 10u; }
    char t[24]; int p = 0;
    while (n) t[p++] = rev[--n];
    t[p] = '\0'; append(d, cap, t);
}

static void hist_push(uint64_t rx_bps, uint64_t tx_bps) {
    if (hist_len == HIST_N) {
        for (int i = 1; i < HIST_N; i++) {
            hist_rx[i - 1] = hist_rx[i];
            hist_tx[i - 1] = hist_tx[i];
        }
        hist_len = HIST_N - 1;
    }
    hist_rx[hist_len] = rx_bps;
    hist_tx[hist_len] = tx_bps;
    hist_len++;
}

static void sample(uint32_t op, int log_it) {
    g_memset(&tio, 0, sizeof(tio));
    tio.op = op;
    if (gui_traffic(&tio) != 0) {
        tio.status[0] = '\0';
        append(tio.status, sizeof(tio.status),
               L("Delegation failed.", "委譲に失敗しました"));
        have_result = 0;
        return;
    }
    have_result = 1;
    if (op == GUI_TRAFFIC_CLEAR) {
        hist_len = 0;
    } else if (tio.have_rate) {
        hist_push(tio.rx_bps, tio.tx_bps);
    }
    if (log_it) {
        char log[224];
        log[0] = '\0';
        append(log, sizeof(log), "traffic: sample rx=");
        append_u64(log, sizeof(log), tio.rx_bytes);
        append(log, sizeof(log), " tx=");
        append_u64(log, sizeof(log), tio.tx_bytes);
        append(log, sizeof(log), " rxpkts=");
        append_u64(log, sizeof(log), tio.rx_pkts);
        append(log, sizeof(log), " txpkts=");
        append_u64(log, sizeof(log), tio.tx_pkts);
        append(log, sizeof(log), " tcp_rx=");
        append_u64(log, sizeof(log), tio.class_rx_bytes[0]);
        gui_log(log);
    }
}

static void draw_bars(int x, int y, int w, int h,
                      const uint64_t *hist, uint32_t color,
                      uint32_t bg) {
    uint64_t peak = 0;
    for (int i = 0; i < hist_len; i++) {
        if (hist[i] > peak) peak = hist[i];
    }
    /* 軸線 */
    gui_fill((uint32_t)x, (uint32_t)(y + h), (uint32_t)w, 1,
             color);
    if (peak == 0 || hist_len == 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("(no traffic in this period)",
                         "(この期間の通信なし)"),
                       color, (int32_t)bg);
        return;
    }
    int bw = w / HIST_N;
    if (bw < 2) bw = 2;
    for (int i = 0; i < hist_len; i++) {
        int bh = (int)(hist[i] * (uint64_t)h / peak);
        if (hist[i] > 0 && bh < 1) bh = 1;
        if (bh > 0) {
            gui_fill((uint32_t)(x + i * bw),
                     (uint32_t)(y + h - bh),
                     (uint32_t)(bw - 1), (uint32_t)bh, color);
        }
    }
}

static void draw(void) {
    gui_theme_refresh();
    uint32_t bg = g_theme.window_bg;
    uint32_t fg = g_theme.text;
    uint32_t dim = g_theme.dim;
    uint32_t accent = g_theme.accent;
    int ch = (int)g_theme.cell_h;
    int sw = (int)g_theme.surf_w;
    int sh = (int)g_theme.surf_h;
    gui_clear(bg);
    gui_text_small(8, 8, L("Traffic Monitor", "通信量モニター"),
                   fg, (int32_t)bg);
    gui_text_small(8, (uint32_t)(8 + ch),
                   L("Auto-refresh every second. R = refresh now, C = clear totals, Esc = back.",
                     "1秒ごとに自動更新。R = 今すぐ更新、C = 累計クリア、Esc = 戻る"),
                   dim, (int32_t)bg);
    int y = 8 + 3 * ch;
    if (have_result) {
        const char *p = tio.text;
        while (*p && y < sh - 2 * ch) {
            char row[192];
            int n = 0;
            while (*p && *p != '\n' && n < 191) {
                row[n++] = *p++;
            }
            row[n] = '\0';
            if (*p == '\n') p++;
            gui_text_small(8, (uint32_t)y, row, fg,
                           (int32_t)bg);
            y += ch;
        }
    }
    /* 履歴グラフ: 受信と送信を分けて直近サンプルの
     * 速度推移をバーで出す (縦軸は期間内の最大値)。 */
    y += ch;
    int graph_h = 3 * ch;
    if (y + 2 * (graph_h + 2 * ch) < sh) {
        gui_text_small(8, (uint32_t)y,
                       L("Receive rate history",
                         "受信速度の履歴"),
                       accent, (int32_t)bg);
        draw_bars(8, y + ch, sw - 16, graph_h, hist_rx,
                  accent, bg);
        y += graph_h + 2 * ch;
        gui_text_small(8, (uint32_t)y,
                       L("Send rate history", "送信速度の履歴"),
                       dim, (int32_t)bg);
        draw_bars(8, y + ch, sw - 16, graph_h, hist_tx,
                  dim, bg);
    }
    gui_text_small(8, (uint32_t)(sh - ch), tio.status,
                   accent, (int32_t)bg);
}

void app_main(void) {
    gui_log("traffic: isolated app started");
    have_result = 0;
    hist_len = 0;
    sample(GUI_TRAFFIC_SAMPLE, 1);
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("traffic: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
        }
        if (ev.type == GUI_EV_TICK) {
            sample(GUI_TRAFFIC_SAMPLE, 0);
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == 'r' || c == 'R' || c == '\n' ||
                c == '\r') {
                sample(GUI_TRAFFIC_SAMPLE, 1);
            } else if (c == 'c' || c == 'C') {
                sample(GUI_TRAFFIC_CLEAR, 1);
            }
        }
        draw();
    }
}
