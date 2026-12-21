/* PrismOS — GIFアニメーション作成 (分離ゲスト)
 *
 * 110 本プログラム第 48 弾 (76/110)。BMP/PNG/PPM 画像を
 * フレームとして集め (最大 6 枚、128x80 へ縮小、
 * 256 色 3-3-2 パレットへ量子化)、GIF89a (LZW 自前
 * 符号化、無限ループ) を anim.gif へ保存する。保存した
 * GIF の読み込み・再生もできる (全体フレームのみ、
 * 部分画像は未対応)。プレビュー再生は 1 秒間隔の
 * tick で進む。フレーム間隔は GIF に記録される。
 *
 * 操作: Tab=画像一覧 (Space=フレーム選択、Enter=開く)、
 * A=選択画像をフレーム追加、V=色違いフレーム追加、
 * D=最終フレーム削除、左右=間隔、N=次フレーム、
 * P=再生/停止、S=保存、L=anim.gif 読込。
 */
#include "imgcommon.h"
#include "../kernel/gifcore.h"
#include "../kernel/gifcore.c"

#define GIF_W 128
#define GIF_H 80
#define GIF_MAX_FRAMES 6

static int sel;
static int list_mode;
static uint8_t marked[IMG_MAX_FILES];
static uint8_t frames[GIF_MAX_FRAMES * GIF_W * GIF_H];
static uint8_t palette[768];
static int frame_count;
static int cur_frame;
static int delay_cs = 50;
static int playing;
static int variant; /* 色違いの段階 */
static char cur_name[64];
static int last_saved;
static int loaded_frames;

static void log_state(const char *what) {
    char buf[224];
    buf[0] = '\0';
    img_cat(buf, sizeof(buf), "gifanim: ");
    img_cat(buf, sizeof(buf), what);
    img_cat(buf, sizeof(buf), " frames ");
    img_cat_num(buf, sizeof(buf), frame_count);
    img_cat(buf, sizeof(buf), " cur ");
    img_cat_num(buf, sizeof(buf), cur_frame);
    img_cat(buf, sizeof(buf), " delay ");
    img_cat_num(buf, sizeof(buf), delay_cs);
    img_cat(buf, sizeof(buf), " saved ");
    img_cat_num(buf, sizeof(buf), last_saved);
    img_cat(buf, sizeof(buf), " loaded ");
    img_cat_num(buf, sizeof(buf), loaded_frames);
    gui_log(buf);
}

/* img_rgb (img_w x img_h) を GIF_W x GIF_H へ拡縮し、
 * 色違い段階 variant を適用してフレームとして追加。 */
static int add_frame_from_current(void) {
    if (!img_loaded || frame_count >= GIF_MAX_FRAMES) {
        return -1;
    }
    img_resize(img_rgb, img_w, img_h, img_scratch, GIF_W,
               GIF_H);
    if (variant > 0) {
        /* 色相をずらす代わりにチャンネルを回し、明るさを
         * 段階的に変える (単純なアニメーション用)。 */
        for (int i = 0; i < GIF_W * GIF_H; i++) {
            uint8_t *p = img_scratch + (size_t)i * 3u;
            uint8_t r = p[0], g = p[1], b = p[2];
            if (variant % 3 == 1) {
                p[0] = g; p[1] = b; p[2] = r;
            } else if (variant % 3 == 2) {
                p[0] = b; p[1] = r; p[2] = g;
            }
            int bright = 100 - variant * 10;
            if (bright < 40) bright = 40;
            p[0] = (uint8_t)(p[0] * bright / 100);
            p[1] = (uint8_t)(p[1] * bright / 100);
            p[2] = (uint8_t)(p[2] * bright / 100);
        }
    }
    gif_quantize332(img_scratch, GIF_W * GIF_H,
                    frames + (size_t)frame_count * GIF_W *
                                 GIF_H);
    frame_count++;
    cur_frame = frame_count - 1;
    return 0;
}

static int open_image(int idx) {
    if (idx < 0 || idx >= img_count) {
        return -1;
    }
    if (img_load(img_names[idx]) != 0) {
        return -1;
    }
    g_strcpy(cur_name, img_names[idx]);
    return 0;
}

