/* PrismOS — ペイントアプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_paint / paint_handle_key
 * とマウス処理) と同じ 64x32 セルキャンバス・パレット・
 * BMP 保存を、自分のアドレス空間で動くゲストとして実装
 * し直したもの。キャンバスの状態はゲスト内にあり、保存は
 * GUI_FILE_WRITE でシェル経由でファイルへ出す。
 */
#include "guilib.h"

#define PAINT_W 64
#define PAINT_H 32
#define PAINT_CELL 11

static uint8_t cells[PAINT_W * PAINT_H];
static int cx, cy;
static int color = 1;
static int brush = 1; /* 1..3 セル */
static char status[96];
static int btn_x[13];
static int btn_w[13];

static const uint32_t COLORS[8] = {
    0xFFFFFF, 0x202226, 0xE5484D, 0xF76B15,
    0xFFD60A, 0x46A758, 0x3E7BFA, 0x8E4EC6,
};

static int canvas_x0(void) {
    return 8;
}
static int canvas_y0(void) {
    return 8 + 2 * (int)g_theme.cell_h + 18;
}

static void apply(int x, int y) {
    for (int dy = 0; dy < brush; dy++) {
        for (int dx = 0; dx < brush; dx++) {
            int px = x + dx;
            int py = y + dy;
            if (px >= 0 && px < PAINT_W && py >= 0 && py < PAINT_H) {
                cells[py * PAINT_W + px] = (uint8_t)color;
            }
        }
    }
    gui_log("paint: cell painted");
}

static void save_bmp(void) {
    /* 24-bit BMP (64x32)。行は 192 バイトで 4 の倍数。 */
    static uint8_t bmp[54 + 192 * PAINT_H];
    size_t total = sizeof(bmp);
    g_memset(bmp, 0, total);
    bmp[0] = 'B';
    bmp[1] = 'M';
    bmp[2] = (uint8_t)total;
    bmp[3] = (uint8_t)(total >> 8);
    bmp[4] = (uint8_t)(total >> 16);
    bmp[10] = 54;
    bmp[14] = 40;
    bmp[18] = PAINT_W;
    bmp[22] = PAINT_H;
    bmp[26] = 1;
    bmp[28] = 24;
    for (int y = 0; y < PAINT_H; y++) {
        int sy = PAINT_H - 1 - y; /* BMP は下から上 */
        for (int x = 0; x < PAINT_W; x++) {
            uint32_t c = COLORS[cells[sy * PAINT_W + x] & 7];
            size_t o = 54 + (size_t)y * 192 + (size_t)x * 3;
            bmp[o] = (uint8_t)c;            /* B */
            bmp[o + 1] = (uint8_t)(c >> 8); /* G */
            bmp[o + 2] = (uint8_t)(c >> 16); /* R */
        }
    }
    if (gui_file_write("paint.bmp", bmp, total) == 0) {
        g_strcpy(status, L("Saved to paint.bmp (open it in Photos).",
                           "paint.bmp に保存しました "
                           "(写真で開けます)"));
        gui_log("paint: saved paint.bmp");
    } else {
        g_strcpy(status, L("Save failed.", "保存に失敗しました"));
    }
}

