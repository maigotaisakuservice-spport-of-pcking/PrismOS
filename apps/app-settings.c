/* PrismOS — 設定 (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_settings 系と設定の
 * キー/クリック処理) と同じ表示と操作を、自分の
 * アドレス空間で動くゲストとして実装し直したもの。
 * すべての設定状態と権限判定 (管理者判定、PIN 確認、
 * FDE・ユーザー管理・セキュリティ設定・更新) はシェル
 * 側が保持し (GUI_SETTINGS = 47)、このゲストは描画と
 * 入力の受け渡しだけを行う委譲型。GET_VIEW が描画に
 * 必要な状態一式を返し、キーとクリックはシェル側が
 * 内蔵版の処理本体でそのまま実行するので、保存・監査・
 * ログは内蔵版と同一になる。PIN・パスフレーズ・Wi-Fi
 * パスワードの実値はゲストへ来ない (長さだけが返る)。
 * 設定ファイル群は保護対象なので直接は読まない。
 *
 * 内蔵版との差 (正直な範囲): PIN ダイアログの影は
 * ゲストの描画 API に無いため描かない。表示領域の端で
 * 切り取られるカードの枠は、内蔵版の角丸クリップでは
 * なく直線で近似する。ゲストのログには "[app] " 接頭
 * 辞が付く。
 */
#include "guilib.h"

#define X0 8 /* text_x() の内容相対 */
#define Y0 8 /* text_y() の内容相対 */
#define rgb(v) ((uint32_t)(v))
#define UI_R_WIN 8 /* ダイアログの角丸 */
#define UI_R_CTL 4 /* カード/入力欄の角丸 */
#define UI_CARD_PAD 16
#define UI_CARD_GAP 6
#define UI_TOGGLE_W 40
#define UI_TOGGLE_H 20
#define SET_SIDE_TOP 44 /* 検索ボックス分 */
#define SET_HIT_MAX 56
#define ADM_HIT_MAX 72

/* スナップショット (状態の実体はシェル保持)。 */
static gui_settings_io v;
static int have_view;
/* ページ別の内容の高さ (スクロール上限の計算用に
 * GET_VIEW へ渡す。内蔵版の set_content_h と同じ役目)。 */
static uint32_t content_h_page[8];
static int last_page;

/* ---- 寸法と色 (テーマから) ---- */
static int cell_w(void) { return (int)g_theme.cell_w; }
static int cell_h(void) { return (int)g_theme.cell_h; }
static int surf_w(void) { return (int)g_theme.surf_w; }
static int surf_h(void) { return (int)g_theme.surf_h; }
static int text_rows(void) { return (surf_h() - 16) / cell_h(); }
static int scale_now(void) { return (int)(g_theme.aa_body_px / 16); }
static int aa_px_body(void) { return (int)g_theme.aa_body_px; }
static int aa_px_title(void) { return 16 * (scale_now() + 1); }
static int ui_title_h(void) {
    int u = scale_now() + 1;
    if (u > 4) {
        u = 4;
    }
    return 16 * u + 12;
}
static int set_x(void) { return X0 + 20 * cell_w() + 12; }
static int set_right(void) { return surf_w() - 12; }
static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_accent(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_border(void) { return g_theme.border; }
static uint32_t col_hover(void) { return g_theme.hover; }
static uint32_t col_card(void) { return g_theme.card; }

static int set_text_w(const char *s) {
    return (int)gui_text_aa_w(s, (uint32_t)aa_px_body());
}

/* ---- 文字列小物 ---- */
static char *cat(char *dst, size_t cap, size_t *p, const char *s) {
    while (*s != '\0' && *p + 1 < cap) {
        dst[(*p)++] = *s++;
    }
    dst[*p] = '\0';
    return dst;
}
static void cat_uint(char *dst, size_t cap, size_t *p, unsigned n) {
    char tmp[12];
    int d = 0;
    if (n == 0) {
        tmp[d++] = '0';
    }
    while (n > 0) {
        tmp[d++] = (char)('0' + (n % 10));
        n /= 10;
    }
    while (d > 0 && *p + 1 < cap) {
        dst[(*p)++] = tmp[--d];
    }
    dst[*p] = '\0';
}
static void cat_masked(char *dst, size_t cap, size_t *p, int n) {
    while (n > 0 && *p + 1 < cap) {
        dst[(*p)++] = '*';
        n--;
    }
    dst[*p] = '\0';
}
static void fmt2(char *out, int n) {
    out[0] = (char)('0' + (n / 10) % 10);
    out[1] = (char)('0' + n % 10);
    out[2] = '\0';
}

/* テキスト行 (内蔵版 draw_text_small と同じ段)。 */
static void text_small(int x, int y, const char *s, uint32_t fg,
                       int32_t bg) {
    gui_text_small((uint32_t)x, (uint32_t)y, s, fg, bg);
}
/* ページ見出し (内蔵版 draw_text_title と同じ段)。 */
static void text_title(int x, int y, const char *s, uint32_t fg,
                       int32_t bg) {
    gui_text_aa_b((uint32_t)x, (uint32_t)y, s, fg, bg,
                  (uint32_t)aa_px_title(), 1);
}

/* ---- カードエンジン (内蔵版 set_* の写し) ---- */
static int g_cx;
static int g_cw;
static int g_scroll;
static int g_view_h;
static int hit_x[SET_HIT_MAX];
static int hit_w[SET_HIT_MAX];
static int hit_y[SET_HIT_MAX];
static int hit_h[SET_HIT_MAX];
static int hit_id[SET_HIT_MAX];
static int hit_sub[SET_HIT_MAX];
static int hit_n;

static int set_card_h(void) {
    int h = 2 * cell_h() + 28;
    return h < 68 ? 68 : h;
}

static void hit_push_xy(int x, int y, int w, int h, int id,
                        int sub) {
    int top = Y0;
    if (hit_n >= SET_HIT_MAX || y + h <= top ||
        y >= top + g_view_h) {
        return;
    }
    int hy = y < top ? top : y;
    int hb = y + h > top + g_view_h ? top + g_view_h : y + h;
    hit_x[hit_n] = x;
    hit_w[hit_n] = w;
    hit_y[hit_n] = hy;
    hit_h[hit_n] = hb - hy;
    hit_id[hit_n] = id;
    hit_sub[hit_n] = sub;
    hit_n++;
}
static void hit_push(int y, int h, int id, int sub) {
    hit_push_xy(g_cx, y, g_cw, h, id, sub);
}
static int hit_at(int x, int y, int *sub) {
    if (x < g_cx || x >= g_cx + g_cw) {
        return -1;
    }
    for (int i = 0; i < hit_n; i++) {
        if (x >= hit_x[i] && x < hit_x[i] + hit_w[i] &&
            y >= hit_y[i] && y < hit_y[i] + hit_h[i]) {
            if (sub != NULL) {
                *sub = hit_sub[i];
            }
            return hit_id[i];
        }
    }
    return -1;
}

/* 表示領域で上下を切り取って塗る (内蔵版のクリップ相当)。 */
static void fill_round_clip(int x, int y, int w, int h, int r,
                            uint32_t c) {
    int top = Y0;
    int fy = y < top ? top : y;
    int fb = y + h > top + g_view_h ? top + g_view_h : y + h;
    if (fb <= fy) {
        return;
    }
    if (fy == y && fb == y + h) {
        gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                       (uint32_t)h, (uint32_t)r, c);
    } else {
        gui_fill((uint32_t)x, (uint32_t)fy, (uint32_t)w,
                 (uint32_t)(fb - fy), c);
    }
}
static void stroke_round_clip(int x, int y, int w, int h,
                              uint32_t c) {
    int top = Y0;
    if (y >= top && y + h <= top + g_view_h) {
        gui_stroke_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                         (uint32_t)h, UI_R_CTL, c);
        return;
    }
    /* 端で切れるカードの枠は直線で近似する。 */
    int fy = y < top ? top : y;
    int fb = y + h > top + g_view_h ? top + g_view_h : y + h;
    if (y >= top) {
        gui_line(x, y, x + w - 1, y, c);
    }
    if (y + h - 1 < top + g_view_h) {
        gui_line(x, y + h - 1, x + w - 1, y + h - 1, c);
    }
    gui_line(x, fy, x, fb - 1, c);
    gui_line(x + w - 1, fy, x + w - 1, fb - 1, c);
}

static void page_begin(void) {
    hit_n = 0;
    g_cx = set_x();
    g_cw = set_right() - set_x();
    g_scroll = (int)v.scroll;
    g_view_h = (int)v.view_h;
}
static void page_end(int content_h) {
    if (v.page < 8) {
        content_h_page[v.page] = (uint32_t)content_h;
    }
}

/* カードを 1 枚描く。戻り値はカード上端の y (画面外は -1)。 */
static int set_card(int id, int sub, int cy, int h, int selected) {
    int top = Y0;
    int sy = top + cy - g_scroll;
    if (sy + h <= top || sy >= top + g_view_h) {
        return -1;
    }
    fill_round_clip(g_cx, sy, g_cw, h, UI_R_CTL, col_card());
    stroke_round_clip(g_cx, sy, g_cw, h,
                      selected ? col_accent() : col_border());
    if (selected) {
        fill_round_clip(g_cx, sy, 6, h, 3, col_accent());
    }
    hit_push(sy, h, id, sub);
    return sy;
}
static int set_info_card(int cy, int h) {
    int top = Y0;
    int sy = top + cy - g_scroll;
    if (sy + h <= top || sy >= top + g_view_h) {
        return -1;
    }
    fill_round_clip(g_cx, sy, g_cw, h, UI_R_CTL, col_card());
    stroke_round_clip(g_cx, sy, g_cw, h, col_border());
    return sy;
}
static int set_title(int cy, const char *title) {
    int sy = Y0 + cy - g_scroll;
    if (sy + ui_title_h() >= Y0 && sy <= Y0 + g_view_h) {
        text_title(g_cx, sy, title, col_text(),
                   (int32_t)col_bg());
    }
    return cy + ui_title_h() + 16;
}
static int set_section(int cy, const char *title) {
    int sy = Y0 + cy - g_scroll;
    if (sy + cell_h() >= Y0 && sy <= Y0 + g_view_h) {
        gui_text_aa_b((uint32_t)g_cx, (uint32_t)sy, title,
                      col_accent(), (int32_t)col_bg(),
                      (uint32_t)aa_px_body(), 1);
    }
    return cy + cell_h() + 12;
}
static void set_text(int x, int y, const char *s, uint32_t fg) {
    text_small(x, y, s, fg, (int32_t)col_card());
}
static void draw_toggle_pill(int x, int y, int on) {
    gui_fill_round((uint32_t)x, (uint32_t)y, UI_TOGGLE_W,
                   UI_TOGGLE_H, 10,
                   on ? col_accent() : rgb(0x3A4763));
    if (on) {
        gui_fill_round((uint32_t)(x + UI_TOGGLE_W - 17),
                       (uint32_t)(y + 3), 14, 14, 7,
                       rgb(0xFFFFFF));
    } else {
        gui_fill_round((uint32_t)(x + 3), (uint32_t)(y + 3), 14,
                       14, 7, rgb(0xC8D2E0));
    }
}
static int set_row_card(int id, int cy, int selected,
                        const char *label, const char *desc,
                        const char *value) {
    int h = set_card_h();
    int sy = set_card(id, 0, cy, h, selected);
    if (sy >= 0) {
        int lx = g_cx + UI_CARD_PAD;
        int mid = sy + (h - 16 * scale_now()) / 2;
        if (desc != NULL) {
            set_text(lx, sy + 12, label, col_text());
            set_text(lx, sy + 12 + cell_h(), desc, col_dim());
        } else {
            set_text(lx, mid, label, col_text());
        }
        if (value != NULL) {
            set_text(g_cx + g_cw - UI_CARD_PAD -
                         set_text_w(value),
                     mid, value, col_accent());
        }
    }
    return cy + h + UI_CARD_GAP;
}
static int set_toggle_card(int id, int cy, int selected,
                           const char *label, const char *desc,
                           int on) {
    int h = set_card_h();
    int sy = set_card(id, 0, cy, h, selected);
    if (sy >= 0) {
        int lx = g_cx + UI_CARD_PAD;
        if (desc != NULL) {
            set_text(lx, sy + 12, label, col_text());
            set_text(lx, sy + 12 + cell_h(), desc, col_dim());
        } else {
            set_text(lx, sy + (h - 16 * scale_now()) / 2, label,
                     col_text());
        }
        draw_toggle_pill(g_cx + g_cw - UI_CARD_PAD - UI_TOGGLE_W,
                         sy + (h - UI_TOGGLE_H) / 2, on);
    }
    return cy + h + UI_CARD_GAP;
}
static int set_field_card_dim(int id, int cy, int selected,
                              const char *label, const char *value,
                              int dim) {
    int h = set_card_h();
    int sy = set_card(id, 0, cy, h, selected);
    if (sy >= 0) {
        int unit = scale_now();
        set_text(g_cx + UI_CARD_PAD, sy + (h - 16 * unit) / 2,
                 label, dim ? col_dim() : col_text());
        int bw = g_cw / 2;
        int bx = g_cx + g_cw - UI_CARD_PAD - bw;
        int bh = 32;
        int by = sy + (h - bh) / 2;
        gui_fill_round((uint32_t)bx, (uint32_t)by, (uint32_t)bw,
                       (uint32_t)bh, UI_R_CTL, col_bg());
        gui_stroke_round((uint32_t)bx, (uint32_t)by, (uint32_t)bw,
                         (uint32_t)bh, UI_R_CTL,
                         selected ? col_accent() : col_border());
        const char *val = value;
        int maxw = bw - 20;
        while (*val != '\0' && set_text_w(val) > maxw) {
            val++;
        }
        text_small(bx + 10, by + (bh - 16 * unit) / 2, val,
                   dim ? col_dim() : col_text(),
                   (int32_t)col_bg());
    }
    return cy + h + UI_CARD_GAP;
}
static int set_field_card(int id, int cy, int selected,
                          const char *label, const char *value) {
    return set_field_card_dim(id, cy, selected, label, value, 0);
}

