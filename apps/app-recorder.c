/* PrismOS — レコーダーアプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_recorder とキー/
 * クリック処理) と同じ録音時間の選択・録音・一覧・
 * 再生・停止・削除を、自分のアドレス空間で動くゲスト
 * として実装し直したもの。録音デバイスと採取・変換
 * バッファと再生状態と状態欄はシェル側にあり、
 * GUI_RECORDER で操作と取得だけをする (再生終了の
 * 検知もシェル側が続ける)。一覧は GUI_FILE_LIST で
 * .wav を数え、内蔵版と同じく名前が rec で始まる
 * ものだけを録音として扱う。
 */
#include "guilib.h"

#define MAX_RECS 128

static int secs = 2; /* 初期値は最初の取得でシェルと同期 */
static int sel;
static char names[MAX_RECS][64];
static uint32_t sizes[MAX_RECS];
static int name_count;
static int btn_x[4];
static int btn_w[4];
static int btn_y;     /* 再生/停止/削除ボタンの y */
static int rec_btn_y; /* 録音ボタンの y */

static int is_rec_name(const char *n) {
    /* 内蔵版の rec_is_name と同じ (末尾は FILE_LIST の
     * .wav 一致で確認済み)。 */
    return n[0] == 'r' && n[1] == 'e' && n[2] == 'c';
}

static void load_names(void) {
    name_count = 0;
    for (int i = 0; i < MAX_RECS; i++) {
        gui_file_ent ent;
        if (gui_file_list(".wav", (uint32_t)i, &ent) != 0) {
            break;
        }
        if (!is_rec_name(ent.name)) {
            continue;
        }
        g_strcpy(names[name_count], ent.name);
        sizes[name_count] = ent.size;
        name_count++;
    }
}

