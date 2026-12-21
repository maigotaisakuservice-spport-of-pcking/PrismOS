/* PrismOS — Prism-V 管理アプリ (分離版)
 *
 * 110 本プログラムの第 10 弾。stage 1 の VM モニタ
 * コア (ソフトウェアエミュレーション) に対する最小の
 * 管理 UI で、最初から分離ゲストとして作る。委譲型
 * (GUI_PRISMV = 59):
 *
 * - VM 本体・ディスクイメージ・実行はすべてシェル側。
 *   ゲストは一覧とコンソール画面 (80x25 のテキスト行)
 *   を描画し、キーとクリックを渡すだけ。
 * - 一覧: 付属デモゲストと VFS の *.img イメージ。
 *   作成はデモイメージの複製で、作った VM はそのまま
 *   起動できる。起動・停止・リセット・状態表示つき。
 * - コンソール: 起動中の VM の画面を表示し、キーを
 *   ゲストへ転送する (Esc で一覧へ戻る)。
 * - 方式はエミュレーション。ハードウェア仮想化の
 *   有無はシェルが CPUID で実測した結果を表示する。
 */
#include "guilib.h"

#define PV_MAX_ROWS 6
#define PV_SCREEN_ROWS 25

static gui_prismv_io vio;
static int console_mode;
static int btn_x[6];
static int btn_w[6];
static int btn_y;
static int list_y;
static int row_h;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }
static int cell_h(void) { return (int)g_theme.cell_h; }

static void line(int row, const char *s, uint32_t fg,
                 uint32_t bg) {
    gui_text_small(8, (uint32_t)(8 + row * cell_h()), s, fg,
                   (int32_t)bg);
}

static void append(char *dst, size_t cap, const char *src) {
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

static void append_size(char *dst, size_t cap, uint64_t bytes) {
    if (bytes >= 1024u * 1024u) {
        append_u64(dst, cap, bytes / (1024u * 1024u));
        append(dst, cap, " MB");
    } else if (bytes >= 1024u) {
        append_u64(dst, cap, bytes / 1024u);
        append(dst, cap, " KB");
    } else {
        append_u64(dst, cap, bytes);
        append(dst, cap, " B");
    }
}

static void do_op(uint32_t op) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = op;
    gui_prismv(&vio);
}

static void set_console(int on) {
    console_mode = on;
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_PRISMV_CONSOLE;
    vio.code = on ? 1u : 0u;
    gui_prismv(&vio);
}

static void send_mgmt_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_PRISMV_KEY;
    vio.code = code;
    if (gui_prismv(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

static void draw_button(int idx, int x, int y,
                        const char *label, int primary) {
    int ch = cell_h();
    int bw = (int)gui_text_aa_w(label, g_theme.aa_body_px) + 20;
    uint32_t face = primary ? col_acc() : col_title();
    uint32_t fg = primary ? 0xFFFFFF : col_text();
    if (!primary && gui_hover(x, y, bw, ch + 6)) {
        face = col_hover();
    }
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)bw,
             (uint32_t)(ch + 6), face);
    gui_text_small((uint32_t)(x + 10), (uint32_t)(y + 3),
                   label, fg, (int32_t)face);
    btn_x[idx] = x;
    btn_w[idx] = bw;
}

static const char *state_name(uint32_t state, uint32_t blocked) {
    if (state == 1) {
        return blocked == 1
                   ? L("Running (waiting for key)",
                       "実行中 (キー待ち)")
                   : blocked == 2
                         ? L("Running (halted, waiting)",
                             "実行中 (停止命令で待機)")
                         : L("Running", "実行中");
    }
    if (state == 2) {
        return L("Halted", "停止 (HLT)");
    }
    if (state == 3) {
        return L("Fault", "フォルトで停止");
    }
    return L("Stopped", "停止中");
}

