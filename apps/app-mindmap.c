/* PrismOS — マインドマップ (分離版)
 *
 * 110 本プログラムの第 15 弾。純ロジック型の分離
 * ゲストで、データは mindmap.txt (1 行 1 件、
 * "ID|親ID|折りたたみ|名前"、親ID 0 = 根) へ
 * GUI_FILE_READ / GUI_FILE_WRITE で読み書きする。
 * 書き込みはシェル側でディスクへ同期されるため、
 * 再起動後も残る。根は複数置ける (森として描く)。
 *
 * 配置は葉へ行を割り当て、親を子の縦範囲の中央へ
 * 置く古典的なツリー配置で、深さごとの列幅はその
 * 列で一番広い箱に合わせるため箱同士は重ならない。
 * 画面に収まらない分は選択ノードが見えるよう自動で
 * パンする。壊れた行・上限を超えた行・親を失った
 * 行は捨てずに生のまま保持し、保存時に末尾へ書き
 * 戻す (黙って落とさない)。保持バッファにも入ら
 * ない場合は保存を止めて画面に正直に出す。名前は
 * IME (F9) 経由の日本語入力に対応。
 */
#include "guilib.h"

#define MAX_NODES 128
#define NAME_CAP 64 /* バイト数 (NUL 含む) */
#define MAX_DEPTH 12 /* 根を 1 段目とする段数の上限 */
#define READ_CAP 32768
#define PRESERVE_CAP 16384
#define SAVE_CAP (MAX_NODES * (NAME_CAP + 24) + PRESERVE_CAP)
#define BOX_MAX_W 210
#define COL_GAP 40 /* 列の間の接続線の場所 (px) */

typedef struct {
    uint32_t id;     /* 1 以上、ファイル内で一意 */
    uint32_t parent; /* 親の ID、0 = 根 */
    uint8_t collapsed;
    char name[NAME_CAP];
} mm_node;

static mm_node nodes[MAX_NODES];
static int node_n;
static int loaded;
static int skipped_n;  /* 読めなかった行の数 */
static int overflow_n; /* 上限超過で保持した行の数 */
static char preserve[PRESERVE_CAP];
static size_t preserve_len;
static int preserve_full; /* 保持しきれず保存不可 */

static int sel; /* nodes 上の選択 (-1 = なし) */
static int confirm_delete;

/* 表示中のノード (折りたたみを反映した深さ優先順) と
 * 描画時に記録する配置。クリック判定にも使う。 */
static int vis[MAX_NODES];
static int vis_n;
static int node_depth[MAX_NODES];
static int box_x[MAX_NODES];
static int box_y[MAX_NODES];
static int box_w[MAX_NODES];
static int box_h;
static int badge_x[MAX_NODES]; /* 折りたたみ印の左端 */
static int origin_x;           /* ツリー原点 (内容相対) */
static int origin_y;
static int origin_init;

static int editing;   /* 0 一覧 1 名前編集中 */
static int edit_kind; /* 0 既存 1 子追加 2 兄弟追加 3 根追加 */
static int edit_idx;  /* 既存: 対象 / 子: 親 / 兄弟: 基準 */
static char edit_name[NAME_CAP];

static char status[160];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* クリック判定用に描画時に記録するボタン配置。 */
static int btn_y;
static int btn_h;
static int child_btn_x;
static int child_btn_w;
static int sib_btn_x;
static int sib_btn_w;
static int fold_btn_x;
static int fold_btn_w;
static int save_btn_x;
static int cancel_btn_x;
static int edit_btn_y;
static int edit_btn_w;
static int tree_top;    /* ツリー表示域の上端 */
static int tree_bottom; /* ツリー表示域の下端 */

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

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

/* ---- ツリーの問い合わせ ---- */

static int index_of_id(uint32_t id) {
    for (int i = 0; i < node_n; i++) {
        if (nodes[i].id == id) {
            return i;
        }
    }
    return -1;
}

static int child_count(int idx) {
    int n = 0;
    for (int i = 0; i < node_n; i++) {
        if (nodes[i].parent == nodes[idx].id) {
            n++;
        }
    }
    return n;
}

static int first_child(int idx) {
    for (int i = 0; i < node_n; i++) {
        if (nodes[i].parent == nodes[idx].id) {
            return i;
        }
    }
    return -1;
}

/* 子孫の数 (自分は含めない)。 */
static int descendant_count(int idx) {
    int n = 0;
    for (int i = 0; i < node_n; i++) {
        if (nodes[i].parent == nodes[idx].id) {
            n += 1 + descendant_count(i);
        }
    }
    return n;
}

/* 段数 (根 = 1)。親をたどる。 */
static int depth_of(int idx) {
    int d = 1;
    int cur = idx;
    while (nodes[cur].parent != 0 && d <= MAX_DEPTH) {
        int p = index_of_id(nodes[cur].parent);
        if (p < 0) {
            break;
        }
        cur = p;
        d++;
    }
    return d;
}