/* ページ共通の末尾 (内蔵版 draw_settings_tail の写し)。 */
static void draw_tail(const char *status, const char *hints,
                      const char *tab_hint) {
    int rows = text_rows();
    if (hints != NULL) {
        text_small(X0 + 20 * cell_w() + 12,
                   Y0 + (rows - 4) * cell_h(), hints, col_dim(),
                   (int32_t)col_bg());
    }
    if (status != NULL && status[0] != '\0') {
        text_small(X0 + 20 * cell_w() + 12,
                   Y0 + (rows - 3) * cell_h(), status,
                   col_accent(), (int32_t)col_bg());
    }
    text_small(X0 + 20 * cell_w() + 12, Y0 + (rows - 2) * cell_h(),
               tab_hint, col_text(), (int32_t)col_bg());
    text_small(X0 + 20 * cell_w() + 12, Y0 + (rows - 1) * cell_h(),
               L("Esc = back to Terminal", "Esc = ターミナルへ戻る"),
               col_dim(), (int32_t)col_bg());
}

/* ---- サイドバー (内蔵版 draw_settings_sidebar の写し) ---- */
static void icon_circle(int cx, int cy, int r, uint32_t c) {
    int x = r;
    int y = 0;
    int e = 1 - r;
    while (x >= y) {
        gui_fill((uint32_t)(cx + x), (uint32_t)(cy + y), 1, 1, c);
        gui_fill((uint32_t)(cx - x), (uint32_t)(cy + y), 1, 1, c);
        gui_fill((uint32_t)(cx + x), (uint32_t)(cy - y), 1, 1, c);
        gui_fill((uint32_t)(cx - x), (uint32_t)(cy - y), 1, 1, c);
        gui_fill((uint32_t)(cx + y), (uint32_t)(cy + x), 1, 1, c);
        gui_fill((uint32_t)(cx - y), (uint32_t)(cy + x), 1, 1, c);
        gui_fill((uint32_t)(cx + y), (uint32_t)(cy - x), 1, 1, c);
        gui_fill((uint32_t)(cx - y), (uint32_t)(cy - x), 1, 1, c);
        y++;
        if (e < 0) {
            e += 2 * y + 1;
        } else {
            x--;
            e += 2 * (y - x) + 1;
        }
    }
}
static void side_icon(int page, int x, int y, uint32_t c) {
    switch (page) {
    case 0: /* 見た目: パレット */
        icon_circle(x + 8, y + 8, 7, c);
        gui_fill((uint32_t)(x + 5), (uint32_t)(y + 5), 3, 3, c);
        gui_fill((uint32_t)(x + 10), (uint32_t)(y + 4), 3, 3, c);
        gui_fill((uint32_t)(x + 11), (uint32_t)(y + 10), 3, 3, c);
        break;
    case 1: /* ショートカット: キーボード */
        gui_fill((uint32_t)x, (uint32_t)(y + 3), 16, 1, c);
        gui_fill((uint32_t)x, (uint32_t)(y + 12), 16, 1, c);
        gui_fill((uint32_t)x, (uint32_t)(y + 3), 1, 10, c);
        gui_fill((uint32_t)(x + 15), (uint32_t)(y + 3), 1, 10, c);
        gui_fill((uint32_t)(x + 3), (uint32_t)(y + 6), 2, 2, c);
        gui_fill((uint32_t)(x + 7), (uint32_t)(y + 6), 2, 2, c);
        gui_fill((uint32_t)(x + 11), (uint32_t)(y + 6), 2, 2, c);
        gui_fill((uint32_t)(x + 5), (uint32_t)(y + 10), 6, 1, c);
        break;
    case 2: /* アカウント: 人 */
        icon_circle(x + 8, y + 5, 3, c);
        gui_fill_round((uint32_t)(x + 2), (uint32_t)(y + 10), 12,
                       6, 3, c);
        break;
    case 3: /* セキュリティ: 盾 */
        gui_line(x + 8, y + 1, x + 2, y + 4, c);
        gui_line(x + 8, y + 1, x + 14, y + 4, c);
        gui_line(x + 2, y + 4, x + 3, y + 10, c);
        gui_line(x + 14, y + 4, x + 13, y + 10, c);
        gui_line(x + 3, y + 10, x + 8, y + 15, c);
        gui_line(x + 13, y + 10, x + 8, y + 15, c);
        gui_line(x + 5, y + 8, x + 7, y + 10, c);
        gui_line(x + 7, y + 10, x + 11, y + 5, c);
        break;
    case 4: /* 更新: 円弧の矢印 */
        icon_circle(x + 8, y + 8, 6, c);
        gui_line(x + 13, y + 1, x + 13, y + 6, c);
        gui_line(x + 13, y + 6, x + 9, y + 3, c);
        break;
    case 5: /* 時刻: 時計 */
        icon_circle(x + 8, y + 8, 7, c);
        gui_line(x + 8, y + 8, x + 8, y + 3, c);
        gui_line(x + 8, y + 8, x + 12, y + 10, c);
        break;
    case 6: /* ネットワーク: 地球 */
        icon_circle(x + 8, y + 8, 7, c);
        gui_line(x + 1, y + 8, x + 15, y + 8, c);
        gui_line(x + 8, y + 1, x + 8, y + 15, c);
        break;
    default: /* 管理: 歯車 */
        icon_circle(x + 8, y + 8, 4, c);
        gui_line(x + 8, y, x + 8, y + 3, c);
        gui_line(x + 8, y + 13, x + 8, y + 16, c);
        gui_line(x, y + 8, x + 3, y + 8, c);
        gui_line(x + 13, y + 8, x + 16, y + 8, c);
        gui_line(x + 2, y + 2, x + 5, y + 5, c);
        gui_line(x + 11, y + 11, x + 14, y + 14, c);
        gui_line(x + 14, y + 2, x + 11, y + 5, c);
        gui_line(x + 5, y + 11, x + 2, y + 14, c);
        break;
    }
}
static int side_row_h(void) {
    int h = cell_h() + 20;
    return h < 40 ? 40 : h;
}
static void draw_sidebar(void) {
    static const char *const names_en[8] = {
        "Appearance", "Shortcuts", "Accounts", "Security",
        "Updates", "Clock", "Network", "Admin"};
    static const char *const names_ja[8] = {
        "見た目", "ショートカット", "アカウント", "セキュリティ",
        "更新", "時刻", "ネットワーク", "管理"};
    static const uint32_t dots[8] = {
        0xE5484D, 0xF76B15, 0xFFB224, 0x46A758,
        0x0090FF, 0x3E63DD, 0x8E4EC6, 0xE93D82};
    uint32_t bg = col_bg();
    int x = X0;
    int y0 = Y0;
    int sw = (set_x() - x) - 12;
    gui_fill((uint32_t)(set_x() - 10), (uint32_t)(y0 - 2), 1,
             (uint32_t)(text_rows() * cell_h()), col_border());
    gui_fill_round((uint32_t)x, (uint32_t)y0, (uint32_t)sw, 32,
                   UI_R_CTL, col_card());
    gui_stroke_round((uint32_t)x, (uint32_t)y0, (uint32_t)sw, 32,
                     UI_R_CTL, col_border());
    icon_circle(x + 12, y0 + 14, 5, col_dim());
    gui_line(x + 16, y0 + 18, x + 21, y0 + 23, col_dim());
    text_small(x + 28, y0 + 8, L("Search", "検索"), col_dim(),
               (int32_t)col_card());
    int rh = side_row_h();
    for (int i = 0; i < 8; i++) {
        int y = y0 + SET_SIDE_TOP + i * rh;
        int sel = (int)v.page == i;
        if (sel) {
            gui_fill_round((uint32_t)(x - 4), (uint32_t)(y + 2),
                           (uint32_t)(sw + 4), (uint32_t)(rh - 4),
                           UI_R_CTL, col_accent());
        }
        side_icon(i, x + 4, y + (rh - 16) / 2,
                  sel ? rgb(0xFFFFFF) : rgb(dots[i]));
        text_small(x + 28, y + (rh - cell_h()) / 2 + 2,
                   LANG_JA ? names_ja[i] : names_en[i],
                   sel ? rgb(0x0A0F22) : col_text(),
                   sel ? (int32_t)col_accent() : (int32_t)bg);
    }
}

/* ---- 見た目ページ ---- */
static const uint32_t ACCENTS[7] = {
    0x4CC2FF, 0x7C5CFF, 0xFF6FB5, 0x4CC26B,
    0xFF9F43, 0xE74C3C, 0x1ABC9C};
