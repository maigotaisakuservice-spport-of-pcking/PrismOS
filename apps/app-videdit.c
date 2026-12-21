/* PrismOS — 動画編集 (分離ゲスト)
 *
 * 110 本プログラム第 44 弾 (61/110)。既存の動画形式
 * PV1 (vid-01.pv1 … のフレーム連番、4 fps、RGB565、
 * 任意の 8 ビット PCM 音声) のクリップを読み、
 * トリミング区間をタイムラインに並べて結合し、
 * edit-01.pv1 … として書き出す。書き出しは全フレーム
 * を復号して再符号化する (キーフレームは 8 枚ごと、
 * 音声は元のフレームのものを引き継ぐ) ので、区間の
 * 途中から始めても再生できる。書き出したクリップは
 * 動画アプリで Tab キーで切り替えて再生できる。
 *
 * 対応形式は PV1 のみ。それ以外 (mp4 等) はデコーダが
 * 無いため一覧に出さず、画面にも明記する。
 * プレビューは 1 秒刻みの簡易再生 (書き出しは 4 fps)。
 * 上限: クリップ 8 本、1 クリップ 64 フレーム、
 * 区間 16 個、書き出し 32 フレーム (再生側の上限)。
 */
#include "guilib.h"

#include "../kernel/videditcore.h"
#include "../kernel/videditcore.c"
#include "../kernel/video.c"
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

#define MAX_CLIPS 8
#define MAX_CLIP_FRAMES 64
#define FILE_CAP (256 * 1024)

typedef struct {
    char prefix[16];
    int nums[MAX_CLIP_FRAMES];
    int frames;
    uint16_t w;
    uint16_t h;
} clip_t;

static clip_t clips[MAX_CLIPS];
static int clip_count;
static int sel_clip;
static int cursor;     /* 選択クリップ内のフレーム位置 */
static int trim_start;
static int trim_end;
static videdit_seg segs[VIDEDIT_SEG_MAX];
static int seg_count;
static int playing;
static char status[160];
static int status_is_err;

static uint8_t file_buf[FILE_CAP];
static uint16_t pixels[PV1_MAX_PIXELS];
static uint16_t prev_pixels[PV1_MAX_PIXELS];
static uint8_t raw_buf[PV1_MAX_PIXELS * 2 + 8192];
/* 読み込みと書き出しは同時には使わないため共用する
 * (ゲストの RW セグメント上限 1MB に収めるため)。 */
#define out_buf file_buf
static uint16_t cur_w;
static uint16_t cur_h;
static int cur_ok;

static void set_status(const char *en, const char *ja, int err) {
    const char *s = L(en, ja);
    size_t i = 0;
    while (s[i] != '\0' && i + 1 < sizeof(status)) {
        status[i] = s[i];
        i++;
    }
    status[i] = '\0';
    status_is_err = err;
}

static void log_line(const char *prefix, int a, int b) {
    char buf[96];
    size_t p = 0;
    while (prefix[p] != '\0' && p + 1 < sizeof(buf)) {
        buf[p] = prefix[p];
        p++;
    }
    buf[p++] = ' ';
    char *e = g_append_u32(buf + p, (uint32_t)a);
    p = (size_t)(e - buf);
    buf[p++] = ' ';
    e = g_append_u32(buf + p, (uint32_t)b);
    p = (size_t)(e - buf);
    buf[p] = '\0';
    gui_log(buf);
}

