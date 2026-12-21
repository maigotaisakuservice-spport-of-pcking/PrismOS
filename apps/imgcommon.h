/* PrismOS — 画像系 4 アプリ共通のゲスト側部品
 * (110 本プログラム第 45 弾)。ファイル一覧・読み込み・
 * プレビュー描画・状態表示を共有する。画像の解釈と
 * 変換は kernel/imgcore.c (純粋ロジック) が行い、
 * ファイルの読み書きは保護ファイル拒否つきの委譲で
 * シェル経由。対応は BMP/PNG/PPM のみで、上限は
 * 320x200・ファイル 256KB (画面にも明記する)。
 */
#ifndef PRISM_IMGCOMMON_H
#define PRISM_IMGCOMMON_H

#include "guilib.h"

#include "../kernel/imgcore.h"
#include "../kernel/imgcore.c"
#include "../shell/inflate.c"
/* inflate.c と同名の静的表があるため改名して取り込む。 */
#define LENGTH_BASE deflate_length_base
#define LENGTH_EXTRA deflate_length_extra
#define DIST_BASE deflate_dist_base
#define DIST_EXTRA deflate_dist_extra
#include "../shell/deflate.c"
#undef LENGTH_BASE
#undef LENGTH_EXTRA
#undef DIST_BASE
#undef DIST_EXTRA

#define IMG_MAX_W 320
#define IMG_MAX_H 200
#define IMG_RGB_CAP (IMG_MAX_W * IMG_MAX_H * 3)
#define IMG_FILE_CAP (256 * 1024)
#define IMG_MAX_FILES 64

static uint8_t img_rgb[IMG_RGB_CAP];
static uint8_t img_file[IMG_FILE_CAP];
/* 作業領域。写真調整では元画像の保管にも使うため
 * 共用体にして RW セグメントを抑える。 */
static union {
    uint8_t scratch[IMG_RGB_CAP + 8192];
    uint8_t orig[IMG_RGB_CAP];
} img_work;
#define img_scratch img_work.scratch
#define img_orig img_work.orig

static char img_names[IMG_MAX_FILES][64];
static uint32_t img_sizes[IMG_MAX_FILES];
static int img_count;
static int img_w;
static int img_h;
static int img_loaded; /* img_rgb に画像がある */
static char img_status[192];
static int img_status_err;

static void img_set_status(const char *en, const char *ja,
                           int err) {
    const char *s = L(en, ja);
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(img_status)) {
        img_status[i] = s[i];
        i++;
    }
    img_status[i] = '\0';
    img_status_err = err;
}

static void img_status_clear(void) {
    img_status[0] = '\0';
    img_status_err = 0;
}

/* 文字列へ数値などを継ぎ足す小物。 */
static void img_cat(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}
static void img_cat_num(char *buf, size_t cap, int v) {
    if (v < 0) {
        img_cat(buf, cap, "-");
        v = -v;
    }
    size_t p = g_strlen(buf);
    if (p + 12 < cap) {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        *e = '\0';
    }
}

/* .bmp/.png/.ppm を走査する (名前順は VFS 順)。 */
static void img_scan(void) {
    img_count = 0;
    static const char *const exts[3] = {".bmp", ".png", ".ppm"};
    for (int e = 0; e < 3; e++) {
        for (uint32_t i = 0; i < 256; i++) {
            gui_file_ent ent;
            g_memset(&ent, 0, sizeof(ent));
            if (gui_file_list(exts[e], i, &ent) != 0) {
                break;
            }
            if (img_count >= IMG_MAX_FILES) {
                return;
            }
            int dup = 0;
            for (int k = 0; k < img_count; k++) {
                int same = 1;
                for (int j = 0; j < 64; j++) {
                    if (img_names[k][j] != ent.name[j]) {
                        same = 0;
                        break;
                    }
                    if (ent.name[j] == '\0') {
                        break;
                    }
                }
                if (same) {
                    dup = 1;
                    break;
                }
            }
            if (dup) {
                continue;
            }
            g_strcpy(img_names[img_count], ent.name);
            img_sizes[img_count] = ent.size;
            img_count++;
        }
    }
}