static void draw_appearance(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_accent();
    page_begin();
    int cy = 0;
    cy = set_title(cy, L("Settings - Appearance", "設定 - 見た目"));
    cy = set_section(cy, L("Theme", "テーマ"));
    {
        int h = cell_h() + 76;
        int sy = set_info_card(cy, h);
        if (sy >= 0) {
            set_text(g_cx + UI_CARD_PAD, sy + 12,
                     L("Accent color", "アクセントカラー"),
                     col_text());
            for (int i = 0; i < 7; i++) {
                int chip = 32;
                int cxp = g_cx + UI_CARD_PAD + i * (chip + 12);
                int cyp = sy + 24 + cell_h();
                gui_fill_round((uint32_t)cxp, (uint32_t)cyp,
                               (uint32_t)chip, (uint32_t)chip,
                               UI_R_CTL, rgb(ACCENTS[i]));
                if (v.accent_rgb == ACCENTS[i]) {
                    gui_stroke_round((uint32_t)(cxp - 2),
                                     (uint32_t)(cyp - 2),
                                     (uint32_t)(chip + 4),
                                     (uint32_t)(chip + 4), UI_R_CTL,
                                     col_text());
                    gui_line(cxp + 9, cyp + 16, cxp + 14, cyp + 21,
                             rgb(0xFFFFFF));
                    gui_line(cxp + 14, cyp + 21, cxp + 23, cyp + 10,
                             rgb(0xFFFFFF));
                }
                hit_push_xy(cxp, cyp, chip, chip, 100, i);
            }
        }
        cy += h + UI_CARD_GAP;
    }
    cy = set_toggle_card(0, cy, 0, L("Dock", "Dock表示"),
                         L("Show the Dock", "Dock を表示します"),
                         (int)v.dock_show);
    {
        const char *tp = v.taskbar_side == 1
                             ? L("left", "左")
                             : v.taskbar_side == 2
                                   ? L("right", "右")
                                   : v.taskbar_top ? L("top", "上")
                                                   : L("bottom", "下");
        cy = set_row_card(1, cy, 0,
                          L("Taskbar position", "タスクバーの位置"),
                          NULL, tp);
    }
    cy = set_toggle_card(2, cy, 0, L("Dark mode", "ダークモード"),
                         NULL, (int)v.dark_mode);
    {
        char wp[96];
        size_t p = 0;
        const char *w = v.wallpaper_image == 2
                            ? L("custom: ", "カスタム: ")
                            : (v.wallpaper_image
                                   ? L("image", "画像")
                                   : L("drawn", "描画"));
        cat(wp, sizeof(wp), &p, w);
        if (v.wallpaper_image == 2) {
            cat(wp, sizeof(wp), &p, v.wallpaper_file);
            if (!v.wp_custom_ok) {
                cat(wp, sizeof(wp), &p,
                    L(" (unreadable)", " (読めません)"));
            }
        }
        wp[p] = '\0';
        cy = set_row_card(3, cy, 0, L("Wallpaper", "壁紙"), NULL,
                          wp);
    }
    {
        int sy = Y0 + cy - g_scroll;
        const char *sv = v.save_failed
            ? L("NOT saved (save failed)", "保存できませんでした (未保存)")
            : v.saved
            ? L("Saved to settings.txt", "settings.txtに保存しました")
            : L("Changes are saved automatically", "変更は自動で保存されます");
        text_small(g_cx, sy, sv,
                   v.save_failed ? rgb(0xC0392B) : acc,
                   (int32_t)bg);
        char sec[96];
        size_t q = 0;
        cat(sec, sizeof(sec), &q,
            L("Security: media=", "セキュリティ: メディア="));
        cat(sec, sizeof(sec), &q, v.ds_usb_media ? "block" : "allow");
        cat(sec, sizeof(sec), &q, L("  PIN>= ", "  PIN最小 "));
        cat_uint(sec, sizeof(sec), &q, v.ds_pin_min_len);
        if (v.ds_pin_require_digit) {
            cat(sec, sizeof(sec), &q, L(" +digit", " +数字"));
        }
        sec[q] = '\0';
        text_small(g_cx, sy + cell_h(), sec, fg, (int32_t)bg);
        int denied = 0;
        for (int i = 0; i < 134; i++) {
            if (!v.desk_allowed[i]) {
                denied++;
            }
        }
        char al[48];
        q = 0;
        cat(al, sizeof(al), &q, L("Allowlist: ", "許可リスト: "));
        if (denied == 0) {
            cat(al, sizeof(al), &q, L("all apps", "全アプリ"));
        } else {
            cat_uint(al, sizeof(al), &q, (unsigned)denied);
            cat(al, sizeof(al), &q, L(" denied", " 拒否"));
        }
        al[q] = '\0';
        text_small(g_cx, sy + 2 * cell_h(), al, fg, (int32_t)bg);
        cy += 3 * cell_h() + 12;
    }
    cy = set_section(cy, L("Layout, input & accessibility",
                           "配置・入力・アクセシビリティ"));
    cy = set_row_card(4, cy, 0, L("Dock position", "Dockの位置"),
                      NULL,
                      v.dock_pos ? L("left", "左")
                                 : L("bottom", "下"));
    cy = set_row_card(5, cy, 0, L("Dock size", "Dockの大きさ"),
                      NULL,
                      v.dock_size ? L("large", "大きい")
                                  : L("normal", "標準"));
    cy = set_toggle_card(6, cy, 0,
                         L("Dock auto-hide", "Dockを自動で隠す"),
                         NULL, (int)v.dock_autohide);
    cy = set_row_card(7, cy, 0, L("Language", "言語"), NULL,
                      v.language ? "日本語" : "English");
    cy = set_row_card(8, cy, 0, L("Keyboard", "キーボード"), NULL,
                      v.kbd_layout ? "JIS" : "US");
    cy = set_toggle_card(9, cy, 0,
                         L("High contrast", "ハイコントラスト"),
                         NULL, (int)v.high_contrast);
    cy = set_row_card(10, cy, 0, L("Text size", "文字サイズ"), NULL,
                      v.text_scale >= 3
                          ? L("extra large", "特大")
                          : v.text_scale >= 2
                          ? L("large", "大")
                          : L("standard", "標準"));
    cy = set_toggle_card(11, cy, 0,
                         L("On-screen keyboard", "画面キーボード"),
                         NULL, (int)v.osk);
    cy = set_toggle_card(12, cy, 0,
                         L("Narrator captions", "ナレーター字幕"),
                         NULL, (int)v.narrator);
    {
        char res[24];
        size_t p = 0;
        cat_uint(res, sizeof(res), &p, v.fb_w);
        cat(res, sizeof(res), &p, "x");
        cat_uint(res, sizeof(res), &p, v.fb_h);
        res[p] = '\0';
        cy = set_row_card(13, cy, 0, L("Resolution", "解像度"),
                          NULL, res);
    }
    {
        char ms[16];
        size_t p = 0;
        cat_uint(ms, sizeof(ms), &p, v.mouse_speed);
        cat(ms, sizeof(ms), &p, "%");
        ms[p] = '\0';
        cy = set_row_card(14, cy, 0, L("Mouse speed", "マウス速度"),
                          NULL, ms);
    }
    cy = set_row_card(15, cy, 0, L("Key repeat", "キーリピート"),
                      NULL,
                      v.key_repeat == 0
                          ? L("slow", "遅い")
                          : v.key_repeat == 2
                          ? L("fast", "速い")
                          : L("normal", "標準"));
    {
        char dc[16];
        size_t p = 0;
        cat_uint(dc, sizeof(dc), &p, v.dblclick_ms);
        cat(dc, sizeof(dc), &p, "ms");
        dc[p] = '\0';
        cy = set_row_card(16, cy, 0,
                          L("Double-click interval",
                            "ダブルクリック間隔"),
                          NULL, dc);
    }
    cy = set_row_card(17, cy, 0,
                      L("Taskbar icons", "タスクバーのアイコン"),
                      NULL,
                      v.taskbar_center ? L("center", "中央")
                                       : L("left", "左"));
    cy = set_toggle_card(18, cy, 0,
                         L("Motion effects", "画面の動き"),
                         L("Animate Start and app opening (167 ms)",
                           "スタートとウィンドウをアニメーション"
                           "させる (167ms)"),
                         (int)v.ui_motion);
    page_end(cy);
    text_small(set_x(), Y0 + (text_rows() - 1) * cell_h(),
               L("Esc = back to Terminal  Tab = Shortcuts page",
                 "Esc = ターミナルへ戻る  Tab = ショートカットのページ"),
               col_dim(), (int32_t)bg);
}