static uint32_t next_id(void) {
    uint32_t m = 0;
    for (int i = 0; i < node_n; i++) {
        if (nodes[i].id > m) {
            m = nodes[i].id;
        }
    }
    return m + 1;
}

static void build_vis_rec(int idx) {
    if (vis_n >= MAX_NODES) {
        return;
    }
    vis[vis_n++] = idx;
    if (nodes[idx].collapsed) {
        return;
    }
    for (int i = 0; i < node_n; i++) {
        if (nodes[i].parent == nodes[idx].id) {
            build_vis_rec(i);
        }
    }
}

static void build_vis(void) {
    vis_n = 0;
    for (int i = 0; i < node_n; i++) {
        if (nodes[i].parent == 0) {
            build_vis_rec(i);
        }
    }
}

static int vis_pos_of(int idx) {
    for (int i = 0; i < vis_n; i++) {
        if (vis[i] == idx) {
            return i;
        }
    }
    return -1;
}

static void log_sel(void) {
    if (sel < 0 || sel >= node_n) {
        return;
    }
    char log[NAME_CAP + 24];
    copy_str(log, sizeof(log), "mindmap: sel ");
    append_str(log, sizeof(log), nodes[sel].name);
    gui_log(log);
}

/* ---- 保存形式 ---- */

/* 1 行を解釈する。成功したら 1。形式は
 * "ID|親ID|折りたたみ(0/1)|名前"。名前に '|' は
 * 入れられない (入力時に除く)。 */
static int parse_line(const char *s, size_t len,
                      mm_node *out) {
    size_t p = 0;
    uint32_t fields[3];
    for (int f = 0; f < 3; f++) {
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
        p++;
        fields[f] = v;
    }
    if (fields[0] == 0 || fields[1] == fields[0] ||
        fields[2] > 1) {
        return 0;
    }
    size_t nl = len - p;
    if (nl == 0 || nl >= NAME_CAP) {
        return 0;
    }
    for (size_t i = 0; i < nl; i++) {
        unsigned char c = (unsigned char)s[p + i];
        if (c < 0x20 || c == 0x7F) {
            return 0;
        }
    }
    out->id = fields[0];
    out->parent = fields[1];
    out->collapsed = (uint8_t)fields[2];
    g_memcpy(out->name, s + p, nl);
    out->name[nl] = '\0';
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

/* 読み込み候補。親が後ろの行にある場合や循環・
 * 親不在・深すぎる場合は受け入れず保持へ回す。 */
#define CAND_MAX 512
static mm_node cand[CAND_MAX];
static const char *cand_line[CAND_MAX];
static size_t cand_len[CAND_MAX];
static uint8_t cand_state[CAND_MAX]; /* 0 未判定 1 受入 2 保持 */
static int cand_depth[CAND_MAX];

static void load_nodes(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    node_n = 0;
    skipped_n = 0;
    overflow_n = 0;
    preserve_len = 0;
    preserve_full = 0;
    static char buf[READ_CAP + 1];
    long n = gui_file_read("mindmap.txt", buf, READ_CAP);
    if (n < 0) {
        n = 0;
    }
    if (n > READ_CAP) {
        n = READ_CAP;
    }
    buf[n] = '\0';
    int truncated = (n == READ_CAP);
    int cand_n = 0;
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
            mm_node t;
            int ok = parse_line(buf + off, len, &t);
            if (ok) {
                for (int i = 0; i < cand_n; i++) {
                    if (cand[i].id == t.id) {
                        ok = 0; /* ID 重複 */
                        break;
                    }
                }
            }
            if (ok && cand_n < CAND_MAX) {
                cand[cand_n] = t;
                cand_line[cand_n] = buf + off;
                cand_len[cand_n] = len;
                cand_state[cand_n] = 0;
                cand_depth[cand_n] = 0;
                cand_n++;
            } else {
                skipped_n++;
                preserve_line(buf + off, len);
            }
        }
        off = eol + 1;
    }
    /* 親が受け入れ済み (または根) の候補を、ファイル
     * 順を保ちながら繰り返し受け入れる。残りは親不在・
     * 循環・深すぎ・上限超過として保持する。 */
    int progress = 1;
    while (progress) {
        progress = 0;
        for (int i = 0; i < cand_n; i++) {
            if (cand_state[i] != 0 || node_n >= MAX_NODES) {
                continue;
            }
            int d = 1;
            if (cand[i].parent != 0) {
                int p = index_of_id(cand[i].parent);
                if (p < 0) {
                    continue;
                }
                d = node_depth[p] + 1;
                if (d > MAX_DEPTH) {
                    continue;
                }
            }
            cand_state[i] = 1;
            cand_depth[i] = d;
            node_depth[node_n] = d;
            nodes[node_n++] = cand[i];
            progress = 1;
        }
    }
    for (int i = 0; i < cand_n; i++) {
        if (cand_state[i] == 0) {
            if (node_n >= MAX_NODES) {
                overflow_n++;
            } else {
                skipped_n++;
            }
            preserve_line(cand_line[i], cand_len[i]);
        }
    }
    if (truncated) {
        /* 読み切れなかった分がある。保存すると消える
         * ため、保存を止めて正直に出す。 */
        preserve_full = 1;
    }
    build_vis();
    sel = vis_n > 0 ? vis[0] : -1;
    char log[64];
    copy_str(log, sizeof(log), "mindmap: loaded ");
    append_num(log, sizeof(log), (uint32_t)node_n);
    append_str(log, sizeof(log), " nodes");
    gui_log(log);
    if (skipped_n > 0 || overflow_n > 0 || preserve_full) {
        set_status("Some lines could not be loaded; they "
                   "are kept as-is on save",
                   "読めない行があります。保存時もそのまま"
                   "保持します");
    }
}

