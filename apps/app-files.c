/* PrismOS — ファイル管理 (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_files / FILES のキー・
 * マウス処理) と同じ表示と操作を、自分のアドレス空間で
 * 動くゲストとして実装し直したもの。一覧・並べ替え・
 * 選択・描画はゲスト側、副作用のあるファイル操作の実行
 * と表示用の中身の変換 (PDF のテキスト抽出と旧文字
 * コードから UTF-8 への変換) と互換アプリの実行判定は
 * シェル側に残す委譲型 (GUI_FILES = 42)。名前を取る
 * 操作はシェル側で保護ファイル検査を通るため、保護
 * ファイルはゲスト経由で読み書き・削除できない。
 * ファイルはターンごとに読み直し、開いたまま保持
 * しない。
 *
 * ドラッグ&ドロップは行判定をゲスト、チップ描画と
 * 落下の実行 (フォルダ移動・ゴミ箱・Dock のアプリで
 * 開く) をシェル側に分けて委譲する (DRAG_BEGIN /
 * DRAG_DROP)。右クリックのファイル用メニューは
 * シェル側の内蔵状態に結び付くため分離版では
 * 使えない。保護ファイルは一覧に名前・
 * 大きさ・日付まで表示される (内蔵版と同じ) が、表示
 * も操作もできない。表示用読み取りは 32KB まで。
 */
#include "guilib.h"

#define rgb(v) ((uint32_t)(v))

/* 内蔵版の寸法 (kernel/desktop.c と同じ値)。 */
#define X0 8 /* text_x() の内容相対 */
#define Y0 8 /* text_y() の内容相対 */
#define MAX_ENT 320
/* 行数の上限。VFS 上限 (320 件) に合わせ、エントリ
 * 上限 + フォルダ行 + ".." が収まる大きさにする。
 * 組み込みファイルが 180 件を超え、192 件上限では
 * 後から作ったファイルが一覧から消えたため広げた。 */
#define MAX_ROWS 352
#define VIEW_CAP 32768

/* ファイル種別 (アイコン用、内蔵版と同じ)。 */
enum {
    FK_DIR, FK_TEXT, FK_IMAGE, FK_AUDIO, FK_VIDEO,
    FK_APP, FK_ARCHIVE, FK_PDF, FK_CODE, FK_OTHER
};

static int s_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static int s_cmp(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
}

static void s_cpy(char *dst, const char *src, size_t cap) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static const char *base_of(const char *name) {
    const char *base = name;
    for (const char *p = name; *p != '\0'; p++) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    return base;
}

/* ---- 状態 (内蔵版の files_* に対応) ---- */
static char cur_dir[32];
static int selected;
static int top_row;
static int sort_mode; /* 0 = 名前、1 = 日付、2 = サイズ */
static int grid;      /* 0 = 一覧、1 = グリッド */
static int viewing;
static char view_name[64];
static char view_buf[VIEW_CAP];
static uint32_t view_len;
static uint64_t view_total;
static int prompt; /* 0=なし, 1=改名, 2=新規, 3=フォルダ, 4=コピー */
static char prompt_buf[28];
static int prompt_len;
static int confirm; /* 0=なし, 1=ゴミ箱を空に, 2=完全削除 */
static char confirm_name[64];
static int last_click_row = -1;
static uint64_t last_click_tick;
/* ドラッグ&ドロップ: 押下行を覚え、8px 超の移動で
 * シェルへ開始を委譲し、離した位置の行判定から
 * 落下を委譲する。 */
static int drag_pending;
static int drag_active;
static int drag_start_x;
static int drag_start_y;
static char drag_name[64];
static int32_t tz_off; /* 分 (GET_STATE で取得) */

/* 一覧 (VFS の並び順のメタデータ)。 */
static char ent_name[MAX_ENT][64];
static uint64_t ent_size[MAX_ENT];
static uint32_t ent_mtime[MAX_ENT];
static int ent_count;

/* 行: >=0 は ent の添字、-1 は ".."、-2-j はサブフォルダ。 */
static int rows_[MAX_ROWS];
static char dirnames[32][28];
static int row_count;

static char places[10][28];
static int places_count;

static int tool_x[8];
static int tool_w[8];
static int tool_n;

static int cell_w(void) { return (int)g_theme.cell_w; }
static int cell_h(void) { return (int)g_theme.cell_h; }
static int rows_text(void) {
    int sh = (int)g_theme.surf_h;
    if (sh < 16) {
        return 0;
    }
    return (sh - 16) / cell_h();
}
static int files_x(void) { return X0 + 15 * cell_w(); }
static int row_h(void) { return cell_h() + 8; }

static int in_trash(void) { return s_eq(cur_dir, "trash"); }

/* dir の下のパスを組み立てる (内蔵版 files_join_path)。 */
static void join_path(char *out, size_t cap, const char *name) {
    size_t p = 0;
    size_t q = 0;
    while (cur_dir[q] != '\0' && p + 1 < cap) {
        out[p++] = cur_dir[q++];
    }
    if (p > 0 && p + 1 < cap) {
        out[p++] = '/';
    }
    q = 0;
    while (name[q] != '\0' && p + 1 < cap) {
        out[p++] = name[q++];
    }
    out[p] = '\0';
}

/* ---- シェルへの問い合わせ ---- */

static void fetch_state(gui_files_io *io) {
    g_memset(io, 0, sizeof(*io));
    io->op = GUI_FILES_GET_STATE;
    if (gui_files(io) == 0) {
        tz_off = io->tz_offset;
    }
}

/* 一覧を取り直す (ターンごとに読み直す)。 */
static void refresh_entries(void) {
    gui_files_io io;
    fetch_state(&io);
    int count = (int)io.count;
    if (count > MAX_ENT) {
        count = MAX_ENT;
    }
    ent_count = 0;
    for (int i = 0; i < count; i++) {
        gui_files_io e;
        g_memset(&e, 0, sizeof(e));
        e.op = GUI_FILES_GET_ENTRY;
        e.index = (uint32_t)i;
        if (gui_files(&e) != 0 || e.result != 0) {
            continue;
        }
        s_cpy(ent_name[ent_count], e.name,
              sizeof(ent_name[ent_count]));
        ent_size[ent_count] = e.size;
        ent_mtime[ent_count] = e.mtime;
        ent_count++;
    }
}

static int do_op(uint32_t op, const char *name, const char *name2) {
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = op;
    if (name != NULL) {
        s_cpy(io.name, name, sizeof(io.name));
    }
    if (name2 != NULL) {
        s_cpy(io.name2, name2, sizeof(io.name2));
    }
    if (gui_files(&io) != 0) {
        return -1;
    }
    return (int)io.result;
}

/* ---- 行の組み立て (内蔵版 files_build_rows と同じ) ---- */

static int row_before(int x, int y) {
    if (sort_mode == 1) {
        if (ent_mtime[x] != ent_mtime[y]) {
            return ent_mtime[x] > ent_mtime[y];
        }
    } else if (sort_mode == 2) {
        if (ent_size[x] != ent_size[y]) {
            return ent_size[x] > ent_size[y];
        }
    }
    return s_cmp(ent_name[x], ent_name[y]) < 0;
}

