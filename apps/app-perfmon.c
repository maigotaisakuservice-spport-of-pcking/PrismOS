/* PrismOS — パフォーマンスモニター (分離版)
 *
 * 物理メモリ・カーネルヒープ・稼働時間・セッション
 * 台帳の実測値と、その推移グラフを表示するアプリ。
 * 110 本プログラムの第 6 弾で、最初から分離ゲスト
 * として作る。デバイスマネージャー (第 5 弾) と同じ
 * 委譲型 (遠隔描画) とした (GUI_PERFMON = 56):
 *
 * - 実測値の取得はすべてシェル側に残る。ゲストは
 *   GET_VIEW のスナップショットで表示し、キーと
 *   クリックをシェル側へ渡すだけ。
 * - 履歴グラフはゲストが持つ。1 秒ごとの TICK で
 *   スナップショットを取り直し、使用率 (%) を
 *   直近 60 件のリングに積んで棒グラフで描く。
 * - CPU 使用率は表示しない。アイドル時間の計測機構
 *   がカーネルに無く、推定値で埋めるのは捏造に
 *   なるため。測れる指標だけを正直に出す。
 * - 読み取り専用のため一般ユーザーも開ける。
 *
 * セッション開始に失敗すれば内蔵版は無く、開けない
 * 旨の代替表示になる。ゲストが異常終了したら
 * シェルが端末へ戻す。
 */
#include "guilib.h"

/* 履歴の保持件数 (1 秒間隔で直近 60 秒)。 */
#define PM_HIST 60

static gui_perfmon_io vio;

/* 使用率 (%) の履歴リング。hist_n 件が有効で、
 * hist_head が次に書く位置。 */
static uint8_t hist_mem[PM_HIST];
static uint8_t hist_heap[PM_HIST];
static int hist_n;
static int hist_head;

/* 描画時に記録する形状 (内容相対)。 */
static int refresh_x;
static int refresh_w;
static int btn_y;
static int back_x;
static int back_w;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }

static int cell_h(void) { return (int)g_theme.cell_h; }

/* デバイスマネージャー版の line と同じ (内容原点は
 * 余白 (8, 8))。 */
static void line(int row, const char *s, uint32_t fg,
                 uint32_t bg) {
    gui_text_small(8, (uint32_t)(8 + row * cell_h()), s, fg,
                   (int32_t)bg);
}

static void append(char *dst, size_t cap, const char *src) {
    if (cap == 0) {
        return;
    }
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_u64(char *dst, size_t cap, uint64_t v) {
    char rev[24];
    int n = 0;
    if (v == 0) {
        append(dst, cap, "0");
        return;
    }
    while (v > 0 && n < (int)sizeof(rev)) {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    char tmp[24];
    int p = 0;
    while (n > 0) {
        tmp[p++] = rev[--n];
    }
    tmp[p] = '\0';
    append(dst, cap, tmp);
}

static void append_mb(char *dst, size_t cap, uint64_t bytes) {
    append_u64(dst, cap, bytes / (1024u * 1024u));
    append(dst, cap, " MB");
}

/* 使用率 (%)。総量 0 のときは 0。 */
static uint32_t pct(uint64_t used, uint64_t total) {
    if (total == 0) {
        return 0;
    }
    uint64_t p = used * 100u / total;
    return p > 100u ? 100u : (uint32_t)p;
}

/* キーをシェル側へ渡す。終了を促されたら終わる。 */
static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_PERFMON_KEY;
    vio.code = code;
    if (gui_perfmon(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

static void draw_button(int x, int y, const char *label,
                        uint32_t face, uint32_t fg, int *out_w) {
    int ch = cell_h();
    int bw = (int)gui_text_aa_w(label, g_theme.aa_body_px) + 20;
    if (gui_hover(x, y, bw, ch + 6)) {
        face = col_hover();
    }
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)bw,
             (uint32_t)(ch + 6), face);
    gui_text_small((uint32_t)(x + 10), (uint32_t)(y + 3),
                   label, fg, (int32_t)face);
    *out_w = bw;
}

/* 現在値の横棒 (背景 + 使用分)。 */
static void draw_bar(int row, uint32_t percent) {
    int ch = cell_h();
    int x = 8;
    int y = 8 + row * ch + 2;
    int w = (int)g_theme.surf_w - 16;
    int h = ch - 4;
    if (w < 40 || h < 4) {
        return;
    }
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)w,
             (uint32_t)h, col_title());
    int fw = (int)((uint32_t)w * percent / 100u);
    if (fw > 0) {
        gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)fw,
                 (uint32_t)h, col_acc());
    }
}

/* 履歴の棒グラフ。rows 行分の高さに、古い順に
 * 左から並べる。 */
static void draw_hist(int row, int rows,
                      const uint8_t *hist) {
    int ch = cell_h();
    int x0 = 8;
    int y1 = 8 + (row + rows) * ch - 2; /* 下端 */
    int gh = rows * ch - 4;
    int w = (int)g_theme.surf_w - 16;
    if (w < 60 || gh < 8) {
        return;
    }
    /* 枠の下地。 */
    gui_fill((uint32_t)x0, (uint32_t)(y1 - gh),
             (uint32_t)w, (uint32_t)gh, col_title());
    int bw = w / PM_HIST;
    if (bw < 1) {
        bw = 1;
    }
    for (int i = 0; i < hist_n; i++) {
        int idx = (hist_head - hist_n + i + PM_HIST) %
                  PM_HIST;
        uint32_t p = hist[idx];
        int bh = (int)((uint32_t)gh * p / 100u);
        if (bh < 1) {
            bh = 1;
        }
        int x = x0 + i * bw;
        gui_fill((uint32_t)x, (uint32_t)(y1 - bh),
                 (uint32_t)(bw > 1 ? bw - 1 : 1),
                 (uint32_t)bh, col_acc());
    }
}