/* ---- ショートカットページ ---- */
/* アクション名 (内蔵版 bind_action_name の写し)。 */
static const char *bind_action_name(int i) {
    static const char *const en[134] = {
        "Terminal", "Files", "Settings", "Browser", "Notes",
        "Calendar", "Search", "Photos", "Music", "Cards",
        "Shooter", "Sheet", "Video", "Installer", "Mail",
        "Docs", "Slides", "Contacts", "Editor", "Paint",
        "Store", "Clock", "Recorder", "Camera", "Policy Editor",
        "Task Manager", "Audit Log Viewer", "Disk Management",
        "Device Manager", "Performance Monitor",
        "Prism Security", "Calculator", "Backup", "Prism-V",
        "Archive Manager", "ToDo",
        "Time Tracker", "Gantt Chart", "Mind Map",
        "Diagram", "Business Cards", "Invoicing",
        "PDF Viewer", "PDF Editor", "Code Editor",
        "Regex Tester", "JSON/XML Viewer",
        "Hex Editor", "Diff Viewer",
        "Encoding Converter", "API Client",
        "Database Browser", "Git Client",
        "Packet Analyzer",
        "Startup Manager",
        "Uninstaller",
        "Disk Usage",
        "File Search",
        "Duplicate Finder",
        "File Shredder",
        "System Information",
        "Font Manager",
        "Task Scheduler",
        "Clipboard History",
        "Password Manager",
        "Password Generator",
        "File Encryption",
        "Authenticator",
        "Certificate Manager",
        "Firewall Manager",
        "Security Check",
        "USB Key Manager",
        "Audit Report",
        "Secret Notes",
        "Remote Desktop",
        "FTP Client",
        "Network Speed Test",
        "Port Scanner",
        "DNS Lookup",
        "Wake-on-LAN",
        "Shared Folder",
        "Traffic Monitor",
        "Download Manager",
        "Connection List",
        "Video Editor",
        "Audio Editor",
        "Screen Recorder",
        "Screenshot Editor",
        "Image Batch Convert",
        "Image Compressor",
        "Photo Adjust",
        "Music Tag Editor",
        "Podcast Player",
        "Media Library",
        "SVG Editor",
        "Icon / Pixel Editor",
        "Color Palette",
        "Watermark",
        "Mosaic / Blur",
        "GIF Animator",
        "QR Code",
        "Barcode",
        "3D Modeler",
        "Color Picker",
        "Dictionary",
        "Flashcards",
        "Spaced Repetition",
        "Function Graph",
        "Unit Converter",
        "Periodic Table",
        "World Map",
        "Typing Practice",
        "Programming Lessons",
        "Reading Log",
        "Screen Reader",
        "Magnifier",
        "On-Screen Keyboard",
        "Transcription",
        "Key Remap",
        "Color Vision Simulator",
        "Pointer Assist",
        "Braille Converter",
        "Caption Maker",
        "Gesture Settings",
        "Household Ledger",
        "Health Log",
        "Recipe Manager",
        "Weather",
        "Offline Map",
        "World Clock",
        "Pomodoro Timer",
        "Roulette",
        "EPUB Reader",
        "Board Games"};
    static const char *const ja[134] = {
        "ターミナル", "ファイル", "設定", "ブラウザ", "メモ",
        "カレンダー", "検索", "写真", "音楽", "カード",
        "シューター", "表計算", "動画", "インストーラ", "メール",
        "文書", "スライド", "連絡先", "エディタ", "ペイント",
        "ストア", "時計", "レコーダー", "カメラ", "ポリシーエディター",
        "タスクマネージャー", "監査ログビューアー", "ディスク管理",
        "デバイスマネージャー", "パフォーマンスモニター",
        "Prism Security", "電卓", "バックアップ", "Prism-V",
        "アーカイブマネージャー", "タスク管理",
        "タイムトラッカー", "ガントチャート",
        "マインドマップ", "ダイアグラム", "名刺管理",
        "請求書作成", "PDFビューアー", "PDF編集",
        "コードエディター", "正規表現テスター",
        "JSON・XMLビューアー", "16進エディター",
        "差分ビューアー", "エンコード変換",
        "APIクライアント",
        "データベースブラウザー",
        "Gitクライアント",
        "パケット解析ビューアー",
        "スタートアップ管理",
        "アンインストーラー",
        "ディスク使用量",
        "高速ファイル検索",
        "重複ファイル検索",
        "ファイル完全消去",
        "システム情報",
        "フォント管理",
        "タスクスケジューラ",
        "クリップボード履歴",
        "パスワードマネージャー",
        "パスワード生成器",
        "ファイル暗号化",
        "認証アプリ",
        "証明書マネージャー",
        "ファイアウォール管理",
        "セキュリティ診断",
        "USB認証キー管理",
        "監査レポート生成",
        "秘密メモ",
        "リモートデスクトップ",
        "FTPクライアント",
        "ネットワーク速度測定",
        "ポートスキャナー",
        "DNSルックアップ",
        "Wake-on-LAN",
        "共有フォルダー",
        "通信量モニター",
        "ダウンロードマネージャー",
        "ネットワーク接続一覧",
        "動画編集",
        "音声編集",
        "画面録画",
        "スクリーンショット編集",
        "画像一括変換",
        "画像圧縮",
        "写真調整",
        "音楽タグ編集",
        "ポッドキャスト",
        "メディアライブラリ",
        "SVGエディター",
        "アイコン/ピクセルエディター",
        "カラーパレット",
        "透かし入れ",
        "モザイク/ぼかし",
        "GIFアニメ作成",
        "QRコード",
        "バーコード",
        "3Dモデリング",
        "カラーピッカー",
        "辞書",
        "フラッシュカード",
        "間隔反復学習",
        "関数グラフ",
        "単位変換",
        "周期表",
        "世界地図",
        "タイピング練習",
        "プログラミング学習",
        "読書管理",
        "スクリーンリーダー",
        "拡大鏡",
        "画面キーボード",
        "音声文字起こし",
        "キーリマップ",
        "色覚シミュレーション",
        "ポインター支援",
        "点字変換",
        "字幕生成",
        "ジェスチャー設定",
        "家計簿",
        "健康記録",
        "レシピ管理",
        "天気",
        "オフライン地図",
        "世界時計",
        "ポモドーロタイマー",
        "抽選ルーレット",
        "EPUBリーダー",
        "ボードゲーム"};
    if (i < 0 || i >= 134) {
        return en[0];
    }
    return LANG_JA ? ja[i] : en[i];
}
/* キー名 (内蔵版 settings_key_name の写し)。 */
static void key_name(int code, char *buf) {
    if (code >= 0x81 && code <= 0x8C) {
        int n = code - 0x81 + 1;
        buf[0] = 'F';
        if (n < 10) {
            buf[1] = (char)('0' + n);
            buf[2] = '\0';
        } else {
            buf[1] = '1';
            buf[2] = (char)('0' + (n - 10));
            buf[3] = '\0';
        }
        return;
    }
    char letter = 0;
    switch (code) {
    case 0xA1: letter = 'o'; break;
    case 0xA2: letter = 'v'; break;
    case 0xA3: letter = 'i'; break;
    case 0xA4: letter = 'm'; break;
    case 0xA5: letter = 'd'; break;
    case 0xA6: letter = 'p'; break;
    case 0xA7: letter = 'n'; break;
    case 0xA8: letter = 'e'; break;
    case 0xA9: letter = 'r'; break;
    default: break;
    }
    if (letter == 0 && code >= 0xB0 && code < 0xB0 + 26) {
        letter = (char)('a' + (code - 0xB0));
    }
    if (letter != 0) {
        buf[0] = 'C';
        buf[1] = '-';
        buf[2] = letter;
        buf[3] = '\0';
        return;
    }
    /* 未割り当て (ディスク管理の既定)。 */
    buf[0] = '-';
    buf[1] = '\0';
}
static void draw_binds(void) {
    page_begin();
    int cy = 0;
    cy = set_title(cy, L("Settings - Shortcuts",
                         "設定 - ショートカット"));
    for (int i = 0; i < 134; i++) {
        char kname[8];
        key_name(v.binds[i], kname);
        cy = set_row_card(i, cy, (int)v.bind_selected == i,
                          bind_action_name(i), NULL, kname);
    }
    cy = set_row_card(70, cy, 0,
                      L("Reset all", "すべてリセット"),
                      L("Restore the default keys",
                        "既定のキー割り当てに戻します"),
                      NULL);
    page_end(cy);
    if (v.bind_capture) {
        char line[96];
        size_t p = 0;
        cat(line, sizeof(line), &p,
            L("Press a key for ", "キーを押してください: "));
        cat(line, sizeof(line), &p,
            bind_action_name((int)v.bind_selected));
        cat(line, sizeof(line), &p,
            L(" (Esc = cancel, arrows reserved)",
              " (Esc = 中止、矢印キーは予約済み)"));
        line[p] = '\0';
        text_small(set_x(), Y0 + (text_rows() - 4) * cell_h(),
                   line, col_accent(), (int32_t)col_bg());
        text_small(set_x(), Y0 + (text_rows() - 1) * cell_h(),
                   L("Esc = back to Terminal",
                     "Esc = ターミナルへ戻る"),
                   col_dim(), (int32_t)col_bg());
    } else {
        const char *status = v.save_failed
            ? L("NOT saved (save failed)", "保存できませんでした (未保存)")
            : v.saved
            ? L("Saved to settings.txt", "settings.txtに保存しました")
            : "";
        draw_tail(
            status,
            L("Up/Down = select  Enter = change key  0 = reset all",
              "上下 = 選択  Enter = キー変更  0 = 全部リセット"),
            L("Changes save automatically  Tab = next page",
              "変更は自動保存  Tab = 次のページ"));
    }
}

/* ---- PIN ダイアログ (内蔵版 draw_pin_dialog の写し。
 * 影はゲストの描画 API に無いため描かない) ---- */
static int pin_pw(void) { return surf_w() * 3 / 5; }
static int pin_ph(void) { return 9 * cell_h(); }
static int pin_px(void) { return (surf_w() - pin_pw()) / 2; }
static int pin_py(void) { return (surf_h() - pin_ph()) / 2; }
static void draw_pin_dialog(void) {
    uint32_t panel = col_card();
    uint32_t fg = col_text();
    uint32_t acc = col_accent();
    int pw = pin_pw();
    int ph = pin_ph();
    int px = pin_px();
    int py = pin_py();
    gui_fill_round((uint32_t)px, (uint32_t)py, (uint32_t)pw,
                   (uint32_t)ph, UI_R_WIN, panel);
    gui_stroke_round((uint32_t)px, (uint32_t)py, (uint32_t)pw,
                     (uint32_t)ph, UI_R_WIN, col_border());
    text_small(px + 16, py + cell_h(),
               L("Admin PIN required", "管理者PINが必要です"), acc,
               (int32_t)panel);
    {
        int fx = px + 16;
        int fy = py + 2 * cell_h() + 6;
        int fw = pw - 32;
        gui_fill_round((uint32_t)fx, (uint32_t)fy, (uint32_t)fw,
                       (uint32_t)(cell_h() + 10), UI_R_CTL,
                       col_bg());
        gui_stroke_round((uint32_t)fx, (uint32_t)fy, (uint32_t)fw,
                         (uint32_t)(cell_h() + 10), UI_R_CTL,
                         col_border());
        char line[67];
        size_t p = 0;
        cat(line, sizeof(line), &p, L("PIN: ", "PIN: "));
        cat_masked(line, sizeof(line), &p, (int)v.pin_len);
        cat(line, sizeof(line), &p, "_");
        text_small(fx + 10, fy + 5, line, fg, (int32_t)col_bg());
    }
    if (v.pin_error) {
        text_small(px + 16, py + 4 * cell_h() + 8,
                   L("Wrong PIN.", "PINが違います"), acc,
                   (int32_t)panel);
    }
    {
        int bw = 110;
        int bh = cell_h() + 10;
        int by = py + ph - bh - 12;
        int bx1 = px + pw - 16 - bw * 2 - 10;
        int bx2 = px + pw - 16 - bw;
        gui_fill_round((uint32_t)bx1, (uint32_t)by, (uint32_t)bw,
                       (uint32_t)bh, UI_R_CTL, acc);
        const char *ok = L("Confirm", "確認");
        uint32_t ow = gui_text_aa_w(ok, (uint32_t)aa_px_body());
        text_small(bx1 + (bw - (int)ow) / 2, by + 5, ok,
                   rgb(0xFFFFFF), (int32_t)acc);
        uint32_t noface = gui_hover(bx2, by, bw, bh)
                              ? col_hover()
                              : col_bg();
        gui_fill_round((uint32_t)bx2, (uint32_t)by, (uint32_t)bw,
                       (uint32_t)bh, UI_R_CTL, noface);
        gui_stroke_round((uint32_t)bx2, (uint32_t)by, (uint32_t)bw,
                         (uint32_t)bh, UI_R_CTL, col_border());
        const char *no = L("Cancel", "中止");
        uint32_t nw = gui_text_aa_w(no, (uint32_t)aa_px_body());
        text_small(bx2 + (bw - (int)nw) / 2, by + 5, no, fg,
                   (int32_t)noface);
    }
    text_small(px + 16, py + ph - cell_h() - 12,
               L("Enter = confirm  Esc = cancel",
                 "Enter = 確認  Esc = 中止"),
               col_dim(), (int32_t)panel);
}