static void build_rows(void) {
    row_count = 0;
    int ndirs = 0;
    if (cur_dir[0] != '\0') {
        rows_[row_count++] = -1;
    }
    size_t pl = g_strlen(cur_dir);
    for (int i = 0; i < ent_count; i++) {
        const char *n = ent_name[i];
        size_t k = 0;
        if (pl > 0) {
            while (k < pl && n[k] == cur_dir[k]) {
                k++;
            }
            if (k != pl || n[pl] != '/') {
                continue;
            }
        }
        const char *rest = n + (pl > 0 ? pl + 1 : 0);
        if (rest[0] == '\0') {
            continue;
        }
        const char *slash = rest;
        while (*slash != '\0' && *slash != '/') {
            slash++;
        }
        if (*slash == '/') {
            size_t dl = (size_t)(slash - rest);
            if (dl >= 28) {
                continue;
            }
            char dn[28];
            for (size_t j = 0; j < dl; j++) {
                dn[j] = rest[j];
            }
            dn[dl] = '\0';
            int seen = 0;
            for (int j = 0; j < ndirs; j++) {
                if (s_eq(dirnames[j], dn)) {
                    seen = 1;
                }
            }
            if (!seen && ndirs < 32 && row_count < MAX_ROWS) {
                s_cpy(dirnames[ndirs], dn, sizeof(dirnames[ndirs]));
                rows_[row_count++] = -2 - ndirs;
                ndirs++;
            }
            continue;
        }
        if (s_eq(rest, ".dir")) {
            continue;
        }
        if (row_count < MAX_ROWS) {
            rows_[row_count++] = i;
        }
    }
    /* ファイル行 (>=0) だけを並び替える。 */
    {
        int pos[MAX_ROWS];
        int vals[MAX_ROWS];
        int nf = 0;
        for (int a = 0; a < row_count; a++) {
            if (rows_[a] >= 0) {
                pos[nf] = a;
                vals[nf] = rows_[a];
                nf++;
            }
        }
        for (int a = 1; a < nf; a++) {
            int v = vals[a];
            int b = a - 1;
            while (b >= 0 && row_before(v, vals[b])) {
                vals[b + 1] = vals[b];
                b--;
            }
            vals[b + 1] = v;
        }
        for (int a = 0; a < nf; a++) {
            rows_[pos[a]] = vals[a];
        }
    }
    if (selected >= row_count) {
        selected = row_count > 0 ? row_count - 1 : 0;
    }
    if (selected < 0) {
        selected = 0;
    }
}

/* 場所サイドバー (内蔵版 files_places_build と同じ)。 */
static void places_build(void) {
    places_count = 0;
    s_cpy(places[0], L("Home", "ホーム"), sizeof(places[0]));
    places_count = 1;
    s_cpy(places[1], "trash", sizeof(places[1]));
    places_count = 2;
    for (int i = 0; i < ent_count && places_count < 10; i++) {
        const char *n = ent_name[i];
        const char *slash = NULL;
        for (const char *q = n; *q != '\0'; q++) {
            if (*q == '/') {
                slash = q;
                break;
            }
        }
        if (slash == NULL || slash == n) {
            continue;
        }
        size_t dl = (size_t)(slash - n);
        int dup = 0;
        for (int j = 1; j < places_count; j++) {
            if (g_strlen(places[j]) == dl) {
                size_t k2 = 0;
                while (k2 < dl && places[j][k2] == n[k2]) {
                    k2++;
                }
                if (k2 == dl) {
                    dup = 1;
                }
            }
        }
        if (dup || dl + 1 >= sizeof(places[0])) {
            continue;
        }
        char *dst = places[places_count];
        for (size_t k = 0; k < dl; k++) {
            dst[k] = n[k];
        }
        dst[dl] = '\0';
        places_count++;
    }
}

static void goto_place(int idx) {
    if (idx == 0) {
        cur_dir[0] = '\0';
    } else if (idx >= 1 && idx < places_count) {
        s_cpy(cur_dir, places[idx], sizeof(cur_dir));
    } else {
        return;
    }
    selected = 0;
    viewing = 0;
    char log[48];
    log[0] = '\0';
    g_strcat(log, "files: cd ");
    g_strcat(log, cur_dir[0] != '\0' ? cur_dir : "/");
    gui_log(log);
    build_rows();
}

static int crumb_count(void) {
    if (cur_dir[0] == '\0') {
        return 1;
    }
    int n = 1;
    for (const char *p = cur_dir; *p != '\0'; p++) {
        if (*p == '/') {
            n++;
        }
    }
    return n;
}

static void goto_crumb(int depth) {
    if (depth <= 0) {
        cur_dir[0] = '\0';
    } else {
        int seen = 0;
        size_t i = 0;
        while (cur_dir[i] != '\0') {
            if (cur_dir[i] == '/') {
                seen++;
                if (seen == depth) {
                    cur_dir[i] = '\0';
                    break;
                }
            }
            i++;
        }
    }
    selected = 0;
    viewing = 0;
    build_rows();
}

/* ファイル種別 (内蔵版 files_name_kind と同じ)。 */
static int name_kind(const char *name) {
    const char *base = base_of(name);
    size_t bn = g_strlen(base);
    const char *ext = NULL;
    for (size_t i = 0; i < bn; i++) {
        if (base[i] == '.') {
            ext = base + i + 1;
        }
    }
    if (ext == NULL) {
        return FK_OTHER;
    }
    char e[6];
    size_t ei = 0;
    while (ext[ei] != '\0' && ei + 1 < sizeof(e)) {
        char ch = ext[ei];
        if (ch >= 'A' && ch <= 'Z') {
            ch = (char)(ch - 'A' + 'a');
        }
        e[ei] = ch;
        ei++;
    }
    e[ei] = '\0';
    if (s_eq(e, "bmp") || s_eq(e, "png") || s_eq(e, "jpg")) {
        return FK_IMAGE;
    }
    if (s_eq(e, "wav") || s_eq(e, "mp3") || s_eq(e, "mid")) {
        return FK_AUDIO;
    }
    if (s_eq(e, "mp4") || s_eq(e, "vid") || s_eq(e, "avi")) {
        return FK_VIDEO;
    }
    if (s_eq(e, "pdf")) {
        return FK_PDF;
    }
    if (s_eq(e, "zip") || s_eq(e, "tar") || s_eq(e, "gz")) {
        return FK_ARCHIVE;
    }
    if (s_eq(e, "elf") || s_eq(e, "exe") || s_eq(e, "app") ||
        s_eq(e, "macho")) {
        return FK_APP;
    }
    if (s_eq(e, "c") || s_eq(e, "h") || s_eq(e, "py") ||
        s_eq(e, "sh")) {
        return FK_CODE;
    }
    return FK_TEXT;
}

