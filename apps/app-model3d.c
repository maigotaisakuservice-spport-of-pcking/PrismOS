/* PrismOS — 簡易3Dモデリング (分離ゲスト)
 *
 * 110 本プログラム第 49 弾 (79/110)。立方体・球・
 * 円柱・円錐・四角錐のプリミティブを最大 8 個配置し、
 * 移動・Y軸回転・拡大縮小して、面塗り (画家法) か
 * ワイヤーフレームで表示する。model.obj へ OBJ 形式
 * (v/f のみ) で保存し、読み込みもできる。読み込んだ
 * メッシュは 1 個のカスタムオブジェクトになる。
 * 座標は固定小数点の整数演算のみ。
 *
 * 操作: Tab=選択、矢印=移動、PgUp/PgDn=奥行き、
 * R=回転、+/-=拡大縮小、1-5=プリミティブ追加、
 * D=削除、W=表示切替、S/F6=保存、O=読込。
 */
#include "guilib.h"
#include "../kernel/model3dcore.h"
#include "../kernel/model3dcore.c"

static m3_object objs[M3_MAX_OBJECTS];
static int nobj;
static int sel;
static int wire;
static m3_vec custom_v[M3_MAX_VERTS];
static m3_face custom_f[M3_MAX_FACES];
static int custom_nv, custom_nf;
static m3_vec verts[M3_MAX_VERTS];
static m3_face faces[M3_MAX_FACES];
static int nv, nf;
static char status[192];
static int status_err;
static char filebuf[65536];

static const uint32_t PALETTE[8] = {
    0xE5484D, 0x3E9B4F, 0x3B82F6, 0xF5A524,
    0x8E4EC6, 0x12A594, 0xE93D82, 0x8B9A46};

static void cat(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void cat_num(char *buf, size_t cap, int v) {
    if (v < 0) {
        cat(buf, cap, "-");
        v = -v;
    }
    size_t p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}
static void set_status(const char *en, const char *ja,
                       int err) {
    const char *s = L(en, ja);
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = s[i];
        i++;
    }
    status[i] = '\0';
    status_err = err;
}

static const char *type_name(int t) {
    switch (t) {
    case M3_CUBE: return L("Cube", "立方体");
    case M3_SPHERE: return L("Sphere", "球");
    case M3_CYLINDER: return L("Cylinder", "円柱");
    case M3_CONE: return L("Cone", "円錐");
    case M3_PYRAMID: return L("Pyramid", "四角錐");
    default: return L("Loaded mesh", "読込メッシュ");
    }
}

static int rebuild(void) {
    return m3_build(objs, nobj, custom_v, custom_nv, custom_f,
                    custom_nf, verts, M3_MAX_VERTS, &nv, faces,
                    M3_MAX_FACES, &nf);
}

static void log_state(const char *what) {
    rebuild();
    char buf[256];
    buf[0] = '\0';
    cat(buf, sizeof(buf), "model3d: ");
    cat(buf, sizeof(buf), what);
    cat(buf, sizeof(buf), " objects ");
    cat_num(buf, sizeof(buf), nobj);
    cat(buf, sizeof(buf), " verts ");
    cat_num(buf, sizeof(buf), nv);
    cat(buf, sizeof(buf), " faces ");
    cat_num(buf, sizeof(buf), nf);
    cat(buf, sizeof(buf), " checksum ");
    cat_num(buf, sizeof(buf),
            (int)(m3_checksum(verts, nv, faces, nf) & 0xFFFF));
    cat(buf, sizeof(buf), " sel ");
    cat_num(buf, sizeof(buf), sel);
    gui_log(buf);
}

static void save_obj(void) {
    if (rebuild() != 0) {
        set_status("Scene too large to build.",
                   "シーンが大きすぎます", 1);
        return;
    }
    int n = m3_obj_write(verts, nv, faces, nf, filebuf,
                         sizeof(filebuf));
    if (n < 0 || gui_file_write("model.obj", filebuf,
                                (size_t)n) != 0) {
        set_status("Could not save model.obj.",
                   "model.obj に保存できませんでした", 1);
        return;
    }
    set_status("Saved model.obj (v/f only).",
               "model.obj に保存しました (v/fのみ)", 0);
    log_state("saved");
}

