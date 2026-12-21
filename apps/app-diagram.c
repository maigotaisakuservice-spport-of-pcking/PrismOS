/* PrismOS — ダイアグラム (分離版)
 *
 * 110 本プログラムの第 16 弾。純ロジック型の分離
 * ゲストで、データは diagram.txt (1 行 1 件、
 * 図形は "S|ID|種別|X|Y|ラベル"、接続は
 * "L|ID|接続元ID|接続先ID") へ GUI_FILE_READ /
 * GUI_FILE_WRITE で読み書きする。書き込みはシェル側
 * でディスクへ同期されるため、再起動後も残る。
 * 種別は 0 矩形 / 1 角丸矩形 / 2 ひし形 / 3 楕円。
 * 座標はキャンバス左上を原点とする図形の左上位置で、
 * 画面に収まるよう表示・移動時に寄せる。
 *
 * 図形はキー 1〜4 か上部ボタンで置き、置いた直後に
 * ラベル入力へ入る (空のまま Enter なら既定名)。
 * クリックで選択、そのままドラッグで移動、選択中の
 * 図形をもう一度クリック (ドラッグなし) でラベル
 * 編集。Tab で選択を巡回、矢印キーで選択中の図形を
 * 移動する。c で接続モードに入り、Tab かクリックで
 * 相手を選んで Enter かクリックで矢印接続する
 * (既に接続済みの組は接続解除になる)。d は確認付き
 * 削除で、その図形の接続も一緒に消える。ラベルは
 * IME (F9) 経由の日本語入力に対応。
 *
 * 壊れた行・上限を超えた行・相手を失った接続の行は
 * 捨てずに生のまま保持し、保存時に末尾へ書き戻す
 * (黙って落とさない)。保持バッファにも入らない
 * 場合は保存を止めて画面に正直に出す。
 */
#include "guilib.h"

#define MAX_SHAPES 64
#define MAX_LINKS 128
#define LABEL_CAP 48 /* バイト数 (NUL 含む) */
#define READ_CAP 32768
#define PRESERVE_CAP 16384
#define SAVE_CAP (MAX_SHAPES * (LABEL_CAP + 32) + \
                  MAX_LINKS * 32 + PRESERVE_CAP)

enum {
    SH_RECT = 0,
    SH_ROUND = 1,
    SH_DIAMOND = 2,
    SH_ELLIPSE = 3
};

typedef struct {
    uint32_t id;
    uint8_t type;
    int x; /* キャンバス相対の左上 */
    int y;
    char label[LABEL_CAP];
} dg_shape;

typedef struct {
    uint32_t id;
    uint32_t from; /* 図形 ID */
    uint32_t to;
} dg_link;

static dg_shape shapes[MAX_SHAPES];
static int shape_n;
static dg_link links[MAX_LINKS];
static int link_n;
static int loaded;
static int skipped_n;  /* 読めなかった行の数 */
static int overflow_n; /* 上限超過で保持した行の数 */
static char preserve[PRESERVE_CAP];
static size_t preserve_len;
static int preserve_full; /* 保持しきれず保存不可 */

static int sel; /* shapes 上の選択 (-1 = なし) */
static int confirm_delete;
static int connect_from; /* 接続モードの元 (-1 = 通常) */
static int connect_to;   /* 接続相手の候補 */

static int editing;   /* ラベル編集中 */
static int edit_idx;
static int edit_fresh; /* 置いた直後 (空なら既定名のまま) */
static char edit_label[LABEL_CAP];

static char status[192];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* キャンバス寸法 (描画時に更新)。座標の寄せに使う。 */
static int canvas_x = 8;
static int canvas_y = 64;
static int canvas_w = 960;
static int canvas_h = 400;
/* 表示位置 (キャンバス内に寄せた左上、内容相対)。 */
static int eff_x[MAX_SHAPES];
static int eff_y[MAX_SHAPES];

/* クリック判定用に描画時に記録するボタン配置。 */
#define BTN_COUNT 5 /* 図形 4 種 + 接続 */
static int btn_y;
static int btn_h;
static int btn_x[BTN_COUNT];
static int btn_w[BTN_COUNT];
static int save_btn_x;
static int cancel_btn_x;
static int edit_btn_y;
static int edit_btn_w;

