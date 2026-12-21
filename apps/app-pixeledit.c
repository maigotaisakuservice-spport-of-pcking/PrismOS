/* PrismOS — アイコン/ピクセルエディター (分離ゲスト)
 *
 * 110 本プログラム第 47 弾 (72/110)。16/24/32/48px の
 * キャンバスにペン・塗りつぶし・スポイト・消しゴムで
 * 描き、icon.ico (単一画像・32bit) と icon.png /
 * icon.bmp へ保存、icon.ico / icon.png / icon.bmp を
 * 読み込む。透明ピクセルは ICO の α と AND マスクに
 * 残る。PNG/BMP へは白地に合成して書き出す。
 *
 * 操作: 矢印=カーソル、Space=描く、F=塗りつぶし、
 * I=スポイト、E=消しゴム切替、C=色、Z=大きさ切替、
 * X=全消去、S=ICO保存、O=ICO読込、P=PNG保存、
 * B=BMP保存、N=PNG読込、M=BMP読込。
 */
#include "imgcommon.h"
#include "../kernel/pixcore.h"
#include "../kernel/pixcore.c"

#define PIX_MAX 48

static uint8_t canvas[PIX_MAX * PIX_MAX * 4];
static int size_px = 32;
static int cur_x, cur_y;
static int color_idx;
static int eraser;
static const uint32_t PALETTE[8] = {
    0xE5484DFFu, 0xF76B15FFu, 0xFFD60AFFu, 0x30A46CFFu,
    0x0090FFFFu, 0x6E56CFFFu, 0x111111FFu, 0xFFFFFFFFu};
static const int SIZES[4] = {16, 24, 32, 48};

static void log_state(const char *what) {
    char buf[192];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "pixeledit: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " size ");
    img_cat_num(buf, sizeof(buf), size_px);
    img_cat(buf, sizeof(buf), " painted ");
    img_cat_num(buf, sizeof(buf),
                pix_painted_count(canvas, size_px, size_px));
    img_cat(buf, sizeof(buf), " sum ");
    img_cat_num(buf, sizeof(buf),
                (int)pix_checksum(canvas, size_px, size_px));
    gui_log(buf);
}

static void set_status_msg(const char *en, const char *ja,
                           int err) {
    img_set_status(en, ja, err);
}

static void save_ico(void) {
    static uint8_t buf[PIX_MAX * PIX_MAX * 4 + 4096];
    int n = pix_ico_encode(canvas, size_px, size_px, buf,
                           sizeof(buf));
    if (n < 0 || gui_file_write("icon.ico", buf,
                                (size_t)n) != 0) {
        set_status_msg("Could not save icon.ico.",
                       "icon.ico を保存できませんでした", 1);
        return;
    }
    set_status_msg("Saved icon.ico.", "icon.ico に保存しました",
                   0);
    log_state("saved ico");
}

static void load_ico(void) {
    static uint8_t buf[65536];
    long len = gui_file_read("icon.ico", buf, sizeof(buf));
    if (len <= 0) {
        set_status_msg("icon.ico not found.",
                       "icon.ico がありません", 1);
        return;
    }
    int w = 0, h = 0;
    int rc = pix_ico_decode(buf, (size_t)len, canvas,
                            sizeof(canvas), &w, &h);
    if (rc != PIX_OK || w != h || w > PIX_MAX) {
        set_status_msg("icon.ico: unsupported (single "
                       "32/24bit image, max 48x48).",
                       "icon.ico: 非対応です (単一32/24bit、"
                       "上限48x48)",
                       1);
        return;
    }
    size_px = w;
    cur_x = cur_y = 0;
    set_status_msg("Loaded icon.ico.",
                   "icon.ico を読み込みました", 0);
    log_state("loaded ico");
}

/* RGBA を白地合成して img_rgb へ。 */
static void to_rgb(void) {
    for (int i = 0; i < size_px * size_px; i++) {
        const uint8_t *s = canvas + i * 4;
        uint8_t *d = img_rgb + i * 3;
        int a = s[3];
        d[0] = (uint8_t)((s[0] * a + 255 * (255 - a)) / 255);
        d[1] = (uint8_t)((s[1] * a + 255 * (255 - a)) / 255);
        d[2] = (uint8_t)((s[2] * a + 255 * (255 - a)) / 255);
    }
    img_w = size_px;
    img_h = size_px;
    img_loaded = 1;
}