/* s x s のファイルアイコン (内蔵版 draw_file_icon と同じ)。 */
static void draw_icon(uint32_t x, uint32_t y, int s, int kind) {
    int u = s / 16;
    if (u < 1) {
        u = 1;
    }
    uint32_t page = rgb(0xF2F4F8);
    uint32_t edge = rgb(0x8A94A6);
    if (kind == FK_DIR) {
        uint32_t body = rgb(0xF5C542);
        uint32_t dark = rgb(0xD9A62E);
        gui_fill(x, y + (uint32_t)(3 * u), (uint32_t)(7 * u),
                 (uint32_t)(3 * u), dark);
        gui_fill(x, y + (uint32_t)(5 * u), (uint32_t)s,
                 (uint32_t)(10 * u), body);
        gui_fill(x, y + (uint32_t)(5 * u), (uint32_t)s,
                 (uint32_t)(2 * u), dark);
        return;
    }
    if (kind == FK_IMAGE) {
        gui_fill(x, y, (uint32_t)s, (uint32_t)s, rgb(0xBFE3FF));
        gui_fill(x, y, (uint32_t)s, (uint32_t)u, edge);
        gui_fill(x, y + (uint32_t)(15 * u), (uint32_t)s,
                 (uint32_t)u, edge);
        gui_fill(x + (uint32_t)(11 * u), y + (uint32_t)(3 * u),
                 (uint32_t)(3 * u), (uint32_t)(3 * u),
                 rgb(0xFFD94D));
        gui_fill(x, y + (uint32_t)(10 * u), (uint32_t)(7 * u),
                 (uint32_t)(5 * u), rgb(0x3FA34D));
        gui_fill(x + (uint32_t)(6 * u), y + (uint32_t)(8 * u),
                 (uint32_t)(10 * u), (uint32_t)(7 * u),
                 rgb(0x2E7D32));
        return;
    }
    gui_fill(x + (uint32_t)(2 * u), y, (uint32_t)(12 * u),
             (uint32_t)s, page);
    gui_fill(x + (uint32_t)(2 * u), y, (uint32_t)(12 * u),
             (uint32_t)u, edge);
    gui_fill(x + (uint32_t)(2 * u), y + (uint32_t)(15 * u),
             (uint32_t)(12 * u), (uint32_t)u, edge);
    if (kind == FK_AUDIO) {
        uint32_t c = rgb(0x7C5CFF);
        gui_fill(x + (uint32_t)(9 * u), y + (uint32_t)(3 * u),
                 (uint32_t)(2 * u), (uint32_t)(8 * u), c);
        gui_fill(x + (uint32_t)(9 * u), y + (uint32_t)(3 * u),
                 (uint32_t)(5 * u), (uint32_t)(2 * u), c);
        gui_fill(x + (uint32_t)(6 * u), y + (uint32_t)(10 * u),
                 (uint32_t)(5 * u), (uint32_t)(4 * u), c);
        return;
    }
    if (kind == FK_VIDEO) {
        gui_fill(x + (uint32_t)(2 * u), y, (uint32_t)(12 * u),
                 (uint32_t)s, rgb(0x263238));
        gui_fill(x + (uint32_t)(6 * u), y + (uint32_t)(5 * u),
                 (uint32_t)(2 * u), (uint32_t)(6 * u),
                 rgb(0xFFFFFF));
        gui_fill(x + (uint32_t)(8 * u), y + (uint32_t)(6 * u),
                 (uint32_t)(2 * u), (uint32_t)(4 * u),
                 rgb(0xFFFFFF));
        gui_fill(x + (uint32_t)(10 * u), y + (uint32_t)(7 * u),
                 (uint32_t)u, (uint32_t)(2 * u), rgb(0xFFFFFF));
        return;
    }
    if (kind == FK_PDF) {
        gui_fill(x + (uint32_t)(2 * u), y + (uint32_t)(2 * u),
                 (uint32_t)(12 * u), (uint32_t)(4 * u),
                 rgb(0xD43A2F));
        gui_fill(x + (uint32_t)(4 * u), y + (uint32_t)(9 * u),
                 (uint32_t)(8 * u), (uint32_t)u, edge);
        gui_fill(x + (uint32_t)(4 * u), y + (uint32_t)(12 * u),
                 (uint32_t)(8 * u), (uint32_t)u, edge);
        return;
    }
    if (kind == FK_APP) {
        gui_fill(x + (uint32_t)(2 * u), y + (uint32_t)(2 * u),
                 (uint32_t)(12 * u), (uint32_t)(12 * u),
                 rgb(0x4CC2FF));
        gui_fill(x + (uint32_t)(2 * u), y + (uint32_t)(2 * u),
                 (uint32_t)(12 * u), (uint32_t)(3 * u),
                 rgb(0x2B7CD3));
        gui_fill(x + (uint32_t)(7 * u), y + (uint32_t)(8 * u),
                 (uint32_t)(3 * u), (uint32_t)(3 * u),
                 rgb(0xFFFFFF));
        return;
    }
    if (kind == FK_ARCHIVE) {
        gui_fill(x + (uint32_t)(2 * u), y, (uint32_t)(12 * u),
                 (uint32_t)s, rgb(0xB08968));
        gui_fill(x + (uint32_t)(7 * u), y, (uint32_t)(2 * u),
                 (uint32_t)s, rgb(0x6F4E37));
        gui_fill(x + (uint32_t)(6 * u), y + (uint32_t)(3 * u),
                 (uint32_t)(4 * u), (uint32_t)(2 * u),
                 rgb(0xEDE0D4));
        gui_fill(x + (uint32_t)(6 * u), y + (uint32_t)(8 * u),
                 (uint32_t)(4 * u), (uint32_t)(2 * u),
                 rgb(0xEDE0D4));
        return;
    }
    if (kind == FK_CODE) {
        uint32_t c = rgb(0x2E9E5B);
        gui_fill(x + (uint32_t)(4 * u), y + (uint32_t)(5 * u),
                 (uint32_t)(2 * u), (uint32_t)(2 * u), c);
        gui_fill(x + (uint32_t)(4 * u), y + (uint32_t)(9 * u),
                 (uint32_t)(2 * u), (uint32_t)(2 * u), c);
        gui_fill(x + (uint32_t)(10 * u), y + (uint32_t)(5 * u),
                 (uint32_t)(2 * u), (uint32_t)(2 * u), c);
        gui_fill(x + (uint32_t)(10 * u), y + (uint32_t)(9 * u),
                 (uint32_t)(2 * u), (uint32_t)(2 * u), c);
        return;
    }
    for (int r = 0; r < 3; r++) {
        gui_fill(x + (uint32_t)(4 * u),
                 y + (uint32_t)((5 + r * 4) * u),
                 (uint32_t)(8 * u), (uint32_t)u, edge);
    }
}

/* epoch 秒 + 時差 (分) から年月日へ (カーネルの
 * rtc_from_unix と同じ計算)。 */
static void civil_from_epoch(uint32_t epoch, int tz_min, int *yr,
                             int *mo, int *da) {
    int64_t sec = (int64_t)epoch + (int64_t)tz_min * 60;
    int64_t days = sec / 86400;
    int64_t rem = sec % 86400;
    if (rem < 0) {
        rem += 86400;
        days -= 1;
    }
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 -
                   doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp + (mp < 10 ? 3 : -9);
    y += m <= 2;
    *yr = (int)y;
    *mo = (int)m;
    *da = (int)d;
}

