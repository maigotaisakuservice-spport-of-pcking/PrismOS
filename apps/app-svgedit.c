/* PrismOS — SVG エディター (分離ゲスト)
 *
 * 110 本プログラム第 47 弾 (71/110)。矩形・円・楕円・
 * 線・パス (折れ線)・テキストを配置・移動・色変更し、
 * drawing.svg へ保存 / 読み込み、drawing.png と
 * drawing.bmp へ書き出す (自前ラスタライズ)。
 * 対応要素は上記 6 種のみで、非対応要素は読み込み時に
 * 数えて画面に表示する。キャンバスは 320x200 固定、
 * 図形は最大 24 個、テキストは英数字 (5x7) のみ。
 *
 * 操作: Tab=図形選択、矢印=移動、[ ]=大きさ、C=色、
 * A=図形追加 (種別が順に変わる)、D=削除、E=テキスト
 * 文言切替、S=SVG保存、O=SVG読込、P=PNG書出、
 * B=BMP書出。
 */
#include "imgcommon.h"
#include "../kernel/svgcore.h"
#include "../kernel/svgcore.c"

#define CANVAS_W 320
#define CANVAS_H 200

static svg_shape shapes[SVG_MAX_SHAPES];
static int shape_count;
static int sel;
static int add_type;
static const uint32_t PALETTE[8] = {
    0xE5484D, 0xF76B15, 0xFFD60A, 0x30A46C,
    0x0090FF, 0x6E56CF, 0x111111, 0xFFFFFF};
static const char *const TEXTS[4] = {"PRISM", "HELLO",
                                     "SVG EDIT", "SAMPLE"};

static uint32_t raster_checksum(void) {
    uint32_t sum = 0;
    size_t n = (size_t)CANVAS_W * CANVAS_H * 3u;
    for (size_t i = 0; i < n; i++) {
        sum = sum * 33u + img_rgb[i];
    }
    return sum;
}

/* 図形を img_rgb へ描く (テキストは 5x7 で重ねる)。 */
static void render(void) {
    svg_rasterize(shapes, shape_count, img_rgb, CANVAS_W,
                  CANVAS_H, 0xFFFFFF);
    for (int i = 0; i < shape_count; i++) {
        if (shapes[i].type == SVG_SHAPE_TEXT) {
            int scale = shapes[i].h / 7;
            if (scale < 1) {
                scale = 1;
            }
            if (scale > 4) {
                scale = 4;
            }
            img_draw_text(img_rgb, CANVAS_W, CANVAS_H,
                          shapes[i].x, shapes[i].y,
                          shapes[i].text, shapes[i].color,
                          scale);
        }
    }
    img_w = CANVAS_W;
    img_h = CANVAS_H;
    img_loaded = 1;
}

static void log_state(const char *what) {
    char buf[192];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "svgedit: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " shapes ");
    img_cat_num(buf, sizeof(buf), shape_count);
    img_cat(buf, sizeof(buf), " sel ");
    img_cat_num(buf, sizeof(buf), sel);
    img_cat(buf, sizeof(buf), " sum ");
    img_cat_num(buf, sizeof(buf), (int)raster_checksum());
    gui_log(buf);
}

static void default_scene(void) {
    shape_count = 3;
    sel = 0;
    for (int i = 0; i < 3; i++) {
        g_memset(&shapes[i], 0, sizeof(shapes[i]));
    }
    shapes[0].type = SVG_SHAPE_RECT;
    shapes[0].x = 30; shapes[0].y = 30;
    shapes[0].w = 120; shapes[0].h = 80;
    shapes[0].color = PALETTE[4];
    shapes[1].type = SVG_SHAPE_CIRCLE;
    shapes[1].x = 210; shapes[1].y = 80; shapes[1].w = 45;
    shapes[1].h = 45;
    shapes[1].color = PALETTE[0];
    shapes[2].type = SVG_SHAPE_TEXT;
    shapes[2].x = 40; shapes[2].y = 140; shapes[2].h = 21;
    shapes[2].color = PALETTE[6];
    g_strcpy(shapes[2].text, TEXTS[0]);
}

static void add_shape(void) {
    if (shape_count >= SVG_MAX_SHAPES) {
        img_set_status("Shape limit reached (24).",
                       "図形の上限 (24) に達しています", 1);
        return;
    }
    svg_shape *s = &shapes[shape_count];
    g_memset(s, 0, sizeof(*s));
    s->type = add_type;
    s->color = PALETTE[shape_count % 8];
    int off = (shape_count % 5) * 12;
    switch (add_type) {
    case SVG_SHAPE_RECT:
        s->x = 60 + off; s->y = 50 + off;
        s->w = 80; s->h = 50;
        break;
    case SVG_SHAPE_CIRCLE:
        s->x = 160 + off; s->y = 100; s->w = 35; s->h = 35;
        break;
    case SVG_SHAPE_ELLIPSE:
        s->x = 160; s->y = 100 + off; s->w = 60; s->h = 25;
        break;
    case SVG_SHAPE_LINE:
        s->x = 40 + off; s->y = 160; s->w = 120; s->h = -60;
        break;
    case SVG_SHAPE_POLYLINE:
        s->npts = 4;
        s->pts[0][0] = 30; s->pts[0][1] = 170;
        s->pts[1][0] = 110; s->pts[1][1] = 110 + off;
        s->pts[2][0] = 190; s->pts[2][1] = 170;
        s->pts[3][0] = 270; s->pts[3][1] = 110;
        s->x = 30; s->y = 170;
        break;
    default:
        s->x = 60 + off; s->y = 90; s->h = 21;
        g_strcpy(s->text, TEXTS[1]);
        break;
    }
    sel = shape_count;
    shape_count++;
    add_type = (add_type + 1) % 6;
    render();
    log_state("added");
}

