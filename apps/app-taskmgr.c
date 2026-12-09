/* PrismOS — タスクマネージャー (分離版)
 *
 * 実行中の分離セッションの一覧と、機械全体の実測値を
 * 表示し、選択したセッションを終了するアプリ。110 本
 * プログラムの第 2 弾で、最初から分離ゲストとして作る。
 * ポリシーエディター (第 16 バッチ) と同じ委譲型
 * (遠隔描画) とした (GUI_TASKMGR = 52):
 *
 * - セッション台帳・実測値・終了の実行はすべてシェル側
 *   に残る。ゲストは GET_VIEW / GET_ENTRY のスナップ
 *   ショットで表示し、キーとクリックをシェル側へ渡す
 *   だけ。
 * - 表示する数値はすべて実測 (稼働時間はタイマ刻み、
 *   物理メモリは PMM のページ数、ヒープはバイト数、
 *   一覧はセッション台帳そのもの)。測る仕組みの無い
 *   指標 (CPU 使用率など) は出さない。
 * - 終了できるのは他のアプリのセッションだけ。自分
 *   自身の行では終了ボタンを出さず、シェル側でも拒否
 *   する (実行中のアドレス空間は壊せない)。
 * - 終了したアプリは、次に開くときに新しいセッション
 *   で起動し直す。
 *
 * セッション開始に失敗すれば内蔵版は無く、開けない旨の
 * 代替表示になる。ゲストが異常終了したらシェルが端末へ
 * 戻す。内蔵版との差は無い (内蔵版自体が存在しない)。
 */
#include "guilib.h"

/* 一覧の表示行数 (これを超える分は選択に合わせて
 * スクロールする)。 */
#define TM_VISIBLE 12

static gui_taskmgr_io vio;

/* 描画時に記録する形状 (内容相対)。 */
static int row_y[TM_VISIBLE];
static int row_idx[TM_VISIBLE];
static int end_x;
static int end_w;
static int end_y;
static int end_shown;
static int back_x;
static int back_w;

/* 現在の選択行が自分自身かどうか (直近の描画で判定)。 */
static int sel_is_self;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }

static int cell_h(void) { return (int)g_theme.cell_h; }

/* ポリシー版の line と同じ (内容原点は余白 (8, 8))。 */
static void line(int row, const char *s, uint32_t fg, uint32_t bg) {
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
    char tmp[16];
    tmp[0] = '\0';
    char *end = g_append_u32(tmp, v);
    *end = '\0';
    append(dst, cap, tmp);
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
    if (cap == 0) {
        return;
    }
    size_t p = g_strlen(dst);
    while (n > 0 && p + 1 < cap) {
        dst[p++] = rev[--n];
    }
    dst[p] = '\0';
}

/* バイト数を「123.4 MiB」の形へ書く (小数 1 桁まで、
 * 整数演算のみ)。 */
static void fmt_mib(char *dst, size_t cap, uint64_t bytes) {
    if (cap == 0) {
        return;
    }
    dst[0] = '\0';
    uint64_t tenths = (bytes * 10u + 524288u) / 1048576u;
    append_u64(dst, cap, tenths / 10u);
    append(dst, cap, ".");
    append_u32(dst, cap, (uint32_t)(tenths % 10u));
    append(dst, cap, " MiB");
}