/* UTF-8 の 1 文字のバイト長 (不正な先行バイトは 1)。 */
static int utf8_len(const char *s, uint32_t avail) {
    uint8_t b = (uint8_t)s[0];
    int n;
    if (b < 0x80) {
        return 1;
    }
    if ((b & 0xE0) == 0xC0) {
        n = 2;
    } else if ((b & 0xF0) == 0xE0) {
        n = 3;
    } else if ((b & 0xF8) == 0xF0) {
        n = 4;
    } else {
        return 1;
    }
    if ((uint32_t)n > avail) {
        return 1;
    }
    for (int i = 1; i < n; i++) {
        if (((uint8_t)s[i] & 0xC0) != 0x80) {
            return 1;
        }
    }
    return n;
}

/* 表示用に折り返した行 (先頭の 1 画面分だけ)。 */
#define MAX_VIEW_LINES 256
static uint32_t vline_off[MAX_VIEW_LINES];
static uint32_t vline_len[MAX_VIEW_LINES];
static int vline_count;
static int view_more;

static void wrap_view(void) {
    vline_count = 0;
    view_more = 0;
    int px = (int)g_theme.aa_body_px;
    int wrap_w = (int)g_theme.surf_w - 16;
    if (wrap_w < 40) {
        wrap_w = 40;
    }
    int rt = rows_text();
    int row = 2;
    uint32_t pos = 0;
    while (pos < view_len) {
        if (row >= rt || vline_count >= MAX_VIEW_LINES) {
            view_more = 1;
            break;
        }
        uint32_t ls = pos;
        int x = 0;
        int has = 0;
        while (pos < view_len && view_buf[pos] != '\n') {
            int nb = utf8_len(view_buf + pos, view_len - pos);
            char one[8];
            for (int i = 0; i < nb; i++) {
                one[i] = view_buf[pos + (uint32_t)i];
            }
            one[nb] = '\0';
            int adv = (int)gui_text_aa_w(one, (uint32_t)px);
            if (x + adv > wrap_w && has) {
                break;
            }
            x += adv;
            has = 1;
            pos += (uint32_t)nb;
        }
        vline_off[vline_count] = ls;
        vline_len[vline_count] = pos - ls;
        vline_count++;
        if (pos < view_len && view_buf[pos] == '\n') {
            pos++;
        }
        row++;
    }
    if (!view_more && view_len < view_total) {
        view_more = 1;
    }
}

/* ファイルを開く: 互換アプリなら実行予約 (成功したら
 * ゲストは終わる)、そうでなければ表示用に読む。 */
static void activate_row(void) {
    build_rows();
    if (selected < 0 || selected >= row_count) {
        return;
    }
    int rowv = rows_[selected];
    if (rowv == -1) {
        /* 親へ (内蔵版と同じ: ログなし)。 */
        size_t n = g_strlen(cur_dir);
        while (n > 0 && cur_dir[n - 1] != '/') {
            n--;
        }
        if (n > 0) {
            cur_dir[n - 1] = '\0';
        } else {
            cur_dir[0] = '\0';
        }
        selected = 0;
        return;
    }
    if (rowv <= -2) {
        const char *dn = dirnames[-2 - rowv];
        size_t p = g_strlen(cur_dir);
        if (p > 0 && p + 1 < sizeof(cur_dir)) {
            cur_dir[p++] = '/';
        }
        size_t q = 0;
        while (dn[q] != '\0' && p + 1 < sizeof(cur_dir)) {
            cur_dir[p++] = dn[q++];
        }
        cur_dir[p] = '\0';
        selected = 0;
        char log[48];
        log[0] = '\0';
        g_strcat(log, "files: cd ");
        g_strcat(log, cur_dir);
        gui_log(log);
        return;
    }
    const char *name = ent_name[rowv];
    if (do_op(GUI_FILES_RUN_APP, name, NULL) == 0) {
        /* 予約が立った: ゲストは終わり、シェルが
         * セッションの外で実行する。 */
        gui_exit(0);
    }
    /* 表示用読み取り (変換はシェル側)。 */
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ;
    s_cpy(io.name, name, sizeof(io.name));
    io.buf = (uint64_t)(uintptr_t)view_buf;
    io.cap = VIEW_CAP;
    if (gui_files(&io) != 0) {
        gui_log("files: view failed");
        refresh_entries();
        build_rows();
        return;
    }
    if (io.result != 0) {
        refresh_entries();
        build_rows();
        return;
    }
    s_cpy(view_name, name, sizeof(view_name));
    view_len = io.len;
    view_total = io.total;
    viewing = 1;
    wrap_view();
}

/* ---- プロンプトと確認 (内蔵版と同じ状態遷移) ---- */

static void prompt_start(int mode, const char *initial) {
    prompt = mode;
    prompt_len = 0;
    if (initial != NULL) {
        while (initial[prompt_len] != '\0' &&
               prompt_len + 1 < (int)sizeof(prompt_buf)) {
            prompt_buf[prompt_len] = initial[prompt_len];
            prompt_len++;
        }
    }
    prompt_buf[prompt_len] = '\0';
}

/* 確定: 名前の検証と通知はシェル側の操作実行が行う。 */
static void prompt_commit(void) {
    int mode = prompt;
    prompt = 0;
    char newname[28];
    s_cpy(newname, prompt_buf, sizeof(newname));
    char dst[64];
    join_path(dst, sizeof(dst), newname);
    if (mode == 3) {
        (void)do_op(GUI_FILES_MKDIR, dst, NULL);
    } else if (mode == 2) {
        (void)do_op(GUI_FILES_CREATE, dst, NULL);
    } else {
        /* 1=改名, 4=コピー: 選択行のファイルが対象。 */
        build_rows();
        if (selected < 0 || selected >= row_count ||
            rows_[selected] < 0) {
            return;
        }
        const char *src = ent_name[rows_[selected]];
        (void)do_op(mode == 1 ? GUI_FILES_RENAME : GUI_FILES_COPY,
                    src, dst);
    }
    refresh_entries();
    build_rows();
}

static const char *selected_base(void) {
    if (selected < 0 || selected >= row_count ||
        rows_[selected] < 0) {
        return NULL;
    }
    return base_of(ent_name[rows_[selected]]);
}

