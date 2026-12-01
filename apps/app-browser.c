/* PrismOS — ブラウザ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_browser 系とブラウザの
 * キー/クリック処理) と同じ表示と操作を、自分のアドレス
 * 空間で動くゲストとして実装し直したもの。取得
 * (HTTP/HTTPS・TLS・証明書ピニング・Cookie の送受信)、
 * HTML 解析・レイアウト・スクリプト実行、タブ/履歴/
 * ブックマーク/ダウンロード/データ消去の状態はすべて
 * シェル側が保持し (GUI_BROWSER = 48)、このゲストは
 * スナップショット (状態 + 表示行) を描き、キーと意味
 * 単位のクリックを渡すだけの委譲型 (遠隔描画)。本文の
 * クリックだけは座標を渡し、判定はシェル側が内蔵版の
 * 処理本体でそのまま実行する。Cookie の実値はゲストへ
 * 来ない。画像はシェル側が保持するデコード済み画素を
 * DRAW_IMAGE でサーフェスへ描く。
 *
 * 内蔵版との差 (正直な範囲): 検索一致箇所の強調は
 * ゲストの描画 API に半透明塗りが無いため不透明で
 * 描く。ページ背景色の塗布は内蔵版が画面右端まで
 * 塗るのに対し、ゲストは自分のサーフェス内に限る。
 * ゲストのログには "[app] " 接頭辞が付く。
 */
#include "guilib.h"

#define X0 8 /* text_x() の内容相対 */
#define Y0 8 /* text_y() の内容相対 */
#define rgb(v) ((uint32_t)(v))
#define UI_R_WIN 8 /* パネルの角丸 */
#define UI_R_CTL 4 /* ボタン/入力欄の角丸 */
#define BR_MAX_LINES_G 220
#define BR_MAX_SEGS_G 10