static void load_obj(void) {
    long len = gui_file_read("model.obj", filebuf,
                             sizeof(filebuf) - 1);
    if (len <= 0) {
        set_status("model.obj not found.",
                   "model.obj がありません", 1);
        return;
    }
    int ignored = 0;
    if (m3_obj_parse(filebuf, (size_t)len, custom_v,
                     M3_MAX_VERTS, &custom_nv, custom_f,
                     M3_MAX_FACES, &custom_nf, &ignored) != 0) {
        set_status("model.obj is broken or too large "
                   "(max 512 verts / 1024 faces).",
                   "model.obj が壊れているか大きすぎます "
                   "(上限512頂点/1024面)",
                   1);
        return;
    }
    nobj = 1;
    sel = 0;
    objs[0].type = M3_CUSTOM;
    objs[0].x = objs[0].y = objs[0].z = 0;
    objs[0].scale = 256;
    objs[0].rot = 0;
    objs[0].color = PALETTE[2];
    rebuild();
    char buf[192];
    buf[0] = '\0';
    cat(buf, sizeof(buf),
        L("Loaded model.obj. Ignored lines: ",
          "model.obj を読み込みました。無視した行: "));
    cat_num(buf, sizeof(buf), ignored);
    size_t i = 0;
    while (buf[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = buf[i];
        i++;
    }
    status[i] = '\0';
    status_err = 0;
    log_state("loaded");
}

/* 三角形の走査線塗り。 */
static void fill_tri(int32_t x0, int32_t y0, int32_t x1,
                     int32_t y1, int32_t x2, int32_t y2,
                     uint32_t rgb) {
    int32_t ymin = y0, ymax = y0;
    if (y1 < ymin) ymin = y1;
    if (y2 < ymin) ymin = y2;
    if (y1 > ymax) ymax = y1;
    if (y2 > ymax) ymax = y2;
    if (ymin < 0) ymin = 0;
    if (ymax > (int32_t)g_theme.surf_h - 1) {
        ymax = (int32_t)g_theme.surf_h - 1;
    }
    const int32_t xs[3] = {x0, x1, x2};
    const int32_t ys[3] = {y0, y1, y2};
    for (int32_t y = ymin; y <= ymax; y++) {
        int32_t lo = 0, hi = 0;
        int found = 0;
        for (int e = 0; e < 3; e++) {
            int32_t ax = xs[e], ay = ys[e];
            int32_t bx = xs[(e + 1) % 3], by = ys[(e + 1) % 3];
            if ((ay <= y && by > y) || (by <= y && ay > y)) {
                int32_t x = ax + (y - ay) * (bx - ax) / (by - ay);
                if (!found || x < lo) lo = x;
                if (!found || x > hi) hi = x;
                found = 1;
            }
        }
        if (found && hi >= lo) {
            if (lo < 0) lo = 0;
            if (hi > (int32_t)g_theme.surf_w - 1) {
                hi = (int32_t)g_theme.surf_w - 1;
            }
            if (hi >= lo) {
                gui_fill((uint32_t)lo, (uint32_t)y,
                         (uint32_t)(hi - lo + 1), 1, rgb);
            }
        }
    }
}

static uint32_t shade(uint32_t rgb, int level) {
    /* level 0..255 */
    uint32_t r = ((rgb >> 16) & 0xFF) * (uint32_t)level / 255;
    uint32_t g = ((rgb >> 8) & 0xFF) * (uint32_t)level / 255;
    uint32_t b = (rgb & 0xFF) * (uint32_t)level / 255;
    return (r << 16) | (g << 8) | b;
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("3D Modeler (max 8 objects, OBJ v/f)",
                     "3Dモデリング (最大8個、OBJ v/f)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    char line[320];
    line[0] = '\0';
    for (int i = 0; i < nobj; i++) {
        cat(line, sizeof(line), i == sel ? "[" : " ");
        cat_num(line, sizeof(line), i + 1);
        cat(line, sizeof(line), ":");
        cat(line, sizeof(line), type_name(objs[i].type));
        cat(line, sizeof(line), i == sel ? "] " : "  ");
    }
    if (nobj == 0) {
        cat(line, sizeof(line),
            L("(empty - press 1-5 to add)",
              "(空です。1-5で追加)"));
    }
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    if (nobj > 0) {
        line[0] = '\0';
        cat(line, sizeof(line), L("Pos ", "位置 "));
        cat_num(line, sizeof(line), objs[sel].x / 64);
        cat(line, sizeof(line), ",");
        cat_num(line, sizeof(line), objs[sel].y / 64);
        cat(line, sizeof(line), ",");
        cat_num(line, sizeof(line), objs[sel].z / 64);
        cat(line, sizeof(line), L("  Scale ", "  拡大 "));
        cat_num(line, sizeof(line), objs[sel].scale * 100 / 256);
        cat(line, sizeof(line), "%  ");
        cat(line, sizeof(line), L("Rot ", "回転 "));
        cat_num(line, sizeof(line), objs[sel].rot);
        cat(line, sizeof(line), "/16  ");
        cat(line, sizeof(line),
            wire ? L("Wireframe", "ワイヤーフレーム")
                 : L("Filled", "面塗り"));
        gui_text_small((uint32_t)x, (uint32_t)y, line, th->dim,
                       (int32_t)th->window_bg);
    }
    /* 描画領域。 */
    int top = y + cell_h + 8;
    int bottom = (int)th->surf_h - 2 * cell_h - 14;
    int cx = (int)th->surf_w / 2;
    int cy = (top + bottom) / 2;
    int zoom = (bottom - top) / 4;
    if (zoom < 30) zoom = 30;
    if (rebuild() == 0 && nv > 0) {
        static int32_t xy[M3_MAX_VERTS][2];
        static int32_t zz[M3_MAX_VERTS];
        m3_project(verts, nv, cx, cy, zoom, xy, zz);
        /* 面を奥から手前へ (単純挿入ソート)。 */
        static int order[M3_MAX_FACES];
        for (int i = 0; i < nf; i++) {
            order[i] = i;
        }
        for (int i = 1; i < nf; i++) {
            int v = order[i];
            int32_t zv = zz[faces[v].a] + zz[faces[v].b] +
                         zz[faces[v].c];
            int j = i - 1;
            while (j >= 0 &&
                   zz[faces[order[j]].a] +
                           zz[faces[order[j]].b] +
                           zz[faces[order[j]].c] <
                       zv) {
                order[j + 1] = order[j];
                j--;
            }
            order[j + 1] = v;
        }
        for (int i = 0; i < nf; i++) {
            const m3_face *f = &faces[order[i]];
            uint32_t base = objs[f->obj].color;
            if (wire) {
                uint32_t c = (int)f->obj == sel
                                 ? th->accent
                                 : base;
                gui_line(xy[f->a][0], xy[f->a][1], xy[f->b][0],
                         xy[f->b][1], c);
                gui_line(xy[f->b][0], xy[f->b][1], xy[f->c][0],
                         xy[f->c][1], c);
                gui_line(xy[f->c][0], xy[f->c][1], xy[f->a][0],
                         xy[f->a][1], c);
            } else {
                /* 法線の z 成分で明暗を付ける。 */
                int64_t ux = verts[f->b].x - verts[f->a].x;
                int64_t uy = verts[f->b].y - verts[f->a].y;
                int64_t vx = verts[f->c].x - verts[f->a].x;
                int64_t vy = verts[f->c].y - verts[f->a].y;
                int64_t nz = ux * vy - uy * vx;
                int level = 150;
                if (nz > 0) {
                    level = 150 + (int)(nz / 512);
                } else {
                    level = 150 + (int)(nz / 1024);
                }
                if (level > 255) level = 255;
                if (level < 60) level = 60;
                fill_tri(xy[f->a][0], xy[f->a][1], xy[f->b][0],
                         xy[f->b][1], xy[f->c][0], xy[f->c][1],
                         shade(base, level));
                if ((int)f->obj == sel) {
                    gui_line(xy[f->a][0], xy[f->a][1],
                             xy[f->b][0], xy[f->b][1],
                             th->accent);
                    gui_line(xy[f->b][0], xy[f->b][1],
                             xy[f->c][0], xy[f->c][1],
                             th->accent);
                    gui_line(xy[f->c][0], xy[f->c][1],
                             xy[f->a][0], xy[f->a][1],
                             th->accent);
                }
            }
        }
    }
    if (status[0] != '\0') {
        gui_text_small(12,
                       (uint32_t)((int)th->surf_h - 2 * cell_h - 6),
                       status,
                       status_err ? 0xE5484D : th->accent,
                       (int32_t)th->window_bg);
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Tab select, arrows move, PgUp/PgDn depth, R rotate, "
          "+/- scale, 1-5 add, D delete, W wire, S save, O load",
          "Tab選択、矢印移動、PgUp/PgDn奥行き、R回転、"
          "+/-拡大、1-5追加、D削除、W表示、S保存、O読込"),
        th->dim, (int32_t)th->window_bg);
}

static void add_object(int type) {
    if (nobj >= M3_MAX_OBJECTS) {
        set_status("At most 8 objects.", "最大8個までです", 1);
        return;
    }
    m3_object *o = &objs[nobj];
    o->type = (uint8_t)type;
    o->x = (nobj % 3 - 1) * 320;
    o->y = (nobj / 3) * 320 - 160;
    o->z = 0;
    o->scale = 256;
    o->rot = 0;
    o->color = PALETTE[nobj & 7];
    sel = nobj;
    nobj++;
    if (rebuild() != 0) {
        nobj--;
        sel = nobj > 0 ? nobj - 1 : 0;
        set_status("Mesh too large (max 512 verts / 1024 "
                   "faces).",
                   "メッシュが大きすぎます (上限512頂点/"
                   "1024面)",
                   1);
        return;
    }
    set_status("Object added.", "オブジェクトを追加しました",
               0);
    log_state("added");
}

static void on_key(int c) {
    if (c >= '1' && c <= '5') {
        add_object(c - '1');
        return;
    }
    if (c == 's' || c == 'S' || c == KEY_F6) {
        save_obj();
        return;
    }
    if (c == 'o' || c == 'O') {
        load_obj();
        return;
    }
    if (c == 'w' || c == 'W') {
        wire = !wire;
        log_state("wire");
        return;
    }
    if (nobj == 0) {
        return;
    }
    m3_object *o = &objs[sel];
    if (c == '\t') {
        sel = (sel + 1) % nobj;
        log_state("select");
    } else if (c == KEY_LEFT) {
        o->x -= 64;
        log_state("move");
    } else if (c == KEY_RIGHT) {
        o->x += 64;
        log_state("move");
    } else if (c == KEY_UP) {
        o->y += 64;
        log_state("move");
    } else if (c == KEY_DOWN) {
        o->y -= 64;
        log_state("move");
    } else if (c == KEY_PGUP) {
        o->z -= 64;
        log_state("move");
    } else if (c == KEY_PGDN) {
        o->z += 64;
        log_state("move");
    } else if (c == 'r') {
        o->rot = (o->rot + 1) & 15;
        log_state("rotate");
    } else if (c == 'R') {
        o->rot = (o->rot + 15) & 15;
        log_state("rotate");
    } else if (c == '+' || c == '=') {
        if (o->scale < 1024) o->scale += 32;
        log_state("scale");
    } else if (c == '-') {
        if (o->scale > 64) o->scale -= 32;
        log_state("scale");
    } else if (c == 'd' || c == 'D') {
        for (int i = sel; i + 1 < nobj; i++) {
            objs[i] = objs[i + 1];
        }
        nobj--;
        if (sel >= nobj && sel > 0) sel--;
        rebuild();
        set_status("Object deleted.",
                   "オブジェクトを削除しました", 0);
        log_state("deleted");
    }
}

void app_main(void) {
    gui_log("model3d: isolated app started");
    nobj = 0;
    sel = 0;
    add_object(M3_CUBE);
    objs[0].x = 0;
    objs[0].y = 0;
    rebuild();
    set_status("Press 1-5 to add primitives. S saves model.obj.",
               "1-5でプリミティブ追加。Sでmodel.obj保存", 0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("model3d: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