static void move_sel(int dx, int dy) {
    if (shape_count == 0) {
        return;
    }
    svg_shape *s = &shapes[sel];
    s->x += dx;
    s->y += dy;
    if (s->type == SVG_SHAPE_POLYLINE) {
        for (int p = 0; p < s->npts; p++) {
            s->pts[p][0] += dx;
            s->pts[p][1] += dy;
        }
    }
    render();
    log_state("moved");
}

static void resize_sel(int d) {
    if (shape_count == 0) {
        return;
    }
    svg_shape *s = &shapes[sel];
    s->w += d;
    s->h += d;
    if (s->w < 4) s->w = 4;
    if (s->h < 4 && s->type != SVG_SHAPE_LINE) s->h = 4;
    if (s->type == SVG_SHAPE_CIRCLE) {
        s->h = s->w;
    }
    render();
    log_state("resized");
}

static void save_svg(void) {
    static char buf[8192];
    int n = svg_serialize(shapes, shape_count, CANVAS_W,
                          CANVAS_H, buf, sizeof(buf));
    if (n < 0 || gui_file_write("drawing.svg", buf,
                                (size_t)n) != 0) {
        img_set_status("Could not save drawing.svg.",
                       "drawing.svg を保存できませんでした",
                       1);
        return;
    }
    char msg[128];
    msg[0] = '\0';
    img_cat(msg, sizeof(msg),
            L("Saved drawing.svg (", "drawing.svg に保存 ("));
    img_cat_num(msg, sizeof(msg), n);
    img_cat(msg, sizeof(msg), " B).");
    size_t i = 0;
    while (msg[i] != '\0' && i + 1 < sizeof(img_status)) {
        img_status[i] = msg[i];
        i++;
    }
    img_status[i] = '\0';
    img_status_err = 0;
    log_state("saved svg");
}

static void load_svg(void) {
    static char buf[16384];
    long len = gui_file_read("drawing.svg", buf,
                             sizeof(buf) - 1);
    if (len <= 0) {
        img_set_status("drawing.svg not found.",
                       "drawing.svg がありません", 1);
        return;
    }
    buf[len] = '\0';
    int unsup = 0;
    int got = svg_parse(buf, (size_t)len, shapes,
                        SVG_MAX_SHAPES, NULL, NULL, &unsup);
    if (got < 0) {
        img_set_status("drawing.svg is not an SVG file.",
                       "drawing.svg はSVG形式ではありません",
                       1);
        return;
    }
    shape_count = got;
    sel = 0;
    render();
    char msg[160];
    msg[0] = '\0';
    img_cat(msg, sizeof(msg),
            L("Loaded drawing.svg: ", "drawing.svg 読込: "));
    img_cat_num(msg, sizeof(msg), got);
    img_cat(msg, sizeof(msg), L(" shapes", " 図形"));
    if (unsup > 0) {
        img_cat(msg, sizeof(msg),
                L(", unsupported elements skipped: ",
                  "、非対応要素を除外: "));
        img_cat_num(msg, sizeof(msg), unsup);
    }
    size_t i = 0;
    while (msg[i] != '\0' && i + 1 < sizeof(img_status)) {
        img_status[i] = msg[i];
        i++;
    }
    img_status[i] = '\0';
    img_status_err = 0;
    log_state("loaded svg");
}