/* ドラッグ状態。 */
static int drag_idx = -1;
static int drag_dx; /* 図形左上からの掴みずれ */
static int drag_dy;
static int drag_start_x;
static int drag_start_y;
static int drag_moved;
static int drag_was_sel;

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void append_str(char *dst, size_t cap, const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_num(char *dst, size_t cap, uint32_t v) {
    char num[12];
    num[0] = '\0';
    (void)g_append_u32(num, v);
    append_str(dst, cap, num);
}

static void append_int(char *dst, size_t cap, int v) {
    if (v < 0) {
        append_str(dst, cap, "-");
        append_num(dst, cap, (uint32_t)(-v));
    } else {
        append_num(dst, cap, (uint32_t)v);
    }
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

static int shape_w(int type) {
    return type == SH_DIAMOND ? 176
           : type == SH_ELLIPSE ? 164
                                : 150;
}

static int shape_h(int type) {
    return type == SH_DIAMOND ? 68
           : type == SH_ELLIPSE ? 58
                                : 44;
}

static const char *type_name_en(int type) {
    return type == SH_ROUND ? "round"
           : type == SH_DIAMOND ? "diamond"
           : type == SH_ELLIPSE ? "ellipse"
                                : "rect";
}

static const char *type_label(int type) {
    return type == SH_ROUND ? L("Round", "角丸")
           : type == SH_DIAMOND ? L("Diamond", "ひし形")
           : type == SH_ELLIPSE ? L("Ellipse", "楕円")
                                : L("Rect", "矩形");
}

static int index_of_id(uint32_t id) {
    for (int i = 0; i < shape_n; i++) {
        if (shapes[i].id == id) {
            return i;
        }
    }
    return -1;
}

static uint32_t next_shape_id(void) {
    uint32_t m = 0;
    for (int i = 0; i < shape_n; i++) {
        if (shapes[i].id > m) {
            m = shapes[i].id;
        }
    }
    return m + 1;
}

static uint32_t next_link_id(void) {
    uint32_t m = 0;
    for (int i = 0; i < link_n; i++) {
        if (links[i].id > m) {
            m = links[i].id;
        }
    }
    return m + 1;
}

static int link_index(uint32_t from, uint32_t to) {
    for (int i = 0; i < link_n; i++) {
        if (links[i].from == from && links[i].to == to) {
            return i;
        }
    }
    return -1;
}

static int shape_link_count(int idx) {
    int n = 0;
    for (int i = 0; i < link_n; i++) {
        if (links[i].from == shapes[idx].id ||
            links[i].to == shapes[idx].id) {
            n++;
        }
    }
    return n;
}

static int clamp_pos(int v, int size, int canvas) {
    int hi = canvas - size;
    if (hi < 0) {
        hi = 0;
    }
    if (v < 0) {
        return 0;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

/* 表示位置をキャンバス内に寄せて記録する。保存座標
 * そのものは変えない (窓を広げれば元の位置に戻る)。 */
static void compute_eff(void) {
    for (int i = 0; i < shape_n; i++) {
        int w = shape_w(shapes[i].type);
        int h = shape_h(shapes[i].type);
        eff_x[i] = canvas_x +
                   clamp_pos(shapes[i].x, w, canvas_w);
        eff_y[i] = canvas_y +
                   clamp_pos(shapes[i].y, h, canvas_h);
    }
}

static void log_sel(void) {
    if (sel < 0 || sel >= shape_n) {
        return;
    }
    char log[LABEL_CAP + 24];
    copy_str(log, sizeof(log), "diagram: sel ");
    append_str(log, sizeof(log), shapes[sel].label);
    gui_log(log);
}

/* ---- 保存形式 ---- */

/* 数値欄を 1 つ読む。成功したら 1 で *pp を進める。 */
static int parse_num(const char *s, size_t len, size_t *pp,
                     uint32_t *out) {
    size_t p = *pp;
    uint32_t v = 0;
    int digits = 0;
    while (p < len && s[p] >= '0' && s[p] <= '9') {
        v = v * 10u + (uint32_t)(s[p] - '0');
        if (v > 99999999u) {
            return 0;
        }
        p++;
        digits++;
    }
    if (digits == 0 || p >= len || s[p] != '|') {
        return 0;
    }
    *pp = p + 1;
    *out = v;
    return 1;
}

static int label_ok(const char *s, size_t len) {
    if (len >= LABEL_CAP) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F) {
            return 0;
        }
    }
    return 1;
}

/* "S|ID|種別|X|Y|ラベル" を解釈する。 */
static int parse_shape(const char *s, size_t len,
                       dg_shape *out) {
    size_t p = 2; /* "S|" の次 */
    uint32_t id, type, x, y;
    if (!parse_num(s, len, &p, &id) ||
        !parse_num(s, len, &p, &type) ||
        !parse_num(s, len, &p, &x) ||
        !parse_num(s, len, &p, &y)) {
        return 0;
    }
    if (id == 0 || type > 3 || x > 4000 || y > 4000) {
        return 0;
    }
    size_t nl = len - p;
    if (!label_ok(s + p, nl)) {
        return 0;
    }
    out->id = id;
    out->type = (uint8_t)type;
    out->x = (int)x;
    out->y = (int)y;
    g_memcpy(out->label, s + p, nl);
    out->label[nl] = '\0';
    return 1;
}

/* "L|ID|接続元ID|接続先ID" を解釈する (末尾の区切り
 * なし)。 */
static int parse_link(const char *s, size_t len,
                      dg_link *out) {
    size_t p = 2;
    uint32_t id, from, to;
    if (!parse_num(s, len, &p, &id) ||
        !parse_num(s, len, &p, &from)) {
        return 0;
    }
    to = 0;
    int digits = 0;
    while (p < len && s[p] >= '0' && s[p] <= '9') {
        to = to * 10u + (uint32_t)(s[p] - '0');
        if (to > 99999999u) {
            return 0;
        }
        p++;
        digits++;
    }
    if (digits == 0 || p != len || id == 0 || from == 0 ||
        to == 0 || from == to) {
        return 0;
    }
    out->id = id;
    out->from = from;
    out->to = to;
    return 1;
}

static void preserve_line(const char *s, size_t len) {
    if (preserve_len + len + 1 > PRESERVE_CAP) {
        preserve_full = 1;
        return;
    }
    g_memcpy(preserve + preserve_len, s, len);
    preserve_len += len;
    preserve[preserve_len++] = '\n';
}

/* 読み込み候補。接続が図形より前の行にあっても
 * 受け入れられるよう、図形を先に確定してから接続を
 * 判定する。 */
#define CAND_SHAPES 256
#define CAND_LINKS 512
static dg_shape cand_s[CAND_SHAPES];
static const char *cand_s_line[CAND_SHAPES];
static size_t cand_s_len[CAND_SHAPES];
static dg_link cand_l[CAND_LINKS];
static const char *cand_l_line[CAND_LINKS];
static size_t cand_l_len[CAND_LINKS];

static void load_diagram(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    shape_n = 0;
    link_n = 0;
    skipped_n = 0;
    overflow_n = 0;
    preserve_len = 0;
    preserve_full = 0;
    sel = -1;
    connect_from = -1;
    connect_to = -1;
    static char buf[READ_CAP + 1];
    long n = gui_file_read("diagram.txt", buf, READ_CAP);
    if (n < 0) {
        n = 0;
    }
    if (n > READ_CAP) {
        n = READ_CAP;
    }
    buf[n] = '\0';
    int truncated = (n == READ_CAP);
    int cs_n = 0;
    int cl_n = 0;
    long off = 0;
    while (off < n) {
        long eol = off;
        while (eol < n && buf[eol] != '\n') {
            eol++;
        }
        size_t len = (size_t)(eol - off);
        if (len > 0 && buf[off + (long)len - 1] == '\r') {
            len--;
        }
        if (len > 0 && buf[off] != '#') {
            int ok = 0;
            if (len >= 2 && buf[off] == 'S' &&
                buf[off + 1] == '|') {
                dg_shape t;
                ok = parse_shape(buf + off, len, &t);
                if (ok) {
                    for (int i = 0; i < cs_n; i++) {
                        if (cand_s[i].id == t.id) {
                            ok = 0; /* ID 重複 */
                            break;
                        }
                    }
                }
                if (ok && cs_n < CAND_SHAPES) {
                    cand_s[cs_n] = t;
                    cand_s_line[cs_n] = buf + off;
                    cand_s_len[cs_n] = len;
                    cs_n++;
                } else {
                    ok = 0;
                }
            } else if (len >= 2 && buf[off] == 'L' &&
                       buf[off + 1] == '|') {
                dg_link t;
                ok = parse_link(buf + off, len, &t);
                if (ok) {
                    for (int i = 0; i < cl_n; i++) {
                        if (cand_l[i].id == t.id) {
                            ok = 0; /* ID 重複 */
                            break;
                        }
                    }
                }
                if (ok && cl_n < CAND_LINKS) {
                    cand_l[cl_n] = t;
                    cand_l_line[cl_n] = buf + off;
                    cand_l_len[cl_n] = len;
                    cl_n++;
                } else {
                    ok = 0;
                }
            }
            if (!ok) {
                skipped_n++;
                preserve_line(buf + off, len);
            }
        }
        off = eol + 1;
    }
    for (int i = 0; i < cs_n; i++) {
        if (shape_n >= MAX_SHAPES) {
            overflow_n++;
            preserve_line(cand_s_line[i], cand_s_len[i]);
        } else {
            shapes[shape_n++] = cand_s[i];
        }
    }
    for (int i = 0; i < cl_n; i++) {
        int ok = index_of_id(cand_l[i].from) >= 0 &&
                 index_of_id(cand_l[i].to) >= 0 &&
                 link_index(cand_l[i].from,
                            cand_l[i].to) < 0;
        if (!ok) {
            skipped_n++;
            preserve_line(cand_l_line[i], cand_l_len[i]);
        } else if (link_n >= MAX_LINKS) {
            overflow_n++;
            preserve_line(cand_l_line[i], cand_l_len[i]);
        } else {
            links[link_n++] = cand_l[i];
        }
    }
    if (truncated) {
        /* 読み切れなかった分がある。保存すると消える
         * ため、保存を止めて正直に出す。 */
        preserve_full = 1;
    }
    sel = shape_n > 0 ? 0 : -1;
    char log[80];
    copy_str(log, sizeof(log), "diagram: loaded ");
    append_num(log, sizeof(log), (uint32_t)shape_n);
    append_str(log, sizeof(log), " shapes ");
    append_num(log, sizeof(log), (uint32_t)link_n);
    append_str(log, sizeof(log), " links");
    gui_log(log);
    if (skipped_n > 0 || overflow_n > 0 || preserve_full) {
        set_status("Some lines could not be loaded; they "
                   "are kept as-is on save",
                   "読めない行があります。保存時もそのまま"
                   "保持します");
    }
}

static int save_diagram(void) {
    if (preserve_full) {
        set_status("diagram.txt is too large to rewrite "
                   "safely; not saved",
                   "diagram.txt が大きすぎて安全に書き直せ"
                   "ません。保存していません");
        gui_log("diagram: save refused (file too large)");
        return -1;
    }
    static char buf[SAVE_CAP];
    size_t p = 0;
    const char *head = "# prism diagram v1\n";
    while (*head != '\0') {
        buf[p++] = *head++;
    }
    for (int i = 0; i < shape_n; i++) {
        char line[LABEL_CAP + 40];
        line[0] = '\0';
        append_str(line, sizeof(line), "S|");
        append_num(line, sizeof(line), shapes[i].id);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), shapes[i].type);
        append_str(line, sizeof(line), "|");
        append_int(line, sizeof(line), shapes[i].x);
        append_str(line, sizeof(line), "|");
        append_int(line, sizeof(line), shapes[i].y);
        append_str(line, sizeof(line), "|");
        append_str(line, sizeof(line), shapes[i].label);
        append_str(line, sizeof(line), "\n");
        size_t ll = g_strlen(line);
        g_memcpy(buf + p, line, ll);
        p += ll;
    }
    for (int i = 0; i < link_n; i++) {
        char line[48];
        line[0] = '\0';
        append_str(line, sizeof(line), "L|");
        append_num(line, sizeof(line), links[i].id);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), links[i].from);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), links[i].to);
        append_str(line, sizeof(line), "\n");
        size_t ll = g_strlen(line);
        g_memcpy(buf + p, line, ll);
        p += ll;
    }
    if (preserve_len > 0) {
        g_memcpy(buf + p, preserve, preserve_len);
        p += preserve_len;
    }
    if (gui_file_write("diagram.txt", buf, p) != 0) {
        set_status("Save failed", "保存に失敗しました");
        gui_log("diagram: save failed");
        return -1;
    }
    char log[80];
    copy_str(log, sizeof(log), "diagram: saved ");
    append_num(log, sizeof(log), (uint32_t)shape_n);
    append_str(log, sizeof(log), " shapes ");
    append_num(log, sizeof(log), (uint32_t)link_n);
    append_str(log, sizeof(log), " links");
    gui_log(log);
    return 0;
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

