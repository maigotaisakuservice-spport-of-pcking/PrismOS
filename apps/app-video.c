/* PrismOS — 動画アプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_video とキー/
 * クリック処理) と同じ HUD・映像・シークバー・再生
 * ボタンを、自分のアドレス空間で動くゲストとして
 * 実装し直したもの。フレーム列とデコードバッファと
 * 再生位置・再生状態とフレーム進行 (4 fps の刻みと
 * フレーム音声) はシェル側にあり、GUI_VIDEO で操作と
 * 取得とフレーム描画の指示だけをする。フレームが
 * 進むたびシェルから再描画イベントが届く。BMP 列の
 * フレームは内蔵版と同じく画像描画 (GUI_DRAW_IMAGE)
 * で描く。
 */
#include "guilib.h"

static int seek_x;
static int seek_y;
static int seek_w;
static int btn_x[4];
static int btn_w[4];
static int btn_y;

/* 最後に描いたときの見える状態。TICK (1 秒周期) では、
 * 状態が変わっていなければ描き直さない (内蔵版も 1 秒
 * 周期では動画の内容を描き直さない。再生中のフレーム
 * 進行はシェルからの再描画イベントで届く)。 */
static int drawn_once;
static uint32_t drawn_frame;
static uint32_t drawn_playing;
static uint32_t drawn_volume;
static uint32_t drawn_count;

static void vid_op(gui_video_io *a, uint32_t op) {
    g_memset(a, 0, sizeof(*a));
    a->op = op;
    gui_video(a);
}

