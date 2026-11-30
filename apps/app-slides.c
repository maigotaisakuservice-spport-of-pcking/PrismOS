/* PrismOS — スライドアプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_slides / draw_slideshow /
 * SLIDES のキー・クリック処理) と同じ表示と操作を、自分の
 * アドレス空間で動くゲストとして実装し直したもの。純粋
 * ロジックは shell/slides.c、.pptx の読み書きは
 * shell/pptx.c (+ xml.c / zip.c) をカーネルとホストテストと
 * 共有のままゲストにも組み込む。保存先は内蔵版と同じ
 * slides.txt / slides.pptx で、読み書きは GUI_FILE_READ /
 * GUI_FILE_WRITE で行う (ターンをまたいでファイルを開いた
 * ままにはしない)。入力は内蔵版と同じく ASCII のみ
 * (IME は通らない)。
 *
 * 内蔵版との差は 1 点だけ正直に記す: タイトルとスライド
 * ショーの見出しは、内蔵版が太字 AA で描くところを、ゲスト
 * 向け描画呼び出しに太字の指定が無いため通常の AA で描く
 * (大きさと色は同じ)。
 */
/* 共有ロジック (slides.c 等) が <string.h> を引き、ホストの
 * 強化版インラインと自前の定義が衝突するため、この翻訳単位
 * では強化を切る (ゲストは nostdlib で libc を使わない)。 */
#undef _FORTIFY_SOURCE
#define _FORTIFY_SOURCE 0
#include "guilib.h"

/* guilib が持たない libc 小物 (共有ロジックが使う分だけ)。 */
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i]) {
            return x[i] < y[i] ? -1 : 1;
        }
    }
    return 0;
}

int strcmp(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == '\0') {
            return (unsigned char)a[i] - (unsigned char)b[i];
        }
    }
    return 0;
}

char *strcpy(char *dst, const char *src) {
    char *d = dst;
    while (*src != '\0') {
        *d++ = *src++;
    }
    *d = '\0';
    return dst;
}

#include "../shell/slides.h"
#include "../shell/slides.c"
#include "../shell/pptx.h"
#include "../shell/xml.c"
#include "../shell/deflate.c"
/* inflate.c は deflate.c と同じ名前の静的表を持つため、
 * 1 つの翻訳単位に含める間だけ名前をずらす。 */
#define LENGTH_BASE INF_LENGTH_BASE
#define LENGTH_EXTRA INF_LENGTH_EXTRA
#define DIST_BASE INF_DIST_BASE
#define DIST_EXTRA INF_DIST_EXTRA
#include "../shell/inflate.c"
#undef LENGTH_BASE
#undef LENGTH_EXTRA
#undef DIST_BASE
#undef DIST_EXTRA
#include "../shell/zip.c"
#include "../shell/pptx.c"

#define IO_CAP 16384 /* VFS のアプリファイル上限と同じ */
#define UNDO_DEPTH 4

/* デスクトップ側のキーコード (desktop.h と同じ値)。 */
#define KEY_CTRL_N 0xA7
#define KEY_CTRL_E 0xA8
#define KEY_CTRL_R 0xA9
#define KEY_CTRL_P_ACT 0xA6 /* PRISM_KEY_CTRL_P (発表切替) */

static slides_state deck;
static int current;
static int loaded;
static int editing;
static int dirty;
static int saved;
static int field; /* 0 = タイトル、1.. = 箇条書き */
static int show;
static int btn_x;
static int btn_w;
static int btn2_x[2];
static int btn2_w[2];

static slides_state undo_stack[UNDO_DEPTH];
static int undo_count;
static slides_state redo_state;
static int redo_valid;

static char edit_buf[SLIDES_LINE_MAX + 1];
static int edit_len;
static char io_buf[IO_CAP];

static int cell_h(void) {
    return (int)g_theme.cell_h;
}

static int text_rows(void) {
    return ((int)g_theme.surf_h - 16) / cell_h();
}