static void add_marked(void) {
    int added = 0;
    for (int i = 0; i < img_count; i++) {
        if (!marked[i]) {
            continue;
        }
        if (open_image(i) != 0) {
            continue;
        }
        variant = 0;
        if (add_frame_from_current() == 0) {
            added++;
        }
    }
    if (added == 0 && img_loaded) {
        variant = 0;
        if (add_frame_from_current() == 0) {
            added++;
        }
    }
    if (added > 0) {
        img_set_status("Frames added.",
                       "フレームを追加しました", 0);
    } else {
        img_set_status("No frame added (max 6).",
                       "追加できませんでした (上限8枚)", 1);
    }
    log_state("added");
}

static void save_gif(void) {
    if (frame_count == 0) {
        img_set_status("Add frames first (A).",
                       "先にフレームを追加してください (A)",
                       1);
        return;
    }
    int n = gif_encode(img_file, sizeof(img_file), GIF_W,
                       GIF_H, frames, frame_count, delay_cs);
    if (n < 0) {
        img_set_status("GIF encode failed.",
                       "GIF符号化に失敗しました", 1);
        return;
    }
    if (gui_file_write("anim.gif", img_file, (size_t)n) != 0) {
        img_set_status("Could not write anim.gif.",
                       "anim.gif を書けませんでした", 1);
        return;
    }
    last_saved = n;
    img_set_status("Saved anim.gif.",
                   "anim.gif に保存しました", 0);
    log_state("saved");
}

static void load_gif(void) {
    long len = gui_file_read("anim.gif", img_file,
                             sizeof(img_file));
    if (len <= 0) {
        img_set_status("anim.gif not found.",
                       "anim.gif がありません", 1);
        return;
    }
    int delays[GIF_MAX_FRAMES];
    int w = 0, h = 0;
    int got = gif_decode(img_file, (size_t)len, frames,
                         GIF_MAX_FRAMES, GIF_W * GIF_H,
                         palette, delays, &w, &h);
    if (got <= 0) {
        img_set_status("Could not decode anim.gif "
                       "(full frames only).",
                       "anim.gif を復号できませんでした "
                       "(全体フレームのみ対応)",
                       1);
        return;
    }
    frame_count = got;
    loaded_frames = got;
    cur_frame = 0;
    if (delays[0] > 0) {
        delay_cs = delays[0];
    }
    img_set_status("Loaded anim.gif.",
                   "anim.gif を読み込みました", 0);
    log_state("loaded");
}

static void draw_frame_preview(int x, int y) {
    if (frame_count == 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("(no frames)", "(フレームなし)"),
                       g_theme.dim,
                       (int32_t)g_theme.window_bg);
        return;
    }
    /* 現在フレームを 2 倍で描く (色は 4bit/成分に丸め、
     * 同色の連なりをまとめる)。 */
    const uint8_t *fr = frames + (size_t)cur_frame * GIF_W *
                                     GIF_H;
    for (int dy = 0; dy < GIF_H; dy++) {
        int run_x = 0;
        uint32_t run_c = 0;
        for (int dx = 0; dx <= GIF_W; dx++) {
            uint32_t c = 0;
            if (dx < GIF_W) {
                const uint8_t *p =
                    palette + (size_t)fr[dy * GIF_W + dx] *
                                  3u;
                c = ((uint32_t)(p[0] & 0xF0) << 16) |
                    ((uint32_t)(p[1] & 0xF0) << 8) |
                    (uint32_t)(p[2] & 0xF0);
            }
            if (dx == 0) {
                run_c = c;
                run_x = 0;
            } else if (c != run_c || dx >= GIF_W) {
                gui_fill((uint32_t)(x + run_x * 2),
                         (uint32_t)(y + dy * 2),
                         (uint32_t)((dx - run_x) * 2), 2,
                         run_c);
                run_c = c;
                run_x = dx;
            }
        }
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12, y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("GIF Animator (max 6 frames, "
                     "128x80, 256 colors)",
                     "GIFアニメ作成 (最大6枚、128x80、"
                     "256色)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    if (list_mode) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("Space = mark frame, Enter = open, "
                         "Tab = back",
                         "Space=フレーム選択、Enter=開く、"
                         "Tab=戻る"),
                       th->text, (int32_t)th->window_bg);
        y += cell_h + 4;
        img_draw_list(x, y, sel, marked, 16);
        img_draw_footer("Up/Down, Space mark, Enter open, "
                        "Tab back",
                        "上下、Space=選択、Enter=開く、"
                        "Tab=戻る");
        return;
    }
    char line[320];
    line[0] = '\0';
    img_cat(line, sizeof(line), L("Frames: ", "フレーム: "));
    img_cat_num(line, sizeof(line), frame_count);
    img_cat(line, sizeof(line), L("  Showing: ", "  表示: "));
    img_cat_num(line, sizeof(line),
                frame_count ? cur_frame + 1 : 0);
    img_cat(line, sizeof(line), L("  Delay: ", "  間隔: "));
    img_cat_num(line, sizeof(line), delay_cs);
    img_cat(line, sizeof(line), " cs");
    img_cat(line, sizeof(line),
            playing ? L("  Playing", "  再生中")
                    : L("  Paused", "  停止中"));
    if (cur_name[0] != '\0') {
        img_cat(line, sizeof(line), "  ");
        img_cat(line, sizeof(line), cur_name);
    }
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 4;
    draw_frame_preview(x, y);
    img_draw_footer(
        "Tab images, A add frames, V variant, D delete, "
        "Left/Right delay, N next, P play, S save, L load",
        "Tab=画像、A=フレーム追加、V=色違い、D=削除、"
        "左右=間隔、N=次、P=再生、S=保存、L=読込");
}