/* ---- アカウントページ ---- */
static void acct_draw_field(int row, const char *label, int len,
                            const char *value, int active,
                            int masked) {
    char line[96];
    size_t p = 0;
    cat(line, sizeof(line), &p, label);
    cat(line, sizeof(line), &p, " ");
    if (masked) {
        cat_masked(line, sizeof(line), &p, len);
    } else {
        cat(line, sizeof(line), &p, value);
    }
    if (active) {
        cat(line, sizeof(line), &p, "_");
    }
    line[p] = '\0';
    int x0 = set_x();
    int fy = Y0 + row * cell_h() - 4;
    int fw = set_right() - x0;
    gui_fill_round((uint32_t)x0, (uint32_t)fy, (uint32_t)fw,
                   (uint32_t)(cell_h() + 8), UI_R_CTL, col_card());
    gui_stroke_round((uint32_t)x0, (uint32_t)fy, (uint32_t)fw,
                     (uint32_t)(cell_h() + 8), UI_R_CTL,
                     active ? col_accent() : col_border());
    text_small(x0 + 12, fy + 4, line, col_text(),
               (int32_t)col_card());
}
static void acct_draw_action(int row, const char *line,
                             int active) {
    int x0 = set_x();
    int fy = Y0 + row * cell_h() - 4;
    int fw = set_right() - x0;
    gui_fill_round((uint32_t)x0, (uint32_t)fy, (uint32_t)fw,
                   (uint32_t)(cell_h() + 8), UI_R_CTL,
                   active ? col_accent() : col_card());
    if (!active) {
        gui_stroke_round((uint32_t)x0, (uint32_t)fy, (uint32_t)fw,
                         (uint32_t)(cell_h() + 8), UI_R_CTL,
                         col_border());
    }
    text_small(x0 + 12, fy + 4, line,
               active ? rgb(0xFFFFFF) : col_text(),
               active ? (int32_t)col_accent()
                      : (int32_t)col_card());
}
static void draw_acct_form(void) {
    uint32_t bg = col_bg();
    uint32_t acc = col_accent();
    int x0 = set_x();
    int y0 = Y0;
    if (v.acct_mode == 1) {
        text_small(x0, y0, L("Add user", "ユーザーを追加"), acc,
                   (int32_t)bg);
        acct_draw_field(2, L("Name:", "名前:"), 0, v.acct_name,
                        v.acct_field == 0, 0);
        acct_draw_field(3, L("PIN:", "PIN:"), (int)v.pin1_len,
                        NULL, v.acct_field == 1, 1);
        acct_draw_field(4, L("Confirm PIN:", "PIN (確認):"),
                        (int)v.pin2_len, NULL, v.acct_field == 2,
                        1);
        char line[80];
        size_t p = 0;
        cat(line, sizeof(line), &p, L("Role: ", "役割: "));
        cat(line, sizeof(line), &p,
            v.acct_role_admin ? L("Admin", "管理者")
                              : L("User", "一般ユーザー"));
        cat(line, sizeof(line), &p,
            L("  (Left/Right)", "  (左右キー)"));
        acct_draw_action(5, line, v.acct_field == 3);
        acct_draw_action(7, L("[ Add user ]", "[ ユーザーを追加 ]"),
                         v.acct_field == 4);
    } else {
        char title[80];
        size_t p = 0;
        cat(title, sizeof(title), &p,
            L("Change PIN: ", "PINを変更: "));
        cat(title, sizeof(title), &p, v.acct_target);
        text_small(x0, y0, title, acc, (int32_t)bg);
        acct_draw_field(2, L("New PIN:", "新しいPIN:"),
                        (int)v.pin1_len, NULL, v.acct_field == 0,
                        1);
        acct_draw_field(3, L("Confirm PIN:", "PIN (確認):"),
                        (int)v.pin2_len, NULL, v.acct_field == 1,
                        1);
        acct_draw_action(5, L("[ Change PIN ]", "[ PINを変更 ]"),
                         v.acct_field == 2);
    }
    draw_tail(v.acct_status,
              L("Tab = next field  Enter = next / submit",
                "Tab = 次の欄  Enter = 次へ / 実行"),
              "");
}
static void draw_accounts(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_accent();
    uint32_t dim = col_dim();
    int x0 = set_x();
    int y0 = Y0;
    if (v.acct_mode == 1 || v.acct_mode == 2) {
        draw_acct_form();
        return;
    }
    if (v.acct_mode == 3) {
        text_title(x0, y0, L("Settings - Accounts",
                             "設定 - アカウント"),
                   acc, (int32_t)bg);
        char line[96];
        size_t p = 0;
        cat(line, sizeof(line), &p, L("Delete user '", "ユーザー「"));
        cat(line, sizeof(line), &p, v.acct_target);
        cat(line, sizeof(line), &p, L("'?", "」を削除しますか？"));
        text_small(x0, y0 + 2 * cell_h(), line, fg, (int32_t)bg);
        draw_tail(v.acct_status,
                  L("Enter = delete  Esc = cancel",
                    "Enter = 削除  Esc = 中止"),
                  L("Tab = Security page",
                    "Tab = セキュリティのページ"));
        return;
    }
    if (v.acct_mode == 4) {
        text_title(x0, y0, L("Settings - Accounts",
                             "設定 - アカウント"),
                   acc, (int32_t)bg);
        char line[96];
        size_t p = 0;
        cat(line, sizeof(line), &p,
            L("TOTP secret for ", "TOTPの秘密: "));
        cat(line, sizeof(line), &p, v.acct_target);
        text_small(x0, y0 + 2 * cell_h(), line, fg, (int32_t)bg);
        text_small(x0, y0 + 3 * cell_h(), v.acct_totp_secret, acc,
                   (int32_t)bg);
        text_small(x0, y0 + 5 * cell_h(),
                   L("Enter it in your authenticator app.",
                     "認証アプリにこの秘密を入力してください"),
                   dim, (int32_t)bg);
        draw_tail(v.acct_status,
                  L("Any key = back", "キー入力で戻ります"),
                  L("Tab = Security page",
                    "Tab = セキュリティのページ"));
        return;
    }
    page_begin();
    int total = (int)v.user_count + 2;
    int cy = 0;
    cy = set_title(cy, L("Settings - Accounts", "設定 - アカウント"));
    {
        char line[134];
        size_t p = 0;
        cat(line, sizeof(line), &p, L("Signed in as: ", "ログイン中: "));
        cat(line, sizeof(line), &p, v.user_name);
        cat(line, sizeof(line), &p, " (");
        cat(line, sizeof(line), &p,
            v.is_guest ? L("guest", "ゲスト")
                       : v.is_admin ? L("admin", "管理者")
                                    : L("user", "一般ユーザー"));
        cat(line, sizeof(line), &p, ")");
        int sy = Y0 + cy - g_scroll;
        text_small(g_cx, sy, line, dim, (int32_t)bg);
        cy += cell_h() + 8;
    }
    for (int i = 0; i < total; i++) {
        char label[67];
        char desc[67];
        char value[32];
        size_t p = 0;
        size_t d = 0;
        size_t val = 0;
        if (i == 0) {
            cat(label, sizeof(label), &p, "admin");
            cat(desc, sizeof(desc), &d,
                L("primary account", "主アカウント"));
            cat(value, sizeof(value), &val, L("TOTP: ", "TOTP: "));
            cat(value, sizeof(value), &val,
                v.acct_admin_totp ? L("on", "オン")
                                  : L("off", "オフ"));
        } else if (i <= (int)v.user_count) {
            cat(label, sizeof(label), &p, v.user_names[i - 1]);
            cat(desc, sizeof(desc), &d,
                v.user_is_admin[i - 1] ? L("admin", "管理者")
                                       : L("user", "一般ユーザー"));
            cat(value, sizeof(value), &val, L("TOTP: ", "TOTP: "));
            cat(value, sizeof(value), &val,
                v.user_totp[i - 1] ? L("on", "オン")
                                   : L("off", "オフ"));
        } else {
            cat(label, sizeof(label), &p,
                L("Add user", "ユーザーを追加"));
            cat(value, sizeof(value), &val, "+");
        }
        label[p] = '\0';
        desc[d] = '\0';
        value[val] = '\0';
        cy = set_row_card(i, cy, (int)v.acct_selected == i, label,
                          d > 0 ? desc : NULL, value);
    }
    page_end(cy);
    const char *hints;
    if (!v.is_admin) {
        hints = v.is_guest
                    ? L("Guests cannot manage users.",
                        "ゲストはユーザーを管理できません")
                    : L("Admin only: view only on this page.",
                        "管理者のみ: このページは見るだけです");
    } else {
        hints = L("Enter = add  p = PIN  d = delete  t = TOTP",
                  "Enter = 追加  p = PIN変更  d = 削除  t = TOTP");
    }
    draw_tail(v.acct_status, hints,
              L("Tab = Security page", "Tab = セキュリティのページ"));
}

/* ---- セキュリティページ ---- */
static const char *sec_app_name(int i) {
    static const char *const names[134] = {
        "terminal", "files", "settings", "browser",
        "notes", "calendar", "photos", "music",
        "cards", "shooter", "sheet", "video",
        "installer", "mail", "docs", "slides",
        "contacts", "editor", "paint", "store",
        "notifications", "clock", "recorder", "camera",
        "policy", "taskmgr", "auditviewer", "diskmgmt", "devmgr",
        "perfmon", "prismsecurity", "calculator", "backup", "prismv",
        "archive", "todo", "timetracker", "gantt",
        "mindmap", "diagram", "bizcard", "invoice",
        "pdfview", "pdfedit", "codeedit", "regex",
        "jsonxml", "hexedit", "diffview", "encode",
        "apiclient", "dbbrowser", "gitclient",
        "pcapview",
        "startup",
        "uninstaller",
        "diskusage",
        "filesearch",
        "dupfinder",
        "shredder",
        "sysinfo",
        "fontmgr",
        "scheduler",
        "cliphist",
        "vault",
        "pwgen",
        "filecrypt",
        "totpapp",
        "certmgr", "firewall", "seccheck", "usbkey",
        "auditreport", "secnotes", "vnc", "ftp", "speed", "portscan", "dnslook", "wol", "share", "traffic", "download", "connlist", "videdit", "audedit", "screc", "shotedit", "imgconv", "imgshrink", "photoedit", "tagedit", "podcast", "medialib", "svgedit", "pixeledit", "palette", "watermark", "mosaic", "gifanim", "qrcode", "barcode", "model3d", "colorpick", "dict", "flashcard", "srs", "funcgraph", "unitconv", "ptable", "worldmap", "typing", "proglearn", "books", "reader", "magnify", "oskapp", "transcribe", "keyremap", "cvdsim", "pointer", "braille", "captions", "gesture", "kakeibo", "health", "recipe", "weather", "offmap", "worldclock", "pomodoro", "roulette", "epub", "boardgames"};
    if (i < 0 || i >= 134) {
        return "";
    }
    return names[i];
}
static void draw_security(void) {
    page_begin();
    int cy = 0;
    cy = set_title(cy, L("Settings - Security", "設定 - セキュリティ"));
    cy = set_row_card(0, cy, v.sec_selected == 0,
                      L("External media (USB)", "外部メディア (USB)"),
                      L("Takes effect at next boot", "次回起動から有効"),
                      v.sec_usb ? L("blocked", "禁止")
                                : L("allowed", "許可"));
    {
        char num[12];
        size_t p = 0;
        cat_uint(num, sizeof(num), &p, v.sec_pin_min);
        num[p] = '\0';
        cy = set_row_card(1, cy, v.sec_selected == 1,
                          L("PIN minimum length", "PINの最小長"),
                          L("Click or Left/Right = change", "クリックまたは左右キーで変更"),
                          num);
    }
    cy = set_toggle_card(2, cy, v.sec_selected == 2,
                         L("PIN requires a digit", "PINに数字を必須"),
                         NULL, (int)v.sec_pin_digit);
    {
        char num[12];
        size_t p = 0;
        cat_uint(num, sizeof(num), &p, v.sec_lock_attempts);
        num[p] = '\0';
        cy = set_row_card(3, cy, v.sec_selected == 3,
                          L("Lockout attempts", "ロックアウトまでの回数"),
                          L("Click or Left/Right = change", "クリックまたは左右キーで変更"),
                          num);
    }
    {
        char num[12];
        size_t p = 0;
        cat_uint(num, sizeof(num), &p, v.sec_lock_seconds);
        num[p] = '\0';
        cy = set_row_card(4, cy, v.sec_selected == 4,
                          L("Lockout seconds", "ロックアウト秒数"),
                          L("Click or Left/Right = change", "クリックまたは左右キーで変更"),
                          num);
    }
    cy = set_row_card(5, cy, v.sec_selected == 5,
                      L("Save security settings", "セキュリティ設定を保存"),
                      v.sec_dirty ? L("Unsaved changes", "未保存の変更があります")
                                  : NULL,
                      v.sec_dirty ? "*" : NULL);
    cy = set_section(cy, L("App allowlist (Space = allow/deny)",
                           "アプリ許可リスト (スペース = 許可/拒否)"));
    for (int i = 0; i < 134; i++) {
        cy = set_row_card(6 + i, cy, (int)v.sec_selected == 6 + i,
                          sec_app_name(i),
                          (i == 0 || i == 1 || i == 2)
                              ? L("cannot be denied", "拒否できません")
                              : NULL,
                          v.desk_allowed[i] ? L("allowed", "許可")
                                            : L("denied", "拒否"));
    }
    page_end(cy);
    const char *hints = v.is_admin
                            ? L("Up/Down = select  Left/Right = change",
                                "上下 = 選択  左右 = 変更")
                            : L("Admin only: view only on this page.",
                                "管理者のみ: このページは見るだけです");
    draw_tail(v.sec_status, hints,
              L("Tab = Updates page", "Tab = 更新のページ"));
}