/* ラベル欄へ文字列を足す。UTF-8 の途中では切らない。
 * 入り切らなければ 0 を返す。 */
static int label_append(const char *s) {
    size_t cur = g_strlen(edit_label);
    size_t i = 0;
    int all = 1;
    while (s[i] != '\0') {
        unsigned char c = (unsigned char)s[i];
        size_t step = c < 0x80 ? 1
                      : (c & 0xE0) == 0xC0 ? 2
                      : (c & 0xF0) == 0xE0 ? 3
                      : (c & 0xF8) == 0xF0 ? 4
                                           : 1;
        if (s[i] == '|' || c < 0x20 || c == 0x7F) {
            i++;
            continue;
        }
        if (cur + step >= LABEL_CAP) {
            all = 0;
            break;
        }
        for (size_t k = 0; k < step && s[i + k] != '\0'; k++) {
            edit_label[cur++] = s[i + k];
        }
        i += step;
    }
    edit_label[cur] = '\0';
    if (!all) {
        set_status("Label is at the 47-byte limit",
                   "ラベルが上限 (47 バイト) に達しています");
    }
    return all;
}

static void label_backspace(void) {
    size_t n = g_strlen(edit_label);
    if (n == 0) {
        return;
    }
    n--;
    while (n > 0 &&
           ((unsigned char)edit_label[n] & 0xC0) == 0x80) {
        n--;
    }
    edit_label[n] = '\0';
}

/* キーを IME へ渡す。消費したら 1。 */
static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        (void)label_append(ime.commit);
    }
    return ime.consumed != 0;
}

/* ---- 操作 ---- */

/* 重ならない置き場所を格子状に探す。無ければ段差で
 * 置く (重なりは許す)。 */
static void find_spot(int type, int *ox, int *oy) {
    int w = shape_w(type);
    int h = shape_h(type);
    for (int y = 20; y + h <= canvas_h; y += 96) {
        for (int x = 24; x + w <= canvas_w; x += 200) {
            int hit = 0;
            for (int i = 0; i < shape_n; i++) {
                int iw = shape_w(shapes[i].type);
                int ih = shape_h(shapes[i].type);
                int ix = clamp_pos(shapes[i].x, iw, canvas_w);
                int iy = clamp_pos(shapes[i].y, ih, canvas_h);
                if (x < ix + iw + 12 && ix < x + w + 12 &&
                    y < iy + ih + 12 && iy < y + h + 12) {
                    hit = 1;
                    break;
                }
            }
            if (!hit) {
                *ox = x;
                *oy = y;
                return;
            }
        }
    }
    *ox = clamp_pos(24 + (shape_n % 6) * 36, w, canvas_w);
    *oy = clamp_pos(20 + (shape_n % 5) * 40, h, canvas_h);
}