/* .pv1 ファイルを走査してクリップにまとめる。 */
static void scan_clips(void) {
    clip_count = 0;
    for (uint32_t i = 0; i < 256; i++) {
        gui_file_ent ent;
        g_memset(&ent, 0, sizeof(ent));
        if (gui_file_list(".pv1", i, &ent) != 0) {
            break;
        }
        char prefix[16];
        int num = 0;
        if (videdit_parse_name(ent.name, prefix, sizeof(prefix),
                               &num) != 0) {
            continue;
        }
        int c = -1;
        for (int k = 0; k < clip_count; k++) {
            int same = 1;
            for (int j = 0; j < 16; j++) {
                if (clips[k].prefix[j] != prefix[j]) {
                    same = 0;
                    break;
                }
                if (prefix[j] == '\0') {
                    break;
                }
            }
            if (same) {
                c = k;
                break;
            }
        }
        if (c < 0) {
            if (clip_count >= MAX_CLIPS) {
                continue;
            }
            c = clip_count++;
            g_memset(&clips[c], 0, sizeof(clips[c]));
            g_strcpy(clips[c].prefix, prefix);
        }
        if (clips[c].frames < MAX_CLIP_FRAMES) {
            /* 番号順に挿入する。 */
            int pos = clips[c].frames;
            while (pos > 0 && clips[c].nums[pos - 1] > num) {
                clips[c].nums[pos] = clips[c].nums[pos - 1];
                pos--;
            }
            clips[c].nums[pos] = num;
            clips[c].frames++;
        }
    }
    /* vid を先頭へ (既定の素材)。 */
    for (int k = 1; k < clip_count; k++) {
        if (clips[k].prefix[0] == 'v' &&
            clips[k].prefix[1] == 'i' &&
            clips[k].prefix[2] == 'd' &&
            clips[k].prefix[3] == '\0') {
            clip_t tmp = clips[0];
            clips[0] = clips[k];
            clips[k] = tmp;
            break;
        }
    }
    if (sel_clip >= clip_count) {
        sel_clip = clip_count > 0 ? clip_count - 1 : 0;
    }
    cursor = 0;
    if (clip_count > 0) {
        trim_start = 0;
        trim_end = clips[sel_clip].frames - 1;
    }
    log_line("videdit: clips", clip_count,
             clip_count > 0 ? clips[0].frames : 0);
}

/* クリップ c の位置 pos のフレームを pixels へ復号する。
 * 直前のキーフレームから順に当てる。音声が要る場合は
 * audio_out (2000 バイト以上) へ写し、長さを返す
 * (無ければ 0)。失敗は -1。 */
static int decode_frame(int c, int pos, uint8_t *audio_out) {
    if (c < 0 || c >= clip_count || pos < 0 ||
        pos >= clips[c].frames) {
        return -1;
    }
    int start = pos - (pos % PV1_KEYFRAME_INTERVAL);
    int audio_len = 0;
    for (int i = start; i <= pos; i++) {
        char name[32];
        if (videdit_make_name(clips[c].prefix, clips[c].nums[i],
                              name, sizeof(name)) != 0) {
            return -1;
        }
        long len = gui_file_read(name, file_buf, sizeof(file_buf));
        if (len <= 0) {
            return -1;
        }
        pv1_header hdr;
        if (pv1_parse_header(file_buf, (size_t)len, &hdr) != 0) {
            return -1;
        }
        uint16_t w = 0, h = 0;
        int rc;
        if (hdr.type == PV1_TYPE_KEY) {
            rc = pv1_decode_key(file_buf, (size_t)len, pixels,
                                PV1_MAX_PIXELS, &w, &h);
        } else {
            rc = pv1_decode_diff(file_buf, (size_t)len, pixels,
                                 PV1_MAX_PIXELS, raw_buf,
                                 sizeof(raw_buf), &w, &h);
        }
        if (rc != 0) {
            return -1;
        }
        cur_w = w;
        cur_h = h;
        clips[c].w = w;
        clips[c].h = h;
        if (i == pos && audio_out != NULL) {
            int al = pv1_audio_len(file_buf, (size_t)len);
            if (al > 0) {
                const uint8_t *ad =
                    pv1_audio_data(file_buf, (size_t)len);
                if (ad != NULL) {
                    if (al > PV1_AUDIO_SAMPLES_PER_FRAME) {
                        al = PV1_AUDIO_SAMPLES_PER_FRAME;
                    }
                    g_memcpy(audio_out, ad, (size_t)al);
                    audio_len = al;
                }
            }
        }
    }
    return audio_len;
}

static void refresh_preview(void) {
    cur_ok = decode_frame(sel_clip, cursor, NULL) >= 0;
}