static int save_nodes(void) {
    if (preserve_full) {
        set_status("mindmap.txt is too large to rewrite "
                   "safely; not saved",
                   "mindmap.txt が大きすぎて安全に書き直せ"
                   "ません。保存していません");
        gui_log("mindmap: save refused (file too large)");
        return -1;
    }
    static char buf[SAVE_CAP];
    size_t p = 0;
    const char *head = "# prism mindmap v1\n";
    while (*head != '\0') {
        buf[p++] = *head++;
    }
    for (int i = 0; i < node_n; i++) {
        char line[NAME_CAP + 24];
        line[0] = '\0';
        append_num(line, sizeof(line), nodes[i].id);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), nodes[i].parent);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), nodes[i].collapsed);
        append_str(line, sizeof(line), "|");
        append_str(line, sizeof(line), nodes[i].name);
        append_str(line, sizeof(line), "\n");
        size_t ll = g_strlen(line);
        g_memcpy(buf + p, line, ll);
        p += ll;
    }
    if (preserve_len > 0) {
        g_memcpy(buf + p, preserve, preserve_len);
        p += preserve_len;
    }
    if (gui_file_write("mindmap.txt", buf, p) != 0) {
        set_status("Save failed", "保存に失敗しました");
        gui_log("mindmap: save failed");
        return -1;
    }
    char log[64];
    copy_str(log, sizeof(log), "mindmap: saved ");
    append_num(log, sizeof(log), (uint32_t)node_n);
    append_str(log, sizeof(log), " nodes");
    gui_log(log);
    return 0;
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

/* 名前欄へ文字列を足す。UTF-8 の途中では切らない。
 * 入り切らなければ 0 を返す。 */
static int name_append(const char *s) {
    size_t cur = g_strlen(edit_name);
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
        if (cur + step >= NAME_CAP) {
            all = 0;
            break;
        }
        for (size_t k = 0; k < step && s[i + k] != '\0'; k++) {
            edit_name[cur++] = s[i + k];
        }
        i += step;
    }
    edit_name[cur] = '\0';
    if (!all) {
        set_status("Name is at the 63-byte limit",
                   "名前が上限 (63 バイト) に達しています");
    }
    return all;
}

static void name_backspace(void) {
    size_t n = g_strlen(edit_name);
    if (n == 0) {
        return;
    }
    n--;
    while (n > 0 &&
           ((unsigned char)edit_name[n] & 0xC0) == 0x80) {
        n--;
    }
    edit_name[n] = '\0';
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
        (void)name_append(ime.commit);
    }
    return ime.consumed != 0;
}

/* ---- 操作 ---- */

static int check_addable(void) {
    if (node_n >= MAX_NODES) {
        set_status("Node limit reached (128); delete "
                   "some first",
                   "ノード上限 (128 件) です。先に削除して"
                   "ください");
        gui_log("mindmap: add refused (limit)");
        return 0;
    }
    return 1;
}

static void begin_edit(int kind, int idx, const char *initial,
                       const char *en, const char *ja) {
    editing = 1;
    edit_kind = kind;
    edit_idx = idx;
    copy_str(edit_name, sizeof(edit_name), initial);
    confirm_delete = 0;
    set_status(en, ja);
}

static void start_add_child(void) {
    if (!check_addable()) {
        return;
    }
    if (sel < 0) {
        begin_edit(3, -1, "",
                   "Type the first node, Enter = save, "
                   "Ctrl+G = cancel",
                   "最初のノードを入力、Enter = 保存、"
                   "Ctrl+G = 取消");
        return;
    }
    if (depth_of(sel) >= MAX_DEPTH) {
        set_status("Depth limit reached (12 levels)",
                   "深さの上限 (12 段) です");
        gui_log("mindmap: add refused (depth)");
        return;
    }
    begin_edit(1, sel, "",
               "Type a child name, Enter = save, "
               "Ctrl+G = cancel",
               "子の名前を入力、Enter = 保存、"
               "Ctrl+G = 取消");
}