static void export_img(const char *name, int fmt) {
    render();
    int n = img_save(name, fmt);
    if (n > 0) {
        char msg[128];
        msg[0] = '\0';
        img_cat(msg, sizeof(msg), L("Exported ", "書き出し "));
        img_cat(msg, sizeof(msg), name);
        img_cat(msg, sizeof(msg), " (");
        img_cat_num(msg, sizeof(msg), n);
        img_cat(msg, sizeof(msg), " B).");
        size_t i = 0;
        while (msg[i] != '\0' && i + 1 < sizeof(img_status)) {
            img_status[i] = msg[i];
            i++;
        }
        img_status[i] = '\0';
        img_status_err = 0;
        log_state(fmt == IMG_FMT_PNG ? "exported png"
                                     : "exported bmp");
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("SVG Editor (rect/circle/ellipse/line/"
                     "path/text, 320x200)",
                     "SVGエディター (矩形/円/楕円/線/パス/"
                     "テキスト、320x200)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    char line[256];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Shapes: ", "図形: "));
    img_cat_num(line, sizeof(line), shape_count);
    if (shape_count > 0) {
        img_cat(line, sizeof(line), "  [");
        img_cat_num(line, sizeof(line), sel + 1);
        img_cat(line, sizeof(line), "] ");
        img_cat(line, sizeof(line),
                svg_shape_name(shapes[sel].type, LANG_JA));
        img_cat(line, sizeof(line), " x=");
        img_cat_num(line, sizeof(line), shapes[sel].x);
        img_cat(line, sizeof(line), " y=");
        img_cat_num(line, sizeof(line), shapes[sel].y);
        img_cat(line, sizeof(line), " w=");
        img_cat_num(line, sizeof(line), shapes[sel].w);
        img_cat(line, sizeof(line), " h=");
        img_cat_num(line, sizeof(line), shapes[sel].h);
    }
    img_cat(line, sizeof(line),
            L("  Next add: ", "  次の追加: "));
    img_cat(line, sizeof(line),
            svg_shape_name(add_type, LANG_JA));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 6;
    /* 白地のキャンバス枠。 */
    gui_fill((uint32_t)x - 2, (uint32_t)y - 2, 484, 304,
             th->border);
    img_preview(x, y, 480, 300, NULL, NULL);
    img_draw_footer(
        "Tab select, arrows move, [ ] size, C color, "
        "A add, D delete, E text, S save SVG, O load, "
        "P PNG, B BMP",
        "Tab=選択、矢印=移動、[ ]=大きさ、C=色、A=追加、"
        "D=削除、E=文言、S=SVG保存、O=読込、P=PNG、B=BMP");
}

static void on_key(int c) {
    if (c == '\t') {
        if (shape_count > 0) {
            sel = (sel + 1) % shape_count;
        }
        log_state("selected");
    } else if (c == KEY_LEFT) {
        move_sel(-5, 0);
    } else if (c == KEY_RIGHT) {
        move_sel(5, 0);
    } else if (c == KEY_UP) {
        move_sel(0, -5);
    } else if (c == KEY_DOWN) {
        move_sel(0, 5);
    } else if (c == '[') {
        resize_sel(-5);
    } else if (c == ']') {
        resize_sel(5);
    } else if (c == 'c' || c == 'C') {
        if (shape_count > 0) {
            uint32_t cur = shapes[sel].color;
            int idx = 0;
            for (int i = 0; i < 8; i++) {
                if (PALETTE[i] == cur) {
                    idx = i;
                }
            }
            shapes[sel].color = PALETTE[(idx + 1) % 8];
            render();
            log_state("color");
        }
    } else if (c == 'a' || c == 'A') {
        add_shape();
    } else if (c == 'd' || c == 'D') {
        if (shape_count > 0) {
            for (int i = sel; i + 1 < shape_count; i++) {
                shapes[i] = shapes[i + 1];
            }
            shape_count--;
            if (sel >= shape_count && sel > 0) {
                sel--;
            }
            render();
            log_state("deleted");
        }
    } else if (c == 'e' || c == 'E') {
        if (shape_count > 0 &&
            shapes[sel].type == SVG_SHAPE_TEXT) {
            int idx = 0;
            for (int i = 0; i < 4; i++) {
                int same = 1;
                for (int j = 0; TEXTS[i][j] != '\0' ||
                                shapes[sel].text[j] != '\0';
                     j++) {
                    if (TEXTS[i][j] != shapes[sel].text[j]) {
                        same = 0;
                        break;
                    }
                }
                if (same) {
                    idx = i;
                }
            }
            g_strcpy(shapes[sel].text, TEXTS[(idx + 1) % 4]);
            render();
            log_state("text");
        }
    } else if (c == 's' || c == 'S') {
        save_svg();
    } else if (c == 'o' || c == 'O') {
        load_svg();
    } else if (c == 'p' || c == 'P') {
        export_img("drawing.png", IMG_FMT_PNG);
    } else if (c == 'b' || c == 'B') {
        export_img("drawing.bmp", IMG_FMT_BMP);
    }
}

void app_main(void) {
    gui_log("svgedit: isolated app started");
    default_scene();
    render();
    img_set_status("Tab selects a shape. S saves "
                   "drawing.svg, P/B export PNG/BMP.",
                   "Tabで図形選択。Sでdrawing.svg保存、"
                   "P/BでPNG/BMP書き出し",
                   0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("svgedit: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK && shape_count > 0) {
            /* クリック位置へ選択図形を寄せる。 */
            int cx = (ev.x - 12) * CANVAS_W / 480;
            int cy = (ev.y - 10 - (int)g_theme.cell_h * 2 - 10) *
                     CANVAS_H / 300;
            if (cx >= 0 && cx < CANVAS_W && cy >= 0 &&
                cy < CANVAS_H) {
                move_sel(cx - shapes[sel].x,
                         cy - shapes[sel].y);
            }
        }
        draw();
    }
}
