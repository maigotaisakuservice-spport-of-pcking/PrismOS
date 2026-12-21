/* PrismOS — 音声編集 (分離ゲスト)
 *
 * 110 本プログラム第 44 弾 (62/110)。WAV (PCM、8/16 ビット、
 * モノラル/ステレオ、4000〜48000 Hz) を読み、実サンプルから
 * 波形を描き、トリミング区間をタイムラインに並べて結合し、
 * 音量調整とフェードイン/アウトを適用して edited.wav へ
 * 書き出す。
 *
 * 書き出しは 8 ビットモノラル WAV に固定する (音楽アプリが
 * 再生できる形式。ステレオは左右平均)。対応できない形式は
 * 理由を画面に出して拒否する。上限: ファイル 16 本、波形と
 * 区間指定は先頭 65536 フレームまで、区間 16 個、書き出しは
 * ファイル上限 256KB 以内。全区間は同じサンプルレートで
 * なければならない (リサンプリングはしない)。
 */
#include "guilib.h"

#include "../kernel/audeditcore.h"
#include "../kernel/audeditcore.c"

#define MAX_FILES 16
#define FILE_CAP (256 * 1024)
#define SAMPLE_CAP 65536

static char file_names[MAX_FILES][32];
static int file_count;
static int sel_file;
static int cursor; /* フレーム位置 */
static int trim_start;
static int trim_end;
static int volume_pct = 100;
static int fade_in_on;
static int fade_out_on;
static audedit_seg segs[AUDEDIT_SEG_MAX];
static int seg_count;
static char status[192];
static int status_is_err;

static uint8_t file_buf[FILE_CAP];
static uint8_t out_buf[FILE_CAP];
static int16_t samples[SAMPLE_CAP];
static audedit_info cur_info;
static int cur_frames; /* 波形に読み込んだフレーム数 */
static int cur_ok;
static int cur_truncated;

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

static void append_num(char *buf, size_t cap, const char *pre,
                       int v, const char *post) {
    size_t p = g_strlen(buf);
    while (*pre != '\0' && p + 1 < cap) {
        buf[p++] = *pre++;
    }
    buf[p] = '\0';
    {
        char *e = g_append_u32(buf + p, (uint32_t)v);
        p = (size_t)(e - buf);
    }
    while (*post != '\0' && p + 1 < cap) {
        buf[p++] = *post++;
    }
    buf[p] = '\0';
}

static void append_str(char *buf, size_t cap, const char *s) {
    size_t p = g_strlen(buf);
    while (*s != '\0' && p + 1 < cap) {
        buf[p++] = *s++;
    }
    buf[p] = '\0';
}

/* 選択ファイルを読んで波形用サンプルに展開する。 */
static void load_selected(void) {
    cur_ok = 0;
    cur_frames = 0;
    cur_truncated = 0;
    if (file_count == 0) {
        return;
    }
    long len = gui_file_read(file_names[sel_file], file_buf,
                             sizeof(file_buf));
    if (len <= 0) {
        set_status("Could not read the file (protected or too "
                   "large).",
                   "ファイルを読めません (保護対象か大きすぎます)",
                   1);
        return;
    }
    int rc = audedit_parse(file_buf, (size_t)len, &cur_info);
    if (rc != 0) {
        if (rc == -1) {
            set_status("Not a WAV file. Only WAV (PCM) can be "
                       "edited.",
                       "WAVファイルではありません。編集できるのは"
                       "WAV (PCM) だけです", 1);
        } else if (rc == -2) {
            set_status("Not PCM. Compressed WAV is not "
                       "supported.",
                       "PCMではありません。圧縮WAVは未対応です",
                       1);
        } else if (rc == -3) {
            set_status("Only mono/stereo, 8/16-bit WAV is "
                       "supported.",
                       "対応はモノラル/ステレオ、8/16ビットだけ"
                       "です", 1);
        } else if (rc == -4) {
            set_status("Sample rate must be 4000-48000 Hz.",
                       "サンプルレートは4000〜48000Hzだけです",
                       1);
        } else {
            set_status("The WAV file is truncated or broken.",
                       "WAVファイルが壊れています", 1);
        }
        log_line("audedit: rejected", rc, 0);
        return;
    }
    uint32_t frames = cur_info.frames;
    if (frames > SAMPLE_CAP) {
        frames = SAMPLE_CAP;
        cur_truncated = 1;
    }
    for (uint32_t i = 0; i < frames; i++) {
        samples[i] =
            audedit_frame_mono(file_buf, &cur_info, i);
    }
    cur_frames = (int)frames;
    cur_ok = 1;
    if (cursor >= cur_frames) {
        cursor = cur_frames - 1;
    }
    if (trim_end >= cur_frames) {
        trim_end = cur_frames - 1;
    }
    if (trim_start > trim_end) {
        trim_start = trim_end;
    }
}