static void begin_edit(int idx, int fresh) {
    editing = 1;
    edit_idx = idx;
    edit_fresh = fresh;
    copy_str(edit_label, sizeof(edit_label),
             fresh ? "" : shapes[idx].label);
    confirm_delete = 0;
    if (fresh) {
        set_status("Type a label, Enter = save (empty "
                   "keeps the default), Ctrl+G = cancel",
                   "ラベルを入力、Enter = 保存 (空なら"
                   "既定名)、Ctrl+G = 取消");
    } else {
        set_status("Edit the label, Enter = save, "
                   "Ctrl+G = cancel",
                   "ラベルを編集、Enter = 保存、"
                   "Ctrl+G = 取消");
    }
}

static void add_shape(int type) {
    if (shape_n >= MAX_SHAPES) {
        set_status("Shape limit reached (64); delete "
                   "some first",
                   "図形上限 (64 件) です。先に削除して"
                   "ください");
        gui_log("diagram: add refused (limit)");
        return;
    }
    dg_shape nd;
    nd.id = next_shape_id();
    nd.type = (uint8_t)type;
    find_spot(type, &nd.x, &nd.y);
    nd.label[0] = '\0';
    append_str(nd.label, sizeof(nd.label),
               L("Step ", "手順 "));
    append_num(nd.label, sizeof(nd.label), nd.id);
    shapes[shape_n] = nd;
    sel = shape_n;
    shape_n++;
    connect_from = -1;
    connect_to = -1;
    confirm_delete = 0;
    (void)save_diagram();
    char log[LABEL_CAP + 40];
    copy_str(log, sizeof(log), "diagram: added ");
    append_str(log, sizeof(log), type_name_en(type));
    append_str(log, sizeof(log), " ");
    append_str(log, sizeof(log), nd.label);
    gui_log(log);
    begin_edit(sel, 1);
}

static void start_edit(void) {
    if (sel < 0 || sel >= shape_n) {
        return;
    }
    begin_edit(sel, 0);
}

static void commit_edit(void) {
    if (edit_idx < 0 || edit_idx >= shape_n) {
        editing = 0;
        return;
    }
    if (edit_label[0] == '\0' && !edit_fresh) {
        set_status("Label is empty", "ラベルが空です");
        return;
    }
    if (edit_label[0] != '\0') {
        copy_str(shapes[edit_idx].label, LABEL_CAP,
                 edit_label);
    }
    sel = edit_idx;
    editing = 0;
    if (save_diagram() == 0) {
        set_status("Label saved", "ラベルを保存しました");
    }
    char log[LABEL_CAP + 32];
    copy_str(log, sizeof(log), "diagram: labeled ");
    append_str(log, sizeof(log), shapes[sel].label);
    gui_log(log);
}

static void cancel_edit(void) {
    editing = 0;
    set_status("Edit cancelled", "編集を取り消しました");
    gui_log("diagram: edit cancelled");
}

static void delete_selected(void) {
    if (sel < 0 || sel >= shape_n) {
        return;
    }
    int nlinks = shape_link_count(sel);
    if (!confirm_delete) {
        confirm_delete = 1;
        char en[128];
        char ja[128];
        copy_str(en, sizeof(en),
                 "Press d again to delete this shape");
        copy_str(ja, sizeof(ja),
                 "もう一度 d でこの図形を削除します");
        if (nlinks > 0) {
            append_str(en, sizeof(en), " and its ");
            append_num(en, sizeof(en), (uint32_t)nlinks);
            append_str(en, sizeof(en), " links");
            append_str(ja, sizeof(ja), " (接続 ");
            append_num(ja, sizeof(ja), (uint32_t)nlinks);
            append_str(ja, sizeof(ja), " 件も削除)");
        }
        copy_str(status, sizeof(status), L(en, ja));
        return;
    }
    confirm_delete = 0;
    char log[LABEL_CAP + 48];
    copy_str(log, sizeof(log), "diagram: deleted ");
    append_str(log, sizeof(log), shapes[sel].label);
    append_str(log, sizeof(log), " (");
    append_num(log, sizeof(log), (uint32_t)nlinks);
    append_str(log, sizeof(log), " links)");
    uint32_t id = shapes[sel].id;
    int w = 0;
    for (int i = 0; i < link_n; i++) {
        if (links[i].from != id && links[i].to != id) {
            links[w++] = links[i];
        }
    }
    link_n = w;
    for (int i = sel + 1; i < shape_n; i++) {
        shapes[i - 1] = shapes[i];
    }
    shape_n--;
    connect_from = -1;
    connect_to = -1;
    if (sel >= shape_n) {
        sel = shape_n - 1;
    }
    if (save_diagram() == 0) {
        set_status("Shape deleted", "図形を削除しました");
    }
    gui_log(log);
}

/* 選択を巡回する (接続モードでは相手候補を巡回)。 */
static void cycle_sel(int delta) {
    if (shape_n == 0) {
        return;
    }
    if (connect_from >= 0) {
        int cur = connect_to;
        for (int k = 0; k < shape_n; k++) {
            cur = (cur + delta + shape_n) % shape_n;
            if (cur != connect_from) {
                break;
            }
        }
        connect_to = cur;
        char log[LABEL_CAP + 32];
        copy_str(log, sizeof(log), "diagram: link to? ");
        append_str(log, sizeof(log),
                   shapes[connect_to].label);
        gui_log(log);
        return;
    }
    sel = sel < 0 ? 0
                  : (sel + delta + shape_n) % shape_n;
    log_sel();
}

static void move_selected(int dx, int dy) {
    if (sel < 0 || sel >= shape_n) {
        return;
    }
    compute_eff();
    int w = shape_w(shapes[sel].type);
    int h = shape_h(shapes[sel].type);
    int nx = clamp_pos(eff_x[sel] - canvas_x + dx, w,
                       canvas_w);
    int ny = clamp_pos(eff_y[sel] - canvas_y + dy, h,
                       canvas_h);
    if (nx == shapes[sel].x && ny == shapes[sel].y) {
        return;
    }
    shapes[sel].x = nx;
    shapes[sel].y = ny;
    (void)save_diagram();
    char log[LABEL_CAP + 48];
    copy_str(log, sizeof(log), "diagram: moved ");
    append_str(log, sizeof(log), shapes[sel].label);
    append_str(log, sizeof(log), " ");
    append_int(log, sizeof(log), nx);
    append_str(log, sizeof(log), " ");
    append_int(log, sizeof(log), ny);
    gui_log(log);
}

static void connect_status(void) {
    char en[LABEL_CAP + 96];
    char ja[LABEL_CAP + 96];
    copy_str(en, sizeof(en), "Link from ");
    append_str(en, sizeof(en), shapes[connect_from].label);
    append_str(en, sizeof(en),
               ": Tab/click picks the target, Enter "
               "connects, c cancels");
    copy_str(ja, sizeof(ja), "接続元 ");
    append_str(ja, sizeof(ja), shapes[connect_from].label);
    append_str(ja, sizeof(ja),
               ": Tab/クリックで相手を選び、Enter で"
               "接続、c で取消");
    copy_str(status, sizeof(status), L(en, ja));
}