static void append_str(char *buf, size_t cap, size_t *p,
                       const char *s) {
    while (*s != '\0' && *p + 1 < cap) {
        buf[(*p)++] = *s++;
    }
    buf[*p] = '\0';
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
    gui_video_io st;
    vid_op(&st, GUI_VIDEO_GET_STATE);
    drawn_once = 1;
    drawn_frame = st.frame;
    drawn_playing = st.playing;
    drawn_volume = st.volume;
    drawn_count = st.frame_count;
    gui_clear(bg);
    if (st.frame_count == 0) {
        /* 空状態は中央に置く (内蔵版と同じ)。 */
        const char *t1 = L("Video - no frames yet",
                           "動画 - フレームがまだありません");
        const char *t2 =
            L("Add vid-01.pv1, vid-02.pv1, ... files to play.",
              "vid-01.pv1、vid-02.pv1、... のファイルを"
              "追加すると再生できます");
        int cx = (int)th->surf_w / 2;
        int ty = y0 + 6 * cell_h;
        uint32_t w1 = gui_text_aa_w(t1, th->aa_body_px);
        gui_text_small((uint32_t)(cx - (int)w1 / 2),
                       (uint32_t)ty, t1, acc, (int32_t)bg);
        uint32_t w2 = gui_text_aa_w(t2, th->aa_body_px);
        gui_text_small((uint32_t)(cx - (int)w2 / 2),
                       (uint32_t)(ty + 2 * cell_h), t2, dim,
                       (int32_t)bg);
        return;
    }
    /* HUD: Video - frame N / M - playing (PV1) */
    {
        char hud[64];
        size_t p = 0;
        append_str(hud, sizeof(hud), &p,
                   L("Video - frame ", "動画 - フレーム "));
        char *ep = g_append_u32(hud + p, st.frame + 1);
        p = (size_t)(ep - hud);
        append_str(hud, sizeof(hud), &p, " / ");
        ep = g_append_u32(hud + p, st.frame_count);
        p = (size_t)(ep - hud);
        append_str(hud, sizeof(hud), &p,
                   st.playing ? L(" - playing", " - 再生中")
                              : L(" - paused", " - 一時停止"));
        if (st.is_pv1) {
            append_str(hud, sizeof(hud), &p, " (PV1)");
        }
        if (st.clip[0] != '\0') {
            append_str(hud, sizeof(hud), &p, " [");
            append_str(hud, sizeof(hud), &p, st.clip);
            append_str(hud, sizeof(hud), &p, "]");
        }
        hud[p] = '\0';
        gui_text_small((uint32_t)x0, (uint32_t)y0, hud, acc,
                       (int32_t)bg);
    }
    /* 映像はウィンドウに合わせて拡縮する (内蔵版と同じ)。 */
    int ih_max = (rows - 7) * cell_h;
    int iw = (int)th->surf_w - 32;
    int ih = ih_max;
    int ix = x0 + ((int)th->surf_w - 16 - iw) / 2;
    int iy = y0 + 2 * cell_h;
    if (st.is_pv1) {
        /* 先に読んでから大きさを決める。 */
        gui_video_io fr;
        g_memset(&fr, 0, sizeof(fr));
        fr.op = GUI_VIDEO_DRAW_FRAME; /* dw/dh = 0: 寸法だけ */
        gui_video(&fr);
        if (fr.img_w > 0 && fr.img_h > 0) {
            ih = (int)((uint32_t)iw * fr.img_h / fr.img_w);
            if (ih > ih_max) {
                ih = ih_max;
                iw = (int)((uint32_t)ih * fr.img_w / fr.img_h);
                ix = x0 + ((int)th->surf_w - 16 - iw) / 2;
            }
        } else {
            ih = 288;
        }
        if (fr.loaded) {
            gui_video_io dr;
            g_memset(&dr, 0, sizeof(dr));
            dr.op = GUI_VIDEO_DRAW_FRAME;
            dr.dx = ix;
            dr.dy = iy;
            dr.dw = (uint32_t)iw;
            dr.dh = (uint32_t)ih;
            gui_video(&dr);
        } else {
            gui_text_small(
                (uint32_t)ix, (uint32_t)iy,
                L("Cannot decode this frame.",
                  "このフレームをデコードできません"),
                fg, (int32_t)bg);
        }
    } else {
        gui_image im;
        g_memset(&im, 0, sizeof(im));
        g_strcpy(im.name, st.name);
        if (gui_draw_image(&im) != 0) {
            gui_text_small((uint32_t)ix, (uint32_t)iy,
                           L("Not a 24-bit BMP file.",
                             "24ビットBMPファイルではありません"),
                           fg, (int32_t)bg);
        } else {
            if (im.img_w > 0 && im.img_h > 0) {
                ih = (int)((uint32_t)iw * im.img_h / im.img_w);
                if (ih > ih_max) {
                    ih = ih_max;
                    iw = (int)((uint32_t)ih * im.img_w /
                               im.img_h);
                    ix = x0 + ((int)th->surf_w - 16 - iw) / 2;
                }
            }
            gui_image dr;
            g_memset(&dr, 0, sizeof(dr));
            g_strcpy(dr.name, st.name);
            dr.dx = ix;
            dr.dy = iy;
            dr.dw = (uint32_t)iw;
            dr.dh = (uint32_t)ih;
            dr.sw = im.img_w;
            dr.sh = im.img_h;
            gui_draw_image(&dr);
        }
    }
    /* プログレスバー (クリックでシーク)。 */
    int bw = iw;
    int bx = ix;
    int by = iy + ih + 16;
    seek_x = bx;
    seek_y = by;
    seek_w = bw;
    gui_fill((uint32_t)bx, (uint32_t)by, (uint32_t)bw, 8, dim);
    {
        uint32_t fill = (uint32_t)(((uint64_t)(st.frame + 1) *
                                    (uint32_t)bw) /
                                   st.frame_count);
        if (fill > 0) {
            gui_fill((uint32_t)bx, (uint32_t)by, fill, 8, acc);
        }
    }
    /* 再生ボタン列。 */
    {
        const char *labels[4];
        labels[0] = L("< Prev", "< 前");
        labels[1] = L("Play/Pause", "再生/停止");
        labels[2] = L("Next >", "次 >");
        labels[3] = L("Restart", "最初から");
        int bbx = bx;
        int bby = by + 16;
        btn_y = bby;
        for (int i = 0; i < 4; i++) {
            uint32_t bw3 = gui_text_aa_w(labels[i],
                                         th->aa_body_px) +
                           16;
            btn_x[i] = bbx;
            btn_w[i] = (int)bw3;
            uint32_t face =
                gui_hover(bbx, bby, (int)bw3, cell_h - 2)
                    ? th->hover
                    : th->title_bg;
            gui_fill((uint32_t)bbx, (uint32_t)bby, bw3,
                     (uint32_t)(cell_h - 2), face);
            gui_text_small((uint32_t)(bbx + 8),
                           (uint32_t)(bby - 1), labels[i], fg,
                           (int32_t)face);
            bbx += (int)bw3 + 8;
        }
    }
    /* フッター (音量つき)。 */
    {
        char foot[192];
        size_t fp = 0;
        append_str(foot, sizeof(foot), &fp,
                   L("Space = play/pause, Left/Right = seek, "
                     "n/p = frame, r = restart, +/- = volume, "
                     "Tab = clip",
                     "Space = 再生/停止、左右 = シーク、"
                     "n/p = フレーム、r = 最初から、+/- = 音量、"
                     "Tab = クリップ切替"));
        append_str(foot, sizeof(foot), &fp,
                   L(" (volume ", " (音量 "));
        char *ep = g_append_u32(foot + fp, st.volume);
        fp = (size_t)(ep - foot);
        append_str(foot, sizeof(foot), &fp, "%)");
        foot[fp] = '\0';
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (rows - 1) * cell_h), foot,
                       dim, (int32_t)bg);
    }
}