static void on_key(int c) {
    /* Esc はシェルの前処理と同じ順序でゲストが扱う。 */
    if (c == 0x1B) {
        if (prompt) {
            prompt = 0;
        } else if (confirm) {
            confirm = 0;
        } else if (viewing) {
            viewing = 0;
        } else {
            gui_exit(0);
        }
        return;
    }
    build_rows();
    if (prompt) {
        if (c == '\n' || c == '\r') {
            prompt_commit();
            return;
        }
        if (c == '\b' || c == 0x7f) {
            if (prompt_len > 0) {
                prompt_len--;
                prompt_buf[prompt_len] = '\0';
            }
            return;
        }
        if (c >= 0x20 && c < 0x7f && c != '/' &&
            prompt_len + 1 < (int)sizeof(prompt_buf)) {
            prompt_buf[prompt_len++] = (char)c;
            prompt_buf[prompt_len] = '\0';
        }
        return;
    }
    if (confirm) {
        if (c == 'y' || c == 'Y' || c == '\n' || c == '\r') {
            int cf = confirm;
            confirm = 0;
            if (cf == 1) {
                (void)do_op(GUI_FILES_EMPTY_TRASH, NULL, NULL);
            } else {
                (void)do_op(GUI_FILES_DELETE, confirm_name, NULL);
            }
            refresh_entries();
            build_rows();
        } else if (c == 'n' || c == 'N') {
            confirm = 0;
        }
        return;
    }
    if (c == KEY_UP) {
        if (grid) {
            int cols = (int)((g_theme.surf_w - 12 - files_x()) / 108);
            if (cols < 1) {
                cols = 1;
            }
            if (selected >= cols) {
                selected -= cols;
            }
        } else if (selected > 0) {
            selected--;
        }
        return;
    }
    if (c == KEY_DOWN) {
        if (grid) {
            int cols = (int)((g_theme.surf_w - 12 - files_x()) / 108);
            if (cols < 1) {
                cols = 1;
            }
            if (selected + cols < row_count) {
                selected += cols;
            }
        } else if (selected + 1 < row_count) {
            selected++;
        }
        return;
    }
    if (!grid && (c == KEY_PGUP || c == KEY_PGDN)) {
        /* 表示行数ぶん選択を進める (端で止まる)。 */
        int vis = (rows_text() - 3) * cell_h() / row_h();
        if (vis < 1) {
            vis = 1;
        }
        selected += c == KEY_PGDN ? vis : -vis;
        if (selected < 0) {
            selected = 0;
        }
        if (selected >= row_count) {
            selected = row_count > 0 ? row_count - 1 : 0;
        }
        return;
    }
    if (grid && c == KEY_LEFT) {
        if (selected > 0) {
            selected--;
        }
        return;
    }
    if (grid && c == KEY_RIGHT) {
        if (selected + 1 < row_count) {
            selected++;
        }
        return;
    }
    if (!viewing && c == 'v') {
        grid = !grid;
        gui_log(grid ? "files: view grid" : "files: view list");
        return;
    }
    if (c == '\n' || c == '\r') {
        activate_row();
        return;
    }
    if (!viewing && c == 'n') {
        prompt_start(2, NULL);
        return;
    }
    if (!viewing && c == 'm') {
        prompt_start(3, NULL);
        return;
    }
    if (!viewing && c == 'r') {
        const char *bs = selected_base();
        if (bs != NULL) {
            if (in_trash()) {
                char btmp[64];
                s_cpy(btmp, bs, sizeof(btmp));
                (void)do_op(GUI_FILES_RESTORE, btmp, NULL);
                refresh_entries();
                build_rows();
            } else {
                prompt_start(1, bs);
            }
        }
        return;
    }
    if (!viewing && c == 'c' && !in_trash()) {
        const char *bs = selected_base();
        if (bs != NULL) {
            prompt_start(4, bs);
        }
        return;
    }
    if (!viewing && c == 'o') {
        sort_mode = (sort_mode + 1) % 3;
        gui_log(sort_mode == 1 ? "files: sort date"
                : sort_mode == 2 ? "files: sort size"
                                 : "files: sort name");
        return;
    }
    if (!viewing && in_trash() && c == 'x') {
        if (selected >= 0 && selected < row_count &&
            rows_[selected] >= 0) {
            s_cpy(confirm_name, ent_name[rows_[selected]],
                  sizeof(confirm_name));
            confirm = 2;
        }
        return;
    }
    if (!viewing && in_trash() && c == 'e') {
        confirm = 1;
        return;
    }
    if (c == 'd' && !in_trash()) {
        if (selected >= 0 && selected < row_count) {
            int rowv = rows_[selected];
            if (rowv >= 0) {
                char tmp[64];
                s_cpy(tmp, ent_name[rowv], sizeof(tmp));
                (void)do_op(GUI_FILES_TRASH, tmp, NULL);
                refresh_entries();
                build_rows();
            } else if (rowv <= -2) {
                char path[64];
                join_path(path, sizeof(path),
                          dirnames[-2 - rowv]);
                (void)do_op(GUI_FILES_DELETE_DIR, path, NULL);
                refresh_entries();
                build_rows();
            }
        }
        return;
    }
}

/* ツールバーのボタン -> キー (内蔵版 files_toolbar_click)。 */
static void toolbar_click(int idx) {
    if (in_trash()) {
        static const char keys[5] = {'r', 'x', 'e', 'o', 'v'};
        if (idx >= 0 && idx < 5) {
            on_key(keys[idx]);
        }
        return;
    }
    static const char keys[7] = {'n', 'm', 'r', 'c', 'd', 'o', 'v'};
    if (idx >= 0 && idx < 7) {
        on_key(keys[idx]);
    }
}

static void on_click(int x, int y) {
    if (viewing) {
        return;
    }
    build_rows();
    int row_y = Y0 + 2 * cell_h();
    if (y >= Y0 && y < Y0 + cell_h()) {
        /* パンくずの区間クリック。 */
        int cx = X0 + 22;
        int nseg = crumb_count();
        const char *seg = cur_dir;
        for (int sgi = 0; sgi < nseg; sgi++) {
            char part[28];
            size_t pp = 0;
            if (sgi == 0) {
                const char *rt = L("Root", "ルート");
                while (rt[pp] != '\0' && pp + 1 < sizeof(part)) {
                    part[pp] = rt[pp];
                    pp++;
                }
            } else {
                while (seg[pp] != '\0' && seg[pp] != '/' &&
                       pp + 1 < sizeof(part)) {
                    part[pp] = seg[pp];
                    pp++;
                }
            }
            part[pp] = '\0';
            uint32_t w = gui_text_aa_w(part, g_theme.aa_body_px);
            if (x >= cx && x < cx + (int)w) {
                goto_crumb(sgi);
                return;
            }
            cx += (int)w + cell_w() + 4;
            while (*seg != '\0' && *seg != '/') {
                seg++;
            }
            if (*seg == '/') {
                seg++;
            }
        }
        return;
    }
    if (y >= Y0 + cell_h() && y < row_y) {
        /* ツールバーのボタン。 */
        for (int i = 0; i < tool_n; i++) {
            if (x >= tool_x[i] && x < tool_x[i] + tool_w[i]) {
                toolbar_click(i);
                return;
            }
        }
        return;
    }
    if (y >= row_y && x < files_x() - 8) {
        /* 場所サイドバー。 */
        places_build();
        int idx = (y - row_y) / row_h();
        if (idx >= 0 && idx < places_count) {
            goto_place(idx);
        }
        return;
    }
    if (grid && y >= row_y) {
        /* グリッドのタイル。 */
        int fx = files_x();
        int cols = (int)((g_theme.surf_w - 12 - fx) / 108);
        if (cols < 1) {
            cols = 1;
        }
        if (x >= fx) {
            int col = (x - fx) / 108;
            int grow = (y - row_y) / 96;
            int idx = grow * cols + col;
            if (col < cols && idx >= 0 && idx < row_count &&
                x < fx + col * 108 + 100) {
                if (idx == selected && idx == last_click_row) {
                    activate_row();
                    last_click_row = -1;
                } else {
                    selected = idx;
                    last_click_row = idx;
                    gui_files_io io;
                    fetch_state(&io);
                    last_click_tick = io.now_ticks;
                }
            }
        }
        return;
    }
    {
        int row = top_row + (y - row_y) / row_h();
        if (row >= 0 && row < row_count && x >= files_x() &&
            x < (int)g_theme.surf_w - 12) {
            gui_files_io io;
            fetch_state(&io);
            unsigned long win_ticks =
                (unsigned long)io.ticks_per_sec *
                (unsigned long)io.dblclick_ms / 1000;
            if (row == selected && row == last_click_row &&
                (win_ticks == 0 ||
                 io.now_ticks - last_click_tick <= win_ticks)) {
                activate_row();
                last_click_row = -1;
            } else {
                selected = row;
                last_click_row = row;
                last_click_tick = io.now_ticks;
            }
        }
    }
}