/* ---- 更新ページ ---- */
#define SHELL_UPDATE_AVAILABLE 1
static void draw_updates(void) {
    page_begin();
    int info_h = 3 * cell_h() + 24;
    int cy = 0;
    cy = set_title(cy, L("Settings - Updates", "設定 - 更新"));
    {
        int sy = set_info_card(cy, info_h);
        if (sy >= 0) {
            char line[160];
            size_t p = 0;
            cat(line, sizeof(line), &p,
                L("Current version: ", "現在のバージョン: "));
            cat(line, sizeof(line), &p, v.prism_version);
            set_text(g_cx + UI_CARD_PAD, sy + 12, line,
                     col_text());
            p = 0;
            cat(line, sizeof(line), &p,
                L("Server: ", "サーバー: "));
            if (v.update_host[0] == '\0') {
                cat(line, sizeof(line), &p,
                    L("(not configured)", "(未設定)"));
            } else {
                cat(line, sizeof(line), &p, v.update_host);
                cat(line, sizeof(line), &p, " ");
                cat(line, sizeof(line), &p, v.update_path);
            }
            set_text(g_cx + UI_CARD_PAD, sy + 12 + cell_h(), line,
                     col_text());
            p = 0;
            cat(line, sizeof(line), &p,
                L("Update state: ", "更新の状態: "));
            if (v.upd_interrupted) {
                cat(line, sizeof(line), &p,
                    L("interrupted (previous update did not finish)",
                      "中断 (前回の更新が終わっていません)"));
            } else {
                cat(line, sizeof(line), &p, L("idle", "通常"));
            }
            set_text(g_cx + UI_CARD_PAD, sy + 12 + 2 * cell_h(),
                     line, col_dim());
        }
        cy += info_h + UI_CARD_GAP;
    }
    cy = set_row_card(0, cy, v.upd_selected == 0,
                      L("Check for updates", "更新を確認"), NULL,
                      NULL);
    cy = set_toggle_card(1, cy, v.upd_selected == 1,
                         L("Auto security updates",
                           "セキュリティ更新の自動適用"),
                         NULL, (int)v.auto_security);
    cy = set_row_card(2, cy, v.upd_selected == 2,
                      L("Channel", "チャンネル"), NULL,
                      v.update_channel ? L("beta", "ベータ")
                                        : L("stable", "安定版"));
    {
        const char *val = NULL;
        if (v.upd_check_rc == SHELL_UPDATE_AVAILABLE) {
            val = v.upd_version;
        }
        cy = set_row_card(3, cy, v.upd_selected == 3,
                          L("Apply update", "更新を適用"), NULL, val);
    }
    cy = set_row_card(4, cy, v.upd_selected == 4,
                      L("Roll back", "巻き戻し"), NULL, NULL);
    {
        int sy = Y0 + cy - g_scroll;
        int row = 0;
        if (v.upd_check_rc == SHELL_UPDATE_AVAILABLE) {
            char line[134];
            size_t p = 0;
            cat(line, sizeof(line), &p,
                L("Update available: ", "更新があります: "));
            cat(line, sizeof(line), &p, v.upd_version);
            cat(line, sizeof(line), &p, " (");
            cat(line, sizeof(line), &p, v.upd_type);
            cat(line, sizeof(line), &p, ", ");
            cat(line, sizeof(line), &p, v.upd_channel);
            cat(line, sizeof(line), &p, ")");
            text_small(g_cx, sy + row * cell_h(), line, col_text(),
                       (int32_t)col_bg());
            row++;
            if (v.upd_has_kernel) {
                text_small(
                    g_cx, sy + row * cell_h(),
                    L("This update includes a kernel update (reboot after applying).",
                      "カーネルの更新を含みます (適用後に再起動)"),
                    col_dim(), (int32_t)col_bg());
                row++;
            }
        }
        text_small(g_cx, sy + row * cell_h(),
                   L("Restore points:", "復元ポイント:"),
                   col_dim(), (int32_t)col_bg());
        row++;
        if (v.upd_snap_count == 0) {
            text_small(g_cx, sy + row * cell_h(),
                       L("(none)", "(なし)"), col_text(),
                       (int32_t)col_bg());
            row++;
        } else {
            for (uint32_t i = 0; i < v.upd_snap_count; i++) {
                text_small(g_cx, sy + row * cell_h(),
                           v.upd_snaps[i], col_text(),
                           (int32_t)col_bg());
                row++;
            }
        }
        cy += row * cell_h() + 8;
    }
    page_end(cy);
    draw_tail(v.upd_status,
              L("Up/Down = select  Enter = run",
                "上下 = 選択  Enter = 実行"),
              L("Tab = Appearance page", "Tab = 見た目のページ"));
}

/* ---- 時計ページ ---- */
static void draw_clock_page(void) {
    page_begin();
    int cy = 0;
    cy = set_title(cy, L("Settings - Clock", "設定 - 時計"));
    {
        char line[67];
        size_t p = 0;
        cat(line, sizeof(line), &p,
            L("Now (RTC): ", "現在 (RTC): "));
        cat(line, sizeof(line), &p, v.clk_now);
        int sy = Y0 + cy - g_scroll;
        text_small(g_cx, sy, line, col_text(), (int32_t)col_bg());
        cy += cell_h() + 8;
    }
    {
        char line[32];
        size_t p = 0;
        while (v.clk_buf[p] != '\0' && p + 1 < sizeof(line)) {
            line[p] = v.clk_buf[p];
            p++;
        }
        if (v.clk_row == 0 && p + 1 < sizeof(line)) {
            line[p++] = '_';
        }
        line[p] = '\0';
        cy = set_field_card(0, cy, v.clk_row == 0,
                            L("Date/time:", "日時:"), line);
    }
    {
        char line[67];
        size_t p = 0;
        cat(line, sizeof(line), &p, "UTC");
        int tz = v.tz_offset;
        line[p++] = tz < 0 ? '-' : '+';
        if (tz < 0) {
            tz = -tz;
        }
        fmt2(line + p, tz / 60);
        p += 2;
        line[p++] = ':';
        fmt2(line + p, tz % 60);
        p += 2;
        line[p] = '\0';
        cy = set_row_card(1, cy, v.clk_row == 1,
                          L("Timezone:", "タイムゾーン:"),
                          L("Left/Right = change by 30 min (saved)",
                            "左右 = 30分ずつ変更 (自動保存)"),
                          line);
    }
    cy = set_row_card(2, cy, v.clk_row == 2,
                      L("Sync with NTP", "NTP で同期"), NULL, NULL);
    page_end(cy);
    draw_tail(v.clk_status,
              L("Up/Down = select  Enter = run",
                "上下 = 選択  Enter = 実行"),
              L("Tab = Appearance page", "Tab = 見た目のページ"));
}