/* キーをシェル側へ渡す。終了を促されたら終わる。 */
static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_TASKMGR_KEY;
    vio.code = code;
    if (gui_taskmgr(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

/* 選択中のセッションの終了をシェル側へ依頼する。 */
static void send_kill(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_TASKMGR_KILL;
    gui_taskmgr(&vio);
}

static void draw(void) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため全面を塗り直す
     * (第 13 バッチの教訓)。 */
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_TASKMGR_GET_VIEW;
    if (gui_taskmgr(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    uint32_t count = vio.count;
    int sel = vio.sel;
    char status[128];
    {
        size_t i = 0;
        while (vio.status[i] != '\0' && i + 1 < sizeof(status)) {
            status[i] = vio.status[i];
            i++;
        }
        status[i] = '\0';
    }

    line(0, L("Task Manager", "タスクマネージャー"), acc, bg);

    /* 実測サマリ (すべてシェル側の実測値)。 */
    {
        char buf[96];
        uint64_t sec = vio.uptime_sec;
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Uptime: ", "稼働時間: "));
        append_u64(buf, sizeof(buf), sec / 3600u);
        append(buf, sizeof(buf), L(" h ", " 時間 "));
        append_u64(buf, sizeof(buf), (sec % 3600u) / 60u);
        append(buf, sizeof(buf), L(" min ", " 分 "));
        append_u64(buf, sizeof(buf), sec % 60u);
        append(buf, sizeof(buf), L(" sec", " 秒"));
        line(1, buf, fg, bg);

        char used[32];
        char total[32];
        fmt_mib(used, sizeof(used), vio.mem_used);
        fmt_mib(total, sizeof(total), vio.mem_total);
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Physical memory: ", "物理メモリ: "));
        append(buf, sizeof(buf), used);
        append(buf, sizeof(buf), " / ");
        append(buf, sizeof(buf), total);
        line(2, buf, fg, bg);

        fmt_mib(used, sizeof(used), vio.heap_used);
        fmt_mib(total, sizeof(total), vio.heap_total);
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Kernel heap: ", "カーネルヒープ: "));
        append(buf, sizeof(buf), used);
        append(buf, sizeof(buf), " / ");
        append(buf, sizeof(buf), total);
        line(3, buf, fg, bg);
    }

    /* 一覧の見出し。 */
    {
        char buf[64];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Running apps (", "実行中のアプリ ("));
        append_u32(buf, sizeof(buf), count);
        append(buf, sizeof(buf), ")");
        line(5, buf, acc, bg);
    }

    /* 表示窓 (選択が見えるよう先頭を決める)。 */
    int top = 0;
    if ((int)count > TM_VISIBLE) {
        top = sel - TM_VISIBLE / 2;
        if (top < 0) {
            top = 0;
        }
        if (top > (int)count - TM_VISIBLE) {
            top = (int)count - TM_VISIBLE;
        }
    }
    int shown = 0;
    sel_is_self = 0;
    for (int vi = 0; vi < TM_VISIBLE; vi++) {
        row_idx[vi] = -1;
    }
    for (int vi = 0; vi < TM_VISIBLE; vi++) {
        int idx = top + vi;
        if (idx >= (int)count) {
            break;
        }
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_TASKMGR_GET_ENTRY;
        vio.index = (uint32_t)idx;
        if (gui_taskmgr(&vio) != 0) {
            break;
        }
        int r = 6 + vi;
        int y = 8 + r * ch;
        row_y[vi] = y;
        row_idx[vi] = idx;
        shown++;
        int is_sel = idx == sel;
        if (is_sel) {
            sel_is_self = vio.is_self ? 1 : 0;
            gui_fill(8 - 4, (uint32_t)(y - 2),
                     g_theme.surf_w - 24, (uint32_t)(ch + 4),
                     col_title());
        }
        uint32_t rowfg = is_sel ? acc : fg;
        int32_t rowbg = (int32_t)(is_sel ? col_title() : bg);
        gui_text_small(8, (uint32_t)y, vio.name, rowfg, rowbg);
        /* 右側: 状態とサーフェスの実測。 */
        char right[80];
        right[0] = '\0';
        append(right, sizeof(right),
               vio.is_self ? L("This app", "このアプリ")
                           : L("Suspended", "待機中"));
        append(right, sizeof(right), "  ");
        append_u32(right, sizeof(right), vio.surf_w);
        append(right, sizeof(right), "x");
        append_u32(right, sizeof(right), vio.surf_h);
        append(right, sizeof(right), "  ");
        {
            char mb[32];
            fmt_mib(mb, sizeof(mb), vio.surf_bytes);
            append(right, sizeof(right), mb);
        }
        uint32_t rw = gui_text_aa_w(right, g_theme.aa_body_px);
        uint32_t rx = g_theme.surf_w - 8 - rw;
        gui_text_small(rx, (uint32_t)y, right, rowfg, rowbg);
    }
    if (count == 0) {
        line(6, L("No sessions.", "セッションがありません"), dim, bg);
    }

    /* 状態行。 */
    line(6 + TM_VISIBLE + 1, status, dim, bg);

    /* ボタン: 終了 (自分自身の行では出さない) と戻る。 */
    {
        int brow = 6 + TM_VISIBLE + 3;
        int by = 8 + brow * ch;
        end_y = by;
        int bx = 8;
        end_shown = 0;
        if (count > 0 && !sel_is_self) {
            static const char *const en = "End task";
            static const char *const ja = "タスクの終了";
            const char *sv = LANG_JA ? ja : en;
            int bw = (int)gui_text_aa_w(sv, g_theme.aa_body_px) + 20;
            end_x = bx;
            end_w = bw;
            end_shown = 1;
            uint32_t face = col_acc();
            gui_fill((uint32_t)bx, (uint32_t)by, (uint32_t)bw,
                     (uint32_t)(ch + 6), face);
            gui_text_small((uint32_t)(bx + 10), (uint32_t)(by + 3),
                           sv, 0xFFFFFFu, (int32_t)face);
            bx += bw + 10;
        }
        static const char *const bk_en = "Back";
        static const char *const bk_ja = "戻る";
        const char *bk = LANG_JA ? bk_ja : bk_en;
        int bw = (int)gui_text_aa_w(bk, g_theme.aa_body_px) + 20;
        back_x = bx;
        back_w = bw;
        uint32_t face = col_title();
        if (gui_hover(bx, by, bw, ch + 6)) {
            face = col_hover();
        }
        gui_fill((uint32_t)bx, (uint32_t)by, (uint32_t)bw,
                 (uint32_t)(ch + 6), face);
        gui_text_small((uint32_t)(bx + 10), (uint32_t)(by + 3), bk,
                       fg, (int32_t)face);
    }
    line(6 + TM_VISIBLE + 5,
         L("Up/Down = select, K = end task, Esc = exit",
           "上下 = 選択、K = 終了、Esc = 閉じる"),
         dim, bg);
}

/* クリックの分類。行のクリックは選択へ移動する。
 * ボタンは終了・終了 (アプリ)。座標は内容相対。 */
static void handle_click(int x, int y) {
    int ch = cell_h();
    if (y >= end_y && y < end_y + ch + 6) {
        if (end_shown && x >= end_x && x < end_x + end_w) {
            send_kill();
            return;
        }
        if (x >= back_x && x < back_x + back_w) {
            gui_exit(0);
            return;
        }
    }
    /* 現在の選択はシェル側が持つので、GET_VIEW で
     * 取り直してから差分だけキーを送る。 */
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_TASKMGR_GET_VIEW;
    if (gui_taskmgr(&vio) != 0) {
        return;
    }
    int cur = vio.sel;
    for (int vi = 0; vi < TM_VISIBLE; vi++) {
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
    gui_log("taskmgr: isolated app started");
    for (int i = 0; i < TM_VISIBLE; i++) {
        row_idx[i] = -1;
    }
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが
             * 封じ込めて端末へ戻ることを確認する。 */
            gui_log("taskmgr: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("taskmgr: fault did NOT happen (unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            /* K は終了 (シェル側のキー処理では扱わない)。 */
            if (ev.code == 'k' || ev.code == 'K') {
                if (!sel_is_self) {
                    send_kill();
                }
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