/* タイムラインを edit-NN.pv1 へ書き出す。 */
static void export_timeline(void) {
    int total = videdit_timeline_frames(segs, seg_count);
    if (total <= 0) {
        set_status("Timeline is empty. Add a segment with A.",
                   "タイムラインが空です。Aで区間を追加してください",
                   1);
        return;
    }
    if (total > VIDEDIT_OUT_MAX) {
        set_status("Too many frames (max 32 for playback).",
                   "フレームが多すぎます (再生上限32枚)", 1);
        return;
    }
    uint16_t out_w = 0, out_h = 0;
    static uint8_t audio[PV1_AUDIO_SAMPLES_PER_FRAME];
    for (int f = 0; f < total; f++) {
        int off = 0;
        int si = videdit_timeline_locate(segs, seg_count, f, &off);
        if (si < 0) {
            set_status("Export failed (timeline).",
                       "書き出しに失敗しました (タイムライン)", 1);
            return;
        }
        int c = segs[si].clip;
        int pos = segs[si].start + off;
        int alen = decode_frame(c, pos, audio);
        if (alen < 0) {
            set_status("Export failed (cannot decode a frame).",
                       "書き出しに失敗しました (フレームを復号できません)",
                       1);
            log_line("videdit: export decode fail", c, pos);
            return;
        }
        if (f == 0) {
            out_w = cur_w;
            out_h = cur_h;
        } else if (cur_w != out_w || cur_h != out_h) {
            set_status("Export failed (frame sizes differ).",
                       "書き出しに失敗しました (フレーム寸法が違います)",
                       1);
            return;
        }
        int n;
        if (f % PV1_KEYFRAME_INTERVAL == 0) {
            n = videdit_encode_key(pixels, out_w, out_h,
                                   alen > 0 ? audio : NULL,
                                   (size_t)alen, raw_buf,
                                   sizeof(raw_buf), out_buf,
                                   sizeof(out_buf));
        } else {
            n = videdit_encode_diff(prev_pixels, pixels, out_w,
                                    out_h,
                                    alen > 0 ? audio : NULL,
                                    (size_t)alen, raw_buf,
                                    sizeof(raw_buf), out_buf,
                                    sizeof(out_buf));
        }
        if (n < 0) {
            set_status("Export failed (frame too large).",
                       "書き出しに失敗しました (フレームが大きすぎます)",
                       1);
            return;
        }
        char name[32];
        if (videdit_make_name("edit", f + 1, name,
                              sizeof(name)) != 0 ||
            gui_file_write(name, out_buf, (size_t)n) != 0) {
            set_status("Export failed (cannot write file).",
                       "書き出しに失敗しました (ファイルに書けません)",
                       1);
            return;
        }
        g_memcpy(prev_pixels, pixels,
                 (size_t)out_w * out_h * sizeof(uint16_t));
    }
    set_status("Exported to edit-01.pv1 ... Play it in Video "
               "with Tab.",
               "edit-01.pv1 ... へ書き出しました。動画アプリで"
               "Tabを押すと再生できます",
               0);
    log_line("videdit: exported frames", total, seg_count);
    scan_clips();
    refresh_preview();
}

static void draw_preview(int x, int y, int max_w, int max_h) {
    if (!cur_ok || cur_w == 0 || cur_h == 0) {
        gui_text_small((uint32_t)x, (uint32_t)y,
                       L("(no preview)", "(プレビューなし)"),
                       g_theme.dim, (int32_t)g_theme.window_bg);
        return;
    }
    /* 2x2 平均で半分に落としてから、同じ色の連なりを
     * まとめて描く。 */
    int dw = max_w;
    int dh = (int)((uint32_t)dw * cur_h / cur_w);
    if (dh > max_h) {
        dh = max_h;
        dw = (int)((uint32_t)dh * cur_w / cur_h);
    }
    for (int dy = 0; dy < dh; dy++) {
        int sy = (int)((uint32_t)dy * cur_h / (uint32_t)dh);
        int run_x = 0;
        uint32_t run_c = 0;
        for (int dx = 0; dx <= dw; dx++) {
            uint32_t c = 0;
            if (dx < dw) {
                int sx = (int)((uint32_t)dx * cur_w /
                               (uint32_t)dw);
                c = videdit_rgb565_to_rgb(
                    pixels[(size_t)sy * cur_w + (size_t)sx]);
            }
            if (dx == 0) {
                run_c = c;
                run_x = 0;
            } else if (c != run_c || dx == dw) {
                gui_fill((uint32_t)(x + run_x), (uint32_t)(y + dy),
                         (uint32_t)(dx - run_x), 1, run_c);
                run_c = c;
                run_x = dx;
            }
        }
    }
}