static void toggle_connect(void) {
    if (connect_from >= 0) {
        connect_from = -1;
        connect_to = -1;
        set_status("Link cancelled", "接続を取り消しました");
        gui_log("diagram: link cancelled");
        return;
    }
    if (sel < 0 || sel >= shape_n) {
        set_status("Select a shape first",
                   "先に図形を選択してください");
        return;
    }
    if (shape_n < 2) {
        set_status("Add another shape to link to",
                   "接続先の図形をもう 1 つ追加して"
                   "ください");
        return;
    }
    connect_from = sel;
    connect_to = (sel + 1) % shape_n;
    confirm_delete = 0;
    connect_status();
    char log[LABEL_CAP + 32];
    copy_str(log, sizeof(log), "diagram: link from ");
    append_str(log, sizeof(log), shapes[sel].label);
    gui_log(log);
}

/* 接続を確定する。既に同じ向きの接続があれば外す。 */
static void commit_connect(int to_idx) {
    if (connect_from < 0 || to_idx < 0 ||
        to_idx >= shape_n || to_idx == connect_from) {
        return;
    }
    uint32_t from_id = shapes[connect_from].id;
    uint32_t to_id = shapes[to_idx].id;
    int li = link_index(from_id, to_id);
    char log[LABEL_CAP * 2 + 32];
    if (li >= 0) {
        for (int i = li + 1; i < link_n; i++) {
            links[i - 1] = links[i];
        }
        link_n--;
        copy_str(log, sizeof(log), "diagram: unlinked ");
        if (save_diagram() == 0) {
            set_status("Link removed",
                       "接続を解除しました");
        }
    } else {
        if (link_n >= MAX_LINKS) {
            set_status("Link limit reached (128)",
                       "接続上限 (128 件) です");
            gui_log("diagram: link refused (limit)");
            connect_from = -1;
            connect_to = -1;
            return;
        }
        links[link_n].id = next_link_id();
        links[link_n].from = from_id;
        links[link_n].to = to_id;
        link_n++;
        copy_str(log, sizeof(log), "diagram: linked ");
        if (save_diagram() == 0) {
            set_status("Linked", "接続しました");
        }
    }
    append_str(log, sizeof(log),
               shapes[connect_from].label);
    append_str(log, sizeof(log), " -> ");
    append_str(log, sizeof(log), shapes[to_idx].label);
    gui_log(log);
    sel = to_idx;
    connect_from = -1;
    connect_to = -1;
}

/* ---- 描画 ---- */

static const uint32_t TYPE_COLORS[4] = {
    0x3E7BFAu, 0x46A758u, 0xF76B15u, 0x8E4EC6u,
};

/* 幅 max_px に収まるよう UTF-8 の切れ目で切り詰める。 */
static void fit_text(char *dst, size_t cap, const char *src,
                     int max_px) {
    copy_str(dst, cap, src);
    if ((int)gui_text_aa_w(dst, g_theme.aa_body_px) <= max_px) {
        return;
    }
    size_t n = g_strlen(dst);
    while (n > 0) {
        n--;
        while (n > 0 &&
               ((unsigned char)dst[n] & 0xC0) == 0x80) {
            n--;
        }
        dst[n] = '\0';
        char tmp[LABEL_CAP + 4];
        copy_str(tmp, sizeof(tmp), dst);
        append_str(tmp, sizeof(tmp), "..");
        if ((int)gui_text_aa_w(tmp, g_theme.aa_body_px) <=
            max_px) {
            copy_str(dst, cap, tmp);
            return;
        }
    }
    copy_str(dst, cap, "..");
}

static int isqrt_int(int v) {
    int r = 0;
    while ((r + 1) * (r + 1) <= v) {
        r++;
    }
    return r;
}

/* ひし形: 行ごとに幅を変えて塗り、辺を線で描く。 */
static void draw_diamond(int x, int y, int w, int h,
                         uint32_t fill, uint32_t stroke) {
    int cx = x + w / 2;
    int cy = y + h / 2;
    for (int row = 0; row < h; row++) {
        int dy = row - h / 2;
        if (dy < 0) {
            dy = -dy;
        }
        int half = (w / 2) * (h / 2 - dy) / (h / 2);
        if (half < 1) {
            half = 1;
        }
        gui_fill((uint32_t)(cx - half), (uint32_t)(y + row),
                 (uint32_t)(half * 2), 1, fill);
    }
    gui_line(cx, y, x + w - 1, cy, stroke);
    gui_line(x + w - 1, cy, cx, y + h - 1, stroke);
    gui_line(cx, y + h - 1, x, cy, stroke);
    gui_line(x, cy, cx, y, stroke);
}

/* 楕円: 行ごとに塗り、左右の縁を点で描く。 */
static void draw_ellipse(int x, int y, int w, int h,
                         uint32_t fill, uint32_t stroke,
                         int fill_on) {
    int cx = x + w / 2;
    int cy = y + h / 2;
    int rx = w / 2;
    int ry = h / 2;
    for (int row = 0; row < h; row++) {
        int dy = row - ry;
        int rem = ry * ry - dy * dy;
        if (rem < 0) {
            rem = 0;
        }
        int half = rx * isqrt_int(rem) / ry;
        if (half < 1) {
            half = 1;
        }
        if (fill_on) {
            gui_fill((uint32_t)(cx - half),
                     (uint32_t)(y + row),
                     (uint32_t)(half * 2), 1, fill);
        }
        gui_fill((uint32_t)(cx - half), (uint32_t)(y + row),
                 2, 1, stroke);
        gui_fill((uint32_t)(cx + half - 2),
                 (uint32_t)(y + row), 2, 1, stroke);
    }
    (void)cy;
}