static void clear_canvas(void) {
    g_memset(cells, 0, sizeof(cells));
    g_strcpy(status, L("Cleared.", "消去しました"));
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = (int)((th->surf_h - 16) / (uint32_t)cell_h);
    gui_clear(bg);
    gui_text_small((uint32_t)x0, (uint32_t)y0, L("Paint", "ペイント"),
                   acc, (int32_t)bg);
    /* パレット行: 色見本、太さ、全消去、保存。 */
    {
        int bx = x0;
        int by = y0 + cell_h + 2;
        for (int i = 0; i < 8; i++) {
            btn_x[i] = bx;
            btn_w[i] = 26;
            gui_fill((uint32_t)bx, (uint32_t)by, 26, 26,
                     COLORS[i & 7]);
            if (i == color) {
                gui_fill((uint32_t)(bx - 2), (uint32_t)(by - 2),
                         30, 2, acc);
                gui_fill((uint32_t)(bx - 2), (uint32_t)(by + 28),
                         30, 2, acc);
                gui_fill((uint32_t)(bx - 2), (uint32_t)(by - 2), 2,
                         32, acc);
                gui_fill((uint32_t)(bx + 28), (uint32_t)(by - 2),
                         2, 32, acc);
            }
            bx += 32;
        }
        bx += 10;
        static const char *const bs_en[3] = {"S", "M", "L"};
        static const char *const bs_ja[3] = {"細", "中", "太"};
        for (int i = 0; i < 3; i++) {
            btn_x[8 + i] = bx;
            btn_w[8 + i] = 34;
            uint32_t fill = brush == i + 1 ? acc : th->title_bg;
            if (brush != i + 1 &&
                gui_hover(bx, by, 34, 26)) {
                fill = th->hover;
            }
            gui_fill((uint32_t)bx, (uint32_t)by, 34, 26, fill);
            gui_text_small((uint32_t)(bx + 8), (uint32_t)(by + 3),
                           LANG_JA ? bs_ja[i] : bs_en[i],
                           brush == i + 1 ? 0xFFFFFF : th->text,
                           (int32_t)fill);
            bx += 40;
        }
        bx += 10;
        btn_x[11] = bx;
        btn_w[11] = 84;
        {
            uint32_t face = gui_hover(bx, by, 84, 26) ? th->hover
                                                      : th->title_bg;
            gui_fill((uint32_t)bx, (uint32_t)by, 84, 26, face);
            gui_text_small((uint32_t)(bx + 8), (uint32_t)(by + 3),
                           L("Clear", "全消去"), th->text,
                           (int32_t)face);
        }
        bx += 92;
        btn_x[12] = bx;
        btn_w[12] = 84;
        {
            uint32_t face = gui_hover(bx, by, 84, 26) ? th->hover
                                                      : th->title_bg;
            gui_fill((uint32_t)bx, (uint32_t)by, 84, 26, face);
            gui_text_small((uint32_t)(bx + 8), (uint32_t)(by + 3),
                           L("Save", "保存"), th->text,
                           (int32_t)face);
        }
    }
    /* 白地キャンバス + 格子。 */
    int cx0 = canvas_x0();
    int cy0 = canvas_y0();
    gui_fill((uint32_t)cx0, (uint32_t)cy0, PAINT_W * PAINT_CELL,
             PAINT_H * PAINT_CELL, 0xFFFFFF);
    for (int y = 0; y < PAINT_H; y++) {
        for (int x = 0; x < PAINT_W; x++) {
            uint8_t v = cells[y * PAINT_W + x];
            if (v != 0) {
                gui_fill((uint32_t)(cx0 + x * PAINT_CELL),
                         (uint32_t)(cy0 + y * PAINT_CELL),
                         PAINT_CELL, PAINT_CELL, COLORS[v & 7]);
            }
        }
    }
    for (int x = 0; x <= PAINT_W; x += 4) {
        gui_fill((uint32_t)(cx0 + x * PAINT_CELL), (uint32_t)cy0,
                 1, PAINT_H * PAINT_CELL, 0xD8DEE9);
    }
    for (int y = 0; y <= PAINT_H; y += 4) {
        gui_fill((uint32_t)cx0, (uint32_t)(cy0 + y * PAINT_CELL),
                 PAINT_W * PAINT_CELL, 1, 0xD8DEE9);
    }
    /* カーソル枠。 */
    gui_fill((uint32_t)(cx0 + cx * PAINT_CELL),
             (uint32_t)(cy0 + cy * PAINT_CELL),
             (uint32_t)(PAINT_CELL * brush), 2, acc);
    gui_fill((uint32_t)(cx0 + cx * PAINT_CELL),
             (uint32_t)(cy0 + (cy + brush) * PAINT_CELL - 2),
             (uint32_t)(PAINT_CELL * brush), 2, acc);
    if (status[0] != '\0') {
        gui_text_small((uint32_t)x0,
                       (uint32_t)(cy0 + PAINT_H * PAINT_CELL + 8),
                       status, acc, (int32_t)bg);
    }
    gui_text_small((uint32_t)x0,
                   (uint32_t)(y0 + (rows - 1) * cell_h),
                   L("Drag to paint, 0-7 colors (0 = eraser), "
                     "b brush, c clear, F6 save",
                     "ドラッグで描く、0-7 色 (0=消しゴム)、"
                     "b 太さ、c 全消去、F6 保存"),
                   th->dim, (int32_t)bg);
}

static void on_key(uint32_t c) {
    if (c == KEY_LEFT) {
        if (cx > 0) {
            cx--;
        }
    } else if (c == KEY_RIGHT) {
        if (cx + 1 < PAINT_W) {
            cx++;
        }
    } else if (c == KEY_UP) {
        if (cy > 0) {
            cy--;
        }
    } else if (c == KEY_DOWN) {
        if (cy + 1 < PAINT_H) {
            cy++;
        }
    } else if (c == ' ') {
        apply(cx, cy);
    } else if (c >= '0' && c <= '7') {
        color = (int)(c - '0');
    } else if (c == 'e') {
        color = 0; /* 消しゴム */
    } else if (c == 'b') {
        brush = brush % 3 + 1;
    } else if (c == 'c') {
        clear_canvas();
    } else if (c == KEY_F6) {
        save_bmp();
    }
}

static void on_click(int x, int y) {
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    int by = 8 + cell_h + 2;
    if (y >= by && y < by + 26) {
        for (int i = 0; i < 13; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i < 8) {
                    color = i;
                } else if (i < 11) {
                    brush = i - 7;
                } else if (i == 11) {
                    clear_canvas();
                } else {
                    save_bmp();
                }
                return;
            }
        }
    }
    int cx0 = canvas_x0();
    int cy0 = canvas_y0();
    if (x >= cx0 && x < cx0 + PAINT_W * PAINT_CELL && y >= cy0 &&
        y < cy0 + PAINT_H * PAINT_CELL) {
        cx = (x - cx0) / PAINT_CELL;
        cy = (y - cy0) / PAINT_CELL;
        apply(cx, cy);
    }
}

static void on_move(int x, int y, uint32_t buttons) {
    if ((buttons & 1) == 0) {
        return;
    }
    int cx0 = canvas_x0();
    int cy0 = canvas_y0();
    if (x >= cx0 && x < cx0 + PAINT_W * PAINT_CELL && y >= cy0 &&
        y < cy0 + PAINT_H * PAINT_CELL) {
        int nx = (x - cx0) / PAINT_CELL;
        int ny = (y - cy0) / PAINT_CELL;
        if (nx != cx || ny != cy) {
            cx = nx;
            cy = ny;
            apply(cx, cy);
        }
    }
}

void app_main(void) {
    gui_log("paint: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        switch (ev.type) {
        case GUI_EV_KEY:
            on_key(ev.code);
            break;
        case GUI_EV_CLICK:
            on_click(ev.x, ev.y);
            break;
        case GUI_EV_MOVE:
            on_move(ev.x, ev.y, ev.code);
            break;
        default:
            break;
        }
        draw();
    }
}