static void save_img(const char *name, int fmt) {
    to_rgb();
    if (img_save(name, fmt) > 0) {
        set_status_msg("Saved image (white background).",
                       "画像に保存しました (白地合成)", 0);
        log_state(fmt == IMG_FMT_PNG ? "saved png"
                                     : "saved bmp");
    }
}

static void load_img(const char *name) {
    if (img_load(name) != 0) {
        return; /* 理由は imgcommon が表示 */
    }
    if (img_w != img_h || img_w > PIX_MAX) {
        set_status_msg("Image must be square, max 48x48.",
                       "正方形・上限48x48の画像が必要です", 1);
        return;
    }
    size_px = img_w;
    for (int i = 0; i < size_px * size_px; i++) {
        canvas[i * 4 + 0] = img_rgb[i * 3 + 0];
        canvas[i * 4 + 1] = img_rgb[i * 3 + 1];
        canvas[i * 4 + 2] = img_rgb[i * 3 + 2];
        canvas[i * 4 + 3] = 255;
    }
    cur_x = cur_y = 0;
    set_status_msg("Loaded image.", "画像を読み込みました", 0);
    log_state("loaded image");
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Icon / Pixel Editor (16-48px, ICO/PNG/"
                     "BMP)",
                     "アイコン/ピクセルエディター "
                     "(16-48px、ICO/PNG/BMP)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    char line[256];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Size: ", "大きさ: "));
    img_cat_num(line, sizeof(line), size_px);
    img_cat(line, sizeof(line), "x");
    img_cat_num(line, sizeof(line), size_px);
    img_cat(line, sizeof(line), L("  Cursor: ", "  位置: "));
    img_cat_num(line, sizeof(line), cur_x);
    img_cat(line, sizeof(line), ",");
    img_cat_num(line, sizeof(line), cur_y);
    img_cat(line, sizeof(line),
            eraser ? L("  Tool: Eraser", "  道具: 消しゴム")
                   : L("  Tool: Pen", "  道具: ペン"));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 6;
    int cell = 384 / size_px;
    if (cell < 4) {
        cell = 4;
    }
    for (int py = 0; py < size_px; py++) {
        for (int px = 0; px < size_px; px++) {
            const uint8_t *s =
                canvas + ((size_t)py * size_px + px) * 4u;
            uint32_t c;
            if (s[3] == 0) {
                /* 透明は市松模様。 */
                c = ((px + py) & 1) ? 0xCCCCCC : 0xFFFFFF;
            } else {
                int a = s[3];
                int r = (s[0] * a + 255 * (255 - a)) / 255;
                int g = (s[1] * a + 255 * (255 - a)) / 255;
                int b = (s[2] * a + 255 * (255 - a)) / 255;
                c = ((uint32_t)r << 16) | ((uint32_t)g << 8) |
                    (uint32_t)b;
            }
            gui_fill((uint32_t)(x + px * cell),
                     (uint32_t)(y + py * cell),
                     (uint32_t)cell, (uint32_t)cell, c);
        }
    }
    /* カーソル枠。 */
    gui_fill((uint32_t)(x + cur_x * cell),
             (uint32_t)(y + cur_y * cell), (uint32_t)cell, 2,
             th->accent);
    gui_fill((uint32_t)(x + cur_x * cell),
             (uint32_t)(y + (cur_y + 1) * cell - 2),
             (uint32_t)cell, 2, th->accent);
    /* 色見本。 */
    int sx = x + size_px * cell + 24;
    gui_text_small((uint32_t)sx, (uint32_t)y,
                   L("Color (C)", "色 (C)"), th->text,
                   (int32_t)th->window_bg);
    for (int i = 0; i < 8; i++) {
        gui_fill((uint32_t)sx,
                 (uint32_t)(y + cell_h + 4 + i * 26), 40, 20,
                 PALETTE[i] >> 8);
        if (i == color_idx) {
            gui_fill((uint32_t)sx - 3,
                     (uint32_t)(y + cell_h + 4 + i * 26), 3,
                     20, th->accent);
        }
    }
    img_draw_footer(
        "Arrows cursor, Space paint, F fill, I pick, "
        "E eraser, C color, Z size, X clear, S/O ICO, "
        "P/B save PNG/BMP, N/M load PNG/BMP",
        "矢印=位置、Space=描く、F=塗りつぶし、I=スポイト、"
        "E=消しゴム、C=色、Z=大きさ、X=全消去、S/O=ICO、"
        "P/B=PNG/BMP保存、N/M=読込");
}