static void draw_shape(int idx) {
    int type = shapes[idx].type;
    int x = eff_x[idx];
    int y = eff_y[idx];
    int w = shape_w(type);
    int h = shape_h(type);
    int ch = (int)g_theme.cell_h;
    int is_sel = idx == sel;
    int is_from = idx == connect_from;
    int is_to = idx == connect_to && connect_from >= 0;
    uint32_t col = TYPE_COLORS[type];
    uint32_t fill = is_sel || is_from || is_to
                        ? g_theme.hover
                        : g_theme.card;
    uint32_t stroke = is_from || is_to ? g_theme.accent
                      : is_sel ? g_theme.text
                               : col;
    if (type == SH_RECT) {
        gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                       (uint32_t)h, 3, fill);
        gui_stroke_round((uint32_t)x, (uint32_t)y,
                         (uint32_t)w, (uint32_t)h, 3, stroke);
    } else if (type == SH_ROUND) {
        gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                       (uint32_t)h, 16, fill);
        gui_stroke_round((uint32_t)x, (uint32_t)y,
                         (uint32_t)w, (uint32_t)h, 16, stroke);
    } else if (type == SH_DIAMOND) {
        draw_diamond(x, y, w, h, fill, stroke);
    } else {
        draw_ellipse(x, y, w, h, fill, stroke, 1);
    }
    if (is_sel || is_from || is_to) {
        /* 選択・接続元・接続先は外側にもう 1 重描く。 */
        if (type == SH_DIAMOND) {
            int cx = x + w / 2;
            int cy = y + h / 2;
            gui_line(cx, y - 3, x + w + 2, cy, stroke);
            gui_line(x + w + 2, cy, cx, y + h + 2, stroke);
            gui_line(cx, y + h + 2, x - 3, cy, stroke);
            gui_line(x - 3, cy, cx, y - 3, stroke);
        } else if (type == SH_ELLIPSE) {
            draw_ellipse(x - 3, y - 3, w + 6, h + 6, 0,
                         stroke, 0);
        } else {
            gui_stroke_round((uint32_t)(x - 3),
                             (uint32_t)(y - 3),
                             (uint32_t)(w + 6),
                             (uint32_t)(h + 6),
                             type == SH_ROUND ? 18 : 5,
                             stroke);
        }
    }
    /* ラベルは中央。ひし形・楕円は使える幅が狭い。 */
    int avail = type == SH_DIAMOND ? w * 55 / 100
                : type == SH_ELLIPSE ? w * 72 / 100
                                     : w - 16;
    char nm[LABEL_CAP + 4];
    fit_text(nm, sizeof(nm), shapes[idx].label, avail);
    int tw = (int)gui_text_aa_w(nm, g_theme.aa_body_px);
    gui_text_small((uint32_t)(x + (w - tw) / 2),
                   (uint32_t)(y + (h - ch) / 2), nm,
                   g_theme.text, (int32_t)fill);
}

/* 中心 (cx,cy) から相手中心へ向かう向きで、図形の
 * 外接矩形の縁に当たる点を返す (256 倍固定小数)。 */
static void edge_point(int cx, int cy, int hw, int hh,
                       int dx, int dy, int *ox, int *oy) {
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    int t = 256;
    if (adx > 0) {
        int tx = hw * 256 / adx;
        if (tx < t) {
            t = tx;
        }
    }
    if (ady > 0) {
        int ty = hh * 256 / ady;
        if (ty < t) {
            t = ty;
        }
    }
    *ox = cx + dx * t / 256;
    *oy = cy + dy * t / 256;
}

static void draw_link_arrow(int from_idx, int to_idx,
                            uint32_t col) {
    int fw = shape_w(shapes[from_idx].type);
    int fh = shape_h(shapes[from_idx].type);
    int tw = shape_w(shapes[to_idx].type);
    int th = shape_h(shapes[to_idx].type);
    int fcx = eff_x[from_idx] + fw / 2;
    int fcy = eff_y[from_idx] + fh / 2;
    int tcx = eff_x[to_idx] + tw / 2;
    int tcy = eff_y[to_idx] + th / 2;
    int dx = tcx - fcx;
    int dy = tcy - fcy;
    if (dx == 0 && dy == 0) {
        return;
    }
    int x0, y0, x1, y1;
    edge_point(fcx, fcy, fw / 2, fh / 2, dx, dy, &x0, &y0);
    edge_point(tcx, tcy, tw / 2, th / 2, -dx, -dy, &x1, &y1);
    gui_line(x0, y0, x1, y1, col);
    /* 矢印: 先端から後ろ 12px、横 5px の 2 本。 */
    int len = isqrt_int(dx * dx + dy * dy);
    if (len < 1) {
        len = 1;
    }
    int ux = dx * 256 / len;
    int uy = dy * 256 / len;
    int bx = x1 - ux * 12 / 256;
    int by = y1 - uy * 12 / 256;
    int px = -uy * 5 / 256;
    int py = ux * 5 / 256;
    gui_line(x1, y1, bx + px, by + py, col);
    gui_line(x1, y1, bx - px, by - py, col);
}

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    int px_body = (int)g_theme.aa_body_px;
    uint32_t w = gui_text_aa_w(ime.display, (uint32_t)px_body) +
                 96;
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        uint32_t cw =
            gui_text_aa_w(ime.cand[i], (uint32_t)px_body) + 96;
        if (cw > w) {
            w = cw;
        }
    }
    uint32_t maxw = g_theme.surf_w > 24 ? g_theme.surf_w - 24 : w;
    if (w > maxw) {
        w = maxw;
    }
    int rows = 1 + (int)ime.cand_count;
    uint32_t h = (uint32_t)(rows * ch) + 8;
    int px = 8;
    int py = bottom_y - (int)h - 2;
    if (py < 0) {
        py = 0;
    }
    uint32_t panel = g_theme.title_bg;
    uint32_t acc = g_theme.accent;
    gui_fill((uint32_t)px, (uint32_t)py, w, h, panel);
    gui_fill((uint32_t)px, (uint32_t)py, w, 2, acc);
    gui_fill((uint32_t)px, (uint32_t)(py + (int)h - 2), w, 2,
             acc);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime.display, 0xFFFFFF, (int32_t)panel);
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        int ry = py + 4 + (int)(i + 1) * ch;
        int chosen = (int)i == (int)ime.cand_index;
        if (chosen) {
            gui_fill((uint32_t)(px + 2), (uint32_t)ry, w - 4,
                     (uint32_t)ch, acc);
        }
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry,
                       ime.cand[i],
                       chosen ? 0xFFFFFF : g_theme.text,
                       (int32_t)(chosen ? acc : panel));
    }
    ime_panel_x = px;
    ime_panel_y = py;
    ime_panel_w = (int)w;
    ime_panel_rows = rows;
}

