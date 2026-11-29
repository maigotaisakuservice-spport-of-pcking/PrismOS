/* PrismOS — カメラアプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_camera とキー/
 * クリック処理) と同じプレビュー・撮影・形式切替を、
 * 自分のアドレス空間で動くゲストとして実装し直した
 * もの。カメラデバイスとフレームバッファと配信状態と
 * 状態欄はシェル側にあり、GUI_CAMERA で操作と取得と
 * フレーム描画の指示だけをする (フレームのポーリング
 * もシェル側が続け、新しいフレームが届くと再描画
 * イベントが来る)。MJPEG 形式は内蔵版と同じく未対応と
 * 表示する。カメラが無い環境では内蔵版と同じ
 * 「見つかりません」画面になる。
 */
#include "guilib.h"

static int btn_x[3];
static int btn_w[3];
static int btn_y;

static void cam_op(gui_camera_io *a, uint32_t op) {
    g_memset(a, 0, sizeof(*a));
    a->op = op;
    gui_camera(a);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    uint32_t dim = th->dim;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = (int)((th->surf_h - 16) / (uint32_t)cell_h);
    gui_camera_io st;
    cam_op(&st, GUI_CAMERA_GET_STATE);
    gui_clear(bg);
    gui_text_small((uint32_t)x0, (uint32_t)y0,
                   L("Camera", "カメラ"), acc, (int32_t)bg);
    if (!st.present) {
        gui_text_small((uint32_t)x0, (uint32_t)(y0 + 3 * cell_h),
                       L("No camera found.", "カメラが見つかりません"),
                       fg, (int32_t)bg);
        gui_text_small(
            (uint32_t)x0, (uint32_t)(y0 + 5 * cell_h),
            L("Connect a USB camera. The preview and capture "
              "work when a camera is present.",
              "USBカメラを接続してください。カメラがあれば"
              "プレビューと撮影ができます"),
            dim, (int32_t)bg);
        return;
    }
    /* 形式表示 (YUY2 / MJPEG と寸法)。 */
    {
        char line[80];
        size_t p = 0;
        const char *t = st.fmt_mjpeg ? "MJPEG " : "YUY2 ";
        while (*t != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *t++;
        }
        char *ep = g_append_u32(line + p, st.fmt_w);
        p = (size_t)(ep - line);
        if (p + 1 < sizeof(line)) {
            line[p++] = 'x';
        }
        ep = g_append_u32(line + p, st.fmt_h);
        p = (size_t)(ep - line);
        line[p] = '\0';
        gui_text_small((uint32_t)x0, (uint32_t)(y0 + 2 * cell_h),
                       line, fg, (int32_t)bg);
    }
    /* プレビュー枠。 */
    int px = x0;
    int py = y0 + 4 * cell_h;
    int pw = (int)th->surf_w - 32;
    int ph = 300;
    if (pw > 560) {
        pw = 560;
    }
    gui_fill((uint32_t)px, (uint32_t)py, (uint32_t)pw,
             (uint32_t)ph, 0x000000);
    gui_fill((uint32_t)px, (uint32_t)py, (uint32_t)pw, 1, dim);
    gui_fill((uint32_t)px, (uint32_t)(py + ph - 1), (uint32_t)pw,
             1, dim);
    gui_fill((uint32_t)px, (uint32_t)py, 1, (uint32_t)ph, dim);
    gui_fill((uint32_t)(px + pw - 1), (uint32_t)py, 1,
             (uint32_t)ph, dim);
    int drawn = 0;
    if (st.have_frame && !st.fmt_mjpeg && pw > 2 && ph > 2) {
        gui_camera_io fr;
        g_memset(&fr, 0, sizeof(fr));
        fr.op = GUI_CAMERA_DRAW_FRAME;
        fr.dx = px + 1;
        fr.dy = py + 1;
        fr.dw = (uint32_t)(pw - 2);
        fr.dh = (uint32_t)(ph - 2);
        gui_camera(&fr);
        drawn = fr.frame_drawn != 0;
    }
    if (!drawn) {
        gui_text_small(
            (uint32_t)(px + 16), (uint32_t)(py + 16),
            st.streaming ? L("Waiting for frames...",
                             "フレーム待ち...")
                         : L("Press Start to preview.",
                             "「開始」でプレビューします"),
            dim, 0x000000);
    }
    if (st.status[0] != '\0') {
        gui_text_small((uint32_t)x0,
                       (uint32_t)(py + ph + cell_h), st.status,
                       acc, (int32_t)bg);
    }
    /* ボタン: 開始/停止、撮影、形式切替。 */
    btn_y = y0 + (rows - 3) * cell_h;
    {
        const char *labels[3];
        labels[0] = st.streaming ? L("Stop", "停止")
                                 : L("Start", "開始");
        labels[1] = L("Capture", "撮影");
        labels[2] = L("Format", "形式切替");
        int bx = x0;
        for (int i = 0; i < 3; i++) {
            int w = (int)gui_text_aa_w(labels[i], th->aa_body_px) +
                    28;
            btn_x[i] = bx;
            btn_w[i] = w;
            uint32_t face = i == 1 ? acc : th->title_bg;
            if (i != 1 && gui_hover(bx, btn_y, w, cell_h + 10)) {
                face = th->hover;
            }
            gui_fill((uint32_t)bx, (uint32_t)btn_y, (uint32_t)w,
                     (uint32_t)(cell_h + 10), face);
            gui_text_small((uint32_t)(bx + 14),
                           (uint32_t)(btn_y + 5), labels[i],
                           i == 1 ? 0xFFFFFF : fg, (int32_t)face);
            bx += w + 10;
        }
    }
    gui_text_small(
        (uint32_t)x0, (uint32_t)(y0 + (rows - 1) * cell_h),
        L("Enter = start/stop  C = capture  Left/Right = format",
          "Enter = 開始/停止  C = 撮影  ←→ = 形式"),
        dim, (int32_t)bg);
}

static void on_key(int c) {
    if (c == '\n' || c == '\r') {
        gui_camera_io st;
        cam_op(&st, GUI_CAMERA_GET_STATE);
        gui_camera_io a;
        cam_op(&a, st.streaming ? GUI_CAMERA_STOP
                                : GUI_CAMERA_START);
    } else if (c == 'c' || c == 'C') {
        gui_camera_io a;
        cam_op(&a, GUI_CAMERA_CAPTURE);
    } else if (c == KEY_LEFT || c == KEY_RIGHT) {
        gui_camera_io a;
        g_memset(&a, 0, sizeof(a));
        a.op = GUI_CAMERA_SET_FORMAT;
        a.delta = c == KEY_RIGHT ? 1 : -1;
        gui_camera(&a);
    }
}

static void on_click(int x, int y) {
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    int rows = (int)((g_theme.surf_h - 16) / (uint32_t)cell_h);
    int by = 8 + (rows - 3) * cell_h;
    if (y >= by && y < by + cell_h + 10) {
        for (int i = 0; i < 3; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i == 0) {
                    on_key('\n');
                } else if (i == 1) {
                    gui_camera_io a;
                    cam_op(&a, GUI_CAMERA_CAPTURE);
                } else {
                    gui_camera_io a;
                    g_memset(&a, 0, sizeof(a));
                    a.op = GUI_CAMERA_SET_FORMAT;
                    a.delta = 1;
                    gui_camera(&a);
                }
                return;
            }
        }
    }
}

void app_main(void) {
    gui_log("camera: isolated app started");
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
