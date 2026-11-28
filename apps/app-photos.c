/* PrismOS — 写真アプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_photos とキー/クリック
 * 処理) と同じサムネイル一覧・表示・ズーム・回転・
 * スライドショー・壁紙設定を、自分のアドレス空間で動く
 * ゲストとして実装し直したもの。BMP の解釈と拡縮描画は
 * GUI_DRAW_IMAGE でシェル側が行い (AA テキストと同じ
 * 考え方)、壁紙設定は GUI_SET_WALLPAPER でシェル側が
 * 保存まで行う。一覧は GUI_FILE_LIST で .bmp を数える。
 * Esc はシェルが先に取るため、ゲストに届いたら表示中は
 * 一覧へ戻り、一覧では終了する (内蔵版の見かけと同じ)。
 */
#include "guilib.h"

#define MAX_PHOTOS 128

static int selected;
static int viewing = -1;
static int zoom;
static int rot;
static int slideshow;
static int slide_count;
static char status[96];
static int btn_x[6];
static int btn_w[6];

static char names[MAX_PHOTOS][64];
static int name_count;

static void load_names(void) {
    name_count = 0;
    for (int i = 0; i < MAX_PHOTOS; i++) {
        gui_file_ent ent;
        if (gui_file_list(".bmp", (uint32_t)i, &ent) != 0) {
            break;
        }
        g_strcpy(names[name_count], ent.name);
        name_count++;
    }
}

static void log_num(const char *head, uint32_t v) {
    char buf[64];
    char *p = buf;
    while (*head != '\0') {
        *p++ = *head++;
    }
    p = g_append_u32(p, v);
    *p = '\0';
    gui_log(buf);
}

static int rows_now(void) {
    int cell_h = (int)g_theme.cell_h;
    if (cell_h <= 0) {
        return 0;
    }
    return (int)((g_theme.surf_h - 16) / (uint32_t)cell_h);
}

/* 解釈できない BMP の代わりに描く簡単な絵アイコン。 */
static void draw_icon(uint32_t x, uint32_t y, uint32_t fg,
                      uint32_t bg) {
    gui_fill(x, y, 32, 32, bg);
    gui_fill(x, y, 32, 2, fg);
    gui_fill(x, y + 30, 32, 2, fg);
    gui_fill(x, y, 2, 32, fg);
    gui_fill(x + 30, y, 2, 32, fg);
    gui_fill(x + 20, y + 7, 5, 5, fg);
    for (int i = 0; i < 14; i++) {
        gui_fill(x + 4 + (uint32_t)i, y + 24 - (uint32_t)(i / 2),
                 2, 2, fg);
        gui_fill(x + 16 + (uint32_t)i, y + 17 - (uint32_t)(i / 3),
                 2, 2, fg);
    }
}

static void draw_viewing(void) {
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = rows_now();
    const char *name = names[viewing];
    {
        char header[64];
        size_t p = 0;
        const char *h = L("Viewing: ", "表示中: ");
        while (*h != '\0' && p + 1 < sizeof(header)) {
            header[p++] = *h++;
        }
        while (*name != '\0' && p + 1 < sizeof(header)) {
            header[p++] = *name++;
        }
        header[p] = '\0';
        gui_text_small((uint32_t)x0, (uint32_t)y0, header, acc,
                       (int32_t)bg);
        name = names[viewing];
    }
    /* 寸法だけ先に聞き、切り出し範囲を決めてから描く。 */
    gui_image req;
    g_memset(&req, 0, sizeof(req));
    g_strcpy(req.name, name);
    req.rot = (uint32_t)rot;
    if (gui_draw_image(&req) != 0) {
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + 2 * cell_h),
                       L("Not a 24-bit BMP file.",
                         "24ビットBMPファイルではありません"),
                       fg, (int32_t)bg);
    } else {
        int pw = (int)req.img_w;
        int ph = (int)req.img_h;
        int zw = pw >> zoom;
        int zh = ph >> zoom;
        if (zw < 1) {
            zw = 1;
        }
        if (zh < 1) {
            zh = 1;
        }
        req.dx = x0;
        req.dy = y0 + 2 * cell_h;
        req.dw = th->surf_w - 16;
        req.dh = (uint32_t)((rows - 3) * cell_h);
        req.sx = (pw - zw) / 2;
        req.sy = (ph - zh) / 2;
        req.sw = (uint32_t)zw;
        req.sh = (uint32_t)zh;
        gui_draw_image(&req);
    }
    /* ビューアのボタン列。 */
    {
        static const char *const bl_en[6] = {
            "< Prev", "Next >", "Zoom +", "Zoom -",
            "Rotate", "Wallpaper"};
        static const char *const bl_ja[6] = {
            "< 前", "次 >", "拡大 +", "縮小 -", "回転", "壁紙"};
        uint32_t bx = (uint32_t)x0;
        uint32_t by = (uint32_t)(y0 + (rows - 3) * cell_h);
        for (int i = 0; i < 6; i++) {
            const char *s = LANG_JA ? bl_ja[i] : bl_en[i];
            uint32_t bw = gui_text_aa_w(s, th->aa_body_px) + 16;
            btn_x[i] = (int)bx;
            btn_w[i] = (int)bw;
            uint32_t face =
                gui_hover((int)bx, (int)by, (int)bw, cell_h - 2)
                    ? th->hover
                    : th->title_bg;
            gui_fill(bx, by, bw, (uint32_t)(cell_h - 2), face);
            gui_text_small(bx + 8, by - 1, s, fg, (int32_t)face);
            bx += bw + 8;
        }
    }
    if (status[0] != '\0') {
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + (rows - 2) * cell_h), status,
                       acc, (int32_t)bg);
    }
    gui_text_small((uint32_t)x0,
                   (uint32_t)(y0 + (rows - 1) * cell_h),
                   L("Left/Right = prev/next  +/- = zoom  "
                     "R = rotate  S = slideshow  "
                     "W = wallpaper  Esc = list",
                     "左右 = 前/次  +/- = 拡大  R = 回転  "
                     "S = スライドショー  W = 壁紙  Esc = 一覧"),
                   th->dim, (int32_t)bg);
}