/* 右上ボタン群を描き、クリック判定用に位置を記録する。 */
static void draw_buttons(int w, int y, int ch) {
    const char *labels[BTN_COUNT];
    labels[0] = L("+ Rect (1)", "+ 矩形 (1)");
    labels[1] = L("+ Round (2)", "+ 角丸 (2)");
    labels[2] = L("+ Diamond (3)", "+ ひし形 (3)");
    labels[3] = L("+ Ellipse (4)", "+ 楕円 (4)");
    labels[4] = L("Link (c)", "接続 (c)");
    btn_y = y;
    btn_h = ch + 4;
    int total = 0;
    for (int i = 0; i < BTN_COUNT; i++) {
        btn_w[i] =
            (int)gui_text_aa_w(labels[i],
                               g_theme.aa_body_px) +
            18;
        total += btn_w[i] + 6;
    }
    int x = w - 8 - total + 6;
    for (int i = 0; i < BTN_COUNT; i++) {
        int active = i == 4 && connect_from >= 0;
        uint32_t bg = i == 0 || active ? g_theme.accent
                                       : g_theme.card;
        btn_x[i] = x;
        gui_fill_round((uint32_t)x, (uint32_t)y,
                       (uint32_t)btn_w[i], (uint32_t)btn_h, 6,
                       bg);
        gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2),
                       labels[i],
                       i == 0 || active ? 0xFFFFFFu
                                        : g_theme.text,
                       (int32_t)bg);
        x += btn_w[i] + 6;
    }
}

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    load_diagram();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = (int)g_theme.cell_h;
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    if (sel >= shape_n) {
        sel = shape_n - 1;
    }
    gui_clear(bg);

    int y = 8;
    gui_text_small(8, (uint32_t)y,
                   L("Diagram", "ダイアグラム"), acc,
                   (int32_t)bg);
    draw_buttons(w, y, ch);
    y += ch + 8;

    {
        char line[224];
        line[0] = '\0';
        append_str(line, sizeof(line), L("Shapes ", "図形 "));
        append_num(line, sizeof(line), (uint32_t)shape_n);
        append_str(line, sizeof(line), L(" / links ", " 件 / 接続 "));
        append_num(line, sizeof(line), (uint32_t)link_n);
        append_str(line, sizeof(line), L(" 件", ""));
        if (skipped_n > 0 || overflow_n > 0) {
            append_str(line, sizeof(line),
                       L(" / kept lines ", " / 保持行 "));
            append_num(line, sizeof(line),
                       (uint32_t)(skipped_n + overflow_n));
        }
        if (connect_from >= 0 && connect_to >= 0) {
            append_str(line, sizeof(line), "  ");
            append_str(line, sizeof(line),
                       shapes[connect_from].label);
            append_str(line, sizeof(line), " -> ");
            append_str(line, sizeof(line),
                       shapes[connect_to].label);
            append_str(line, sizeof(line), " ?");
        }
        gui_text_small(8, (uint32_t)y, line, dim, (int32_t)bg);
    }
    y += ch + 4;

    int bottom_h = editing ? (ch * 2 + 16) : (ch * 3 + 8);
    canvas_x = 8;
    canvas_y = y;
    canvas_w = w - 16;
    canvas_h = h - bottom_h - 8 - canvas_y;
    if (canvas_h < ch) {
        canvas_h = ch;
    }
    compute_eff();

    if (shape_n == 0) {
        gui_text_small(12, (uint32_t)(canvas_y + ch),
                       L("No shapes yet. Press 1-4 or use "
                         "the buttons to add one.",
                         "図形はありません。1〜4 キーか"
                         "ボタンで追加します"),
                       dim, (int32_t)bg);
    }

    /* 接続線を先に描き、図形を上へ重ねる。 */
    for (int i = 0; i < link_n; i++) {
        int fi = index_of_id(links[i].from);
        int ti = index_of_id(links[i].to);
        if (fi < 0 || ti < 0) {
            continue;
        }
        uint32_t col = fi == sel || ti == sel ? acc : dim;
        draw_link_arrow(fi, ti, col);
    }
    if (connect_from >= 0 && connect_to >= 0) {
        draw_link_arrow(connect_from, connect_to, acc);
    }
    for (int i = 0; i < shape_n; i++) {
        draw_shape(i);
    }

    int by = h - bottom_h;
    if (editing) {
        gui_fill(8, (uint32_t)by, (uint32_t)(w - 16),
                 (uint32_t)(bottom_h - 4), g_theme.title_bg);
        char line[LABEL_CAP + 64];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Label: ", "ラベル: "));
        append_str(line, sizeof(line), edit_label);
        append_str(line, sizeof(line), "_");
        if (edit_fresh && edit_idx >= 0 &&
            edit_idx < shape_n) {
            append_str(line, sizeof(line), "  (");
            append_str(line, sizeof(line),
                       shapes[edit_idx].label);
            append_str(line, sizeof(line), ")");
        }
        gui_text_small(12, (uint32_t)(by + 4), line, fg,
                       (int32_t)g_theme.title_bg);
        edit_btn_y = by + 4 + ch;
        const char *sv = L("Save (Enter)", "保存 (Enter)");
        const char *cn = L("Cancel (Ctrl+G)", "取消 (Ctrl+G)");
        uint32_t sw =
            gui_text_aa_w(sv, g_theme.aa_body_px) + 18;
        uint32_t cw =
            gui_text_aa_w(cn, g_theme.aa_body_px) + 18;
        edit_btn_w = (int)(sw > cw ? sw : cw);
        save_btn_x = 12;
        cancel_btn_x = 12 + edit_btn_w + 8;
        gui_fill_round((uint32_t)save_btn_x,
                       (uint32_t)edit_btn_y, sw,
                       (uint32_t)(ch + 2), 6, acc);
        gui_text_small((uint32_t)(save_btn_x + 9),
                       (uint32_t)(edit_btn_y + 1), sv, 0xFFFFFF,
                       (int32_t)acc);
        gui_fill_round((uint32_t)cancel_btn_x,
                       (uint32_t)edit_btn_y, cw,
                       (uint32_t)(ch + 2), 6, g_theme.card);
        gui_text_small((uint32_t)(cancel_btn_x + 9),
                       (uint32_t)(edit_btn_y + 1), cn, fg,
                       (int32_t)g_theme.card);
        if (status[0] != '\0') {
            gui_text_small(
                (uint32_t)(cancel_btn_x + (int)cw + 12),
                (uint32_t)(edit_btn_y + 1), status, dim,
                (int32_t)bg);
        }
    } else {
        gui_text_small(
            8, (uint32_t)by,
            connect_from >= 0
                ? L("Link mode: Tab/click picks the "
                    "target, Enter connects, c cancels",
                    "接続モード: Tab/クリックで相手を"
                    "選び、Enter で接続、c で取消")
                : L("1-4 add, Tab select, arrows move, "
                    "Enter label, c link, d delete, F9 IME",
                    "1〜4 追加、Tab 選択、矢印 移動、"
                    "Enter ラベル、c 接続、d 削除、"
                    "F9 日本語入力"),
            dim, (int32_t)bg);
        gui_text_small(8, (uint32_t)(by + ch),
                       status[0] != '\0' ? status : "",
                       acc, (int32_t)bg);
        char line[256];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Limit: 64 shapes, 128 links, label "
                     "47 bytes. Saved to diagram.txt. ",
                     "上限: 図形 64 件、接続 128 件、"
                     "ラベル 47 バイト。diagram.txt に"
                     "保存します。"));
        if (sel >= 0 && sel < shape_n) {
            append_str(line, sizeof(line), shapes[sel].label);
            append_str(line, sizeof(line), " (");
            append_str(line, sizeof(line),
                       type_label(shapes[sel].type));
            append_str(line, sizeof(line), ", ");
            append_int(line, sizeof(line), shapes[sel].x);
            append_str(line, sizeof(line), ",");
            append_int(line, sizeof(line), shapes[sel].y);
            append_str(line, sizeof(line), ") ");
        }
        if (ime.on) {
            append_str(line, sizeof(line), "[IME F9] ");
        }
        gui_text_small(8, (uint32_t)(by + ch * 2), line, dim,
                       (int32_t)bg);
    }
    draw_ime_panel(by);
}