static void start_add_sibling(void) {
    if (!check_addable()) {
        return;
    }
    if (sel < 0) {
        begin_edit(3, -1, "",
                   "Type the first node, Enter = save, "
                   "Ctrl+G = cancel",
                   "最初のノードを入力、Enter = 保存、"
                   "Ctrl+G = 取消");
        return;
    }
    begin_edit(2, sel, "",
               "Type a sibling name, Enter = save, "
               "Ctrl+G = cancel",
               "兄弟の名前を入力、Enter = 保存、"
               "Ctrl+G = 取消");
}

static void start_edit(void) {
    if (sel < 0 || sel >= node_n) {
        return;
    }
    begin_edit(0, sel, nodes[sel].name,
               "Edit the name, Enter = save, "
               "Ctrl+G = cancel",
               "名前を編集、Enter = 保存、Ctrl+G = 取消");
}

static void commit_edit(void) {
    if (edit_name[0] == '\0') {
        set_status("Name is empty", "名前が空です");
        return;
    }
    int is_new = edit_kind != 0;
    if (is_new && !check_addable()) {
        editing = 0;
        return;
    }
    if (edit_kind == 0) {
        copy_str(nodes[edit_idx].name, NAME_CAP, edit_name);
        sel = edit_idx;
    } else {
        mm_node nd;
        nd.id = next_id();
        nd.collapsed = 0;
        copy_str(nd.name, NAME_CAP, edit_name);
        if (edit_kind == 1) {
            nd.parent = nodes[edit_idx].id;
            /* 折りたたまれていたら開いて見せる。 */
            nodes[edit_idx].collapsed = 0;
            nodes[node_n] = nd;
            sel = node_n;
            node_n++;
        } else if (edit_kind == 2) {
            nd.parent = nodes[edit_idx].parent;
            /* 基準ノードの直後へ挿入し、次の兄弟にする。
             * 親参照は ID なので並び替えで壊れない。 */
            for (int i = node_n; i > edit_idx + 1; i--) {
                nodes[i] = nodes[i - 1];
            }
            nodes[edit_idx + 1] = nd;
            node_n++;
            sel = edit_idx + 1;
        } else {
            nd.parent = 0;
            nodes[node_n] = nd;
            sel = node_n;
            node_n++;
        }
    }
    editing = 0;
    build_vis();
    if (save_nodes() == 0) {
        set_status(is_new ? "Node added" : "Node updated",
                   is_new ? "ノードを追加しました"
                          : "ノードを更新しました");
    }
    char log[NAME_CAP + 24];
    copy_str(log, sizeof(log),
             is_new ? "mindmap: added " : "mindmap: edited ");
    append_str(log, sizeof(log), nodes[sel].name);
    gui_log(log);
}

static void cancel_edit(void) {
    editing = 0;
    set_status("Edit cancelled", "編集を取り消しました");
    gui_log("mindmap: edit cancelled");
}

static void toggle_fold(void) {
    if (sel < 0 || sel >= node_n) {
        return;
    }
    if (child_count(sel) == 0) {
        set_status("This node has no children",
                   "このノードに子はありません");
        return;
    }
    nodes[sel].collapsed = nodes[sel].collapsed ? 0 : 1;
    build_vis();
    (void)save_nodes();
    char log[NAME_CAP + 32];
    copy_str(log, sizeof(log),
             nodes[sel].collapsed ? "mindmap: folded "
                                  : "mindmap: unfolded ");
    append_str(log, sizeof(log), nodes[sel].name);
    gui_log(log);
    set_status(nodes[sel].collapsed ? "Folded" : "Unfolded",
               nodes[sel].collapsed ? "折りたたみました"
                                    : "展開しました");
}