static char *add_num(char *buf, size_t *p, size_t cap, int v) {
    char rev[12];
    int n = 0;
    if (v == 0) {
        rev[n++] = '0';
    }
    while (v > 0 && n < 12) {
        rev[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0 && *p + 1 < cap) {
        buf[(*p)++] = rev[--n];
    }
    buf[*p] = '\0';
    return buf;
}

/* ---- 履歴 (内蔵版と同じ) ---- */

static void history_push(void) {
    if (undo_count > 0 &&
        memcmp(&undo_stack[undo_count - 1], &deck,
               sizeof(slides_state)) == 0) {
        return;
    }
    if (undo_count == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) {
            undo_stack[i - 1] = undo_stack[i];
        }
        undo_count--;
    }
    undo_stack[undo_count++] = deck;
    redo_valid = 0;
}

static void undo_apply(void) {
    if (undo_count == 0) {
        return; /* 内蔵版は通知を出すが、ゲストには通知の
                 * 橋渡しが無いため無言で戻らないだけにする */
    }
    redo_state = deck;
    redo_valid = 1;
    deck = undo_stack[--undo_count];
    if (current >= deck.count) {
        current = deck.count > 0 ? deck.count - 1 : 0;
    }
    field = 0;
    editing = 0;
    dirty = 1;
    saved = 0;
    gui_log("slides: undo");
}

static void redo_apply(void) {
    if (!redo_valid) {
        return;
    }
    if (undo_count < UNDO_DEPTH) {
        undo_stack[undo_count++] = deck;
    }
    deck = redo_state;
    redo_valid = 0;
    if (current >= deck.count) {
        current = deck.count > 0 ? deck.count - 1 : 0;
    }
    field = 0;
    editing = 0;
    dirty = 1;
    saved = 0;
    gui_log("slides: redo");
}

/* ---- 読み込み・保存・書き出し・取り込み ---- */

static void load(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    current = 0;
    field = 0;
    editing = 0;
    edit_len = 0;
    show = 0;
    dirty = 0;
    saved = 0;
    slides_clear(&deck);
    gui_theme_refresh();
    long len = gui_file_read("slides.txt", io_buf, sizeof(io_buf));
    const char *content = len > 0 ? io_buf : NULL;
    static const char default_en[] =
        "Welcome to Slides\n"
        "- Press Ctrl+P to start the slideshow\n"
        "- Tab moves between the title and the bullets\n"
        "===\n"
        "Second Slide\n"
        "- One more point\n";
    int is_default = content != NULL &&
                     (size_t)len == g_strlen(default_en) &&
                     memcmp(content, default_en, (size_t)len) == 0;
    if (content != NULL && len > 0 &&
        !(LANG_JA && is_default)) {
        if (slides_parse(&deck, content, (size_t)len) <= 0) {
            slides_clear(&deck);
        }
    } else if (content == NULL || (LANG_JA && is_default)) {
        /* 初回はサンプルのデッキ (内蔵版と同じ)。 */
        const char *sample =
            LANG_JA
                ? "===\n"
                  "Prism Office スライド\n"
                  "これはサンプルスライドです\n"
                  "左の一覧でスライドを選べます\n"
                  "===\n"
                  "使い方\n"
                  "Tab で項目を移動します\n"
                  "発表ボタンでスライドショー開始\n"
                : "===\n"
                  "Prism Office Slides\n"
                  "This is a sample slide\n"
                  "Pick a slide from the list on the left\n"
                  "===\n"
                  "How to use\n"
                  "Tab moves between fields\n"
                  "The Present button starts the show\n";
        if (slides_parse(&deck, sample, g_strlen(sample)) <= 0) {
            slides_clear(&deck);
        }
    }
}