/* ---- キー ---- */

#define K_CTRL_G 0xB6

static void on_key_edit(int c) {
    if (c == K_CTRL_G) {
        if (ime.active) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_CANCEL;
            (void)gui_ime(&ime);
            return;
        }
        cancel_edit();
        return;
    }
    /* IME: 変換中は Enter/Space も変換に使う。
     * 変換中でなければ通常キーとして扱う。 */
    if (ime.on &&
        (ime.active || (c >= 32 && c <= 126) ||
         c == '\b' || c == 0x7F)) {
        if (ime_feed_key(c)) {
            return;
        }
    }
    if (c == '\n' || c == '\r') {
        commit_edit();
        return;
    }
    if (c == '\b' || c == 0x7F) {
        label_backspace();
        return;
    }
    if (c >= 32 && c <= 126 && c != '|') {
        char s[2] = {(char)c, '\0'};
        (void)label_append(s);
    }
}

static void on_key(int c) {
    load_diagram();
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (editing) {
        on_key_edit(c);
        return;
    }
    if (c != 'd' && c != 'D') {
        confirm_delete = 0;
    }
    if (connect_from >= 0) {
        switch (c) {
        case '\t':
            cycle_sel(1);
            break;
        case KEY_PGDN:
            cycle_sel(1);
            break;
        case KEY_PGUP:
            cycle_sel(-1);
            break;
        case '\n':
        case '\r':
            commit_connect(connect_to);
            break;
        case 'c':
        case 'C':
        case K_CTRL_G:
            toggle_connect();
            break;
        default:
            break;
        }
        return;
    }
    switch (c) {
    case '1':
        add_shape(SH_RECT);
        break;
    case '2':
        add_shape(SH_ROUND);
        break;
    case '3':
        add_shape(SH_DIAMOND);
        break;
    case '4':
        add_shape(SH_ELLIPSE);
        break;
    case '\t':
    case KEY_PGDN:
        cycle_sel(1);
        break;
    case KEY_PGUP:
        cycle_sel(-1);
        break;
    case KEY_LEFT:
        move_selected(-8, 0);
        break;
    case KEY_RIGHT:
        move_selected(8, 0);
        break;
    case KEY_UP:
        move_selected(0, -8);
        break;
    case KEY_DOWN:
        move_selected(0, 8);
        break;
    case '\n':
    case '\r':
    case 'e':
    case 'E':
        start_edit();
        break;
    case 'c':
    case 'C':
        toggle_connect();
        break;
    case 'd':
    case 'D':
        delete_selected();
        break;
    default:
        break;
    }
}

/* 位置にある図形 (上にあるもの優先)。無ければ -1。 */
static int shape_at(int x, int y) {
    compute_eff();
    for (int i = shape_n - 1; i >= 0; i--) {
        int w = shape_w(shapes[i].type);
        int h = shape_h(shapes[i].type);
        if (x >= eff_x[i] && x < eff_x[i] + w &&
            y >= eff_y[i] && y < eff_y[i] + h) {
            return i;
        }
    }
    return -1;
}

static void on_click(int x, int y) {
    load_diagram();
    int ch = (int)g_theme.cell_h;
    drag_idx = -1;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && editing) {
                (void)label_append(ime.commit);
            }
        }
        return;
    }
    if (editing) {
        if (y >= edit_btn_y && y < edit_btn_y + ch + 2) {
            if (x >= save_btn_x &&
                x < save_btn_x + edit_btn_w) {
                commit_edit();
            } else if (x >= cancel_btn_x &&
                       x < cancel_btn_x + edit_btn_w) {
                cancel_edit();
            }
        }
        return;
    }
    if (y >= btn_y && y < btn_y + btn_h) {
        for (int i = 0; i < BTN_COUNT; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i < 4) {
                    add_shape(i);
                } else {
                    toggle_connect();
                }
                return;
            }
        }
        return;
    }
    int idx = shape_at(x, y);
    if (connect_from >= 0) {
        if (idx >= 0 && idx != connect_from) {
            commit_connect(idx);
        }
        return;
    }
    if (idx < 0) {
        if (x >= canvas_x && y >= canvas_y) {
            sel = -1;
            confirm_delete = 0;
        }
        return;
    }
    confirm_delete = 0;
    drag_was_sel = idx == sel;
    sel = idx;
    if (!drag_was_sel) {
        log_sel();
    }
    drag_idx = idx;
    drag_dx = x - eff_x[idx];
    drag_dy = y - eff_y[idx];
    drag_start_x = x;
    drag_start_y = y;
    drag_moved = 0;
}

/* ドラッグ移動。ボタンが離れたら確定し、動いていな
 * ければ選択中図形の再クリックとしてラベル編集へ。 */
static void on_move(int x, int y, uint32_t buttons) {
    if (drag_idx < 0 || drag_idx >= shape_n || editing) {
        return;
    }
    if ((buttons & 1) == 0) {
        int idx = drag_idx;
        drag_idx = -1;
        if (drag_moved) {
            (void)save_diagram();
            char log[LABEL_CAP + 48];
            copy_str(log, sizeof(log), "diagram: moved ");
            append_str(log, sizeof(log), shapes[idx].label);
            append_str(log, sizeof(log), " ");
            append_int(log, sizeof(log), shapes[idx].x);
            append_str(log, sizeof(log), " ");
            append_int(log, sizeof(log), shapes[idx].y);
            gui_log(log);
            set_status("Shape moved", "図形を移動しました");
        } else if (drag_was_sel) {
            start_edit();
        }
        return;
    }
    int dx = x - drag_start_x;
    int dy = y - drag_start_y;
    if (dx > 3 || dx < -3 || dy > 3 || dy < -3) {
        drag_moved = 1;
    }
    if (!drag_moved) {
        return;
    }
    int w = shape_w(shapes[drag_idx].type);
    int h = shape_h(shapes[drag_idx].type);
    shapes[drag_idx].x =
        clamp_pos(x - drag_dx - canvas_x, w, canvas_w);
    shapes[drag_idx].y =
        clamp_pos(y - drag_dy - canvas_y, h, canvas_h);
}

void app_main(void) {
    gui_log("diagram: isolated app started");
    load_diagram();
    ime_query();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("diagram: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("diagram: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        if (ev.type == GUI_EV_MOVE) {
            on_move((int)ev.x, (int)ev.y, ev.code);
        }
        draw();
    }
}