static int cell_h(void) { return (int)g_theme.cell_h; }
static int surf_w(void) { return (int)g_theme.surf_w; }
static int surf_h(void) { return (int)g_theme.surf_h; }
static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_window_bg(void) { return g_theme.window_bg; }
static uint32_t col_accent(void) { return g_theme.accent; }
static uint32_t col_title_bg(void) { return g_theme.title_bg; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_border(void) { return g_theme.border; }
static uint32_t col_hover(void) { return g_theme.hover; }
static uint32_t col_card(void) { return g_theme.card; }
static int aa_px_body(void) { return (int)g_theme.aa_body_px; }
static int text_rows(void) { return (surf_h() - 16) / cell_h(); }
static int br_tab_h(void) { return cell_h() + 8; }
static int br_tool_h(void) { return cell_h() + 6; }
static int br_tool_y(void) { return Y0 + br_tab_h() + 4; }
static int br_content_top(void) {
    return Y0 + br_tab_h() + 4 + br_tool_h() + 8;
}

/* スナップショット (状態の実体はシェル保持)。 */
static gui_browser_io st;
static uint8_t lines_buf[GUI_BROWSER_LINES_MAX];

typedef struct {
    char text[80];
    uint32_t color;
    int link;
    int img;
    int ctrl;
    int x;
    int w;
} gseg;

typedef struct {
    char text[240];
    uint32_t color;
    int heading;
    int h_px;
    int xoff;
    int ncols;
    int colx[7];
    int nsegs;
    gseg segs[BR_MAX_SEGS_G];
} gline;

static gline glines[BR_MAX_LINES_G];
static int gline_count; /* glines[0] が st.scroll 行に対応 */

/* 描画時に記録するクリック幾何 (内蔵版の静的変数と同役)。 */
static int g_tab_x[GUI_BROWSER_TABS];
static int g_tab_w[GUI_BROWSER_TABS];
static int g_tab_plus_x;
static int g_btn_x[7];
static int g_btn_w[7];
static int g_panel_list_y;
static int g_panel_row_h;
static int g_panel_rows;

static int px_body(void) {
    return st.zoom == 1 ? 16 : (st.zoom == 2 ? 20 : 25);
}
static int px_for_heading(int heading) {
    int b = px_body();
    if (heading == 3) {
        return b * 2;
    }
    if (heading == 2) {
        return b * 3 / 2;
    }
    if (heading == 1) {
        return b * 5 / 4;
    }
    return b;
}
static int step_for_px(int px) { return px * 5 / 4; }

/* UTF-8 の先行バイトからコードポイントのバイト数を得る。 */
static int utf8_len(const char *p) {
    unsigned char c = (unsigned char)p[0];
    if ((c & 0x80) == 0) {
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        return 3;
    }
    return 4;
}

/* 内蔵版 br_trunc_aa の鏡像 (実幅で切り詰める)。 */
static void trunc_aa(const char *s, char *out, size_t cap, int px,
                     int bold, uint32_t maxw) {
    size_t n = 0;
    out[0] = '\0';
    const char *p = s;
    while (*p != '\0') {
        int adv = utf8_len(p);
        if (n + (size_t)adv + 1 >= cap) {
            break;
        }
        for (int i = 0; i < adv; i++) {
            out[n + (size_t)i] = p[i];
        }
        n += (size_t)adv;
        out[n] = '\0';
        if (gui_text_aa_w_b(out, (uint32_t)px, bold) > maxw) {
            n -= (size_t)adv;
            out[n] = '\0';
            break;
        }
        p += adv;
    }
}

static void call_io(gui_browser_io *io) { gui_browser(io); }

static void fetch_state(void) {
    g_memset(&st, 0, sizeof(st));
    st.op = GUI_BROWSER_GET_STATE;
    call_io(&st);
    gline_count = 0;
    if (st.state != 1) {
        return;
    }
    static gui_browser_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_BROWSER_GET_LINES;
    io.index = (int32_t)st.scroll;
    io.buf = (uint64_t)(uintptr_t)lines_buf;
    io.cap = (uint32_t)sizeof(lines_buf);
    call_io(&io);
    /* 詰め込み形式をほぐす。 */
    const uint8_t *p = lines_buf;
    const uint8_t *end = lines_buf + io.len;
    int n = 0;
    while (p < end && n < BR_MAX_LINES_G) {
        gline *ln = &glines[n];
        uint32_t v;
#define RD(dst)                                                        \
        do {                                                           \
            g_memcpy(&v, p, 4);                                        \
            p += 4;                                                    \
            (dst) = (__typeof__(dst))v;                                \
        } while (0)
        RD(ln->h_px);
        RD(ln->xoff);
        RD(ln->heading);
        RD(ln->color);
        RD(ln->ncols);
        for (int ci = 0; ci < 7; ci++) {
            RD(ln->colx[ci]);
        }
        RD(ln->nsegs);
        size_t tl = g_strlen((const char *)p);
        if (tl > sizeof(ln->text) - 1) {
            tl = sizeof(ln->text) - 1;
        }
        g_memcpy(ln->text, p, tl);
        ln->text[tl] = '\0';
        p += g_strlen((const char *)p) + 1;
        if (ln->nsegs > BR_MAX_SEGS_G) {
            ln->nsegs = BR_MAX_SEGS_G;
        }
        for (int si = 0; si < ln->nsegs; si++) {
            gseg *s = &ln->segs[si];
            RD(s->color);
            RD(s->link);
            RD(s->img);
            RD(s->ctrl);
            RD(s->x);
            RD(s->w);
            size_t sl = g_strlen((const char *)p);
            if (sl > sizeof(s->text) - 1) {
                sl = sizeof(s->text) - 1;
            }
            g_memcpy(s->text, p, sl);
            s->text[sl] = '\0';
            p += g_strlen((const char *)p) + 1;
        }
#undef RD
        n++;
    }
    gline_count = n;
}

/* ---- 検索一致の強調 (内蔵版 br_draw_find_marks の鏡像。
 * 半透明の代わりに不透明で描く)。 ---- */
static int match_at(const char *t, const char *q) {
    while (*q != '\0') {
        char a = *t;
        char b = *q;
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
        t++;
        q++;
    }
    return 1;
}

static void draw_find_marks(gline *ln, int li, int x0, int y, int px,
                            int bold) {
    if (st.find_len == 0 || ln->ncols > 0) {
        return;
    }
    const char *t = ln->text;
    size_t tl = g_strlen(t);
    if (tl == 0) {
        return;
    }
    static int xat[241];
    int boff = 0;
    int x = 0;
    for (int si = 0; si < ln->nsegs; si++) {
        gseg *s = &ln->segs[si];
        if (s->img >= 0 || s->ctrl >= 0) {
            x += s->w;
            continue;
        }
        const char *p = s->text;
        while (*p != '\0') {
            if (boff > 240) {
                break;
            }
            xat[boff] = x;
            int clen = utf8_len(p);
            char tmp[5];
            for (int i = 0; i < clen; i++) {
                tmp[i] = p[i];
            }
            tmp[clen] = '\0';
            x += (int)gui_text_aa_w_b(tmp, (uint32_t)px, bold);
            p += clen;
            boff += clen;
        }
    }
    if (boff > 240) {
        boff = 240;
    }
    xat[boff] = x;
    int cur = (li == (int)st.find_last);
    for (size_t s0 = 0; s0 + (size_t)st.find_len <= tl; s0++) {
        if (match_at(t + s0, st.find_buf)) {
            int xs = x0 + ln->xoff + xat[s0];
            int xe = x0 + ln->xoff + xat[s0 + st.find_len];
            gui_fill((uint32_t)xs, (uint32_t)(y + 1),
                     (uint32_t)(xe - xs), (uint32_t)(ln->h_px - 2),
                     cur ? 0xFF9F1C : 0xFFD54F);
            s0 += (size_t)st.find_len - 1;
        }
    }
}

/* ---- 表示行 1 行 (内蔵版 br_draw_line の鏡像) ---- */
static void draw_line(gline *ln, int li, int x0, int y, uint32_t fg) {
    uint32_t acc = col_accent();
    if (ln->ncols > 0) {
        int px = px_body();
        int bx = x0 + ln->xoff;
        int total = ln->colx[ln->ncols - 1] +
                    ln->segs[ln->ncols - 1].w;
        gui_line(bx, y, bx + total, y, col_border());
        gui_line(bx, y + ln->h_px - 1, bx + total, y + ln->h_px - 1,
                 col_border());
        for (int i = 0; i < ln->ncols; i++) {
            int cx = bx + ln->colx[i];
            gseg *s = &ln->segs[i];
            gui_line(cx, y, cx, y + ln->h_px - 1, col_border());
            if (s->text[0] != '\0') {
                char tb[80];
                trunc_aa(s->text, tb, sizeof(tb), px, 0,
                         (uint32_t)(s->w - 12));
                uint32_t cc = s->link >= 0 ? acc : fg;
                if (s->link >= 0 && s->link == (int)st.focus) {
                    gui_fill((uint32_t)cx + 1, (uint32_t)y + 1,
                             (uint32_t)s->w - 2,
                             (uint32_t)ln->h_px - 2, acc);
                    cc = rgb(0xFFFFFF);
                }
                gui_text_aa((uint32_t)cx + 8, (uint32_t)y + 3, tb,
                            cc, -1, (uint32_t)px);
            }
        }
        gui_line(bx + total, y, bx + total, y + ln->h_px - 1,
                 col_border());
        return;
    }
    int px = px_for_heading(ln->heading);
    int bold = ln->heading > 0;
    draw_find_marks(ln, li, x0, y, px, bold);
    int base_x = x0 + ln->xoff;
    for (int si = 0; si < ln->nsegs; si++) {
        gseg *s = &ln->segs[si];
        int sx = base_x + s->x;
        if (s->img >= 0) {
            if (s->img < GUI_BROWSER_IMAGES && st.img_ok[s->img]) {
                static gui_browser_io io;
                g_memset(&io, 0, sizeof(io));
                io.op = GUI_BROWSER_DRAW_IMAGE;
                io.index = s->img;
                io.x = sx;
                io.y = y;
                call_io(&io);
            }
            continue;
        }
        if (s->ctrl >= 0) {
            static gui_browser_io io;
            g_memset(&io, 0, sizeof(io));
            io.op = GUI_BROWSER_GET_CTRL;
            io.index = s->ctrl;
            call_io(&io);
            int bpx = px_body();
            int ch = step_for_px(bpx) - 4;
            if (io.ctrl_button) {
                gui_fill_round((uint32_t)sx, (uint32_t)y + 2,
                               (uint32_t)s->w, (uint32_t)ch, UI_R_CTL,
                               col_title_bg());
                gui_stroke_round((uint32_t)sx, (uint32_t)y + 2,
                                 (uint32_t)s->w, (uint32_t)ch,
                                 UI_R_CTL, col_border());
                gui_text_aa((uint32_t)sx + 12, (uint32_t)y + 2,
                            io.ctrl_label, fg, -1, (uint32_t)bpx);
            } else {
                gui_fill_round((uint32_t)sx, (uint32_t)y + 2,
                               (uint32_t)s->w, (uint32_t)ch, UI_R_CTL,
                               col_card());
                gui_stroke_round(
                    (uint32_t)sx, (uint32_t)y + 2, (uint32_t)s->w,
                    (uint32_t)ch, UI_R_CTL,
                    s->ctrl == (int)st.ctrl_focus ? acc
                                                  : col_border());
                const char *vs = io.ctrl_value;
                while (*vs != '\0' &&
                       gui_text_aa_w(vs, (uint32_t)bpx) >
                           (uint32_t)(s->w - 20)) {
                    vs += utf8_len(vs);
                }
                char vb[100];
                size_t vp = 0;
                while (vs[vp] != '\0' && vp + 1 < sizeof(vb)) {
                    vb[vp] = vs[vp];
                    vp++;
                }
                vb[vp] = '\0';
                if (s->ctrl == (int)st.ctrl_focus) {
                    size_t l2 = g_strlen(vb);
                    if (l2 + 2 < sizeof(vb)) {
                        vb[l2] = '_';
                        vb[l2 + 1] = '\0';
                    }
                }
                gui_text_aa((uint32_t)sx + 8, (uint32_t)y + 2, vb,
                            fg, -1, (uint32_t)bpx);
            }
            continue;
        }
        if (s->text[0] == '\0') {
            continue;
        }
        uint32_t cc = s->color != 0 ? s->color : fg;
        int focused = s->link >= 0 && s->link == (int)st.focus;
        if (focused) {
            gui_fill((uint32_t)sx, (uint32_t)y, (uint32_t)s->w,
                     (uint32_t)ln->h_px, acc);
            cc = rgb(0xFFFFFF);
        }
        gui_text_aa_b((uint32_t)sx, (uint32_t)y, s->text, cc, -1,
                      (uint32_t)px, bold);
        if (s->link >= 0 && !focused) {
            int hover = gui_hover(sx, y, s->w, ln->h_px);
            gui_fill((uint32_t)sx,
                     (uint32_t)(y + ln->h_px - (hover ? 4 : 3)),
                     (uint32_t)s->w, hover ? 2 : 1,
                     hover ? acc : cc);
        }
    }
}

/* ---- パネル (内蔵版 br_draw_panel の鏡像) ---- */
static void draw_panel(void) {
    if (!st.panel) {
        g_panel_rows = 0;
        return;
    }
    uint32_t pw = (uint32_t)surf_w() - 16;
    if (pw > 640) {
        pw = 640;
    }
    uint32_t px0 = X0;
    uint32_t py0 = (uint32_t)br_content_top() + 6;
    uint32_t rh = (uint32_t)cell_h() + 8;
    if (st.panel == 3) {
        static const char *const scope_en[3] = {
            "History", "Cookies", "Temporary files"};
        static const char *const scope_ja[3] = {
            "履歴", "Cookie", "一時ファイル"};
        static const int scope_bit[3] = {1, 2, 4};
        uint32_t ph = (uint32_t)cell_h() + 10 + 4 * rh +
                      (uint32_t)cell_h() + 10;
        g_panel_list_y = (int)(py0 + (uint32_t)cell_h() + 8);
        g_panel_row_h = (int)rh;
        g_panel_rows = 4;
        gui_fill_round(px0, py0, pw, ph, UI_R_WIN, col_card());
        gui_stroke_round(px0, py0, pw, ph, UI_R_WIN, col_border());
        gui_text_small(px0 + 12, py0 + 5,
                       L("Clear browsing data", "閲覧データを消去"),
                       col_accent(), (int32_t)col_card());
        for (int r = 0; r < 4; r++) {
            uint32_t ry = py0 + (uint32_t)cell_h() + 8 +
                          (uint32_t)r * rh;
            int sel = (r == st.panel_sel);
            uint32_t rbg = col_card();
            if (sel) {
                gui_fill_round(px0 + 6, ry, pw - 12, rh - 3, UI_R_CTL,
                               col_accent());
                rbg = col_accent();
            } else if (gui_hover((int)px0 + 6, (int)ry, (int)pw - 12,
                                 (int)rh - 3)) {
                gui_fill_round(px0 + 6, ry, pw - 12, rh - 3, UI_R_CTL,
                               col_hover());
                rbg = col_hover();
            }
            char lbuf[64];
            size_t lp = 0;
            if (r < 3) {
                const char *box = (st.clear_mask &
                                   (uint32_t)scope_bit[r])
                                      ? "[x] "
                                      : "[ ] ";
                while (*box != '\0' && lp + 1 < sizeof(lbuf)) {
                    lbuf[lp++] = *box++;
                }
                const char *s = LANG_JA ? scope_ja[r] : scope_en[r];
                while (*s != '\0' && lp + 1 < sizeof(lbuf)) {
                    lbuf[lp++] = *s++;
                }
            } else {
                const char *s = L("Clear selected", "選んだ範囲を消去");
                while (*s != '\0' && lp + 1 < sizeof(lbuf)) {
                    lbuf[lp++] = *s++;
                }
            }
            lbuf[lp] = '\0';
            gui_text_small(px0 + 12, ry + 2, lbuf,
                           sel ? rgb(0xFFFFFF) : col_text(),
                           (int32_t)rbg);
        }
        gui_text_small(
            px0 + 12, py0 + (uint32_t)cell_h() + 8 + 4 * rh + 2,
            L("Space: select, Enter: run, Esc: cancel",
              "Space: 選択、Enter: 実行、Esc: キャンセル"),
            col_dim(), (int32_t)col_card());
        return;
    }
    int rows = st.panel_rows;
    uint32_t ph = (uint32_t)cell_h() + 10 +
                  (uint32_t)(rows > 0 ? rows : 1) * rh + 4;
    g_panel_list_y = (int)(py0 + (uint32_t)cell_h() + 8);
    g_panel_row_h = (int)rh;
    g_panel_rows = rows;
    gui_fill_round(px0, py0, pw, ph, UI_R_WIN, col_card());
    gui_stroke_round(px0, py0, pw, ph, UI_R_WIN, col_border());
    gui_text_small(px0 + 12, py0 + 5,
                   st.panel == 1 ? L("Bookmarks", "ブックマーク")
                                 : L("History", "履歴"),
                   col_accent(), (int32_t)col_card());
    if (st.count == 0) {
        gui_text_small(px0 + 12, py0 + (uint32_t)cell_h() + 8,
                       st.panel == 1
                           ? L("(no bookmarks)",
                               "(ブックマークはありません)")
                           : L("(no history)", "(履歴はありません)"),
                       col_dim(), (int32_t)col_card());
        return;
    }
    int px = aa_px_body();
    for (int r = 0; r < rows; r++) {
        int idx = st.panel_top + r;
        uint32_t ry = py0 + (uint32_t)cell_h() + 8 + (uint32_t)r * rh;
        int sel = (idx == st.panel_sel);
        uint32_t rbg = col_card();
        if (sel) {
            gui_fill_round(px0 + 6, ry, pw - 12, rh - 3, UI_R_CTL,
                           col_accent());
            rbg = col_accent();
        } else if (gui_hover((int)px0 + 6, (int)ry, (int)pw - 12,
                             (int)rh - 3)) {
            gui_fill_round(px0 + 6, ry, pw - 12, rh - 3, UI_R_CTL,
                           col_hover());
            rbg = col_hover();
        }
        static gui_browser_io io;
        g_memset(&io, 0, sizeof(io));
        io.op = GUI_BROWSER_GET_PANEL_ROW;
        io.index = idx;
        call_io(&io);
        const char *t = io.row_title;
        const char *u = io.row_url;
        const char *main_s = (t[0] != '\0') ? t : u;
        uint32_t uw = 0;
        if (t[0] != '\0' && u[0] != '\0') {
            uw = gui_text_aa_w(u, (uint32_t)px);
            if (uw + 40 >= pw) {
                uw = 0;
            }
        }
        char mbuf[160];
        trunc_aa(main_s, mbuf, sizeof(mbuf), px, 0,
                 pw - 24 - (uw > 0 ? uw + 16 : 0));
        gui_text_aa(px0 + 12, ry + 2, mbuf,
                    sel ? rgb(0xFFFFFF) : col_text(), (int32_t)rbg,
                    (uint32_t)px);
        if (uw > 0) {
            gui_text_aa(px0 + pw - uw - 12, ry + 2, u,
                        sel ? rgb(0xFFFFFF) : col_dim(), (int32_t)rbg,
                        (uint32_t)px);
        }
    }
}

/* ---- 全体描画 (内蔵版 draw_browser の鏡像) ---- */
static void draw(void) {
    gui_theme_refresh();
    /* サーフェスはターン間で保持されるため、内蔵版が
     * 前提にするウィンドウ背景の塗り直しを毎回行う。 */
    gui_clear(col_window_bg());
    fetch_state();
    uint32_t fg = st.page_fg != 0 ? st.page_fg : col_text();
    uint32_t bg = st.page_bg != 0 ? st.page_bg : col_window_bg();
    uint32_t acc = col_accent();
    const int x0 = X0;
    const int y0 = Y0;
    /* タブバー */
    {
        int tpx = aa_px_body();
        int tx = x0;
        int ty = y0;
        int th = br_tab_h();
        uint32_t avail = (uint32_t)surf_w() - 16;
        uint32_t each = avail / (uint32_t)(st.tab_count + 1);
        if (each > 190) {
            each = 190;
        }
        if (each < 70) {
            each = 70;
        }
        for (int i = 0; i < (int)st.tab_count &&
                        i < GUI_BROWSER_TABS;
             i++) {
            const char *label = st.tab_titles[i][0] != '\0'
                                    ? st.tab_titles[i]
                                    : (st.tab_urls[i][0] != '\0'
                                           ? st.tab_urls[i]
                                           : L("New tab",
                                               "新しいタブ"));
            char lbuf[128];
            trunc_aa(label, lbuf, sizeof(lbuf), tpx, 0, each - 36);
            int active = (i == (int)st.tab_cur);
            uint32_t tbg = active ? col_card() : col_title_bg();
            if (!active && gui_hover(tx, ty, (int)each - 4, th)) {
                tbg = col_hover();
            }
            g_tab_x[i] = tx;
            g_tab_w[i] = (int)each;
            gui_fill_round((uint32_t)tx, (uint32_t)ty, each - 4,
                           (uint32_t)th, UI_R_CTL, tbg);
            if (active) {
                gui_fill((uint32_t)tx + 6,
                         (uint32_t)(ty + th - 3), each - 16, 2, acc);
            }
            gui_text_aa((uint32_t)tx + 8,
                        (uint32_t)(ty + (br_tab_h() - cell_h()) / 2),
                        lbuf, active ? col_text() : col_dim(),
                        (int32_t)tbg, (uint32_t)tpx);
            gui_text_aa((uint32_t)(tx + (int)each - 4 - 14),
                        (uint32_t)(ty + (br_tab_h() - cell_h()) / 2),
                        "x", col_dim(), (int32_t)tbg, (uint32_t)tpx);
            tx += (int)each;
        }
        g_tab_plus_x = tx;
        {
            uint32_t pface = gui_hover(tx, ty, th, th) ? col_hover()
                                                       : col_title_bg();
            gui_fill_round((uint32_t)tx, (uint32_t)ty, (uint32_t)th,
                           (uint32_t)th, UI_R_CTL, pface);
            gui_text_aa((uint32_t)tx + 9,
                        (uint32_t)(ty + (br_tab_h() - cell_h()) / 2),
                        "+", col_text(), (int32_t)pface,
                        (uint32_t)tpx);
        }
    }
    /* ツールバー + アドレス欄 */
    {
        static const char *const blab_en[7] = {
            "Back", "Forward", "Reload",
            "Bookmark", "Bookmarks", "History", "Clear"};
        static const char *const blab_ja[7] = {
            "戻る", "進む", "更新",
            "ブックマーク", "ブックマーク一覧", "履歴", "消去"};
        int bx = x0;
        int by = br_tool_y();
        int bmk_on = (int)st.bmk_on;
        for (int i = 0; i < 7; i++) {
            const char *s = LANG_JA ? blab_ja[i] : blab_en[i];
            int en = (i == 0 && st.hist_pos > 0) ||
                     (i == 1 && st.hist_pos + 1 < st.hist_len) ||
                     i == 2 || i == 4 || i == 5 || i == 6 ||
                     (i == 3 && st.state == 1);
            uint32_t bw = gui_text_aa_w(s, (uint32_t)aa_px_body()) +
                          18;
            g_btn_x[i] = bx;
            g_btn_w[i] = (int)bw;
            uint32_t fill = en ? col_title_bg() : col_window_bg();
            if (i == 3 && bmk_on) {
                fill = acc;
            } else if (en && gui_hover(bx, by, (int)bw, br_tool_h())) {
                fill = col_hover();
            }
            gui_fill_round((uint32_t)bx, (uint32_t)by, bw,
                           (uint32_t)br_tool_h(), UI_R_CTL, fill);
            if (en) {
                gui_stroke_round((uint32_t)bx, (uint32_t)by, bw,
                                 (uint32_t)br_tool_h(), UI_R_CTL,
                                 col_border());
            }
            gui_text_small((uint32_t)bx + 9,
                           (uint32_t)(by + (br_tool_h() - cell_h()) / 2),
                           s,
                           (i == 3 && bmk_on)
                               ? rgb(0xFFFFFF)
                               : (en ? col_text() : col_dim()),
                           (int32_t)fill);
            bx += (int)bw + 6;
        }
        int fx = bx + 2;
        int fw = x0 + surf_w() - 16 - fx;
        gui_fill_round((uint32_t)fx, (uint32_t)by, (uint32_t)fw,
                       (uint32_t)br_tool_h(), UI_R_CTL, col_card());
        gui_stroke_round((uint32_t)fx, (uint32_t)by, (uint32_t)fw,
                         (uint32_t)br_tool_h(), UI_R_CTL,
                         st.state == 0 ? acc : col_border());
        char abuf[300];
        size_t ap2 = 0;
        for (int i2 = 0; st.url[i2] != '\0' && ap2 + 1 < sizeof(abuf);
             i2++) {
            abuf[ap2++] = st.url[i2];
        }
        if (st.state == 0 && ap2 + 1 < sizeof(abuf)) {
            abuf[ap2++] = '_';
        }
        abuf[ap2] = '\0';
        const char *show = abuf;
        while (gui_text_aa_w(show, (uint32_t)aa_px_body()) >
               (uint32_t)(fw - 16)) {
            show += utf8_len(show);
        }
        gui_text_small((uint32_t)fx + 8,
                       (uint32_t)(by + (br_tool_h() - cell_h()) / 2),
                       show, col_text(), (int32_t)col_card());
    }
    if (st.state == 0) {
        int ct = br_content_top();
        gui_text_small((uint32_t)x0, (uint32_t)(ct + cell_h()),
                       L("Type an address, Enter to fetch.",
                         "アドレスを入力し、Enterで取得"),
                       col_text(), (int32_t)col_window_bg());
        gui_text_small((uint32_t)x0, (uint32_t)(ct + 2 * cell_h()),
                       L("Links: Tab selects, Enter opens, click "
                         "works too.",
                         "リンク: Tabで選択、Enterで開く、"
                         "クリックでも可"),
                       col_dim(), (int32_t)col_window_bg());
        draw_panel();
        return;
    }
    if (st.state < 0) {
        int ct = br_content_top();
        gui_text_small((uint32_t)x0, (uint32_t)(ct + cell_h()),
                       st.fetch_err, col_text(),
                       (int32_t)col_window_bg());
        gui_text_small((uint32_t)x0, (uint32_t)(ct + 2 * cell_h()),
                       L("Edit the address and press Enter to retry.",
                         "アドレスを直してEnterで再試行"),
                       col_dim(), (int32_t)col_window_bg());
        draw_panel();
        return;
    }
    if (st.page_bg != 0) {
        int top = br_content_top();
        int bot = y0 + (text_rows() - 1) * cell_h();
        if (bot > top) {
            gui_fill(0, (uint32_t)top, (uint32_t)surf_w(),
                     (uint32_t)(bot - top), bg);
        }
    }
    {
        int content_top = br_content_top();
        int content_bot = y0 + (text_rows() - 1) * cell_h();
        int y = content_top;
        int scroll = (int)st.scroll;
        if (scroll < 0) {
            scroll = 0;
        }
        for (int li = 0; li < gline_count && y < content_bot; li++) {
            draw_line(&glines[li], scroll + li, x0, y, fg);
            y += glines[li].h_px;
        }
    }
    draw_panel();
    if (st.find_mode) {
        char fbuf[96];
        size_t fp3 = 0;
        const char *fp_pre = L("Find: ", "検索: ");
        while (*fp_pre != '\0' && fp3 + 1 < sizeof(fbuf)) {
            fbuf[fp3++] = *fp_pre++;
        }
        for (int i3 = 0; i3 < (int)st.find_len &&
                        fp3 + 1 < sizeof(fbuf);
             i3++) {
            fbuf[fp3++] = st.find_buf[i3];
        }
        fbuf[fp3] = '\0';
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (text_rows() - 2) * cell_h()),
                       fbuf, acc, (int32_t)col_window_bg());
    }
    char foot[300];
    size_t fp2 = 0;
    if (st.focus_url[0] != '\0') {
        const char *pre = L("Link: ", "リンク: ");
        while (*pre != '\0' && fp2 + 1 < sizeof(foot)) {
            foot[fp2++] = *pre++;
        }
        const char *u = st.focus_url;
        while (*u != '\0' && fp2 + 1 < sizeof(foot)) {
            foot[fp2++] = *u++;
        }
    } else {
        const char *d =
            L("Up/Down scroll, Tab = link, Ctrl+F = find, "
              "Ctrl+S = save, Ctrl+/- = zoom, Ctrl+T = new tab, "
              "Ctrl+D = bookmark",
              "上下でスクロール、Tab = リンク、Ctrl+F = 検索、"
              "Ctrl+S = 保存、Ctrl+/- = 拡大、Ctrl+T = 新規タブ、"
              "Ctrl+D = ブックマーク");
        while (*d != '\0' && fp2 + 1 < sizeof(foot)) {
            foot[fp2++] = *d++;
        }
    }
    foot[fp2] = '\0';
    gui_text_small((uint32_t)x0,
                   (uint32_t)(y0 + (text_rows() - 1) * cell_h()), foot,
                   col_dim(), (int32_t)col_window_bg());
}