/* ---- ネットワークページ ---- */
/* aa_truncate 相当: 幅に収まるよう文字列を切る。 */
static void clip_text(char *dst, size_t cap, const char *src,
                      int maxw) {
    size_t p = 0;
    while (src[p] != '\0' && p + 1 < cap) {
        dst[p] = src[p];
        p++;
    }
    dst[p] = '\0';
    /* 幅を超える分を文字単位で落とす (内蔵版 aa_truncate
     * と同じ: コードポイント幅の累積で判断)。 */
    int x = 0;
    size_t i = 0;
    size_t last = 0;
    while (dst[i] != '\0') {
        /* UTF-8 の先行バイトからバイト数を出す。 */
        unsigned char c = (unsigned char)dst[i];
        int nb = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        char tmp[8];
        int t = 0;
        for (int k = 0; k < nb && dst[i + k] != '\0'; k++) {
            tmp[t++] = dst[i + k];
        }
        tmp[t] = '\0';
        int adv = (int)gui_text_aa_w(tmp, (uint32_t)aa_px_body());
        if (x + adv > maxw) {
            break;
        }
        x += adv;
        i += (size_t)nb;
        last = i;
    }
    dst[last] = '\0';
}
static int wifi_saved_card(int id, int cy, int selected, int idx) {
    int h = set_card_h();
    int sy = set_info_card(cy, h);
    if (sy >= 0) {
        int del_w = 84;
        int del_x = g_cx + g_cw - UI_CARD_PAD - del_w;
        int del_y = sy + (h - 34) / 2;
        hit_push_xy(del_x, del_y, del_w, 34, id, 1);
        hit_push(sy, h, id, 0);
        int lx = g_cx + UI_CARD_PAD + 8;
        int tw = del_x - lx - 12;
        {
            char clip[40];
            clip_text(clip, sizeof(clip), v.saved_ssid[idx], tw);
            set_text(lx, sy + 10, clip, col_text());
        }
        char desc[96];
        size_t p = 0;
        desc[0] = '\0';
        cat(desc, sizeof(desc), &p,
            v.saved_connected[idx] ? L("Connected", "接続済み")
                                    : L("Saved", "保存済み"));
        cat(desc, sizeof(desc), &p, "  ");
        cat(desc, sizeof(desc), &p,
            v.saved_secured[idx]
                ? (v.saved_has_psk[idx]
                       ? L("Password saved", "パスワード保存済み")
                       : L("Password not saved", "パスワード未保存"))
                : L("Open network", "オープンなネットワーク"));
        {
            char clip[96];
            clip_text(clip, sizeof(clip), desc, tw);
            set_text(lx, sy + 10 + cell_h() + 6, clip,
                     col_dim());
        }
        int hov = gui_hover(del_x, del_y, del_w, 34);
        uint32_t del_bg = hov ? col_hover() : col_bg();
        gui_fill_round((uint32_t)del_x, (uint32_t)del_y,
                       (uint32_t)del_w, 34, UI_R_CTL, del_bg);
        gui_stroke_round((uint32_t)del_x, (uint32_t)del_y,
                         (uint32_t)del_w, 34, UI_R_CTL,
                         col_border());
        const char *del = L("Remove", "削除");
        text_small(del_x + (del_w - set_text_w(del)) / 2,
                   del_y + 7, del, col_text(), (int32_t)del_bg);
        if (selected) {
            fill_round_clip(g_cx, sy, 6, h, 3, col_accent());
            gui_stroke_round((uint32_t)g_cx, (uint32_t)sy,
                             (uint32_t)g_cw, (uint32_t)h, UI_R_WIN,
                             col_accent());
        }
    }
    return cy + h + UI_CARD_GAP;
}
static void draw_network(void) {
    page_begin();
    int cy = 0;
    cy = set_title(cy, L("Settings - Network", "設定 - ネットワーク"));
    {
        int sy = Y0 + cy - g_scroll;
        text_small(g_cx, sy, v.net_cur, col_dim(),
                   (int32_t)col_bg());
        cy += cell_h() + 8;
    }
    const char *labels[6] = {
        L("Mode:", "方式:"),
        L("IP address:", "IPアドレス:"),
        L("Subnet mask:", "サブネットマスク:"),
        L("Gateway:", "ゲートウェイ:"),
        L("DNS server:", "DNSサーバ:"),
        L("Apply", "適用する"),
    };
    for (int r = 0; r < 6; r++) {
        if (r == 0) {
            cy = set_row_card(0, cy, v.net_row == 0, labels[0],
                              NULL,
                              v.net_mode_static
                                  ? L("Static IP", "固定IP")
                                  : L("DHCP (automatic)",
                                      "DHCP (自動)"));
        } else if (r == 5) {
            cy = set_row_card(5, cy, v.net_row == 5, labels[5],
                              NULL, NULL);
        } else {
            char val[20];
            size_t p = 0;
            cat(val, sizeof(val), &p, v.net_fields[r - 1]);
            if ((int)v.net_row == r) {
                cat(val, sizeof(val), &p, "_");
            }
            val[p] = '\0';
            cy = set_field_card_dim(r, cy, (int)v.net_row == r,
                                    labels[r], val,
                                    !v.net_mode_static);
        }
    }
    cy = set_section(cy, L("Widget feeds", "ウィジェットのフィード"));
    {
        const char *flabels[2] = {
            L("Weather feed:", "天気フィード:"),
            L("News feed:", "ニュースフィード:"),
        };
        for (int r = 0; r < 2; r++) {
            char val[134];
            size_t p = 0;
            cat(val, sizeof(val), &p, v.net_feed_fields[r]);
            if ((int)v.net_row == 6 + r) {
                cat(val, sizeof(val), &p, "_");
            }
            val[p] = '\0';
            cy = set_field_card(6 + r, cy, (int)v.net_row == 6 + r,
                                flabels[r], val);
        }
    }
    cy = set_section(cy, L("Wi-Fi", "Wi-Fi"));
    cy = set_toggle_card(8, cy, v.net_row == 8, L("Wi-Fi", "Wi-Fi"),
                         v.wifi_state_text, (int)v.wifi_enabled);
    if (v.wifi_note > 0) {
        const char *note =
            v.wifi_note == 1
                ? L("No Wi-Fi hardware found. Wired networking is available.",
                    "Wi-Fi ハードウェアが見つかりません。有線ネットワークは使えます。")
                : v.wifi_note == 2
                      ? L("Wi-Fi is off. Turn it on to see networks.",
                          "Wi-Fi はオフです。オンにするとネットワークが表示されます。")
                      : L("No networks found.",
                          "ネットワークが見つかりません。");
        int sy = Y0 + cy - g_scroll;
        if (sy >= Y0 - cell_h() && sy < surf_h() - cell_h()) {
            char clip[134];
            clip_text(clip, sizeof(clip), note, g_cw);
            text_small(g_cx, sy, clip, col_dim(),
                       (int32_t)col_bg());
        }
        cy += cell_h() + 8;
    }
    if (v.wifi_hw && v.wifi_enabled) {
        for (uint32_t i = 0; i < v.scan_count; i++) {
            char desc[96];
            size_t p = 0;
            desc[0] = '\0';
            cat(desc, sizeof(desc), &p, L("Signal ", "信号 "));
            char num[8];
            size_t q = 0;
            int sv = v.scan_signal[i];
            if (sv >= 100) {
                num[q++] = '1';
                num[q++] = '0';
                num[q++] = '0';
            } else {
                if (sv >= 10) {
                    num[q++] = (char)('0' + sv / 10);
                }
                num[q++] = (char)('0' + sv % 10);
            }
            num[q] = '\0';
            cat(desc, sizeof(desc), &p, num);
            cat(desc, sizeof(desc), &p, "%  ");
            cat(desc, sizeof(desc), &p,
                v.scan_secured[i] ? L("Secured", "暗号化あり")
                                  : L("Open", "オープン"));
            const char *val = NULL;
            if (v.scan_connected[i]) {
                val = L("Connected", "接続済み");
            } else if (v.scan_saved[i]) {
                val = L("Saved", "保存済み");
            }
            cy = set_row_card(9 + (int)i, cy,
                              (int)v.net_row == 9 + (int)i,
                              v.scan_ssid[i], desc, val);
        }
    }
    cy = set_row_card((int)v.other_row, cy,
                      (int)v.net_row == (int)v.other_row,
                      L("Other network...", "その他のネットワーク..."),
                      L("Enter a network name (SSID) manually",
                        "ネットワーク名 (SSID) を手入力して接続"),
                      NULL);
    for (uint32_t i = 0; i < v.saved_count; i++) {
        cy = wifi_saved_card((int)v.saved_base + (int)i, cy,
                             (int)v.net_row ==
                                 (int)v.saved_base + (int)i,
                             (int)i);
    }
    if (!v.is_admin) {
        int sy = Y0 + cy - g_scroll;
        text_small(g_cx, sy,
                   L("Admin only", "管理者のみ変更できます"),
                   col_accent(), (int32_t)col_bg());
        cy += cell_h() + 8;
    }
    page_end(cy);
    draw_tail(v.net_status_msg,
              L("Up/Down = select  Enter = run  X = remove saved network",
                "上下 = 選択  Enter = 実行  X = 保存済みを削除"),
              L("Tab = next page", "Tab = 次のページ"));
}