/* ドラッグ&ドロップのマウス追跡。押下は MOVE
 * (buttons) で届き、クリック選択は別途 CLICK で
 * 行われる。落下先がフォルダ行ならそのフォルダ、
 * ゴミ箱行ならゴミ箱、それ以外は内容相対座標を
 * 渡してシェルが Dock の当たり判定をする。 */
static void on_move(int x, int y, uint32_t buttons) {
    if (viewing || grid || prompt || confirm) {
        drag_pending = 0;
        return;
    }
    int row_y = Y0 + 2 * cell_h();
    if (buttons & 1) {
        if (!drag_pending && !drag_active) {
            build_rows();
            int row = top_row + (y - row_y) / row_h();
            if (y >= row_y && row >= 0 && row < row_count &&
                rows_[row] >= 0 && x >= files_x() &&
                x < (int)g_theme.surf_w - 12) {
                s_cpy(drag_name, ent_name[rows_[row]],
                      sizeof(drag_name));
                drag_pending = 1;
                drag_start_x = x;
                drag_start_y = y;
            }
        } else if (drag_pending) {
            int dx = x - drag_start_x;
            int dy = y - drag_start_y;
            if (dx > 8 || dx < -8 || dy > 8 || dy < -8) {
                drag_pending = 0;
                if (do_op(GUI_FILES_DRAG_BEGIN, drag_name,
                          NULL) == 0) {
                    drag_active = 1;
                }
            }
        }
        return;
    }
    if (drag_pending) {
        drag_pending = 0;
        return;
    }
    if (!drag_active) {
        return;
    }
    drag_active = 0;
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_DRAG_DROP;
    s_cpy(io.name, drag_name, sizeof(io.name));
    io.index = 0; /* Dock 座標 */
    io.cap = (uint32_t)x;
    io.len = (uint32_t)y;
    build_rows();
    int row = top_row + (y - row_y) / row_h();
    if (y >= row_y && row >= 0 && row < row_count &&
        x >= files_x() && x < (int)g_theme.surf_w - 12) {
        int v = rows_[row];
        if (v == -1) {
            /* 親フォルダ。 */
            s_cpy(io.name2, cur_dir, sizeof(io.name2));
            size_t n = g_strlen(io.name2);
            while (n > 0 && io.name2[n - 1] != '/') {
                n--;
            }
            if (n > 0) {
                n--;
            }
            io.name2[n] = '\0';
            io.index = 1;
        } else if (v <= -2) {
            join_path(io.name2, sizeof(io.name2),
                      dirnames[-2 - v]);
            io.index = s_eq(io.name2, "trash") ? 2 : 1;
        }
    }
    (void)gui_files(&io);
    refresh_entries();
    build_rows();
}

/* ---- 描画 (内蔵版 draw_files と同じ配置) ---- */

static void append_u64(char *dst, uint64_t v) {
    char rev[21];
    int ri = 0;
    if (v == 0) {
        rev[ri++] = '0';
    }
    while (v > 0 && ri < 20) {
        rev[ri++] = (char)('0' + (v % 10));
        v /= 10;
    }
    size_t n = g_strlen(dst);
    while (ri > 0) {
        dst[n++] = rev[--ri];
    }
    dst[n] = '\0';
}

static void draw_viewing(void) {
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    char header[96];
    header[0] = '\0';
    g_strcat(header, L("Viewing: ", "表示中: "));
    size_t hp = g_strlen(header);
    const char *nm = view_name;
    while (*nm != '\0' && hp + 1 < sizeof(header)) {
        header[hp++] = *nm++;
    }
    header[hp] = '\0';
    gui_text_small(X0, Y0, header, acc, (int32_t)bg);
    int row = 2;
    for (int i = 0; i < vline_count; i++) {
        if (vline_len[i] > 0) {
            char line[1200];
            uint32_t n = vline_len[i];
            if (n + 1 > sizeof(line)) {
                n = sizeof(line) - 1;
            }
            for (uint32_t k = 0; k < n; k++) {
                line[k] = view_buf[vline_off[i] + k];
            }
            line[n] = '\0';
            gui_text_aa(X0, Y0 + (uint32_t)(row * cell_h()), line,
                        fg, (int32_t)bg, g_theme.aa_body_px);
        }
        row++;
    }
    if (view_more) {
        gui_text_aa(X0, Y0 + (uint32_t)(row * cell_h()), "...",
                    g_theme.dim, (int32_t)bg, g_theme.aa_body_px);
    }
    gui_text_small(X0, Y0 + (uint32_t)((rows_text() - 1) * cell_h()),
                   L("Esc = back to list", "Esc = 一覧へ戻る"),
                   g_theme.dim, (int32_t)bg);
}