static void draw_list(void) {
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = rows_now();
    gui_text_small((uint32_t)x0, (uint32_t)y0,
                   L("Photos - Up/Down to move, Enter or click "
                     "to open",
                     "写真 - 上下で移動、Enterかクリックで開く"),
                   th->dim, (int32_t)bg);
    int cols = (int)((th->surf_w - 16) / 128);
    if (cols < 1) {
        cols = 1;
    }
    int maxrows = (rows - 3) * cell_h / 104;
    for (int i = 0; i < name_count && i < cols * maxrows; i++) {
        const char *name = names[i];
        uint32_t tx = (uint32_t)(x0 + (i % cols) * 128);
        uint32_t ty = (uint32_t)(y0 + 2 * cell_h +
                                 (i / cols) * 104);
        int is_sel = i == selected;
        if (is_sel) {
            gui_fill(tx, ty, 120, 100, acc);
        }
        gui_image req;
        g_memset(&req, 0, sizeof(req));
        g_strcpy(req.name, name);
        int thumb = 0;
        if (gui_draw_image(&req) == 0) {
            req.dx = (int32_t)(tx + 12);
            req.dy = (int32_t)(ty + 4);
            req.dw = 96;
            req.dh = 72;
            req.sx = 0;
            req.sy = 0;
            req.sw = req.img_w;
            req.sh = req.img_h;
            if (gui_draw_image(&req) == 0) {
                thumb = 1;
            }
        }
        if (!thumb) {
            draw_icon(tx + 44, ty + 20, fg, bg);
        }
        /* タイル名: UTF-8 の文字境界で切り、幅にも収める。 */
        char nm[12];
        size_t np = 0;
        while (name[np] != '\0') {
            size_t cl = ((unsigned char)name[np] & 0xE0) == 0xC0
                            ? 2
                        : ((unsigned char)name[np] & 0xF0) == 0xE0
                            ? 3
                        : ((unsigned char)name[np] & 0xF8) == 0xF0
                            ? 4
                            : 1;
            if (np + cl > sizeof(nm) - 1) {
                break;
            }
            for (size_t k = 0; k < cl; k++) {
                nm[np + k] = name[np + k];
            }
            np += cl;
        }
        nm[np] = '\0';
        while (np > 0 && gui_text_aa_w(nm, th->aa_body_px) > 112) {
            np--;
            while (np > 0 && (nm[np] & 0xC0) == 0x80) {
                np--;
            }
            nm[np] = '\0';
        }
        uint32_t nw = gui_text_aa_w(nm, th->aa_body_px);
        uint32_t tile_face = bg;
        if (is_sel) {
            tile_face = acc;
        } else if (gui_hover((int)tx, (int)ty, 120, 100)) {
            gui_fill(tx, ty + 76, 120, 24, th->hover);
            tile_face = th->hover;
        }
        gui_text_small(tx + (120 - nw) / 2, ty + 78, nm,
                       is_sel ? 0xFFFFFFu : fg, (int32_t)tile_face);
    }
    if (name_count == 0) {
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + 2 * cell_h),
                       L("(no photos)", "(写真なし)"), th->dim,
                       (int32_t)bg);
    }
    gui_text_small((uint32_t)x0,
                   (uint32_t)(y0 + (rows - 1) * cell_h),
                   L("Esc = back to Terminal",
                     "Esc = ターミナルへ戻る"),
                   th->dim, (int32_t)bg);
}