static void scan_files(void) {
    file_count = 0;
    for (uint32_t i = 0; i < 256 && file_count < MAX_FILES;
         i++) {
        gui_file_ent ent;
        g_memset(&ent, 0, sizeof(ent));
        if (gui_file_list(".wav", i, &ent) != 0) {
            break;
        }
        size_t j = 0;
        while (ent.name[j] != '\0' &&
               j + 1 < sizeof(file_names[0])) {
            file_names[file_count][j] = ent.name[j];
            j++;
        }
        file_names[file_count][j] = '\0';
        file_count++;
    }
    if (sel_file >= file_count) {
        sel_file = file_count > 0 ? file_count - 1 : 0;
    }
    cursor = 0;
    trim_start = 0;
    trim_end = 0;
    load_selected();
    if (cur_ok) {
        trim_end = cur_frames - 1;
    }
    log_line("audedit: files", file_count,
             cur_ok ? cur_frames : 0);
}

static void select_file(int f) {
    if (f < 0 || f >= file_count) {
        return;
    }
    sel_file = f;
    cursor = 0;
    trim_start = 0;
    load_selected();
    trim_end = cur_ok ? cur_frames - 1 : 0;
    log_line("audedit: file frames", f,
             cur_ok ? cur_frames : 0);
}

/* タイムラインを edited.wav へ書き出し、読み戻して
 * サンプル値をログに残す (検証用)。 */
static void export_timeline(void) {
    if (seg_count == 0) {
        set_status("Timeline is empty. Add a segment with A.",
                   "タイムラインが空です。Aで区間を追加して"
                   "ください", 1);
        return;
    }
    int total = audedit_timeline_frames(segs, seg_count);
    if (total <= 0 || total > AUDEDIT_EXPORT_MAX_FRAMES) {
        set_status("Export would exceed the 256KB file limit.",
                   "書き出しがファイル上限256KBを超えます", 1);
        return;
    }
    uint32_t rate = 0;
    size_t out_pos = 44;
    for (int s = 0; s < seg_count; s++) {
        long len = gui_file_read(file_names[segs[s].file],
                                 file_buf, sizeof(file_buf));
        audedit_info info;
        if (len <= 0 ||
            audedit_parse(file_buf, (size_t)len, &info) != 0) {
            set_status("A segment file could not be read.",
                       "区間のファイルを読めませんでした", 1);
            return;
        }
        if (rate == 0) {
            rate = info.sample_rate;
        } else if (info.sample_rate != rate) {
            set_status("All segments must share one sample "
                       "rate (no resampling).",
                       "全区間のサンプルレートを揃えてください"
                       " (変換はしません)", 1);
            return;
        }
        int seg_len = segs[s].end - segs[s].start + 1;
        int fade_len = audedit_fade_len(seg_len, rate);
        for (int i = 0; i < seg_len; i++) {
            int16_t v = audedit_frame_mono(
                file_buf, &info,
                (uint32_t)(segs[s].start + i));
            v = audedit_process(
                v, segs[s].volume_pct,
                segs[s].fade_in ? i : 0,
                segs[s].fade_in ? fade_len : 0,
                segs[s].fade_out ? seg_len - 1 - i : 0,
                segs[s].fade_out ? fade_len : 0);
            out_buf[out_pos++] = audedit_to_u8(v);
        }
    }
    if (audedit_header8(out_buf, sizeof(out_buf), rate,
                        (uint32_t)total) != 0 ||
        gui_file_write("edited.wav", out_buf, out_pos) != 0) {
        set_status("Writing edited.wav failed.",
                   "edited.wav の書き込みに失敗しました", 1);
        return;
    }
    set_status("Exported edited.wav (8-bit mono WAV).",
               "edited.wav を書き出しました (8ビットモノラル)",
               0);
    /* 読み戻して実サンプルを検証ログに出す。 */
    long len = gui_file_read("edited.wav", file_buf,
                             sizeof(file_buf));
    audedit_info info;
    if (len > 0 &&
        audedit_parse(file_buf, (size_t)len, &info) == 0) {
        int peak = 0;
        for (uint32_t i = 0; i < info.frames; i++) {
            int d = (int)file_buf[info.data_off + i] - 128;
            if (d < 0) {
                d = -d;
            }
            if (d > peak) {
                peak = d;
            }
        }
        log_line("audedit: exported frames", (int)info.frames,
                 peak);
        char buf[96];
        buf[0] = '\0';
        append_str(buf, sizeof(buf), "audedit: samples");
        append_num(buf, sizeof(buf), " ",
                   file_buf[info.data_off], "");
        append_num(buf, sizeof(buf), " ",
                   file_buf[info.data_off + info.frames / 4],
                   "");
        append_num(buf, sizeof(buf), " ",
                   file_buf[info.data_off + info.frames / 2],
                   "");
        gui_log(buf);
    }
    scan_files();
}