static void on_key(int c) {
    if (list_mode) {
        if (c == '\t') {
            list_mode = 0;
        } else if (c == KEY_UP && sel > 0) {
            sel--;
        } else if (c == KEY_DOWN && sel + 1 < img_count) {
            sel++;
        } else if (c == ' ') {
            if (sel < img_count) {
                marked[sel] = !marked[sel];
            }
        } else if (c == '\n' || c == '\r') {
            if (open_image(sel) == 0) {
                list_mode = 0;
                log_state("opened");
            }
        }
        return;
    }
    if (c == '\t') {
        img_scan();
        list_mode = 1;
        if (sel >= img_count) {
            sel = img_count > 0 ? img_count - 1 : 0;
        }
    } else if (c == 'a' || c == 'A') {
        add_marked();
    } else if (c == 'v' || c == 'V') {
        variant++;
        if (add_frame_from_current() == 0) {
            img_set_status("Variant frame added.",
                           "色違いフレームを追加しました",
                           0);
        } else {
            img_set_status("No frame added (max 6).",
                           "追加できませんでした (上限8枚)",
                           1);
        }
        log_state("variant");
    } else if (c == 'd' || c == 'D') {
        if (frame_count > 0) {
            frame_count--;
            if (cur_frame >= frame_count) {
                cur_frame = frame_count > 0
                                ? frame_count - 1
                                : 0;
            }
        }
        log_state("deleted");
    } else if (c == KEY_LEFT) {
        delay_cs -= 10;
        if (delay_cs < 10) delay_cs = 10;
        log_state("delay");
    } else if (c == KEY_RIGHT) {
        delay_cs += 10;
        if (delay_cs > 200) delay_cs = 200;
        log_state("delay");
    } else if (c == 'n' || c == 'N') {
        if (frame_count > 0) {
            cur_frame = (cur_frame + 1) % frame_count;
        }
        log_state("next");
    } else if (c == 'p' || c == 'P') {
        playing = !playing;
        log_state("play");
    } else if (c == 's' || c == 'S') {
        save_gif();
    } else if (c == 'l' || c == 'L') {
        load_gif();
    }
}

void app_main(void) {
    gui_log("gifanim: isolated app started");
    gif_palette332(palette);
    img_scan();
    if (img_count > 0) {
        sel = 0;
        marked[0] = 1;
        (void)open_image(0);
        variant = 0;
        (void)add_frame_from_current();
    }
    img_set_status("V adds variant frames. S saves anim.gif, "
                   "L loads it back.",
                   "Vで色違いフレーム追加。Sでanim.gif保存、"
                   "Lで読み戻し",
                   0);
    log_state("ready");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            if (playing && frame_count > 0) {
                cur_frame = (cur_frame + 1) % frame_count;
                draw();
            }
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("gifanim: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