static void delete_selected(void) {
    if (sel < 0 || sel >= node_n) {
        return;
    }
    int desc = descendant_count(sel);
    if (!confirm_delete) {
        confirm_delete = 1;
        if (desc > 0) {
            char en[96];
            char ja[96];
            copy_str(en, sizeof(en), "Press d again to "
                                     "delete this node and ");
            append_num(en, sizeof(en), (uint32_t)desc);
            append_str(en, sizeof(en), " below it");
            copy_str(ja, sizeof(ja),
                     "もう一度 d でこのノードと子孫 ");
            append_num(ja, sizeof(ja), (uint32_t)desc);
            append_str(ja, sizeof(ja), " 件を削除します");
            copy_str(status, sizeof(status), L(en, ja));
        } else {
            set_status("Press d again to delete this node",
                       "もう一度 d でこのノードを削除します");
        }
        return;
    }
    confirm_delete = 0;
    char log[NAME_CAP + 48];
    copy_str(log, sizeof(log), "mindmap: deleted ");
    append_str(log, sizeof(log), nodes[sel].name);
    append_str(log, sizeof(log), " (");
    append_num(log, sizeof(log), (uint32_t)(desc + 1));
    append_str(log, sizeof(log), " nodes)");
    uint32_t parent_id = nodes[sel].parent;
    /* 子孫もろとも消す。消す集合を先に印付ける。 */
    static uint8_t drop[MAX_NODES];
    for (int i = 0; i < node_n; i++) {
        drop[i] = 0;
    }
    drop[sel] = 1;
    int changed = 1;
    while (changed) {
        changed = 0;
        for (int i = 0; i < node_n; i++) {
            if (drop[i] || nodes[i].parent == 0) {
                continue;
            }
            int p = index_of_id(nodes[i].parent);
            if (p >= 0 && drop[p]) {
                drop[i] = 1;
                changed = 1;
            }
        }
    }
    int w = 0;
    for (int i = 0; i < node_n; i++) {
        if (!drop[i]) {
            nodes[w++] = nodes[i];
        }
    }
    node_n = w;
    build_vis();
    sel = parent_id != 0 ? index_of_id(parent_id) : -1;
    if (sel < 0) {
        sel = vis_n > 0 ? vis[0] : -1;
    }
    if (save_nodes() == 0) {
        set_status("Node deleted", "ノードを削除しました");
    }
    gui_log(log);
}

/* 上下: 表示順 (深さ優先) で前後へ。 */
static void move_vis(int delta) {
    if (vis_n == 0) {
        return;
    }
    int pos = vis_pos_of(sel);
    if (pos < 0) {
        pos = 0;
    } else {
        pos += delta;
    }
    if (pos < 0) {
        pos = 0;
    }
    if (pos >= vis_n) {
        pos = vis_n - 1;
    }
    if (vis[pos] != sel) {
        sel = vis[pos];
        log_sel();
    }
}

static void move_parent(void) {
    if (sel < 0 || nodes[sel].parent == 0) {
        return;
    }
    int p = index_of_id(nodes[sel].parent);
    if (p >= 0) {
        sel = p;
        log_sel();
    }
}

static void move_child(void) {
    if (sel < 0) {
        return;
    }
    if (nodes[sel].collapsed && child_count(sel) > 0) {
        toggle_fold();
        return;
    }
    int c = first_child(sel);
    if (c >= 0) {
        sel = c;
        log_sel();
    }
}

/* ---- 配置 ---- */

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
        char tmp[NAME_CAP + 4];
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

/* 折りたたみ印の文字列 ("+3" / "-")。子が無ければ空。 */
static void badge_text(int idx, char *dst, size_t cap) {
    dst[0] = '\0';
    if (child_count(idx) == 0) {
        return;
    }
    if (nodes[idx].collapsed) {
        append_str(dst, cap, "+");
        append_num(dst, cap,
                   (uint32_t)descendant_count(idx));
    } else {
        append_str(dst, cap, "-");
    }
}

static int row_h_px;
static int next_row;
static int node_cy[MAX_NODES]; /* ツリー座標での中心 y */

/* 葉へ行を割り当て、親は子の中央へ。戻り値は中心 y。 */
static int layout_rec(int idx, int depth) {
    node_depth[idx] = depth;
    int kids = 0;
    int first_cy = 0;
    int last_cy = 0;
    if (!nodes[idx].collapsed) {
        for (int i = 0; i < node_n; i++) {
            if (nodes[i].parent == nodes[idx].id) {
                int cy = layout_rec(i, depth + 1);
                if (kids == 0) {
                    first_cy = cy;
                }
                last_cy = cy;
                kids++;
            }
        }
    }
    int cy;
    if (kids == 0) {
        cy = next_row * row_h_px + row_h_px / 2;
        next_row++;
    } else {
        cy = (first_cy + last_cy) / 2;
    }
    node_cy[idx] = cy;
    return cy;
}

/* 箱の寸法と列位置を決め、原点 (パン) を選択が見える
 * よう調整する。view は表示域 (内容相対)。 */