/* ---- 管理ページ ---- */
static int adm_hit_x[ADM_HIT_MAX];
static int adm_hit_y[ADM_HIT_MAX];
static int adm_hit_w[ADM_HIT_MAX];
static int adm_hit_h[ADM_HIT_MAX];
static int adm_hit_id[ADM_HIT_MAX];
static int adm_hit_n;
static int adm_cy;
static const char *adm_tab_label(int i) {
    switch (i) {
    case 0:
        return L("FDE", "暗号化");
    case 1:
        return L("Snapshots", "復元");
    case 2:
        return L("Audit log", "監査ログ");
    case 3:
        return L("Drivers", "ドライバ");
    default:
        return L("Firewall", "ファイアウォール");
    }
}
static void adm_card(int id, const char *title, const char *value,
                     int selected, int dim_title) {
    int h = set_card_h();
    int top = (int)v.adm_body_top;
    int y = top + adm_cy - (int)v.adm_scroll;
    int x = set_x();
    int w = set_right() - set_x();
    if (y + h > top && y < top + (int)v.adm_body_h) {
        /* 本文領域で上下を切り取る。 */
        int fy = y < top ? top : y;
        int fb = y + h > top + (int)v.adm_body_h
                     ? top + (int)v.adm_body_h
                     : y + h;
        gui_fill((uint32_t)x, (uint32_t)fy, (uint32_t)w,
                 (uint32_t)(fb - fy), col_card());
        if (fy == y && fb == y + h) {
            gui_stroke_round((uint32_t)x, (uint32_t)y,
                             (uint32_t)w, (uint32_t)h, UI_R_CTL,
                             selected ? col_accent()
                                      : col_border());
        }
        if (selected) {
            gui_fill((uint32_t)x, (uint32_t)fy, 6,
                     (uint32_t)(fb - fy), col_accent());
        }
        int tx = x + UI_CARD_PAD;
        if (value != NULL) {
            text_small(tx, y + 10, title,
                       dim_title ? col_dim() : col_text(), -1);
            text_small(tx, y + 10 + cell_h(), value, col_dim(),
                       -1);
        } else {
            text_small(tx, y + (h - cell_h()) / 2, title,
                       dim_title ? col_dim() : col_text(), -1);
        }
        if (id >= 0 && adm_hit_n < ADM_HIT_MAX) {
            int i = adm_hit_n++;
            adm_hit_x[i] = x;
            adm_hit_y[i] = y;
            adm_hit_w[i] = w;
            adm_hit_h[i] = h;
            adm_hit_id[i] = id;
        }
    }
    adm_cy += h + UI_CARD_GAP;
}
static void adm_note(const char *text) {
    int top = (int)v.adm_body_top;
    int y = top + adm_cy - (int)v.adm_scroll;
    if (y + cell_h() > top && y < top + (int)v.adm_body_h) {
        text_small(set_x(), y, text, col_dim(), -1);
    }
    adm_cy += cell_h() + UI_CARD_GAP;
}
static void draw_admin(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_accent();
    int x0 = set_x();
    int y0 = Y0;
    text_title(x0, y0, L("Settings - Administration",
                         "設定 - 管理"),
               fg, (int32_t)bg);
    {
        int tx = x0;
        int ty = y0 + ui_title_h() + 12;
        int px = 16 * scale_now();
        (void)px;
        for (int i = 0; i < 5; i++) {
            int w = set_text_w(adm_tab_label(i)) + 24;
            int sel = (int)v.adm_section == i;
            gui_fill_round((uint32_t)tx, (uint32_t)ty,
                           (uint32_t)w, 32, 16,
                           sel ? acc : col_card());
            if (!sel) {
                gui_stroke_round((uint32_t)tx, (uint32_t)ty,
                                 (uint32_t)w, 32, 16,
                                 col_border());
            }
            gui_text_aa_b((uint32_t)(tx + 12),
                          (uint32_t)(ty + (32 - 16 * scale_now()) /
                                          2),
                          adm_tab_label(i),
                          sel ? rgb(0xFFFFFF) : fg, -1,
                          (uint32_t)aa_px_body(), 0);
            tx += w + 8;
        }
    }
    adm_hit_n = 0;
    adm_cy = 0;
    if (v.adm_form) {
        const char *labels[2] = {
            L("New passphrase:", "新しいパスフレーズ:"),
            L("Confirm:", "確認:")};
        int fields = v.adm_form == 1 ? 2 : 1;
        if (v.adm_form == 2) {
            labels[0] = L("Disk passphrase:",
                          "ディスクパスフレーズ:");
        }
        for (int f = 0; f < fields; f++) {
            char stars[67];
            int n = f == 0 ? (int)v.pass1_len : (int)v.pass2_len;
            int p = 0;
            for (int i = 0; i < n && p < 60; i++) {
                stars[p++] = '*';
            }
            if ((int)v.adm_field == f) {
                stars[p++] = '_';
            }
            stars[p] = '\0';
            adm_card(f, labels[f], stars,
                     (int)v.adm_field == f, 0);
        }
        adm_note(L("Tab = next field  Enter = continue  "
                   "Esc = cancel",
                   "Tab = 次の欄  Enter = 進む  Esc = 中止"));
    } else if (v.adm_section == 0) {
        const char *st;
        if (!v.fde_disk) {
            st = L("No disk.", "ディスクがありません");
        } else if (!v.fde_present) {
            st = L("Full-disk encryption: off",
                   "ディスク全体の暗号化: オフ");
        } else if (v.fde_unlocked) {
            st = L("Full-disk encryption: on (unlocked)",
                   "ディスク全体の暗号化: オン (解除済み)");
        } else {
            st = L("Full-disk encryption: on (locked)",
                   "ディスク全体の暗号化: オン (ロック中)");
        }
        adm_card(-1, st, NULL, 0, 0);
        if (v.fde_migration == 1) {
            adm_card(-1,
                     L("Encryption setup incomplete; resumes "
                       "at unlock.",
                       "暗号化の途中です。解除時に再開します"),
                     NULL, 0, 1);
        } else if (v.fde_migration == 2) {
            adm_card(-1,
                     L("Encryption removal incomplete; resumes "
                       "at unlock.",
                       "暗号化解除の途中です。解除時に再開します"),
                     NULL, 0, 1);
        }
        const char *act = !v.fde_present
            ? L("Enable encryption...", "暗号化を有効にする...")
            : (v.fde_unlocked
                   ? L("Disable encryption...",
                       "暗号化を解除する...")
                   : L("(locked)", "(ロック中)"));
        adm_card(0, act, NULL, v.adm_selected == 0, 0);
        if (v.adm_recovery[0] != '\0') {
            char rl[67];
            size_t p = 0;
            cat(rl, sizeof(rl), &p,
                L("Recovery key: ", "回復キー: "));
            cat(rl, sizeof(rl), &p, v.adm_recovery);
            rl[p] = '\0';
            adm_card(-1, rl, NULL, 0, 1);
        }
    } else if (v.adm_section == 1) {
        for (uint32_t i = 0; i < v.adm_snap_count; i++) {
            char line[96];
            size_t p = 0;
            cat(line, sizeof(line), &p, v.adm_snap_names[i]);
            line[p++] = ' ';
            line[p++] = ' ';
            cat(line, sizeof(line), &p, v.adm_snap_ts[i]);
            line[p] = '\0';
            adm_card((int)i, line, NULL,
                     (int)v.adm_selected == (int)i, 0);
        }
        if (v.adm_snap_count == 0) {
            adm_card(-1, L("(no restore points)",
                           "(復元ポイントなし)"),
                     NULL, 0, 1);
        }
        adm_card((int)v.adm_snap_count,
                 L("Create restore point", "復元ポイントを作成"),
                 NULL, (int)v.adm_selected == (int)v.adm_snap_count,
                 0);
        adm_note(L("Enter = restore / create  D = delete",
                   "Enter = 復元 / 作成  D = 削除"));
    } else if (v.adm_section == 2) {
        int x = set_x();
        int w = set_right() - set_x();
        int top = (int)v.adm_body_top;
        int h = (int)v.adm_body_h;
        gui_fill_round((uint32_t)x, (uint32_t)top, (uint32_t)w,
                       (uint32_t)h, UI_R_CTL, col_card());
        gui_stroke_round((uint32_t)x, (uint32_t)top, (uint32_t)w,
                         (uint32_t)h, UI_R_CTL, col_border());
        int ly = top + 10;
        if (v.audit_sealed) {
            text_small(x + UI_CARD_PAD, ly,
                       L("Audit log is sealed until login.",
                         "監査ログはログインまで封印されています"),
                       fg, -1);
        } else {
            char vline[96];
            size_t p = 0;
            cat(vline, sizeof(vline), &p,
                L("Chain: ", "チェーン: "));
            const char *vs = v.audit_rc == 0
                                 ? L("OK", "正常")
                                 : (v.audit_rc == -1
                                        ? L("BROKEN (tampered?)",
                                            "破損 (改ざん?)")
                                        : L("format broken",
                                            "形式が壊れています"));
            cat(vline, sizeof(vline), &p, vs);
            vline[p] = '\0';
            text_small(x + UI_CARD_PAD, ly, vline, acc, -1);
            ly += 2 * cell_h();
            for (uint32_t i = 0; i < v.audit_line_count; i++) {
                text_small(x + UI_CARD_PAD, ly,
                           v.audit_lines[i], fg, -1);
                ly += cell_h();
            }
            if (v.audit_total == 0) {
                text_small(x + UI_CARD_PAD, ly,
                           L("(no audit entries yet)",
                             "(監査記録はまだありません)"),
                           col_dim(), -1);
            }
        }
    } else if (v.adm_section == 3) {
        for (uint32_t i = 0; i < v.drv_count; i++) {
            const char *st = v.drv_disabled[i]
                                 ? L("[disabled]", "[無効]")
                                 : L("[enabled]", "[有効]");
            adm_card((int)i, v.drv_rows[i], st,
                     (int)v.adm_selected == (int)i, 0);
        }
        if (v.drv_count == 0) {
            adm_card(-1, L("(no add-on drivers)",
                           "(追加ドライバなし)"),
                     NULL, 0, 1);
        }
        adm_note(L("Enter = enable/disable (installs are "
                   "refused while disabled)",
                   "Enter = 有効/無効 (無効の間は導入を拒否)"));
    } else {
        uint32_t n = v.fw_count;
        for (uint32_t i = 0; i < n; i++) {
            adm_card((int)i, v.fw_lines[i], NULL,
                     (int)v.adm_selected == (int)i, 0);
        }
        if (n == 0) {
            adm_card(-1, L("(no rules - all traffic allowed)",
                           "(ルールなし - 全て許可)"),
                     NULL, 0, 1);
        }
        {
            char line[67];
            size_t p = 0;
            cat(line, sizeof(line), &p,
                L("Add drop rule: ", "遮断を追加: "));
            cat(line, sizeof(line), &p, v.fw_ip);
            if ((int)v.adm_selected == (int)n) {
                line[p++] = '_';
            }
            line[p] = '\0';
            adm_card((int)n, line, NULL,
                     (int)v.adm_selected == (int)n, 0);
        }
        adm_card((int)n + 1, L("Clear all rules", "全ルールを消去"),
                 NULL, (int)v.adm_selected == (int)n + 1, 0);
        adm_note(L("Enter on a rule = remove it. Full "
                   "management: Firewall Manager app",
                   "ルールで Enter = 削除。詳細な管理は"
                   "ファイアウォール管理アプリで"));
    }
    if (!v.is_admin) {
        text_small(x0, Y0 + (text_rows() - 3) * cell_h(),
                   L("Admin only", "管理者のみ変更できます"), acc,
                   (int32_t)bg);
    }
    draw_tail(v.adm_status,
              L("Left/Right = section  Up/Down = select  Enter = run",
                "左右 = 分類  上下 = 選択  Enter = 実行"),
              L("Tab = next page", "Tab = 次のページ"));
}

/* ---- 委譲と描画の統括 ---- */
static void fetch_view(void) {
    gui_settings_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = GUI_SETTINGS_GET_VIEW;
    a.page = (uint32_t)last_page;
    a.content_h = content_h_page[last_page];
    if (gui_settings(&a) == 0) {
        v = a;
        have_view = 1;
        last_page = (int)v.page;
    }
}
static void send_op(uint32_t op, int32_t id, int32_t sub,
                    uint32_t code) {
    gui_settings_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = op;
    a.id = id;
    a.sub = sub;
    a.code = code;
    gui_settings(&a);
    if (op == GUI_SETTINGS_KEY && a.exit_req) {
        gui_exit(0);
    }
}
static void draw(void) {
    gui_theme_refresh();
    fetch_view();
    if (!have_view) {
        return;
    }
    gui_clear(col_bg());
    draw_sidebar();
    switch (v.page) {
    case 0:
        draw_appearance();
        break;
    case 1:
        draw_binds();
        break;
    case 2:
        draw_accounts();
        if (v.pin_open) {
            draw_pin_dialog();
        }
        break;
    case 3:
        draw_security();
        if (v.pin_open) {
            draw_pin_dialog();
        }
        break;
    case 4:
        draw_updates();
        if (v.pin_open) {
            draw_pin_dialog();
        }
        break;
    case 5:
        draw_clock_page();
        if (v.pin_open) {
            draw_pin_dialog();
        }
        break;
    case 6:
        draw_network();
        if (v.pin_open) {
            draw_pin_dialog();
        }
        break;
    default:
        draw_admin();
        if (v.pin_open) {
            draw_pin_dialog();
        }
        break;
    }
}

static void on_key(int code) {
    /* すべてのキー処理 (モーダルの取り消し、PIN 照合、
     * 管理者判定を含む) はシェル側。Esc も KEY で送り、
     * 終了すべきときは exit_req で返る。 */
    send_op(GUI_SETTINGS_KEY, 0, 0, (uint32_t)code);
}

static void on_click(int x, int y) {
    if (!have_view) {
        return;
    }
    if (v.pin_open) {
        /* ダイアログのボタン (内蔵版と同じ寸法)。 */
        int bw = 110;
        int bh = cell_h() + 10;
        int by = pin_py() + pin_ph() - bh - 12;
        int bx1 = pin_px() + pin_pw() - 16 - bw * 2 - 10;
        int bx2 = pin_px() + pin_pw() - 16 - bw;
        if (y >= by && y < by + bh) {
            if (x >= bx1 && x < bx1 + bw) {
                send_op(GUI_SETTINGS_CLICK_PINBTN, 0, 0, 0);
            } else if (x >= bx2 && x < bx2 + bw) {
                send_op(GUI_SETTINGS_CLICK_PINBTN, 1, 0, 0);
            }
        }
        return;
    }
    if (y < Y0) {
        return;
    }
    /* サイドバー (内蔵版 settings_mouse_click と同じ)。 */
    if (x < set_x() - 10) {
        int ly = y - Y0;
        if (ly >= 0 && ly < 32) {
            send_op(GUI_SETTINGS_CLICK_SIDEBAR, -1, 0, 0);
            return;
        }
        int idx = (ly - SET_SIDE_TOP) / side_row_h();
        if (ly >= SET_SIDE_TOP && idx >= 0 && idx < 8) {
            send_op(GUI_SETTINGS_CLICK_SIDEBAR, idx, 0, 0);
        }
        return;
    }
    if (v.page == 7) {
        if (v.adm_form) {
            return;
        }
        /* 分類タブ (ピル)。 */
        int tx = set_x();
        int ty = Y0 + ui_title_h() + 12;
        if (y >= ty && y < ty + 32) {
            for (int i = 0; i < 5; i++) {
                int w = set_text_w(adm_tab_label(i)) + 24;
                if (x >= tx && x < tx + w) {
                    send_op(GUI_SETTINGS_CLICK_ADMTAB, i, 0,
                            0);
                    return;
                }
                tx += w + 8;
            }
        }
        for (int i = 0; i < adm_hit_n; i++) {
            if (x >= adm_hit_x[i] &&
                x < adm_hit_x[i] + adm_hit_w[i] &&
                y >= adm_hit_y[i] &&
                y < adm_hit_y[i] + adm_hit_h[i]) {
                send_op(GUI_SETTINGS_CLICK_CARD,
                        adm_hit_id[i], 0, 0);
                return;
            }
        }
        return;
    }
    if (v.page == 2 && v.acct_mode != 0) {
        return; /* フォーム表示中はカード操作なし */
    }
    int sub = -1;
    int id = hit_at(x, y, &sub);
    if (id >= 0 || v.page == 6) {
        send_op(GUI_SETTINGS_CLICK_CARD, id, sub, 0);
    }
}

void app_main(void) {
    gui_log("settings: isolated app started");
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