static void draw(void) {
    gui_theme_refresh();
    load_names();
    if (viewing >= name_count) {
        viewing = -1;
    }
    if (selected >= name_count) {
        selected = name_count > 0 ? name_count - 1 : 0;
    }
    gui_clear(g_theme.window_bg);
    if (viewing >= 0) {
        draw_viewing();
    } else {
        draw_list();
    }
}

static void set_wallpaper(void) {
    const char *name = names[viewing];
    if (gui_set_wallpaper(name) != 0) {
        const char *e = L("Not a 24-bit BMP file.",
                          "24ビットBMPファイルではありません");
        size_t p = 0;
        while (*e != '\0' && p + 1 < sizeof(status)) {
            status[p++] = *e++;
        }
        status[p] = '\0';
        return;
    }
    size_t p = 0;
    const char *s = L("Set as wallpaper: ", "壁紙に設定しました: ");
    while (*s != '\0' && p + 1 < sizeof(status)) {
        status[p++] = *s++;
    }
    while (*name != '\0' && p + 1 < sizeof(status)) {
        status[p++] = *name++;
    }
    status[p] = '\0';
}

static void step_viewing(int dir) {
    if (name_count <= 0) {
        return;
    }
    viewing = (viewing + (dir > 0 ? 1 : name_count - 1)) %
              name_count;
    selected = viewing;
    zoom = 0;
    rot = 0;
    status[0] = '\0';
    log_num("photos: viewing ", (uint32_t)viewing);
}

static void on_key(int c) {
    if (c == 0x1B) {
        /* Esc: 表示中なら一覧へ、一覧なら終了する。 */
        if (viewing >= 0) {
            viewing = -1;
            slideshow = 0;
            zoom = 0;
            rot = 0;
        } else {
            gui_exit(0);
        }
        return;
    }
    if (viewing >= 0) {
        if (c == 'w' || c == 'W') {
            set_wallpaper();
        } else if (c == KEY_LEFT) {
            step_viewing(-1);
        } else if (c == KEY_RIGHT) {
            step_viewing(1);
        } else if (c == '+' || c == '-') {
            zoom += c == '+' ? 1 : -1;
            if (zoom > 2) {
                zoom = 2;
            }
            if (zoom < 0) {
                zoom = 0;
            }
            log_num("photos: zoom ", (uint32_t)zoom);
        } else if (c == 'r' || c == 'R') {
            rot = (rot + 1) % 4;
            log_num("photos: rotate ", (uint32_t)(rot * 90));
        } else if (c == 's' || c == 'S') {
            slideshow = !slideshow;
            gui_log(slideshow ? "photos: slideshow on"
                              : "photos: slideshow off");
        }
        return;
    }
    if (c == KEY_UP || c == KEY_DOWN || c == KEY_LEFT ||
        c == KEY_RIGHT) {
        gui_theme_refresh();
        int cols = (int)((g_theme.surf_w - 16) / 128);
        if (cols < 1) {
            cols = 1;
        }
        int d = c == KEY_LEFT ? -1
                : c == KEY_RIGHT ? 1
                : c == KEY_UP ? -cols
                              : cols;
        int ns = selected + d;
        if (ns >= 0 && ns < name_count) {
            selected = ns;
        }
        return;
    }
    if (c == '\n' || c == '\r') {
        if (name_count > 0) {
            viewing = selected;
        }
    }
}

static void on_click(int x, int y) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = rows_now();
    if (viewing >= 0) {
        int by = y0 + (rows - 3) * cell_h;
        if (y >= by && y < by + cell_h) {
            static const int bkeys[6] = {KEY_LEFT, KEY_RIGHT,
                                         '+', '-', 'r', 'w'};
            for (int i = 0; i < 6; i++) {
                if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                    on_key(bkeys[i]);
                    return;
                }
            }
        }
        return;
    }
    int cols = (int)((th->surf_w - 16) / 128);
    if (cols < 1) {
        cols = 1;
    }
    int gy = y0 + 2 * cell_h;
    if (y >= gy && x >= x0) {
        int col = (x - x0) / 128;
        int grow = (y - gy) / 104;
        int idx = grow * cols + col;
        if (col < cols && idx >= 0 && idx < name_count &&
            x < x0 + col * 128 + 120) {
            if (idx == selected) {
                viewing = idx;
                zoom = 0;
                rot = 0;
            } else {
                selected = idx;
            }
        }
    }
}

static void on_tick(void) {
    if (slideshow && viewing >= 0) {
        slide_count++;
        if (slide_count >= 3) {
            slide_count = 0;
            if (name_count > 0) {
                viewing = (viewing + 1) % name_count;
                selected = viewing;
                zoom = 0;
                rot = 0;
                gui_log("photos: slideshow next");
            }
        }
    }
}

void app_main(void) {
    gui_log("photos: isolated app started");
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
        case GUI_EV_TICK:
            on_tick();
            break;
        default:
            break;
        }
        draw();
    }
}