static void edit_start(void) {
    const slide *sl = &deck.slides[current];
    const char *src = "";
    if (field == 0) {
        src = sl->title;
    } else if (field - 1 < sl->line_count) {
        src = sl->lines[field - 1];
    }
    size_t n = 0;
    while (src[n] != '\0' && n < sizeof(edit_buf) - 1) {
        edit_buf[n] = src[n];
        n++;
    }
    edit_buf[n] = '\0';
    edit_len = (int)n;
    editing = 1;
}

static void commit_edit(void) {
    if (!editing) {
        return;
    }
    history_push();
    editing = 0;
    edit_buf[edit_len] = '\0';
    const slide *sl = &deck.slides[current];
    if (field == 0) {
        slides_set_title(&deck, current, edit_buf);
    } else if (field - 1 < sl->line_count) {
        slides_set_line(&deck, current, field - 1, edit_buf);
    } else if (edit_len > 0) {
        slides_add_line(&deck, current, edit_buf);
    }
    dirty = 1;
    saved = 0;
}

static void save(void) {
    commit_edit();
    int n = slides_serialize(&deck, io_buf, sizeof(io_buf));
    if (n < 0) {
        gui_log("slides: too big to save (slides.txt)");
        return;
    }
    if (gui_file_write("slides.txt", io_buf, (size_t)n) != 0) {
        gui_log("slides: save failed");
        return;
    }
    dirty = 0;
    saved = 1;
    gui_log("slides: saved slides.txt");
}

static void export_pptx(void) {
    commit_edit();
    int n = pptx_export(&deck, (uint8_t *)io_buf, sizeof(io_buf));
    if (n < 0) {
        gui_log(L("slides: export failed (too big for the file "
                  "limit)",
                  "スライド: 書き出し失敗 (ファイル上限超過)"));
        return;
    }
    if (gui_file_write("slides.pptx", io_buf, (size_t)n) != 0) {
        gui_log("slides: export failed (write)");
        return;
    }
    char msg[64];
    char *p = msg;
    const char *h = "slides: exported slides.pptx (";
    while (*h != '\0') {
        *p++ = *h++;
    }
    p = g_append_u32(p, (uint32_t)n);
    const char *t = " bytes)";
    while (*t != '\0') {
        *p++ = *t++;
    }
    *p = '\0';
    gui_log(msg);
}

static void import_pptx(void) {
    long len = gui_file_read("slides.pptx", io_buf, sizeof(io_buf));
    if (len <= 0) {
        gui_log("slides: import failed (no slides.pptx)");
        return;
    }
    static slides_state tmp;
    int n = pptx_import((const uint8_t *)io_buf, (size_t)len, &tmp);
    if (n <= 0) {
        gui_log("slides: import failed");
        return;
    }
    deck = tmp;
    current = 0;
    field = 0;
    editing = 0;
    dirty = 1;
    saved = 0;
    char msg[64];
    char *p = msg;
    const char *h = "slides: imported slides.pptx (";
    while (*h != '\0') {
        *p++ = *h++;
    }
    p = g_append_u32(p, (uint32_t)n);
    const char *t = " slides)";
    while (*t != '\0') {
        *p++ = *t++;
    }
    *p = '\0';
    gui_log(msg);
}

static void new_slide(void) {
    int was_editing = editing;
    commit_edit();
    if (!was_editing) {
        history_push();
    }
    int n = slides_add(&deck);
    if (n >= 0) {
        current = n;
        field = 0;
        editing = 0;
        dirty = 1;
        saved = 0;
    }
}

/* ---- 描画 ---- */