static void compute_layout(int view_x, int view_w) {
    int ch = (int)g_theme.cell_h;
    box_h = ch + 8;
    row_h_px = box_h + 8;
    build_vis();
    next_row = 0;
    for (int i = 0; i < node_n; i++) {
        if (nodes[i].parent == 0) {
            (void)layout_rec(i, 1);
        }
    }
    /* 列幅: その深さで一番広い箱に合わせる。 */
    int col_w[MAX_DEPTH + 1];
    int col_x[MAX_DEPTH + 1];
    for (int d = 0; d <= MAX_DEPTH; d++) {
        col_w[d] = 0;
        col_x[d] = 0;
    }
    for (int v = 0; v < vis_n; v++) {
        int idx = vis[v];
        char nm[NAME_CAP + 4];
        fit_text(nm, sizeof(nm), nodes[idx].name,
                 BOX_MAX_W - 24);
        int tw = (int)gui_text_aa_w(nm, g_theme.aa_body_px);
        char badge[16];
        badge_text(idx, badge, sizeof(badge));
        int bw = badge[0] != '\0'
                     ? (int)gui_text_aa_w(
                           badge, g_theme.aa_body_px) + 10
                     : 0;
        int w = tw + 20 + bw;
        if (w > BOX_MAX_W) {
            w = BOX_MAX_W;
        }
        box_w[idx] = w;
        int d = node_depth[idx];
        if (d >= 1 && d <= MAX_DEPTH && w > col_w[d]) {
            col_w[d] = w;
        }
    }
    int tree_w = 0;
    for (int d = 1; d <= MAX_DEPTH; d++) {
        if (col_w[d] == 0) {
            col_x[d] = tree_w;
            continue;
        }
        col_x[d] = tree_w;
        tree_w += col_w[d] + COL_GAP;
    }
    if (tree_w > 0) {
        tree_w -= COL_GAP;
    }
    int tree_h = next_row * row_h_px;
    int view_h = tree_bottom - tree_top;
    if (!origin_init) {
        origin_init = 1;
        origin_x = view_x;
        origin_y = tree_top;
    }
    /* 横パン: 収まれば中央、収まらなければ選択優先。 */
    if (tree_w <= view_w) {
        origin_x = view_x + (view_w - tree_w) / 2;
    } else {
        int lo = view_x + view_w - tree_w;
        if (origin_x > view_x) {
            origin_x = view_x;
        }
        if (origin_x < lo) {
            origin_x = lo;
        }
    }
    if (tree_h <= view_h) {
        origin_y = tree_top + (view_h - tree_h) / 2;
    } else {
        int lo = tree_bottom - tree_h;
        if (origin_y > tree_top) {
            origin_y = tree_top;
        }
        if (origin_y < lo) {
            origin_y = lo;
        }
    }
    for (int v = 0; v < vis_n; v++) {
        int idx = vis[v];
        int d = node_depth[idx];
        box_x[idx] = origin_x + col_x[d];
        box_y[idx] = origin_y + node_cy[idx] - box_h / 2;
    }
    /* 選択が見えるよう原点を寄せる (範囲内に収める)。 */
    if (sel >= 0 && vis_pos_of(sel) >= 0) {
        int dx = 0;
        int dy = 0;
        if (box_x[sel] < view_x + 4) {
            dx = view_x + 4 - box_x[sel];
        } else if (box_x[sel] + box_w[sel] >
                   view_x + view_w - 4) {
            dx = view_x + view_w - 4 -
                 (box_x[sel] + box_w[sel]);
        }
        if (box_y[sel] < tree_top + 2) {
            dy = tree_top + 2 - box_y[sel];
        } else if (box_y[sel] + box_h > tree_bottom - 2) {
            dy = tree_bottom - 2 - (box_y[sel] + box_h);
        }
        if (dx != 0 || dy != 0) {
            origin_x += dx;
            origin_y += dy;
            for (int v = 0; v < vis_n; v++) {
                box_x[vis[v]] += dx;
                box_y[vis[v]] += dy;
            }
        }
    }
}

/* ---- 描画 ---- */