/* 失敗理由を状態行へ。 */
static void img_report_err(int rc, const char *name) {
    char buf[192];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), name);
    img_cat(buf, sizeof(buf), ": ");
    if (rc == IMG_ERR_FORMAT) {
        img_cat(buf, sizeof(buf),
                L("unsupported format (BMP/PNG/PPM only)",
                  "未対応の形式です (BMP/PNG/PPMのみ)"));
    } else if (rc == IMG_ERR_BROKEN) {
        img_cat(buf, sizeof(buf),
                L("file is broken or truncated",
                  "ファイルが壊れています"));
    } else if (rc == IMG_ERR_TOO_BIG) {
        img_cat(buf, sizeof(buf),
                L("too large (max 320x200, 256KB)",
                  "大きすぎます (上限320x200・256KB)"));
    } else {
        img_cat(buf, sizeof(buf),
                L("could not read/write",
                  "読み書きできませんでした"));
    }
    size_t i = 0;
    while (buf[i] != '\0' && i + 1 < sizeof(img_status)) {
        img_status[i] = buf[i];
        i++;
    }
    img_status[i] = '\0';
    img_status_err = 1;
}

/* ファイルを img_rgb へ読む。成功したら 0。 */
static int img_load(const char *name) {
    long len = gui_file_read(name, img_file, sizeof(img_file));
    if (len <= 0) {
        img_report_err(IMG_ERR_BROKEN, name);
        return -1;
    }
    int rc = img_decode(img_file, (size_t)len, img_rgb,
                        IMG_RGB_CAP, &img_w, &img_h, img_scratch,
                        sizeof(img_work.scratch));
    if (rc != IMG_OK) {
        img_report_err(rc, name);
        img_loaded = 0;
        return -1;
    }
    img_loaded = 1;
    return 0;
}

/* img_rgb を形式 fmt で名前 name へ保存する。書いた
 * バイト数、失敗は負数。 */
static int img_save(const char *name, int fmt) {
    int n = img_encode(fmt, img_rgb, img_w, img_h, img_file,
                       sizeof(img_file), img_scratch,
                       sizeof(img_work.scratch));
    if (n < 0) {
        img_report_err(n, name);
        return n;
    }
    if (gui_file_write(name, img_file, (size_t)n) != 0) {
        img_report_err(IMG_ERR_NOMEM, name);
        return -1;
    }
    return n;
}

/* プレビュー描画。同じ色の連なりをまとめて描く
 * (色は 4 ビット/成分に落として連なりを増やす)。 */
static void img_preview(int x, int y, int max_w, int max_h,
                        int *out_w, int *out_h) {
    if (!img_loaded || img_w <= 0 || img_h <= 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("(no image)", "(画像なし)"), g_theme.dim,
                       (int32_t)g_theme.window_bg);
        if (out_w != NULL) *out_w = 0;
        if (out_h != NULL) *out_h = 0;
        return;
    }
    int dw = max_w;
    int dh = dw * img_h / img_w;
    if (dh > max_h) {
        dh = max_h;
        dw = dh * img_w / img_h;
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    /* 描画 syscall の回数を抑えるため、大きなプレビュー
     * は 2px ブロックで描く。 */
    int step_x = dw > 160 ? 4 : dw > 96 ? 3 : dw > 48 ? 2 : 1;
    int step_y = dh > 120 ? 4 : dh > 72 ? 3 : dh > 36 ? 2 : 1;
    for (int dy = 0; dy < dh; dy += step_y) {
        int sy = dy * img_h / dh;
        int run_x = 0;
        uint32_t run_c = 0;
        for (int dx = 0; dx <= dw; dx += step_x) {
            uint32_t c = 0;
            if (dx < dw) {
                int sx = dx * img_w / dw;
                const uint8_t *p =
                    img_rgb + ((size_t)sy * (size_t)img_w +
                               (size_t)sx) *
                                  3u;
                c = ((uint32_t)(p[0] & 0xF0) << 16) |
                    ((uint32_t)(p[1] & 0xF0) << 8) |
                    (uint32_t)(p[2] & 0xF0);
            }
            if (dx == 0) {
                run_c = c;
                run_x = 0;
            } else if (c != run_c || dx >= dw) {
                int run_w = dx - run_x;
                if (run_x + run_w > dw) {
                    run_w = dw - run_x;
                }
                int run_h = step_y;
                if (dy + run_h > dh) {
                    run_h = dh - dy;
                }
                if (run_w > 0) {
                    gui_fill((uint32_t)(x + run_x),
                             (uint32_t)(y + dy),
                             (uint32_t)run_w, (uint32_t)run_h,
                             run_c);
                }
                run_c = c;
                run_x = dx;
            }
        }
    }
    if (out_w != NULL) *out_w = dw;
    if (out_h != NULL) *out_h = dh;
}