static void draw_show(void) {
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int x0 = 8;
    int y0 = 8;
    int ch = cell_h();
    const slide *sl = &deck.slides[current];
    char title[41];
    size_t n = 0;
    while (sl->title[n] != '\0' && n < sizeof(title) - 1) {
        title[n] = sl->title[n];
        n++;
    }
    title[n] = '\0';
    int tpx = (int)th->aa_body_px * 3;
    if (tpx > 64) {
        tpx = 64;
    }
    gui_text_aa((uint32_t)x0, (uint32_t)(y0 + 2 * ch), title, acc,
                (int32_t)bg, (uint32_t)tpx);
    for (int i = 0; i < sl->line_count; i++) {
        char line[SLIDES_LINE_MAX + 3];
        size_t p = 0;
        line[p++] = '-';
        line[p++] = ' ';
        size_t k = 0;
        while (sl->lines[i][k] != '\0' && p + 1 < sizeof(line)) {
            line[p++] = sl->lines[i][k++];
        }
        line[p] = '\0';
        int bpx = (int)th->aa_body_px * 2;
        if (bpx > 64) {
            bpx = 64;
        }
        gui_text_aa((uint32_t)x0,
                    (uint32_t)(y0 + (6 + i * 2) * ch), line, fg,
                    (int32_t)bg, (uint32_t)bpx);
    }
    char foot[64];
    size_t p = 0;
    const char *pre = L("Slide ", "スライド ");
    while (*pre != '\0' && p + 1 < sizeof(foot)) {
        foot[p++] = *pre++;
    }
    add_num(foot, &p, sizeof(foot), current + 1);
    const char *mid = " / ";
    while (*mid != '\0' && p + 1 < sizeof(foot)) {
        foot[p++] = *mid++;
    }
    add_num(foot, &p, sizeof(foot), deck.count);
    const char *tail = L(" - Left/Right = move, Esc = exit",
                         " - 左右 = 移動、Esc = 終了");
    while (*tail != '\0' && p + 1 < sizeof(foot)) {
        foot[p++] = *tail++;
    }
    foot[p] = '\0';
    gui_text_small((uint32_t)x0,
                   (uint32_t)(y0 + (text_rows() - 1) * ch), foot,
                   th->dim, (int32_t)bg);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int x0 = 8;
    int y0 = 8;
    int ch = cell_h();
    int rows = text_rows();
    gui_clear(bg);
    load();
    if (show) {
        draw_show();
        return;
    }
    const slide *sl = &deck.slides[current];
    char head[48];
    size_t p = 0;
    const char *pre = L("Slides - slide ", "スライド - ");
    while (*pre != '\0' && p + 1 < sizeof(head)) {
        head[p++] = *pre++;
    }
    add_num(head, &p, sizeof(head), current + 1);
    const char *mid = " / ";
    while (*mid != '\0' && p + 1 < sizeof(head)) {
        head[p++] = *mid++;
    }
    add_num(head, &p, sizeof(head), deck.count);
    head[p] = '\0';
    gui_text_small((uint32_t)x0, (uint32_t)y0, head, acc,
                   (int32_t)bg);
    /* 左のスライド一覧。 */
    {
        int ly = y0 + 2 * ch;
        for (int i = 0; i < deck.count; i++) {
            int iy = ly + i * 60;
            if (iy + 54 > y0 + (rows - 2) * ch) {
                break;
            }
            int sel = i == current;
            uint32_t face = sel ? th->title_bg : bg;
            gui_fill((uint32_t)x0, (uint32_t)iy, 140, 54, face);
            gui_fill((uint32_t)x0, (uint32_t)iy, 140, 1,
                     sel ? acc : th->dim);
            gui_fill((uint32_t)x0, (uint32_t)(iy + 53), 140, 1,
                     sel ? acc : th->dim);
            gui_fill((uint32_t)x0, (uint32_t)iy, 1, 54,
                     sel ? acc : th->dim);
            gui_fill((uint32_t)(x0 + 139), (uint32_t)iy, 1, 54,
                     sel ? acc : th->dim);
            char nb[8];
            size_t np2 = 0;
            nb[np2++] = (char)('0' + (i + 1) / 10);
            nb[np2++] = (char)('0' + (i + 1) % 10);
            nb[np2] = '\0';
            gui_text_small((uint32_t)(x0 + 6), (uint32_t)(iy + 4),
                           nb, acc, (int32_t)face);
            char tt[16];
            size_t tp = 0;
            const char *t0 = deck.slides[i].title;
            while (t0[tp] != '\0') {
                size_t cl = ((unsigned char)t0[tp] & 0xE0) == 0xC0
                                ? 2
                            : ((unsigned char)t0[tp] & 0xF0) == 0xE0
                                ? 3
                            : ((unsigned char)t0[tp] & 0xF8) == 0xF0
                                ? 4
                                : 1;
                if (tp + cl > sizeof(tt) - 1) {
                    break;
                }
                for (size_t k = 0; k < cl; k++) {
                    tt[tp + k] = t0[tp + k];
                }
                tp += cl;
            }
            tt[tp] = '\0';
            gui_text_small((uint32_t)(x0 + 6), (uint32_t)(iy + 26),
                           tt, fg, (int32_t)face);
        }
        /* 発表ボタン (右上)。左に新規/保存も並べる。 */
        const char *pb = L("Present", "発表");
        int pw = (int)gui_text_aa_w(pb, th->aa_body_px) + 20;
        int px = x0 + (int)th->surf_w - 16 - pw;
        btn_x = px;
        btn_w = pw;
        gui_fill((uint32_t)px, (uint32_t)y0, (uint32_t)pw,
                 (uint32_t)(ch + 2), acc);
        gui_text_small((uint32_t)(px + 10), (uint32_t)(y0 + 1), pb,
                       0xFFFFFF, (int32_t)acc);
        {
            static const char *const sb2_en[2] = {"New slide",
                                                  "Save"};
            static const char *const sb2_ja[2] = {"新規スライド",
                                                  "保存"};
            int bx = px;
            for (int i = 1; i >= 0; i--) {
                const char *s = LANG_JA ? sb2_ja[i] : sb2_en[i];
                int bw = (int)gui_text_aa_w(s, th->aa_body_px) + 20;
                bx -= bw + 8;
                btn2_x[i] = bx;
                btn2_w[i] = bw;
                uint32_t face = gui_hover(bx, y0, bw, ch + 2)
                                    ? th->hover
                                    : th->title_bg;
                gui_fill((uint32_t)bx, (uint32_t)y0, (uint32_t)bw,
                         (uint32_t)(ch + 2), face);
                gui_text_small((uint32_t)(bx + 10),
                               (uint32_t)(y0 + 1), s, fg,
                               (int32_t)face);
            }
        }
        /* スライドの枠。 */
        int fx2 = x0 + 152;
        int fy2 = y0 + ch + 4;
        int fw2 = (int)th->surf_w - 16 - 152;
        int fh2 = (rows - 3) * ch;
        gui_fill((uint32_t)fx2, (uint32_t)fy2, (uint32_t)fw2, 1,
                 th->dim);
        gui_fill((uint32_t)fx2, (uint32_t)(fy2 + fh2),
                 (uint32_t)fw2, 1, th->dim);
        gui_fill((uint32_t)fx2, (uint32_t)fy2, 1, (uint32_t)fh2,
                 th->dim);
        gui_fill((uint32_t)(fx2 + fw2 - 1), (uint32_t)fy2, 1,
                 (uint32_t)fh2, th->dim);
    }
    /* 本体は一覧の右から描く。 */
    x0 += 160;
    const char *title = (editing && field == 0) ? edit_buf : sl->title;
    {
        int tpx = (int)th->aa_body_px * 2;
        uint32_t tw = gui_text_aa((uint32_t)x0,
                                  (uint32_t)(y0 + 2 * ch), title,
                                  acc, (int32_t)bg, (uint32_t)tpx);
        if (editing && field == 0) {
            gui_text_aa((uint32_t)((int)x0 + (int)tw),
                        (uint32_t)(y0 + 2 * ch), "_", fg,
                        (int32_t)bg, (uint32_t)tpx);
        }
    }
    for (int i = 0; i < sl->line_count; i++) {
        const char *text =
            (editing && field == i + 1) ? edit_buf : sl->lines[i];
        char line[SLIDES_LINE_MAX + 3];
        size_t q = 0;
        line[q++] = '-';
        line[q++] = ' ';
        size_t k = 0;
        while (text[k] != '\0' && q + 1 < sizeof(line)) {
            line[q++] = text[k++];
        }
        line[q] = '\0';
        int py = y0 + (5 + i) * ch;
        if (field == i + 1) {
            gui_fill((uint32_t)x0, (uint32_t)py,
                     (uint32_t)((int)th->surf_w - 16),
                     (uint32_t)ch, th->title_bg);
            gui_text_small((uint32_t)x0, (uint32_t)py, line, acc,
                           (int32_t)th->title_bg);
            if (editing) {
                uint32_t lw = gui_text_aa_w(line, th->aa_body_px);
                gui_text_aa((uint32_t)((int)x0 + (int)lw),
                            (uint32_t)py, "_", fg,
                            (int32_t)th->title_bg, th->aa_body_px);
            }
        } else {
            gui_text_small((uint32_t)x0, (uint32_t)py, line, fg,
                           (int32_t)bg);
        }
    }
    if (sl->line_count < SLIDES_LINES_MAX) {
        int f = sl->line_count + 1;
        int py = y0 + (5 + sl->line_count) * ch;
        if (field == f) {
            const char *text = editing ? edit_buf : "";
            char line[SLIDES_LINE_MAX + 3];
            size_t q = 0;
            line[q++] = '-';
            line[q++] = ' ';
            size_t k = 0;
            while (text[k] != '\0' && q + 1 < sizeof(line)) {
                line[q++] = text[k++];
            }
            line[q] = '\0';
            gui_fill((uint32_t)x0, (uint32_t)py,
                     (uint32_t)((int)th->surf_w - 16),
                     (uint32_t)ch, th->title_bg);
            gui_text_small((uint32_t)x0, (uint32_t)py, line, acc,
                           (int32_t)th->title_bg);
            if (editing) {
                uint32_t lw = gui_text_aa_w(line, th->aa_body_px);
                gui_text_aa((uint32_t)((int)x0 + (int)lw),
                            (uint32_t)py, "_", fg,
                            (int32_t)th->title_bg, th->aa_body_px);
            }
        } else {
            gui_text_small((uint32_t)x0, (uint32_t)py, "- ", th->dim,
                           (int32_t)bg);
        }
    }
    const char *foot =
        dirty
            ? L("Tab = next field  Enter = new bullet  Ctrl+N = new "
                "slide  Ctrl+P = show  F6 = save (unsaved)",
                "Tab = 次の項目  Enter = 新規箇条書き  Ctrl+N = "
                "新規スライド  Ctrl+P = 発表  F6 = 保存 (未保存)")
            : L("Tab = next field  Enter = new bullet  Ctrl+N = new "
                "slide  Ctrl+P = show  F6 = save",
                "Tab = 次の項目  Enter = 新規箇条書き  Ctrl+N = "
                "新規スライド  Ctrl+P = 発表  F6 = 保存");
    gui_text_small((uint32_t)x0, (uint32_t)(y0 + (rows - 1) * ch),
                   foot, dirty ? acc : th->dim, (int32_t)bg);
}

