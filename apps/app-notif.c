/* PrismOS — 通知履歴アプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_notiflog とキー/クリック
 * 処理) と同じ一覧・スクロール・すべて消去を、自分の
 * アドレス空間で動くゲストとして実装し直したもの。履歴
 * そのものはシェルが保持する (アプリが前面でなくても
 * 通知は届くため) ので、ゲストは GUI_NOTIF で読み取りと
 * 消去だけをする。描画のたびに取り直すので、前面に
 * いる間に届いた通知も次の描画で現れる。
 */
#include "guilib.h"

static int scroll;
static int clear_x;
static int clear_w;
static int clear_shown;

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int full_rows = (int)((th->surf_h - 16) / (uint32_t)cell_h);
    gui_clear(bg);
    gui_text_small((uint32_t)x0, (uint32_t)y0,
                   L("Notifications", "通知履歴"), acc,
                   (int32_t)bg);
    gui_notif_io cnt;
    g_memset(&cnt, 0, sizeof(cnt));
    cnt.op = GUI_NOTIF_COUNT;
    gui_notif(&cnt);
    int total = (int)cnt.count;
    if (total == 0) {
        gui_text_small((uint32_t)x0, (uint32_t)(y0 + 2 * cell_h),
                       L("(no notifications yet)",
                         "(まだ通知はありません)"),
                       th->dim, (int32_t)bg);
    }
    int rows = full_rows - 4;
    if (rows < 1) {
        rows = 1;
    }
    if (scroll > total - 1) {
        scroll = total > 0 ? total - 1 : 0;
    }
    if (scroll < 0) {
        scroll = 0;
    }
    for (int i = 0; i < rows && scroll + i < total; i++) {
        gui_notif_io n;
        g_memset(&n, 0, sizeof(n));
        n.op = GUI_NOTIF_GET;
        n.index = (uint32_t)(scroll + i);
        if (gui_notif(&n) != 0) {
            continue;
        }
        uint32_t ry = (uint32_t)(y0 + (2 + i) * cell_h);
        /* 新着の印: アクセント色の四角に白い i。 */
        gui_fill((uint32_t)(x0 + 4), ry + 2, 14, 14, acc);
        gui_text_small((uint32_t)(x0 + 8), ry, "i", 0xFFFFFF,
                       (int32_t)acc);
        int tx = x0 + 26;
        if (n.time[0] != '\0') {
            gui_text_small((uint32_t)tx, ry, n.time, th->dim,
                           (int32_t)bg);
            tx += (int)gui_text_aa_w("00:00 ", th->aa_body_px);
        }
        gui_text_small((uint32_t)tx, ry, n.text, fg, (int32_t)bg);
    }
    clear_shown = 0;
    if (total > 0) {
        const char *cl = L("Clear all", "すべて消去");
        uint32_t cw = gui_text_aa_w(cl, th->aa_body_px) + 18;
        uint32_t cx = (uint32_t)(x0 + (int)th->surf_w - 16 -
                                 (int)cw);
        clear_x = (int)cx;
        clear_w = (int)cw;
        clear_shown = 1;
        uint32_t face =
            gui_hover((int)cx, y0, (int)cw, cell_h - 2)
                ? th->hover
                : th->title_bg;
        gui_fill(cx, (uint32_t)y0, cw, (uint32_t)(cell_h - 2),
                 face);
        gui_text_small(cx + 9, (uint32_t)(y0 - 1), cl, fg,
                       (int32_t)face);
    }
    gui_text_small((uint32_t)x0,
                   (uint32_t)(y0 + (full_rows - 1) * cell_h),
                   L("Up/Down = scroll  Esc = back",
                     "上下 = スクロール  Esc = 戻る"),
                   th->dim, (int32_t)bg);
}

static void on_key(int c) {
    if (c == KEY_UP) {
        if (scroll > 0) {
            scroll--;
        }
    } else if (c == KEY_DOWN) {
        scroll++;
    }
}

static void on_click(int x, int y) {
    if (!clear_shown) {
        return;
    }
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    if (y >= 8 && y < 8 + cell_h && x >= clear_x &&
        x < clear_x + clear_w) {
        gui_notif_io n;
        g_memset(&n, 0, sizeof(n));
        n.op = GUI_NOTIF_CLEAR;
        gui_notif(&n);
    }
}

void app_main(void) {
    gui_log("notif: isolated app started");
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