static void draw_console(int top_row) {
    int ch = cell_h();
    int y0 = 8 + top_row * ch;
    int w = (int)g_theme.surf_w - 16;
    int h = PV_SCREEN_ROWS * ch + 8;
    if (y0 + h > (int)g_theme.surf_h - 8) {
        h = (int)g_theme.surf_h - 8 - y0;
    }
    gui_fill(8, (uint32_t)y0, (uint32_t)w, (uint32_t)h,
             0x101418);
    for (int r = 0; r < PV_SCREEN_ROWS; r++) {
        int y = y0 + 4 + r * ch;
        if (y + ch > y0 + h) {
            break;
        }
        gui_prismv_io e;
        g_memset(&e, 0, sizeof(e));
        e.op = GUI_PRISMV_GET_SCREEN;
        e.index = (uint32_t)r;
        if (gui_prismv(&e) != 0) {
            continue;
        }
        e.screen[sizeof(e.screen) - 1] = '\0';
        if (e.screen[0] != '\0') {
            gui_text_small(14, (uint32_t)y, e.screen,
                           0xE8F0E8, 0x101418);
        }
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_PRISMV_GET_VIEW;
    if (gui_prismv(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    int count = (int)vio.count;
    int sel = vio.sel;
    int running = vio.running_index != 0xFFFFFFFFu;

    line(0, "Prism-V", acc, bg);
    {
        char buf[192];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Backend: software emulation. ",
                 "方式: ソフトウェアエミュレーション。"));
        append(buf, sizeof(buf),
               (vio.hw_vmx || vio.hw_svm)
                   ? L("Hardware virtualization: present "
                       "(not used yet).",
                       "ハードウェア仮想化: あり (未使用)")
                   : L("Hardware virtualization: not "
                       "available here.",
                       "ハードウェア仮想化: この環境では"
                       "使えません"));
        line(1, buf, dim, bg);
    }
    {
        char buf[192];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("State: ", "状態: "));
        append(buf, sizeof(buf),
               state_name(vio.vm_state, vio.blocked));
        append(buf, sizeof(buf),
               L("   Guest memory: ", "   ゲストメモリ: "));
        append_u64(buf, sizeof(buf), vio.mem_mb);
        append(buf, sizeof(buf), " MB");
        append(buf, sizeof(buf),
               L("   Instructions: ", "   実行命令数: "));
        append_u64(buf, sizeof(buf), vio.insns);
        line(2, buf, fg, bg);
    }

    if (console_mode && running) {
        draw_console(3);
        int help_row = 3 + PV_SCREEN_ROWS + 1;
        line(help_row,
             L("Console: keys go to the guest. "
               "Esc = back to list",
               "コンソール: キーはゲストへ送られます。"
               "Esc = 一覧へ戻る"),
             dim, bg);
        return;
    }
    if (console_mode) {
        set_console(0);
    }

    list_y = 8 + 3 * ch;
    row_h = ch + 4;
    for (int r = 0; r < PV_MAX_ROWS; r++) {
        int i = r;
        if (i >= count) {
            break;
        }
        gui_prismv_io e;
        g_memset(&e, 0, sizeof(e));
        e.op = GUI_PRISMV_GET_ENTRY;
        e.index = (uint32_t)i;
        if (gui_prismv(&e) != 0) {
            continue;
        }
        int y = list_y + r * row_h;
        uint32_t face = i == sel ? acc : bg;
        uint32_t rfg = i == sel ? 0xFFFFFF : fg;
        if (i == sel) {
            gui_fill(8, (uint32_t)y,
                     (uint32_t)((int)g_theme.surf_w - 16),
                     (uint32_t)row_h, face);
        }
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               (int)vio.running_index == i ? "> " : "  ");
        append(buf, sizeof(buf), e.name);
        append(buf, sizeof(buf), "   ");
        append_size(buf, sizeof(buf), e.disk_size);
        gui_text_small(14, (uint32_t)(y + 2), buf, rfg,
                       (int32_t)face);
    }

    int status_row = 3 + PV_MAX_ROWS + 1;
    {
        char status[128];
        size_t i = 0;
        while (vio.status[i] != '\0' &&
               i + 1 < sizeof(status)) {
            status[i] = vio.status[i];
            i++;
        }
        status[i] = '\0';
        line(status_row, status, dim, bg);
    }

    if (running) {
        draw_console(status_row + 1);
    }

    btn_y = (int)g_theme.surf_h - ch - 40;
    int bx = 8;
    const char *labels[6] = {
        L("Start", "起動"), L("Console", "コンソール"),
        L("Stop", "停止"), L("Reset", "リセット"),
        L("Create", "作成"), L("Back", "戻る")};
    for (int i = 0; i < 6; i++) {
        draw_button(i, bx, btn_y, labels[i],
                    i == 0 && !running);
        bx += btn_w[i] + 10;
    }
    line(status_row + 1 + (running ? PV_SCREEN_ROWS + 1 : 0),
         "",
         dim, bg);
}

static void on_key(uint32_t c) {
    if (console_mode) {
        if (c == 0x1B) {
            set_console(0);
            return;
        }
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_PRISMV_SEND_KEY;
        vio.code = c == '\n' ? '\r' : c;
        gui_prismv(&vio);
        return;
    }
    if (c == '\n' || c == '\r' || c == 's' || c == 'S') {
        do_op(GUI_PRISMV_START);
        set_console(1);
    } else if (c == 'x' || c == 'X') {
        do_op(GUI_PRISMV_STOP);
    } else if (c == 'r' || c == 'R') {
        do_op(GUI_PRISMV_RESET);
    } else if (c == 'c' || c == 'C') {
        do_op(GUI_PRISMV_CREATE);
    } else {
        send_mgmt_key(c);
    }
}

static void on_click(int x, int y) {
    if (console_mode) {
        return;
    }
    int ch = cell_h();
    if (y >= btn_y && y < btn_y + ch + 6) {
        for (int i = 0; i < 6; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i == 0) {
                    do_op(GUI_PRISMV_START);
                    set_console(1);
                } else if (i == 1) {
                    g_memset(&vio, 0, sizeof(vio));
                    vio.op = GUI_PRISMV_GET_VIEW;
                    if (gui_prismv(&vio) == 0 &&
                        vio.running_index != 0xFFFFFFFFu) {
                        set_console(1);
                    }
                } else if (i == 2) {
                    do_op(GUI_PRISMV_STOP);
                } else if (i == 3) {
                    do_op(GUI_PRISMV_RESET);
                } else if (i == 4) {
                    do_op(GUI_PRISMV_CREATE);
                } else {
                    gui_exit(0);
                }
                return;
            }
        }
        return;
    }
    if (y >= list_y && y < list_y + PV_MAX_ROWS * row_h &&
        x >= 8) {
        int target = (y - list_y) / row_h;
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_PRISMV_GET_VIEW;
        if (gui_prismv(&vio) != 0) {
            return;
        }
        int sel = vio.sel;
        int count = (int)vio.count;
        if (target < 0 || target >= count) {
            return;
        }
        while (sel < target) {
            send_mgmt_key(KEY_DOWN);
            sel++;
        }
        while (sel > target) {
            send_mgmt_key(KEY_UP);
            sel--;
        }
    }
}

void app_main(void) {
    gui_log("prismv: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("prismv: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("prismv: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key(ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