static void rec_op(gui_recorder_io *a, uint32_t op) {
    g_memset(a, 0, sizeof(*a));
    a->op = op;
    a->secs = (uint32_t)secs;
    gui_recorder(a);
    if (a->secs >= 1 && a->secs <= 3) {
        secs = (int)a->secs;
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    uint32_t dim = th->dim;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = (int)((th->surf_h - 16) / (uint32_t)cell_h);
    gui_recorder_io st;
    rec_op(&st, GUI_RECORDER_GET_STATE);
    load_names();
    if (sel >= name_count) {
        sel = name_count > 0 ? name_count - 1 : 0;
    }
    gui_clear(bg);
    gui_text_small((uint32_t)x0, (uint32_t)y0,
                   L("Recorder", "レコーダー"), acc, (int32_t)bg);
    gui_text_small((uint32_t)x0, (uint32_t)(y0 + 2 * cell_h),
                   st.has_device
                       ? L("Microphone: available",
                           "マイク: 利用できます")
                       : L("Microphone: no device",
                           "マイク: デバイスがありません"),
                   st.has_device ? fg : dim, (int32_t)bg);
    /* 録音ボタン (3 行目)。押している間の「録音中...」
     * 表示は内蔵版でも採取中は画面が止まるため、ボタンは
     * 通常表示のままにする (状態は状態欄に出る)。 */
    rec_btn_y = y0 + 3 * cell_h;
    {
        const char *rl = L("Record", "録音開始");
        int rw = (int)gui_text_aa_w(rl, th->aa_body_px) + 28;
        btn_x[0] = x0;
        btn_w[0] = rw;
        uint32_t rface = st.has_device ? acc : th->title_bg;
        gui_fill((uint32_t)x0, (uint32_t)rec_btn_y, (uint32_t)rw,
                 (uint32_t)(cell_h + 10), rface);
        gui_text_small((uint32_t)(x0 + 14),
                       (uint32_t)(rec_btn_y + 5), rl,
                       st.has_device ? 0xFFFFFF : dim,
                       (int32_t)rface);
    }
    /* 録音時間。 */
    {
        char line[64];
        size_t p = 0;
        const char *h = L("Length: ", "録音時間: ");
        while (*h != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *h++;
        }
        line[p++] = (char)('0' + secs);
        const char *u = L(" sec", " 秒");
        while (*u != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *u++;
        }
        line[p] = '\0';
        gui_text_small((uint32_t)x0, (uint32_t)(y0 + 5 * cell_h),
                       line, fg, (int32_t)bg);
    }
    if (st.status[0] != '\0') {
        gui_text_small((uint32_t)x0, (uint32_t)(y0 + 6 * cell_h),
                       st.status, acc, (int32_t)bg);
    }
    /* 録音ファイルの一覧。 */
    gui_text_small((uint32_t)x0, (uint32_t)(y0 + 8 * cell_h),
                   L("Recordings", "録音ファイル"), acc,
                   (int32_t)bg);
    if (name_count == 0) {
        gui_text_small(
            (uint32_t)x0, (uint32_t)(y0 + 10 * cell_h),
            L("No recordings yet. Press Record to make one.",
              "まだ録音がありません。「録音開始」で作れます"),
            dim, (int32_t)bg);
    }
    for (int i = 0; i < name_count; i++) {
        uint32_t ry = (uint32_t)(y0 + (9 + i) * cell_h);
        if (i == sel) {
            gui_fill((uint32_t)(x0 - 4), ry, th->surf_w - 24,
                     (uint32_t)cell_h, acc);
        }
        gui_text_small((uint32_t)x0, ry, names[i],
                       i == sel ? 0xFFFFFF : fg,
                       i == sel ? (int32_t)acc : (int32_t)bg);
        char sz[24];
        size_t q = 0;
        unsigned kb = (unsigned)(sizes[i] / 1024);
        char tmp[10];
        int td = 0;
        if (kb == 0) {
            tmp[td++] = '0';
        }
        while (kb > 0) {
            tmp[td++] = (char)('0' + kb % 10);
            kb /= 10;
        }
        while (td > 0) {
            sz[q++] = tmp[--td];
        }
        sz[q++] = ' ';
        sz[q++] = 'K';
        sz[q++] = 'B';
        sz[q] = '\0';
        gui_text_small((uint32_t)(x0 + 300), ry, sz,
                       i == sel ? 0xFFFFFF : dim,
                       i == sel ? (int32_t)acc : (int32_t)bg);
    }
    /* 再生 / 停止 / 削除ボタン。 */
    btn_y = y0 + (rows - 3) * cell_h;
    {
        const char *labels[3] = {L("Play", "再生"),
                                 L("Stop", "停止"),
                                 L("Delete", "削除")};
        int bx = x0;
        for (int i = 0; i < 3; i++) {
            int w = (int)gui_text_aa_w(labels[i], th->aa_body_px) +
                    28;
            btn_x[1 + i] = bx;
            btn_w[1 + i] = w;
            int primary = i == 0 && name_count > 0;
            uint32_t face = primary ? acc : th->title_bg;
            if (!primary &&
                gui_hover(bx, btn_y, w, cell_h + 10)) {
                face = th->hover;
            }
            gui_fill((uint32_t)bx, (uint32_t)btn_y, (uint32_t)w,
                     (uint32_t)(cell_h + 10), face);
            gui_text_small((uint32_t)(bx + 14),
                           (uint32_t)(btn_y + 5), labels[i],
                           primary ? 0xFFFFFF
                                   : (i == 0 ? dim : fg),
                           (int32_t)face);
            bx += w + 10;
        }
    }
    gui_text_small(
        (uint32_t)x0, (uint32_t)(y0 + (rows - 1) * cell_h),
        L("Enter = record  Left/Right = length  Up/Down = select",
          "Enter = 録音  ←→ = 時間  ↑↓ = 選択"),
        dim, (int32_t)bg);
}

static void do_record(void) {
    gui_recorder_io a;
    rec_op(&a, GUI_RECORDER_RECORD);
}

static void do_play(void) {
    load_names();
    if (name_count == 0 || sel < 0 || sel >= name_count) {
        return;
    }
    gui_recorder_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = GUI_RECORDER_PLAY;
    a.secs = (uint32_t)secs;
    g_strcpy(a.name, names[sel]);
    gui_recorder(&a);
}

static void do_delete(void) {
    load_names();
    if (name_count == 0 || sel < 0 || sel >= name_count) {
        return;
    }
    gui_recorder_io a;
    g_memset(&a, 0, sizeof(a));
    a.op = GUI_RECORDER_DELETE;
    a.secs = (uint32_t)secs;
    g_strcpy(a.name, names[sel]);
    gui_recorder(&a);
}

static void on_key(int c) {
    if (c == '\n' || c == '\r') {
        do_record();
    } else if (c == KEY_LEFT) {
        if (secs > 1) {
            secs--;
        }
    } else if (c == KEY_RIGHT) {
        if (secs < 3) {
            secs++;
        }
    } else if (c == KEY_UP) {
        if (sel > 0) {
            sel--;
        }
    } else if (c == KEY_DOWN) {
        load_names();
        if (sel + 1 < name_count) {
            sel++;
        }
    } else if (c == 'p' || c == 'P') {
        do_play();
    } else if (c == 's' || c == 'S') {
        gui_recorder_io a;
        rec_op(&a, GUI_RECORDER_STOP);
    } else if (c == 'd' || c == 'D') {
        do_delete();
    }
}

static void on_click(int x, int y) {
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    int rows = (int)((g_theme.surf_h - 16) / (uint32_t)cell_h);
    int by = 8 + (rows - 3) * cell_h;
    /* 録音ボタン。 */
    if (y >= rec_btn_y && y < rec_btn_y + cell_h + 10 &&
        x >= btn_x[0] && x < btn_x[0] + btn_w[0]) {
        do_record();
        return;
    }
    /* 一覧の行クリックで選択。 */
    int ly = 8 + 9 * cell_h;
    if (y >= ly) {
        int row = (y - ly) / cell_h;
        load_names();
        if (row >= 0 && row < name_count) {
            sel = row;
            return;
        }
    }
    /* 再生 / 停止 / 削除ボタン。 */
    if (y >= by && y < by + cell_h + 10) {
        for (int i = 0; i < 3; i++) {
            if (x >= btn_x[1 + i] &&
                x < btn_x[1 + i] + btn_w[1 + i]) {
                if (i == 0) {
                    do_play();
                } else if (i == 1) {
                    gui_recorder_io a;
                    rec_op(&a, GUI_RECORDER_STOP);
                } else {
                    do_delete();
                }
                return;
            }
        }
    }
}

void app_main(void) {
    gui_log("recorder: isolated app started");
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