static void paint(void) {
    pix_set(canvas, size_px, cur_x, cur_y,
            eraser ? 0 : PALETTE[color_idx]);
    log_state("painted");
}

static void on_key(int c) {
    if (c == KEY_LEFT && cur_x > 0) {
        cur_x--;
    } else if (c == KEY_RIGHT && cur_x + 1 < size_px) {
        cur_x++;
    } else if (c == KEY_UP && cur_y > 0) {
        cur_y--;
    } else if (c == KEY_DOWN && cur_y + 1 < size_px) {
        cur_y++;
    } else if (c == ' ') {
        paint();
    } else if (c == 'f' || c == 'F') {
        pix_flood_fill(canvas, size_px, size_px, cur_x, cur_y,
                       eraser ? 0 : PALETTE[color_idx]);
        log_state("filled");
    } else if (c == 'i' || c == 'I') {
        uint32_t picked =
            pix_get(canvas, size_px, cur_x, cur_y);
        for (int i = 0; i < 8; i++) {
            if (PALETTE[i] == picked) {
                color_idx = i;
            }
        }
        eraser = picked == 0;
        log_state("picked");
    } else if (c == 'e' || c == 'E') {
        eraser = !eraser;
        log_state("tool");
    } else if (c == 'c' || c == 'C') {
        color_idx = (color_idx + 1) % 8;
        eraser = 0;
        log_state("color");
    } else if (c == 'z' || c == 'Z') {
        int idx = 2;
        for (int i = 0; i < 4; i++) {
            if (SIZES[i] == size_px) {
                idx = i;
            }
        }
        int ns = SIZES[(idx + 1) % 4];
        static uint8_t keep[PIX_MAX * PIX_MAX * 4];
        g_memset(keep, 0, sizeof(keep));
        int m = ns < size_px ? ns : size_px;
        for (int py = 0; py < m; py++) {
            for (int px = 0; px < m; px++) {
                pix_set(keep, ns, px, py,
                        pix_get(canvas, size_px, px, py));
            }
        }
        g_memcpy(canvas, keep, sizeof(canvas));
        size_px = ns;
        if (cur_x >= size_px) cur_x = size_px - 1;
        if (cur_y >= size_px) cur_y = size_px - 1;
        log_state("resized");
    } else if (c == 'x' || c == 'X') {
        g_memset(canvas, 0, sizeof(canvas));
        log_state("cleared");
    } else if (c == 's' || c == 'S') {
        save_ico();
    } else if (c == 'o' || c == 'O') {
        load_ico();
    } else if (c == 'p' || c == 'P') {
        save_img("icon.png", IMG_FMT_PNG);
    } else if (c == 'b' || c == 'B') {
        save_img("icon.bmp", IMG_FMT_BMP);
    } else if (c == 'n' || c == 'N') {
        load_img("icon.png");
    } else if (c == 'm' || c == 'M') {
        load_img("icon.bmp");
    }
}

void app_main(void) {
    gui_log("pixeledit: isolated app started");
    /* 初期絵: 赤い枠と青い点 (すぐ保存を試せる)。 */
    for (int i = 0; i < size_px; i++) {
        pix_set(canvas, size_px, i, 0, PALETTE[0]);
        pix_set(canvas, size_px, i, size_px - 1, PALETTE[0]);
        pix_set(canvas, size_px, 0, i, PALETTE[0]);
        pix_set(canvas, size_px, size_px - 1, i, PALETTE[0]);
    }
    pix_set(canvas, size_px, 8, 8, PALETTE[4]);
    set_status_msg("Space paints. S saves icon.ico, "
                   "O loads it back.",
                   "Spaceで描画。Sでicon.ico保存、"
                   "Oで読み戻し",
                   0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("pixeledit: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            int cell = 384 / size_px;
            int px = (ev.x - 12) / cell;
            int py = (ev.y - 10 - (int)g_theme.cell_h * 2 - 10) /
                     cell;
            if (px >= 0 && px < size_px && py >= 0 &&
                py < size_px) {
                cur_x = px;
                cur_y = py;
                paint();
            }
        }
        draw();
    }
}