static const uint32_t DEPTH_COLORS[6] = {
    0x3E7BFAu, 0x46A758u, 0xF76B15u,
    0x8E4EC6u, 0x12A594u, 0xE5484Du,
};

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
    uint32_t acc = g_theme.accent;
    uint32_t fg = g_theme.text;
    btn_y = y;
    btn_h = ch + 4;
    const char *cb = L("+ Child (Tab)", "+ 子 (Tab)");
    const char *sb = L("+ Sibling (n)", "+ 兄弟 (n)");
    const char *fb = L("Fold (Space)", "折りたたみ (Space)");
    uint32_t cw = gui_text_aa_w(cb, g_theme.aa_body_px) + 18;
    uint32_t sw = gui_text_aa_w(sb, g_theme.aa_body_px) + 18;
    uint32_t fw = gui_text_aa_w(fb, g_theme.aa_body_px) + 18;
    int x = w - 8;
    x -= (int)cw;
    child_btn_x = x;
    child_btn_w = (int)cw;
    gui_fill_round((uint32_t)x, (uint32_t)y, cw,
                   (uint32_t)btn_h, 6, acc);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2), cb,
                   0xFFFFFF, (int32_t)acc);
    x -= 6 + (int)sw;
    sib_btn_x = x;
    sib_btn_w = (int)sw;
    gui_fill_round((uint32_t)x, (uint32_t)y, sw,
                   (uint32_t)btn_h, 6, g_theme.card);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2), sb,
                   fg, (int32_t)g_theme.card);
    x -= 6 + (int)fw;
    fold_btn_x = x;
    fold_btn_w = (int)fw;
    gui_fill_round((uint32_t)x, (uint32_t)y, fw,
                   (uint32_t)btn_h, 6, g_theme.card);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2), fb,
                   fg, (int32_t)g_theme.card);
}

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    load_nodes();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = (int)g_theme.cell_h;
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    if (sel >= node_n) {
        sel = node_n - 1;
    }
    gui_clear(bg);

    int y = 8;
    gui_text_small(8, (uint32_t)y,
                   L("Mind Map", "マインドマップ"), acc,
                   (int32_t)bg);
    draw_buttons(w, y, ch);
    y += ch + 8;

    /* 件数 (全体 / 根 / 折りたたみで隠れている分)。 */
    {
        build_vis();
        int roots = 0;
        for (int i = 0; i < node_n; i++) {
            if (nodes[i].parent == 0) {
                roots++;
            }
        }
        char line[224];
        line[0] = '\0';
        append_str(line, sizeof(line), L("Nodes ", "全 "));
        append_num(line, sizeof(line), (uint32_t)node_n);
        append_str(line, sizeof(line), L(" / roots ", " 件 / 根 "));
        append_num(line, sizeof(line), (uint32_t)roots);
        append_str(line, sizeof(line), L(" / hidden ", " / 隠れ "));
        append_num(line, sizeof(line),
                   (uint32_t)(node_n - vis_n));
        if (skipped_n > 0 || overflow_n > 0) {
            append_str(line, sizeof(line),
                       L(" / kept lines ", " / 保持行 "));
            append_num(line, sizeof(line),
                       (uint32_t)(skipped_n + overflow_n));
        }
        gui_text_small(8, (uint32_t)y, line, dim, (int32_t)bg);
    }
    y += ch + 4;

    int bottom_h = editing ? (ch * 2 + 16) : (ch * 3 + 8);
    tree_top = y;
    tree_bottom = h - bottom_h - 8;
    if (tree_bottom < tree_top + ch) {
        tree_bottom = tree_top + ch;
    }
    compute_layout(8, w - 16);

    if (node_n == 0) {
        gui_text_small(12, (uint32_t)(tree_top + ch),
                       L("No nodes yet. Press n to add the "
                         "first node.",
                         "ノードはありません。n で最初の"
                         "ノードを追加します"),
                       dim, (int32_t)bg);
    }

    /* 接続線 (肘型): 親の右端から中点で曲がって子の左端へ。 */
    for (int v = 0; v < vis_n; v++) {
        int idx = vis[v];
        if (nodes[idx].parent == 0) {
            continue;
        }
        int p = index_of_id(nodes[idx].parent);
        if (p < 0) {
            continue;
        }
        int x0 = box_x[p] + box_w[p];
        int y0 = box_y[p] + box_h / 2;
        int x1 = box_x[idx];
        int y1 = box_y[idx] + box_h / 2;
        int xm = (x0 + x1) / 2;
        uint32_t col =
            DEPTH_COLORS[(node_depth[idx] - 1) % 6];
        gui_line(x0, y0, xm, y0, col);
        gui_line(xm, y0, xm, y1, col);
        gui_line(xm, y1, x1, y1, col);
    }

    /* ノードの箱。 */
    for (int v = 0; v < vis_n; v++) {
        int idx = vis[v];
        int x = box_x[idx];
        int by2 = box_y[idx];
        int bw = box_w[idx];
        int is_root = nodes[idx].parent == 0;
        int is_sel = idx == sel;
        uint32_t col =
            DEPTH_COLORS[(node_depth[idx] - 1) % 6];
        uint32_t fill = is_root ? acc
                        : is_sel ? g_theme.hover
                                 : g_theme.card;
        if (x + bw < 0 || x > w || by2 + box_h < tree_top ||
            by2 > tree_bottom) {
            badge_x[idx] = -1;
            continue;
        }
        gui_fill_round((uint32_t)x, (uint32_t)by2,
                       (uint32_t)bw, (uint32_t)box_h, 7, fill);
        gui_stroke_round((uint32_t)x, (uint32_t)by2,
                         (uint32_t)bw, (uint32_t)box_h, 7,
                         is_sel ? fg : col);
        if (is_sel) {
            gui_stroke_round((uint32_t)(x + 1),
                             (uint32_t)(by2 + 1),
                             (uint32_t)(bw - 2),
                             (uint32_t)(box_h - 2), 6, fg);
        }
        if (!is_root) {
            gui_fill((uint32_t)(x + 3), (uint32_t)(by2 + 4), 3,
                     (uint32_t)(box_h - 8), col);
        }
        char badge[16];
        badge_text(idx, badge, sizeof(badge));
        int badge_w = badge[0] != '\0'
                          ? (int)gui_text_aa_w(
                                badge, g_theme.aa_body_px) + 10
                          : 0;
        char nm[NAME_CAP + 4];
        fit_text(nm, sizeof(nm), nodes[idx].name,
                 bw - 20 - badge_w);
        gui_text_small((uint32_t)(x + 10),
                       (uint32_t)(by2 + 4), nm,
                       is_root ? 0xFFFFFFu : fg,
                       (int32_t)fill);
        badge_x[idx] = -1;
        if (badge[0] != '\0') {
            int bx = x + bw - badge_w - 2;
            badge_x[idx] = bx;
            gui_fill_round((uint32_t)bx,
                           (uint32_t)(by2 + 3),
                           (uint32_t)badge_w,
                           (uint32_t)(box_h - 6), 6,
                           nodes[idx].collapsed ? col
                                                : g_theme.title_bg);
            gui_text_small(
                (uint32_t)(bx + 5), (uint32_t)(by2 + 4),
                badge,
                nodes[idx].collapsed ? 0xFFFFFFu : dim,
                (int32_t)(nodes[idx].collapsed
                              ? col
                              : g_theme.title_bg));
        }
    }

    int by = h - bottom_h;
    if (editing) {
        gui_fill(8, (uint32_t)by, (uint32_t)(w - 16),
                 (uint32_t)(bottom_h - 4), g_theme.title_bg);
        char line[NAME_CAP + 64];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   edit_kind == 1 ? L("Child: ", "子: ")
                   : edit_kind == 2
                       ? L("Sibling: ", "兄弟: ")
                   : edit_kind == 3 ? L("Root: ", "根: ")
                                    : L("Name: ", "名前: "));
        append_str(line, sizeof(line), edit_name);
        append_str(line, sizeof(line), "_");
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
            L("Tab child, n sibling, Enter edit, d delete, "
              "Space fold, arrows move, F9 IME",
              "Tab 子、n 兄弟、Enter 編集、d 削除、"
              "Space 折りたたみ、矢印 移動、F9 日本語入力"),
            dim, (int32_t)bg);
        gui_text_small(8, (uint32_t)(by + ch),
                       status[0] != '\0' ? status : "",
                       acc, (int32_t)bg);
        char line[256];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Limit: 128 nodes, name 63 bytes, "
                     "12 levels. Saved to mindmap.txt. ",
                     "上限: 128 件、名前 63 バイト、"
                     "12 段。mindmap.txt に保存します。"));
        if (sel >= 0 && sel < node_n) {
            append_str(line, sizeof(line), nodes[sel].name);
            append_str(line, sizeof(line), L(" (level ",
                                             " ("));
            append_num(line, sizeof(line),
                       (uint32_t)depth_of(sel));
            append_str(line, sizeof(line), L(", children ",
                                             " 段目、子 "));
            append_num(line, sizeof(line),
                       (uint32_t)child_count(sel));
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
        name_backspace();
        return;
    }
    if (c >= 32 && c <= 126 && c != '|') {
        char s[2] = {(char)c, '\0'};
        (void)name_append(s);
    }
}