static void draw_list(void) {
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int px = (int)g_theme.aa_body_px;
    int sw = (int)g_theme.surf_w;
    build_rows();
    {
        /* パンくずアドレスバー (行0)。 */
        int cx = X0;
        draw_icon((uint32_t)cx, Y0 + 2, 16, FK_DIR);
        cx += 22;
        int nseg = crumb_count();
        const char *seg = cur_dir;
        for (int sgi = 0; sgi < nseg; sgi++) {
            char part[28];
            size_t pp = 0;
            if (sgi == 0) {
                const char *rt = L("Root", "ルート");
                while (rt[pp] != '\0' && pp + 1 < sizeof(part)) {
                    part[pp] = rt[pp];
                    pp++;
                }
            } else {
                while (seg[pp] != '\0' && seg[pp] != '/' &&
                       pp + 1 < sizeof(part)) {
                    part[pp] = seg[pp];
                    pp++;
                }
            }
            part[pp] = '\0';
            uint32_t sc = sgi == nseg - 1 ? fg : dim;
            gui_text_small((uint32_t)cx, Y0, part, sc, (int32_t)bg);
            cx += (int)gui_text_aa_w(part, (uint32_t)px);
            if (sgi + 1 < nseg) {
                gui_text_small((uint32_t)(cx + 2), Y0, ">", dim,
                               (int32_t)bg);
                cx += cell_w() + 4;
                while (*seg != '\0' && *seg != '/') {
                    seg++;
                }
                if (*seg == '/') {
                    seg++;
                }
            }
        }
        const char *srt = sort_mode == 1
            ? L("[by date]", "[日付順]")
            : sort_mode == 2 ? L("[by size]", "[サイズ順]")
                             : L("[by name]", "[名前順]");
        gui_text_small(
            (uint32_t)(X0 + sw - 16 -
                       (int)gui_text_aa_w(srt, (uint32_t)px)),
            Y0, srt, dim, (int32_t)bg);
    }
    {
        /* ツールバー (行1)。 */
        const char *labels[8];
        int n = 0;
        if (in_trash()) {
            labels[n++] = L("Restore", "復元");
            labels[n++] = L("Delete", "完全削除");
            labels[n++] = L("Empty", "空にする");
        } else {
            labels[n++] = L("New file", "新規ファイル");
            labels[n++] = L("New folder", "新規フォルダ");
            labels[n++] = L("Rename", "名前変更");
            labels[n++] = L("Copy", "コピー");
            labels[n++] = L("Trash", "ゴミ箱へ");
        }
        labels[n++] = L("Sort", "並び替え");
        labels[n++] = grid ? L("List view", "一覧表示")
                           : L("Grid view", "グリッド表示");
        tool_n = n;
        int tx = X0;
        int ty = Y0 + cell_h() + 2;
        for (int i = 0; i < n; i++) {
            int w = (int)gui_text_aa_w(labels[i], (uint32_t)px) + 16;
            tool_x[i] = tx;
            tool_w[i] = w;
            uint32_t face = gui_hover(tx, ty, w, cell_h() - 4)
                                ? g_theme.hover
                                : g_theme.title_bg;
            gui_fill_round((uint32_t)tx, (uint32_t)ty, (uint32_t)w,
                           (uint32_t)(cell_h() - 4), 4, face);
            gui_stroke_round((uint32_t)tx, (uint32_t)ty,
                             (uint32_t)w, (uint32_t)(cell_h() - 4),
                             4, g_theme.border);
            gui_text_small((uint32_t)(tx + 8), (uint32_t)ty,
                           labels[i], fg, (int32_t)face);
            tx += w + 8;
        }
    }
    {
        /* 場所サイドバー (行2以降)。 */
        places_build();
        int fx = files_x();
        int div_h = (rows_text() - 3) * cell_h();
        if (div_h > 0) {
            gui_fill((uint32_t)(fx - 8), Y0 + (uint32_t)(2 * cell_h()),
                     1, (uint32_t)div_h, dim);
        }
        for (int i = 0; i < places_count; i++) {
            int py = Y0 + 2 * cell_h() + i * row_h();
            int cur = (i == 0 && cur_dir[0] == '\0') ||
                      (i >= 1 && s_eq(places[i], cur_dir));
            if (cur) {
                gui_fill((uint32_t)(X0 - 2), (uint32_t)py,
                         (uint32_t)(fx - X0 - 12),
                         (uint32_t)row_h(), acc);
            } else if (gui_hover(X0 - 2, py, fx - X0 - 12,
                                 row_h())) {
                gui_fill((uint32_t)(X0 - 2), (uint32_t)py,
                         (uint32_t)(fx - X0 - 12),
                         (uint32_t)row_h(), g_theme.hover);
            }
            draw_icon((uint32_t)(X0 + 2),
                      (uint32_t)(py + (row_h() - 16) / 2), 16,
                      i == 1 ? FK_ARCHIVE : FK_DIR);
            char pname[16];
            s_cpy(pname, places[i], sizeof(pname));
            size_t pp2 = g_strlen(pname);
            while (pp2 > 0 &&
                   gui_text_aa_w(pname, (uint32_t)px) >
                       (uint32_t)(11 * cell_w())) {
                pp2--;
                while (pp2 > 0 && (pname[pp2] & 0xC0) == 0x80) {
                    pp2--;
                }
                pname[pp2] = '\0';
            }
            gui_text_small((uint32_t)(X0 + 24),
                           (uint32_t)(py + (row_h() - cell_h()) / 2),
                           pname, cur ? rgb(0xFFFFFF) : fg,
                           (int32_t)(cur ? acc : bg));
        }
    }
    /* 一覧のスクロール位置を選択行に追随させる。 */
    int vis = (rows_text() - 3) * cell_h() / row_h();
    if (vis < 1) {
        vis = 1;
    }
    if (!grid) {
        if (top_row > row_count - vis) {
            top_row = row_count - vis;
        }
        if (top_row < 0) {
            top_row = 0;
        }
        if (selected < top_row) {
            top_row = selected;
        }
        if (selected >= top_row + vis) {
            top_row = selected - vis + 1;
        }
    }
    if (!grid) {
        for (int vi = 0; vi < vis; vi++) {
            int i = top_row + vi;
            if (i >= row_count) {
                break;
            }
            int rowv = rows_[i];
            const char *name;
            uint64_t len = 0;
            char dirbuf[36];
            if (rowv == -1) {
                name = "..";
            } else if (rowv <= -2) {
                size_t dp = 0;
                const char *dn = dirnames[-2 - rowv];
                while (*dn != '\0' && dp + 1 < sizeof(dirbuf)) {
                    dirbuf[dp++] = *dn++;
                }
                if (dp + 1 < sizeof(dirbuf)) {
                    dirbuf[dp++] = '/';
                }
                dirbuf[dp] = '\0';
                name = dirbuf;
            } else {
                name = ent_name[rowv];
                len = ent_size[rowv];
            }
            char nm[80];
            s_cpy(nm, name, sizeof(nm));
            char line[64];
            line[0] = '\0';
            if (rowv >= 0) {
                g_strcat(line, "(");
                append_u64(line, len);
                g_strcat(line, L(" bytes)", " バイト)"));
                uint32_t mt = ent_mtime[rowv];
                if (mt > 0) {
                    int yr, mo, da;
                    civil_from_epoch(mt, tz_off, &yr, &mo, &da);
                    g_strcat(line, "  ");
                    char num[8];
                    num[0] = (char)('0' + (yr / 1000) % 10);
                    num[1] = (char)('0' + (yr / 100) % 10);
                    num[2] = (char)('0' + (yr / 10) % 10);
                    num[3] = (char)('0' + yr % 10);
                    num[4] = '\0';
                    g_strcat(line, num);
                    g_strcat(line, "/");
                    num[0] = (char)('0' + (mo / 10) % 10);
                    num[1] = (char)('0' + mo % 10);
                    num[2] = '\0';
                    g_strcat(line, num);
                    g_strcat(line, "/");
                    num[0] = (char)('0' + (da / 10) % 10);
                    num[1] = (char)('0' + da % 10);
                    num[2] = '\0';
                    g_strcat(line, num);
                }
            }
            int py = Y0 + 2 * cell_h() + vi * row_h();
            int fx = files_x();
            int kind = rowv < 0 ? FK_DIR : name_kind(ent_name[rowv]);
            uint32_t face = bg;
            if (i == selected) {
                face = acc;
            } else if (gui_hover(fx - 4, py, sw - 12 - fx + 4,
                                 row_h())) {
                face = g_theme.hover;
            }
            if (face != bg) {
                gui_fill((uint32_t)(fx - 4), (uint32_t)py,
                         (uint32_t)(sw - 12 - fx + 4),
                         (uint32_t)row_h(), face);
            }
            draw_icon((uint32_t)fx,
                      (uint32_t)(py + (row_h() - 16) / 2), 16, kind);
            gui_text_small((uint32_t)(fx + 22),
                           (uint32_t)(py + (row_h() - cell_h()) / 2),
                           nm, i == selected ? rgb(0xFFFFFF) : fg,
                           (int32_t)face);
            if (line[0] != '\0') {
                uint32_t mw = gui_text_aa_w(line, (uint32_t)px);
                gui_text_small((uint32_t)(sw - 12 - (int)mw),
                               (uint32_t)(py +
                                          (row_h() - cell_h()) / 2),
                               line,
                               i == selected ? rgb(0xFFFFFF) : dim,
                               (int32_t)face);
            }
        }
    }
    if (grid) {
        int fx = files_x();
        int gy = Y0 + 2 * cell_h();
        int cols = (sw - 12 - fx) / 108;
        if (cols < 1) {
            cols = 1;
        }
        int maxrows = (rows_text() - 3) * cell_h() / 96;
        for (int i = 0; i < row_count && i < cols * maxrows; i++) {
            int rowv = rows_[i];
            int tx = fx + (i % cols) * 108;
            int ty = gy + (i / cols) * 96;
            const char *name;
            char dirbuf[36];
            if (rowv == -1) {
                name = "..";
            } else if (rowv <= -2) {
                s_cpy(dirbuf, dirnames[-2 - rowv], sizeof(dirbuf));
                name = dirbuf;
            } else {
                name = base_of(ent_name[rowv]);
            }
            if (i == selected) {
                gui_fill((uint32_t)tx, (uint32_t)ty, 100, 88, acc);
            } else if (gui_hover(tx, ty, 100, 88)) {
                gui_fill((uint32_t)tx, (uint32_t)ty, 100, 88,
                         g_theme.hover);
            }
            int kind = rowv < 0 ? FK_DIR : name_kind(name);
            int thumb = 0;
            if (rowv >= 0 && kind == FK_IMAGE) {
                gui_image im;
                g_memset(&im, 0, sizeof(im));
                s_cpy(im.name, ent_name[rowv], sizeof(im.name));
                im.dx = tx + 18;
                im.dy = ty + 4;
                im.dw = 0;
                im.dh = 0;
                if (gui_draw_image(&im) == 0 && im.img_w > 0 &&
                    im.img_h > 0) {
                    im.dw = 64;
                    im.dh = 48;
                    im.sw = im.img_w;
                    im.sh = im.img_h;
                    if (gui_draw_image(&im) == 0) {
                        thumb = 1;
                    }
                }
            }
            if (!thumb) {
                draw_icon((uint32_t)(tx + 34), (uint32_t)(ty + 8),
                          32, kind);
            }
            char nm[16];
            s_cpy(nm, name, sizeof(nm));
            size_t np = g_strlen(nm);
            while (np > 0 &&
                   gui_text_aa_w(nm, (uint32_t)px) > 96) {
                np--;
                while (np > 0 && (nm[np] & 0xC0) == 0x80) {
                    np--;
                }
                nm[np] = '\0';
            }
            uint32_t nw = gui_text_aa_w(nm, (uint32_t)px);
            gui_text_small((uint32_t)(tx + (100 - (int)nw) / 2),
                           (uint32_t)(ty + 60), nm,
                           i == selected ? rgb(0xFFFFFF) : fg,
                           (int32_t)(i == selected ? acc : bg));
        }
    }
    if (row_count == 0) {
        gui_text_small((uint32_t)files_x(), Y0 + (uint32_t)(2 * cell_h()),
                       L("(no files)", "(ファイルなし)"), dim,
                       (int32_t)bg);
    }
    if (!grid && row_count > 0) {
        char cnt[40];
        cnt[0] = '\0';
        append_u64(cnt, (uint64_t)(top_row + 1));
        g_strcat(cnt, "-");
        int hi = top_row + vis;
        if (hi > row_count) {
            hi = row_count;
        }
        append_u64(cnt, (uint64_t)hi);
        g_strcat(cnt, " / ");
        append_u64(cnt, (uint64_t)row_count);
        uint32_t cw2 = gui_text_aa_w(cnt, (uint32_t)px);
        gui_text_small((uint32_t)(sw - 12 - (int)cw2),
                       Y0 + (uint32_t)((rows_text() - 1) * cell_h()),
                       cnt, dim, (int32_t)bg);
    }
    if (prompt) {
        const char *pl = prompt == 1
            ? L("Rename to: ", "新しい名前: ")
            : prompt == 2 ? L("New file: ", "新規ファイル: ")
            : prompt == 3 ? L("New folder: ", "新規フォルダ: ")
                          : L("Copy to: ", "コピー先の名前: ");
        char pline[64];
        pline[0] = '\0';
        g_strcat(pline, pl);
        g_strcat(pline, prompt_buf);
        g_strcat(pline, "_");
        gui_text_small(X0,
                       Y0 + (uint32_t)((rows_text() - 2) * cell_h()),
                       pline, acc, (int32_t)bg);
    }
    if (confirm) {
        gui_text_small(X0,
                       Y0 + (uint32_t)((rows_text() - 2) * cell_h()),
                       confirm == 1
                           ? L("Empty the trash? y = yes, n = no",
                               "ゴミ箱を空にしますか？ y = はい, n = いいえ")
                           : L("Delete permanently? y = yes, n = no",
                               "完全に削除しますか？ y = はい, n = いいえ"),
                       acc, (int32_t)bg);
    }
    gui_text_small(X0, Y0 + (uint32_t)((rows_text() - 1) * cell_h()),
                   L("Esc = back to Terminal", "Esc = ターミナルへ戻る"),
                   dim, (int32_t)bg);
}

static void draw(void) {
    gui_theme_refresh();
    gui_fill(0, 0, g_theme.surf_w, g_theme.surf_h,
             g_theme.window_bg);
    if (viewing) {
        draw_viewing();
    } else {
        draw_list();
    }
}

void app_main(void) {
    gui_log("files: isolated app started");
    gui_theme_refresh();
    refresh_entries();
    build_rows();
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        switch (ev.type) {
        case GUI_EV_INIT:
            gui_theme_refresh();
            refresh_entries();
            build_rows();
            break;
        case GUI_EV_KEY:
            on_key((int)ev.code);
            break;
        case GUI_EV_CLICK:
            on_click((int)ev.x, (int)ev.y);
            break;
        case GUI_EV_MOVE:
            on_move((int)ev.x, (int)ev.y, ev.code);
            break;
        case GUI_EV_RESIZE:
            gui_theme_refresh();
            if (viewing) {
                wrap_view();
            }
            break;
        case GUI_EV_REDRAW:
            refresh_entries();
            build_rows();
            break;
        default:
            break;
        }
        draw();
    }
}