/* 状態行と操作説明を画面下へ描く。 */
static void img_draw_footer(const char *help_en,
                            const char *help_ja) {
    int cell_h = (int)g_theme.cell_h;
    if (img_status[0] != '\0') {
        gui_text_small(12,
                       (uint32_t)((int)g_theme.surf_h -
                                  2 * cell_h - 6),
                       img_status,
                       img_status_err ? 0xE5484D : g_theme.accent,
                       (int32_t)g_theme.window_bg);
    }
    gui_text_small(12,
                   (uint32_t)((int)g_theme.surf_h - cell_h - 4),
                   L(help_en, help_ja), g_theme.dim,
                   (int32_t)g_theme.window_bg);
}

/* ファイル一覧を描く。selected 行を強調し、marked が
 * 非 NULL なら選択マークも出す。戻り値は一覧の下端 y。 */
static int img_draw_list(int x, int y, int selected,
                         const uint8_t *marked, int max_rows) {
    int cell_h = (int)g_theme.cell_h;
    int rows = img_count < max_rows ? img_count : max_rows;
    int start = 0;
    if (selected >= rows && rows > 0) {
        start = selected - rows + 1;
    }
    for (int i = 0; i < rows; i++) {
        int idx = start + i;
        char line[128];
        line[0] = '\0';
        img_cat(line, sizeof(line), idx == selected ? "> " : "  ");
        if (marked != NULL) {
            img_cat(line, sizeof(line),
                    marked[idx] ? "[x] " : "[ ] ");
        }
        img_cat(line, sizeof(line), img_names[idx]);
        img_cat(line, sizeof(line), "  ");
        img_cat_num(line, sizeof(line), (int)img_sizes[idx]);
        img_cat(line, sizeof(line), " B");
        gui_text_small((uint32_t)x,
                       (uint32_t)(y + i * cell_h), line,
                       idx == selected ? g_theme.accent
                                       : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    if (img_count == 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("No BMP/PNG/PPM images found.",
                         "BMP/PNG/PPM画像がありません"),
                       g_theme.text,
                       (int32_t)g_theme.window_bg);
        return y + cell_h;
    }
    return y + rows * cell_h;
}

/* 基名 + 接尾辞 + 拡張子で出力名を作る。 */
static void img_out_name(char *out, size_t cap, const char *src,
                         const char *suffix, int fmt) {
    size_t n = g_strlen(src);
    size_t base = n;
    for (size_t i = 0; i < n; i++) {
        if (src[i] == '.') {
            base = i;
        }
    }
    size_t p = 0;
    for (size_t i = 0; i < base && p + 1 < cap; i++) {
        out[p++] = src[i];
    }
    /* 名前上限 (32 文字) に収まるよう基名を切り詰める。 */
    size_t need = g_strlen(suffix) + 4;
    if (p + need >= cap) {
        p = cap > need + 1 ? cap - need - 1 : 0;
    }
    out[p] = '\0';
    img_cat(out, cap, suffix);
    img_cat(out, cap, img_fmt_ext(fmt));
}

#endif /* PRISM_IMGCOMMON_H */