static void append_num(char *buf, size_t cap, const char *pre,
                       int v, const char *post) {
    size_t p = g_strlen(buf);
    while (*pre != '\0' && p + 1 < cap) {
        buf[p++] = *pre++;
    }
    char *e = g_append_u32(buf + p, (uint32_t)v);
    p = (size_t)(e - buf);
    while (*post != '\0' && p + 1 < cap) {
        buf[p++] = *post++;
    }
    buf[p] = '\0';
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12;
    int y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Video Editor (PV1 clips, 4 fps)",
                     "動画編集 (PV1クリップ、4fps)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    if (clip_count == 0) {
        gui_text_small(
            (uint32_t)x, (uint32_t)y,
            L("No PV1 clips found. Only PV1 frame sequences "
              "(name-NN.pv1) can be edited.",
              "PV1クリップがありません。編集できるのはPV1の"
              "フレーム連番 (名前-NN.pv1) だけです"),
            th->text, (int32_t)th->window_bg);
        return;
    }
    /* クリップ一覧 (左) とプレビュー (右)。 */
    int list_w = 300;
    for (int i = 0; i < clip_count; i++) {
        char line[96];
        line[0] = '\0';
        append_num(line, sizeof(line),
                   i == sel_clip ? "> " : "  ", 0, "");
        /* 接頭辞と枚数 */
        size_t p = g_strlen(line);
        const char *pre = clips[i].prefix;
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        line[p] = '\0';
        append_num(line, sizeof(line), "-NN.pv1  ",
                   clips[i].frames, L(" frames", " 枚"));
        uint32_t fg = i == sel_clip ? th->accent : th->text;
        gui_text_small((uint32_t)x, (uint32_t)(y + i * cell_h),
                       line, fg, (int32_t)th->window_bg);
    }
    int py = y;
    draw_preview(x + list_w + 16, py,
                 (int)th->surf_w - list_w - 48, 300);
    y += (clip_count > 4 ? clip_count : 4) * cell_h + 8;
    if (y < py + 308) {
        y = py + 308;
    }
    char line[192];
    line[0] = '\0';
    append_num(line, sizeof(line), L("Frame ", "フレーム "),
               cursor + 1, " / ");
    append_num(line, sizeof(line), "", clips[sel_clip].frames,
               "");
    append_num(line, sizeof(line), L("  trim ", "  区間 "),
               trim_start + 1, " - ");
    append_num(line, sizeof(line), "", trim_end + 1, "");
    append_num(line, sizeof(line), L("  size ", "  寸法 "),
               (int)cur_w, "x");
    append_num(line, sizeof(line), "", (int)cur_h, "");
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h;
    /* フレーム帯: 区間内を強調。 */
    {
        int bw = (int)th->surf_w - 24;
        int frames = clips[sel_clip].frames;
        gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)bw, 10,
                 th->card);
        if (frames > 0) {
            int sx = x + bw * trim_start / frames;
            int ex = x + bw * (trim_end + 1) / frames;
            gui_fill((uint32_t)sx, (uint32_t)y,
                     (uint32_t)(ex - sx > 0 ? ex - sx : 1), 10,
                     th->accent);
            int cx = x + bw * cursor / frames;
            gui_fill((uint32_t)cx, (uint32_t)(y - 2), 2, 14,
                     th->text);
        }
    }
    y += 18;
    line[0] = '\0';
    append_num(line, sizeof(line),
               L("Timeline: ", "タイムライン: "), seg_count,
               L(" segments, ", " 区間、"));
    append_num(line, sizeof(line), "",
               videdit_timeline_frames(segs, seg_count),
               L(" frames (max 32)", " 枚 (上限32)"));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h;
    for (int i = 0; i < seg_count && i < 6; i++) {
        line[0] = '\0';
        append_num(line, sizeof(line), "  ", i + 1, ". ");
        size_t p = g_strlen(line);
        const char *pre = clips[segs[i].clip].prefix;
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        line[p] = '\0';
        append_num(line, sizeof(line), " ", segs[i].start + 1,
                   " - ");
        append_num(line, sizeof(line), "", segs[i].end + 1, "");
        gui_text_small((uint32_t)x, (uint32_t)y, line, th->dim,
                       (int32_t)th->window_bg);
        y += cell_h;
    }
    if (status[0] != '\0') {
        gui_text_small((uint32_t)x,
                       (uint32_t)((int)th->surf_h - 2 * cell_h - 6),
                       status,
                       status_is_err ? 0xE5484D : th->accent,
                       (int32_t)th->window_bg);
    }
    gui_text_small(
        (uint32_t)x, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Up/Down clip, Left/Right frame, I/O trim, A add, "
          "D delete, C clear, E export, Space preview, R rescan",
          "上下=クリップ、左右=フレーム、I/O=区間、A=追加、"
          "D=削除、C=全消去、E=書き出し、Space=プレビュー、"
          "R=再走査"),
        th->dim, (int32_t)th->window_bg);
}