static void on_key(int c) {
    gui_video_io a;
    if (c == ' ') {
        vid_op(&a, GUI_VIDEO_PLAY_PAUSE);
    } else if (c == KEY_LEFT || c == 'p' || c == 'P') {
        g_memset(&a, 0, sizeof(a));
        a.op = GUI_VIDEO_SEEK_REL;
        a.delta = -1;
        gui_video(&a);
    } else if (c == KEY_RIGHT || c == 'n' || c == 'N') {
        g_memset(&a, 0, sizeof(a));
        a.op = GUI_VIDEO_SEEK_REL;
        a.delta = 1;
        gui_video(&a);
    } else if (c == '\t') {
        vid_op(&a, GUI_VIDEO_NEXT_CLIP);
    } else if (c == 'r' || c == 'R') {
        vid_op(&a, GUI_VIDEO_RESTART);
    } else if (c == '+' || c == '-') {
        g_memset(&a, 0, sizeof(a));
        a.op = GUI_VIDEO_VOLUME;
        a.delta = c == '+' ? 10 : -10;
        gui_video(&a);
    }
}

static void on_click(int x, int y) {
    gui_video_io st;
    vid_op(&st, GUI_VIDEO_GET_STATE);
    if (st.frame_count == 0) {
        return;
    }
    if (y >= seek_y && y < seek_y + 10 && x >= seek_x &&
        x < seek_x + seek_w) {
        int f = (int)(((int64_t)(x - seek_x) *
                       (int)st.frame_count) /
                      seek_w);
        if (f < 0) {
            f = 0;
        }
        if (f >= (int)st.frame_count) {
            f = (int)st.frame_count - 1;
        }
        gui_video_io a;
        g_memset(&a, 0, sizeof(a));
        a.op = GUI_VIDEO_SEEK_TO;
        a.frame = (uint32_t)f;
        gui_video(&a);
        return;
    }
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    if (y >= btn_y && y < btn_y + cell_h) {
        for (int i = 0; i < 4; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i == 0) {
                    on_key('p');
                } else if (i == 1) {
                    on_key(' ');
                } else if (i == 2) {
                    on_key('n');
                } else {
                    on_key('r');
                }
                return;
            }
        }
    }
}

void app_main(void) {
    gui_log("video: isolated app started");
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
        case GUI_EV_TICK: {
            /* 見える状態が変わっていなければ描き直さない。 */
            gui_video_io st;
            vid_op(&st, GUI_VIDEO_GET_STATE);
            if (drawn_once && st.frame == drawn_frame &&
                st.playing == drawn_playing &&
                st.volume == drawn_volume &&
                st.frame_count == drawn_count) {
                continue;
            }
            break;
        }
        default:
            break;
        }
        draw();
    }
}