/* ---- 入力 (内蔵版の SLIDES キー処理と同じ) ---- */

static void on_key(int c) {
    load();
    if (c == KEY_CTRL_P_ACT) { /* 発表の切り替え (起動操作) */
        commit_edit();
        show = !show;
        return;
    }
    if (c == KEY_CTRL_N) {
        if (!show) {
            new_slide();
        }
        return;
    }
    if (c == KEY_CTRL_E) {
        if (!show) {
            export_pptx();
        }
        return;
    }
    if (c == KEY_CTRL_R) {
        if (!show) {
            import_pptx();
        }
        return;
    }
    if (c == KEY_F6) {
        save();
        return;
    }
    if (c == 0x1B && show) { /* Esc: ショーを終える */
        show = 0;
        return;
    }
    if (!show && c == 0xC9) { /* Ctrl+Z */
        undo_apply();
        return;
    }
    if (!show && c == 0xC8) { /* Ctrl+Y */
        redo_apply();
        return;
    }
    if (show) {
        if (c == KEY_LEFT || c == KEY_UP) {
            if (current > 0) {
                current--;
            }
            return;
        }
        if (c == KEY_RIGHT || c == KEY_DOWN || c == ' ' ||
            c == '\n' || c == '\r') {
            if (current + 1 < deck.count) {
                current++;
            }
            return;
        }
        return;
    }
    if (c == '\t') {
        commit_edit();
        const slide *sl = &deck.slides[current];
        int max_field = sl->line_count + 1;
        if (max_field > SLIDES_LINES_MAX) {
            max_field = SLIDES_LINES_MAX;
        }
        field++;
        if (field > max_field) {
            field = 0;
        }
        edit_start();
        return;
    }
    if (c == KEY_UP) {
        commit_edit();
        if (field > 0) {
            field--;
        }
        edit_start();
        return;
    }
    if (c == KEY_DOWN) {
        commit_edit();
        const slide *sl = &deck.slides[current];
        int max_field = sl->line_count + 1;
        if (max_field > SLIDES_LINES_MAX) {
            max_field = SLIDES_LINES_MAX;
        }
        if (field < max_field) {
            field++;
        }
        edit_start();
        return;
    }
    if (c == '\n' || c == '\r') {
        int was_field = field;
        commit_edit();
        const slide *sl = &deck.slides[current];
        if (was_field == 0) {
            field = 1;
        } else {
            field = was_field + 1;
            if (field > sl->line_count + 1) {
                field = sl->line_count + 1;
            }
            if (field > SLIDES_LINES_MAX) {
                field = SLIDES_LINES_MAX;
            }
        }
        edit_start();
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (!editing) {
            edit_start();
        }
        if (edit_len > 0) {
            edit_buf[--edit_len] = '\0';
            dirty = 1;
            saved = 0;
        } else if (field > 0 &&
                   field - 1 < deck.slides[current].line_count) {
            /* 空の箇条書き項目: 行を消す。 */
            commit_edit();
            slides_remove_line(&deck, current, field - 1);
            if (field > 1) {
                field--;
            }
            dirty = 1;
            saved = 0;
            edit_start();
        }
        return;
    }
    if (c >= 32 && c <= 126) {
        if (!editing) {
            edit_start();
        }
        if (edit_len + 1 < (int)sizeof(edit_buf)) {
            edit_buf[edit_len++] = (char)c;
            edit_buf[edit_len] = '\0';
            dirty = 1;
            saved = 0;
        }
        return;
    }
}

static void on_click(int x, int y) {
    if (show) {
        return; /* 内蔵版もショー中はクリックを受けない */
    }
    gui_theme_refresh();
    int y0 = 8;
    int x0 = 8;
    int ch = cell_h();
    if (y >= y0 && y < y0 + ch + 2 && x >= btn_x &&
        x < btn_x + btn_w) {
        commit_edit();
        show = 1;
        return;
    }
    if (y >= y0 && y < y0 + ch + 2) {
        for (int i = 0; i < 2; i++) {
            if (x >= btn2_x[i] && x < btn2_x[i] + btn2_w[i]) {
                if (i == 0) {
                    new_slide();
                } else {
                    save();
                }
                return;
            }
        }
    }
    int ly = y0 + 2 * ch;
    if (x >= x0 && x < x0 + 140 && y >= ly) {
        int idx = (y - ly) / 60;
        if (idx >= 0 && idx < deck.count && y < ly + idx * 60 + 54) {
            commit_edit();
            current = idx;
            field = 0;
            editing = 0;
        }
    }
}

void app_main(void) {
    gui_log("slides: isolated app started");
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