/* ---- 入力 ---- */
static void send_op(uint32_t op, int32_t index, int32_t sub,
                    int32_t x, int32_t y) {
    static gui_browser_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = op;
    io.index = index;
    io.sub = sub;
    io.x = x;
    io.y = y;
    call_io(&io);
}

static void on_key(int c) {
    static gui_browser_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_BROWSER_KEY;
    io.code = (uint32_t)c;
    call_io(&io);
    if (io.exit_req) {
        gui_exit(0);
    }
}

static void on_click(int x, int y) {
    /* タブバー (内蔵版のマウス処理と同じ順序)。 */
    if (y >= Y0 && y < Y0 + br_tab_h()) {
        for (int i = 0; i < (int)st.tab_count &&
                        i < GUI_BROWSER_TABS;
             i++) {
            if (x >= g_tab_x[i] &&
                x < g_tab_x[i] + g_tab_w[i] - 4) {
                if (x >= g_tab_x[i] + g_tab_w[i] - 4 - 18) {
                    send_op(GUI_BROWSER_CLICK_TAB, i, 1, 0, 0);
                } else {
                    send_op(GUI_BROWSER_CLICK_TAB, i, 0, 0, 0);
                }
                return;
            }
        }
        if (x >= g_tab_plus_x && x < g_tab_plus_x + br_tab_h()) {
            send_op(GUI_BROWSER_CLICK_TAB, -1, 0, 0, 0);
            return;
        }
    }
    /* パネル表示中: 行なら実行、それ以外は閉じてから
     * 後段の判定へ進む (内蔵版と同じ)。 */
    if (st.panel) {
        uint32_t pw = (uint32_t)surf_w() - 16;
        if (pw > 640) {
            pw = 640;
        }
        int hit = 0;
        if (x >= X0 && x < X0 + (int)pw && y >= g_panel_list_y &&
            g_panel_row_h > 0) {
            int r = (y - g_panel_list_y) / g_panel_row_h;
            if (r >= 0 && r < g_panel_rows) {
                send_op(GUI_BROWSER_CLICK_PANEL,
                        st.panel == 3 ? r : st.panel_top + r, 0, 0,
                        0);
                hit = 1;
            }
        }
        if (hit) {
            return;
        }
        send_op(GUI_BROWSER_CLICK_PANEL, 0, 1, 0, 0);
        fetch_state();
    }
    /* ツールバー */
    if (y >= br_tool_y() && y < br_tool_y() + br_tool_h()) {
        for (int i = 0; i < 7; i++) {
            if (x >= g_btn_x[i] && x < g_btn_x[i] + g_btn_w[i]) {
                send_op(GUI_BROWSER_CLICK_TOOL, i, 0, 0, 0);
                return;
            }
        }
    }
    /* 本文 (判定はシェル側)。 */
    if (st.state == 1) {
        send_op(GUI_BROWSER_CLICK_CONTENT, 0, 0, x, y);
    }
}

void app_main(void) {
    gui_log("browser: isolated app started");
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