static void on_key(int c) {
    load_nodes();
    build_vis();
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
    switch (c) {
    case '\t':
        start_add_child();
        break;
    case 'n':
    case 'N':
        start_add_sibling();
        break;
    case '\n':
    case '\r':
    case 'e':
    case 'E':
        start_edit();
        break;
    case 'd':
    case 'D':
        delete_selected();
        break;
    case ' ':
    case 'z':
    case 'Z':
        toggle_fold();
        break;
    case KEY_UP:
        move_vis(-1);
        break;
    case KEY_DOWN:
        move_vis(1);
        break;
    case KEY_LEFT:
        move_parent();
        break;
    case KEY_RIGHT:
        move_child();
        break;
    case KEY_PGUP:
        move_vis(-10);
        break;
    case KEY_PGDN:
        move_vis(10);
        break;
    default:
        break;
    }
}

static void on_click(int x, int y) {
    load_nodes();
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && editing) {
                (void)name_append(ime.commit);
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
        if (x >= child_btn_x && x < child_btn_x + child_btn_w) {
            start_add_child();
        } else if (x >= sib_btn_x &&
                   x < sib_btn_x + sib_btn_w) {
            start_add_sibling();
        } else if (x >= fold_btn_x &&
                   x < fold_btn_x + fold_btn_w) {
            toggle_fold();
        }
        return;
    }
    build_vis();
    for (int v = 0; v < vis_n; v++) {
        int idx = vis[v];
        if (x >= box_x[idx] && x < box_x[idx] + box_w[idx] &&
            y >= box_y[idx] && y < box_y[idx] + box_h) {
            confirm_delete = 0;
            if (badge_x[idx] >= 0 && x >= badge_x[idx]) {
                sel = idx;
                toggle_fold();
            } else if (idx == sel) {
                start_edit();
            } else {
                sel = idx;
                log_sel();
            }
            return;
        }
    }
}

void app_main(void) {
    gui_log("mindmap: isolated app started");
    load_nodes();
    ime_query();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("mindmap: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("mindmap: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