static void select_clip(int c) {
    if (c < 0 || c >= clip_count) {
        return;
    }
    sel_clip = c;
    cursor = 0;
    trim_start = 0;
    trim_end = clips[c].frames - 1;
    playing = 0;
    refresh_preview();
    log_line("videdit: clip frames", c, clips[c].frames);
}

static void on_key(int c) {
    if (clip_count == 0) {
        if (c == 'r' || c == 'R') {
            scan_clips();
            refresh_preview();
        }
        return;
    }
    if (c == KEY_UP) {
        select_clip(sel_clip - 1);
    } else if (c == KEY_DOWN) {
        select_clip(sel_clip + 1);
    } else if (c == KEY_LEFT) {
        if (cursor > 0) {
            cursor--;
            refresh_preview();
        }
    } else if (c == KEY_RIGHT) {
        if (cursor + 1 < clips[sel_clip].frames) {
            cursor++;
            refresh_preview();
        }
    } else if (c == 'i' || c == 'I') {
        trim_start = cursor;
        if (trim_end < trim_start) {
            trim_end = trim_start;
        }
        log_line("videdit: trim", trim_start, trim_end);
    } else if (c == 'o' || c == 'O') {
        trim_end = cursor;
        if (trim_start > trim_end) {
            trim_start = trim_end;
        }
        log_line("videdit: trim", trim_start, trim_end);
    } else if (c == 'a' || c == 'A') {
        if (seg_count >= VIDEDIT_SEG_MAX) {
            set_status("Timeline is full (16 segments).",
                       "タイムラインがいっぱいです (16区間)", 1);
            return;
        }
        segs[seg_count].clip = sel_clip;
        segs[seg_count].start = trim_start;
        segs[seg_count].end = trim_end;
        seg_count++;
        set_status("Segment added.", "区間を追加しました", 0);
        log_line("videdit: segment added frames",
                 videdit_timeline_frames(segs, seg_count),
                 seg_count);
    } else if (c == 'd' || c == 'D') {
        if (seg_count > 0) {
            seg_count--;
            set_status("Last segment removed.",
                       "最後の区間を消しました", 0);
        }
    } else if (c == 'c' || c == 'C') {
        seg_count = 0;
        set_status("Timeline cleared.",
                   "タイムラインを消しました", 0);
    } else if (c == 'e' || c == 'E') {
        export_timeline();
    } else if (c == ' ') {
        playing = !playing;
        if (playing && (cursor < trim_start ||
                        cursor > trim_end)) {
            cursor = trim_start;
            refresh_preview();
        }
        log_line("videdit: preview", playing, cursor);
    } else if (c == 'r' || c == 'R') {
        int keep = sel_clip;
        scan_clips();
        if (keep < clip_count) {
            sel_clip = keep;
        }
        cursor = 0;
        trim_start = 0;
        trim_end = clip_count > 0 ? clips[sel_clip].frames - 1 : 0;
        refresh_preview();
    }
}

void app_main(void) {
    gui_log("videdit: isolated app started");
    scan_clips();
    refresh_preview();
    set_status("PV1 only. Trim with I/O, add with A, export "
               "with E.",
               "対応はPV1のみ。I/Oで区間、Aで追加、Eで書き出し",
               0);
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("videdit: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        } else if (ev.type == GUI_EV_TICK && playing &&
                   clip_count > 0) {
            cursor++;
            if (cursor > trim_end) {
                cursor = trim_start;
            }
            refresh_preview();
        }
        draw();
    }
}
