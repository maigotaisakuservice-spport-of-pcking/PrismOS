/* PrismOS — デバイスマネージャー (分離版)
 *
 * 検出デバイスの実一覧と状態 (動作中 / 見つからない /
 * ドライバなし) を表示するアプリ。110 本プログラムの
 * 第 5 弾で、最初から分離ゲストとして作る。ディスク
 * 管理 (第 4 弾) と同じ委譲型 (遠隔描画) とした
 * (GUI_DEVMGR = 55):
 *
 * - デバイス列挙 (CPU・メモリ・表示・ストレージ・
 *   ネットワーク・音声・入力・USB・カメラ・PCI 機能
 *   など) と状態判定はすべてシェル側に残る。ゲストは
 *   GET_VIEW / GET_DEV のスナップショットで表示し、
 *   キーとクリックをシェル側へ渡すだけ。
 * - 表示するのは実データのみ。対応していない機器は
 *   「ドライバなし」、見つからない機器はその旨を
 *   正直に表示する。
 * - 読み取り専用の一覧のため一般ユーザーも開ける。
 *   デバイスの有効化/無効化やドライバ操作は行わない
 *   (安全に実行できる既存の仕組みが無いため)。
 *
 * セッション開始に失敗すれば内蔵版は無く、開けない
 * 旨の代替表示になる。ゲストが異常終了したら
 * シェルが端末へ戻す。
 */
#include "guilib.h"

/* 一覧の表示行数 (シェル側 DEVMGR_PAGE と一致)。 */
#define DV_PAGE 14

static gui_devmgr_io vio;

/* 描画時に記録する形状 (内容相対)。 */
static int row_y[DV_PAGE];
static int row_idx[DV_PAGE];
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

/* ディスク管理版の line と同じ (内容原点は余白
 * (8, 8))。 */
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