static void draw(int sample) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため全面を塗り直す
     * (第 13 バッチの教訓)。 */
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_PERFMON_GET_VIEW;
    if (gui_perfmon(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    uint32_t mem_pct = pct(vio.mem_used, vio.mem_total);
    uint32_t heap_pct = pct(vio.heap_used, vio.heap_total);
    if (sample) {
        hist_mem[hist_head] = (uint8_t)mem_pct;
        hist_heap[hist_head] = (uint8_t)heap_pct;
        hist_head = (hist_head + 1) % PM_HIST;
        if (hist_n < PM_HIST) {
            hist_n++;
        }
    }
    char status[128];
    {
        size_t i = 0;
        while (vio.status[i] != '\0' &&
               i + 1 < sizeof(status)) {
            status[i] = vio.status[i];
            i++;
        }
        status[i] = '\0';
    }

    line(0, L("Performance Monitor",
              "パフォーマンスモニター"),
         acc, bg);

    /* 稼働時間・コア数・セッション数 (実測)。 */
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Uptime: ", "稼働: "));
        append_u64(buf, sizeof(buf), vio.uptime_sec / 3600u);
        append(buf, sizeof(buf), "h ");
        append_u64(buf, sizeof(buf),
                   (vio.uptime_sec / 60u) % 60u);
        append(buf, sizeof(buf), "m ");
        append_u64(buf, sizeof(buf), vio.uptime_sec % 60u);
        append(buf, sizeof(buf), "s    ");
        append(buf, sizeof(buf), L("Cores: ", "コア: "));
        append_u64(buf, sizeof(buf), vio.cpu_count);
        append(buf, sizeof(buf), "    ");
        append(buf, sizeof(buf),
               L("Sessions: ", "セッション: "));
        append_u64(buf, sizeof(buf), vio.session_count);
        line(1, buf, fg, bg);
    }

    /* 物理メモリ。 */
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Memory: ", "メモリ: "));
        append_mb(buf, sizeof(buf), vio.mem_used);
        append(buf, sizeof(buf), " / ");
        append_mb(buf, sizeof(buf), vio.mem_total);
        append(buf, sizeof(buf), "  (");
        append_u64(buf, sizeof(buf), mem_pct);
        append(buf, sizeof(buf), "%, ");
        append(buf, sizeof(buf), L("free ", "空き "));
        append_mb(buf, sizeof(buf), vio.mem_free);
        append(buf, sizeof(buf), ")");
        line(2, buf, fg, bg);
    }
    draw_bar(3, mem_pct);
    draw_hist(4, 5, hist_mem);

    /* カーネルヒープ。 */
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Kernel heap: ", "カーネルヒープ: "));
        append_mb(buf, sizeof(buf), vio.heap_used);
        append(buf, sizeof(buf), " / ");
        append_mb(buf, sizeof(buf), vio.heap_total);
        append(buf, sizeof(buf), "  (");
        append_u64(buf, sizeof(buf), heap_pct);
        append(buf, sizeof(buf), "%, ");
        append(buf, sizeof(buf), L("free ", "空き "));
        append_mb(buf, sizeof(buf), vio.heap_free);
        append(buf, sizeof(buf), ")");
        line(9, buf, fg, bg);
    }
    draw_bar(10, heap_pct);
    draw_hist(11, 4, hist_heap);

    /* ゲスト表面メモリとティック速度。 */
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Guest surfaces: ", "ゲスト表面: "));
        append_mb(buf, sizeof(buf), vio.surf_bytes);
        append(buf, sizeof(buf), "    ");
        append(buf, sizeof(buf),
               L("Timer: ", "タイマ: "));
        append_u64(buf, sizeof(buf), vio.tick_rate);
        append(buf, sizeof(buf), " tick/s");
        line(15, buf, fg, bg);
    }

    /* 状態行。 */
    line(16, status, dim, bg);

    /* ボタン: 再読み込み・戻る。 */
    {
        int by = 8 + 17 * ch;
        btn_y = by;
        int bx = 8;
        const char *rf = L("Refresh", "再読み込み");
        refresh_x = bx;
        draw_button(bx, by, rf, col_title(), fg, &refresh_w);
        bx += refresh_w + 10;
        const char *bk = L("Back", "戻る");
        back_x = bx;
        draw_button(bx, by, bk, col_title(), fg, &back_w);
    }
    line(19,
         L("Updates every second, R = refresh, "
           "Esc = exit",
           "1 秒ごとに更新、R = 再読み込み、"
           "Esc = 閉じる"),
         dim, bg);
}

static void handle_click(int x, int y) {
    int ch = cell_h();
    if (y >= btn_y && y < btn_y + ch + 6) {
        if (x >= back_x && x < back_x + back_w) {
            gui_exit(0);
        }
        /* 再読み込みは再描画で取り直す。 */
    }
}

void app_main(void) {
    gui_log("perfmon: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが
             * 封じ込めて端末へ戻ることを確認する。 */
            gui_log("perfmon: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("perfmon: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            /* R は再読み込み (シェル側のキー処理では
             * 扱わない)。 */
            if (ev.code != 'r' && ev.code != 'R') {
                send_key(ev.code);
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            handle_click((int)ev.x, (int)ev.y);
        }
        /* 履歴に積むのは 1 秒ごとの TICK と初回だけ。
         * キーやクリックの再描画では積まない。 */
        draw(ev.type == GUI_EV_TICK ||
             ev.type == GUI_EV_INIT);
    }
}