static void draw_wave(int x, int y, int w, int h) {
    const gui_theme *th = &g_theme;
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)w,
             (uint32_t)h, th->card);
    if (!cur_ok || cur_frames <= 0) {
        gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 8),
                       L("(no waveform)", "(波形なし)"),
                       th->dim, (int32_t)th->card);
        return;
    }
    /* 区間内を強調。 */
    int sx = x + w * trim_start / cur_frames;
    int ex = x + w * (trim_end + 1) / cur_frames;
    if (ex > sx) {
        gui_fill((uint32_t)sx, (uint32_t)y, (uint32_t)(ex - sx),
                 (uint32_t)h, th->accent);
    }
    int mid = y + h / 2;
    gui_fill((uint32_t)x, (uint32_t)mid, (uint32_t)w, 1,
             th->dim);
    for (int px = 0; px < w; px++) {
        int start = cur_frames * px / w;
        int end = cur_frames * (px + 1) / w;
        if (end <= start) {
            end = start + 1;
        }
        int16_t mn = 0, mx = 0;
        audedit_wave_peak(samples, start, end, &mn, &mx);
        int top = mid - (int)mx * (h / 2 - 2) / 32768;
        int bot = mid - (int)mn * (h / 2 - 2) / 32768;
        if (bot < top) {
            bot = top;
        }
        gui_fill((uint32_t)(x + px), (uint32_t)top, 1,
                 (uint32_t)(bot - top + 1), th->text);
    }
    int cx = x + w * cursor / cur_frames;
    gui_fill((uint32_t)cx, (uint32_t)y, 2, (uint32_t)h,
             0xE5484D);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    int x = 12;
    int y = 10;
    gui_text_small((uint32_t)x, (uint32_t)y,
                   L("Audio Editor (WAV PCM)",
                     "音声編集 (WAV PCM)"),
                   th->accent, (int32_t)th->window_bg);
    y += cell_h + 4;
    if (file_count == 0) {
        gui_text_small(
            (uint32_t)x, (uint32_t)y,
            L("No WAV files found. Only WAV (PCM, mono/stereo, "
              "8/16-bit) can be edited.",
              "WAVファイルがありません。編集できるのはWAV "
              "(PCM、モノラル/ステレオ、8/16ビット) だけです"),
            th->text, (int32_t)th->window_bg);
        return;
    }
    for (int i = 0; i < file_count && i < 6; i++) {
        char line[96];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   i == sel_file ? "> " : "  ");
        append_str(line, sizeof(line), file_names[i]);
        gui_text_small((uint32_t)x,
                       (uint32_t)(y + i * cell_h), line,
                       i == sel_file ? th->accent : th->text,
                       (int32_t)th->window_bg);
    }
    y += 6 * cell_h + 6;
    draw_wave(x, y, (int)th->surf_w - 24, 150);
    y += 158;
    char line[224];
    line[0] = '\0';
    if (cur_ok) {
        append_num(line, sizeof(line), "", (int)cur_info.sample_rate,
                   " Hz ");
        append_num(line, sizeof(line), "",
                   (int)cur_info.channels,
                   L(" ch ", " ch "));
        append_num(line, sizeof(line), "", (int)cur_info.bits,
                   L("-bit  frames ", "ビット  フレーム "));
        append_num(line, sizeof(line), "", cur_frames, "");
        if (cur_truncated) {
            append_str(line, sizeof(line),
                       L(" (first 65536 shown)",
                         " (先頭65536のみ表示)"));
        }
        append_num(line, sizeof(line), L("  cursor ", "  位置 "),
                   cursor, "");
        append_num(line, sizeof(line), L("  trim ", "  区間 "),
                   trim_start, " - ");
        append_num(line, sizeof(line), "", trim_end, "");
    } else {
        append_str(line, sizeof(line),
                   L("(unsupported file)", "(非対応ファイル)"));
    }
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h;
    line[0] = '\0';
    append_num(line, sizeof(line), L("Volume ", "音量 "),
               volume_pct, "%");
    append_str(line, sizeof(line),
               fade_in_on ? L("  fade-in ON", "  フェードイン入")
                          : L("  fade-in off",
                              "  フェードイン切"));
    append_str(line, sizeof(line),
               fade_out_on
                   ? L("  fade-out ON", "  フェードアウト入")
                   : L("  fade-out off", "  フェードアウト切"));
    append_num(line, sizeof(line), L("  Timeline: ", "  区間: "),
               seg_count, L(" segments, ", " 個、"));
    append_num(line, sizeof(line), "",
               audedit_timeline_frames(segs, seg_count),
               L(" frames", " フレーム"));
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h;
    for (int i = 0; i < seg_count && i < 4; i++) {
        line[0] = '\0';
        append_num(line, sizeof(line), "  ", i + 1, ". ");
        append_str(line, sizeof(line),
                   file_names[segs[i].file]);
        append_num(line, sizeof(line), " ", segs[i].start,
                   " - ");
        append_num(line, sizeof(line), "", segs[i].end, "");
        append_num(line, sizeof(line), "  ", segs[i].volume_pct,
                   "%");
        if (segs[i].fade_in) {
            append_str(line, sizeof(line), " FI");
        }
        if (segs[i].fade_out) {
            append_str(line, sizeof(line), " FO");
        }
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
        L("Up/Down file, Left/Right cursor (0.1s), I/O trim, "
          "+/- volume, F/G fade, A add, D delete, C clear, "
          "E export edited.wav, R rescan",
          "上下=ファイル、左右=位置(0.1秒)、I/O=区間、"
          "+/-=音量、F/G=フェード、A=追加、D=削除、C=全消去、"
          "E=edited.wav書き出し、R=再走査"),
        th->dim, (int32_t)th->window_bg);
}