static void append_u32(char *dst, size_t cap, uint32_t v) {
    char rev[12];
    int n = 0;
    if (v == 0) {
        append(dst, cap, "0");
        return;
    }
    while (v > 0 && n < (int)sizeof(rev)) {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    char tmp[12];
    int p = 0;
    while (n > 0) {
        tmp[p++] = rev[--n];
    }
    tmp[p] = '\0';
    append(dst, cap, tmp);
}

/* キーをシェル側へ渡す。終了を促されたら終わる。 */
static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DEVMGR_KEY;
    vio.code = code;
    if (gui_devmgr(&vio) == 0 && vio.exit_req) {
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

static const char *state_label(uint32_t state) {
    if (state == GUI_DEVMGR_ST_WORKING) {
        return L("Working", "動作中");
    }
    if (state == GUI_DEVMGR_ST_NOTFOUND) {
        return L("Not found", "見つからない");
    }
    return L("No driver", "ドライバなし");
}

static void draw(void) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため全面を塗り直す
     * (第 13 バッチの教訓)。 */
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DEVMGR_GET_VIEW;
    if (gui_devmgr(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    uint32_t dev_count = vio.dev_count;
    int sel = vio.sel;
    int top = vio.top;
    uint32_t working = vio.working_count;
    uint32_t nodriver = vio.nodriver_count;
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

    line(0, L("Device Manager", "デバイスマネージャー"),
         acc, bg);

    /* サマリ (件数はシェル側の実列挙)。 */
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Devices: ", "デバイス: "));
        append_u32(buf, sizeof(buf), dev_count);
        append(buf, sizeof(buf), "    ");
        append(buf, sizeof(buf), L("Working: ", "動作中: "));
        append_u32(buf, sizeof(buf), working);
        append(buf, sizeof(buf), "    ");
        append(buf, sizeof(buf),
               L("No driver: ", "ドライバなし: "));
        append_u32(buf, sizeof(buf), nodriver);
        if (dev_count > 0) {
            append(buf, sizeof(buf), "    ");
            append_u32(buf, sizeof(buf), (uint32_t)(sel + 1));
            append(buf, sizeof(buf), " / ");
            append_u32(buf, sizeof(buf), dev_count);
        }
        line(1, buf, fg, bg);
    }

    for (int vi = 0; vi < DV_PAGE; vi++) {
        row_idx[vi] = -1;
    }
    /* 選択中デバイスの詳細 (控え)。 */
    char sel_name[96];
    char sel_detail[160];
    sel_name[0] = '\0';
    sel_detail[0] = '\0';
    for (int vi = 0; vi < DV_PAGE; vi++) {
        int idx = top + vi;
        if (idx < 0 || idx >= (int)dev_count) {
            break;
        }
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_DEVMGR_GET_DEV;
        vio.index = (uint32_t)idx;
        if (gui_devmgr(&vio) != 0) {
            break;
        }
        int r = 2 + vi;
        int y = 8 + r * ch;
        row_y[vi] = y;
        row_idx[vi] = idx;
        int is_sel = idx == sel;
        if (is_sel) {
            gui_fill(8 - 4, (uint32_t)(y - 2),
                     g_theme.surf_w - 24, (uint32_t)(ch + 4),
                     col_title());
        }
        uint32_t rowfg = is_sel ? acc : fg;
        int32_t rowbg = (int32_t)(is_sel ? col_title() : bg);
        char left[128];
        left[0] = '\0';
        append(left, sizeof(left), vio.category);
        append(left, sizeof(left), "  ");
        append(left, sizeof(left), vio.name);
        gui_text_small(8, (uint32_t)y, left, rowfg, rowbg);
        /* 右側: 状態。 */
        const char *st = state_label(vio.state);
        uint32_t stfg = vio.state == GUI_DEVMGR_ST_WORKING
                            ? dim
                            : acc;
        uint32_t rw = gui_text_aa_w(st, g_theme.aa_body_px);
        uint32_t rx = g_theme.surf_w - 8 - rw;
        gui_text_small(rx, (uint32_t)y, st, is_sel ? acc : stfg,
                       rowbg);
        if (is_sel) {
            append(sel_name, sizeof(sel_name), left);
            append(sel_name, sizeof(sel_name), "  (");
            append(sel_name, sizeof(sel_name), st);
            append(sel_name, sizeof(sel_name), ")");
            append(sel_detail, sizeof(sel_detail),
                   vio.detail);
        }
    }
    if (dev_count == 0) {
        line(2, L("No devices enumerated.",
                  "列挙されたデバイスがありません"),
             dim, bg);
    }

    /* 選択中デバイスの詳細。 */
    line(16, L("Selected device", "選択中のデバイス"),
         acc, bg);
    line(17, sel_name, fg, bg);
    line(18, sel_detail, dim, bg);

    /* 状態行。 */
    line(19, status, dim, bg);

    /* ボタン: 再読み込み・戻る。 */
    {
        int by = 8 + 20 * ch;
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
    line(22,
         L("Up/Down = select, PgUp/PgDn = page, "
           "R = refresh, Esc = exit",
           "上下 = 選択、PgUp/PgDn = ページ、"
           "R = 再読み込み、Esc = 閉じる"),
         dim, bg);
}

/* クリックの分類。行のクリックは選択へ移動する。
 * ボタンは再読み込み・戻る。座標は内容相対。 */
static void handle_click(int x, int y) {
    int ch = cell_h();
    if (y >= btn_y && y < btn_y + ch + 6) {
        if (x >= refresh_x && x < refresh_x + refresh_w) {
            return; /* 再描画で取り直す */
        }
        if (x >= back_x && x < back_x + back_w) {
            gui_exit(0);
            return;
        }
    }
    /* 現在の選択はシェル側が持つので、GET_VIEW で
     * 取り直してから差分だけキーを送る。 */
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_DEVMGR_GET_VIEW;
    if (gui_devmgr(&vio) != 0) {
        return;
    }
    int cur = vio.sel;
    for (int vi = 0; vi < DV_PAGE; vi++) {
        if (row_idx[vi] < 0) {
            continue;
        }
        if (y >= row_y[vi] - 2 && y < row_y[vi] + ch + 2) {
            int steps = row_idx[vi] - cur;
            uint32_t key = steps < 0 ? KEY_UP : KEY_DOWN;
            if (steps < 0) {
                steps = -steps;
            }
            for (int k = 0; k < steps; k++) {
                send_key(key);
            }
            return;
        }
    }
}

void app_main(void) {
    gui_log("devmgr: isolated app started");
    for (int i = 0; i < DV_PAGE; i++) {
        row_idx[i] = -1;
    }
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが
             * 封じ込めて端末へ戻ることを確認する。 */
            gui_log("devmgr: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("devmgr: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            /* R は再読み込み (シェル側のキー処理では
             * 扱わない)。 */
            if (ev.code == 'r' || ev.code == 'R') {
                /* 再描画で取り直す */
            } else {
                send_key(ev.code);
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            handle_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