static void on_key(int c) {
    if (file_count == 0) {
        if (c == 'r' || c == 'R') {
            scan_files();
        }
        return;
    }
    int step = cur_ok ? (int)cur_info.sample_rate / 10 : 800;
    if (step < 1) {
        step = 1;
    }
    if (c == KEY_UP) {
        select_file(sel_file - 1);
    } else if (c == KEY_DOWN) {
        select_file(sel_file + 1);
    } else if (c == KEY_LEFT) {
        cursor -= step;
        if (cursor < 0) {
            cursor = 0;
        }
    } else if (c == KEY_RIGHT) {
        cursor += step;
        if (cur_ok && cursor >= cur_frames) {
            cursor = cur_frames - 1;
        }
    } else if (c == 'i' || c == 'I') {
        trim_start = cursor;
        if (trim_end < trim_start) {
            trim_end = trim_start;
        }
        log_line("audedit: trim", trim_start, trim_end);
    } else if (c == 'o' || c == 'O') {
        trim_end = cursor;
        if (trim_start > trim_end) {
            trim_start = trim_end;
        }
        log_line("audedit: trim", trim_start, trim_end);
    } else if (c == '+' || c == '=') {
        volume_pct += 10;
        if (volume_pct > 200) {
            volume_pct = 200;
        }
        log_line("audedit: volume", volume_pct, 0);
    } else if (c == '-') {
        volume_pct -= 10;
        if (volume_pct < 0) {
            volume_pct = 0;
        }
        log_line("audedit: volume", volume_pct, 0);
    } else if (c == 'f' || c == 'F') {
        fade_in_on = !fade_in_on;
        log_line("audedit: fade in", fade_in_on, 0);
    } else if (c == 'g' || c == 'G') {
        fade_out_on = !fade_out_on;
        log_line("audedit: fade out", fade_out_on, 0);
    } else if (c == 'a' || c == 'A') {
        if (!cur_ok) {
            set_status("This file cannot be edited.",
                       "このファイルは編集できません", 1);
            return;
        }
        if (seg_count >= AUDEDIT_SEG_MAX) {
            set_status("Timeline is full (16 segments).",
                       "タイムラインがいっぱいです (16区間)", 1);
            return;
        }
        segs[seg_count].file = sel_file;
        segs[seg_count].start = trim_start;
        segs[seg_count].end = trim_end;
        segs[seg_count].volume_pct = volume_pct;
        segs[seg_count].fade_in = fade_in_on;
        segs[seg_count].fade_out = fade_out_on;
        seg_count++;
        set_status("Segment added.", "区間を追加しました", 0);
        log_line("audedit: segment added frames",
                 audedit_timeline_frames(segs, seg_count),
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
    } else if (c == 'r' || c == 'R') {
        scan_files();
    }
}

void app_main(void) {
    gui_log("audedit: isolated app started");
    scan_files();
    set_status("WAV PCM only. Trim with I/O, add with A, "
               "export with E.",
               "対応はWAV PCMのみ。I/Oで区間、Aで追加、"
               "Eで書き出し", 0);
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("audedit: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
