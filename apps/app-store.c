/* PrismOS — ストア (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_store / store_handle_key
 * / ストアのクリック処理) と同じ表示と操作を、自分の
 * アドレス空間で動くゲストとして実装し直したもの。
 * カタログ本体・導入状態・サーバー設定・標準アプリの
 * 着脱状態はシェル側が保持し (GUI_STORE = 45)、この
 * ゲストは閲覧・選択・フォーム編集などの UI 状態だけを
 * 持つ委譲型。カタログ取得の通信、パッケージの署名検証
 * と導入、削除、サーバー設定の保存 (管理者判定を含む)
 * はすべてシェル側が内蔵版と同じ手順で実行する。ゲスト
 * アカウントの入口ゲートもシェル側で、GATE だけでなく
 * 副作用のある操作すべてで検査される。
 *
 * Esc の扱いは内蔵版の実効挙動に合わせる: フォーム入力
 * 中なら取り消し、それ以外はゲストが終わってターミナル
 * へ戻る。内蔵版との差 (正直な範囲): Esc で閉じると
 * 選択位置と表示ビューの状態が初期値に戻る (内蔵版は
 * 静的変数に残る。カタログと導入状態はシェル保持なので
 * 失われない)。ゲストのログには "[app] " 接頭辞が付く。
 */
#include "guilib.h"

#define X0 8 /* text_x() の内容相対 */
#define Y0 8 /* text_y() の内容相対 */
#define rgb(v) ((uint32_t)(v))
#define UI_R_CTL 4 /* カード/ボタン/タイルの角丸 */
#define STORE_MAX GUI_STORE_MAX
#define APP_MAX 24 /* DESK_APP_COUNT */

/* UI 状態 (ゲスト保持)。 */
static int view_apps; /* 端末内アプリビューか */
static int app_sel;   /* 端末内アプリの選択 */
static int sel;       /* カタログの選択 */
static char status[96];
static int srv_mode;
static int srv_field; /* 0=host, 1=port, 2=base, 3=保存 */
static char srv_host[64];
static char srv_port[8];
static char srv_base[64];

/* カタログの写し (本体はシェル保持)。 */
static int cat_count;
static char cat_names[STORE_MAX][32];
static char cat_vers[STORE_MAX][16];
static uint8_t cat_inst[STORE_MAX];

/* 標準アプリの写し (状態はシェル保持)。 */
static int app_count;
static char app_names[APP_MAX][32];
static uint8_t app_states[APP_MAX];

/* クリック判定 (描画時に記録、内蔵版と同じ)。 */
static int btn_x[2];
static int btn_w[2];
static int tile_btn_x[STORE_MAX];
static int tile_btn_y[STORE_MAX];
static int tile_btn_w[STORE_MAX];

static void copy_str(char *dst, size_t cap, const char *src) {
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

static void set_status(const char *s) {
    copy_str(status, sizeof(status), s);
}

/* 操作の結果 (状態欄とカタログ) を取り込む。拒否された
 * 操作はカタログを返さないので状態欄だけを取り込む。 */
static void apply_io(const gui_store_io *io) {
    set_status(io->status);
    if (io->refused) {
        return;
    }
    cat_count = (int)io->count;
    if (cat_count > STORE_MAX) {
        cat_count = STORE_MAX;
    }
    for (int i = 0; i < cat_count; i++) {
        copy_str(cat_names[i], sizeof(cat_names[i]), io->names[i]);
        copy_str(cat_vers[i], sizeof(cat_vers[i]), io->vers[i]);
        cat_inst[i] = io->installed[i];
    }
    if (sel >= cat_count) {
        sel = cat_count > 0 ? cat_count - 1 : 0;
    }
}

static void store_op(gui_store_io *io, uint32_t op) {
    g_memset(io, 0, sizeof(*io));
    io->op = op;
    (void)gui_store(io);
}

/* 入口ゲート (ゲストアカウントはシェル側で拒否される)。
 * 拒否されたら状態欄を取り込んで 1 を返す。 */
static int gate(void) {
    gui_store_io io;
    store_op(&io, GUI_STORE_GATE);
    if (io.refused) {
        set_status(io.status);
        return 1;
    }
    return 0;
}

static void load_catalog(void) {
    gui_store_io io;
    store_op(&io, GUI_STORE_GET_CATALOG);
    apply_io(&io);
}

static void load_apps(void) {
    gui_store_io io;
    store_op(&io, GUI_STORE_APP_LIST);
    app_count = (int)io.app_count;
    if (app_count > APP_MAX) {
        app_count = APP_MAX;
    }
    for (int i = 0; i < app_count; i++) {
        gui_store_io it;
        g_memset(&it, 0, sizeof(it));
        it.op = GUI_STORE_APP_LIST;
        it.index = (uint32_t)i;
        (void)gui_store(&it);
        copy_str(app_names[i], sizeof(app_names[i]), it.app_name);
        app_states[i] = (uint8_t)it.app_state;
    }
    if (app_sel >= app_count) {
        app_sel = app_count > 0 ? app_count - 1 : 0;
    }
}

/* サーバー設定フォームを開く (現在の設定はシェル側が
 * 読み、ログもシェル側が出す)。 */
static void srv_open(void) {
    gui_store_io io;
    store_op(&io, GUI_STORE_SERVER_GET);
    copy_str(srv_host, sizeof(srv_host), io.host);
    copy_str(srv_port, sizeof(srv_port), io.port);
    copy_str(srv_base, sizeof(srv_base), io.base);
    srv_field = 0;
    srv_mode = 1;
}

static void srv_save(void) {
    gui_store_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_STORE_SERVER_SAVE;
    copy_str(io.host, sizeof(io.host), srv_host);
    copy_str(io.port, sizeof(io.port), srv_port);
    copy_str(io.base, sizeof(io.base), srv_base);
    (void)gui_store(&io);
    set_status(io.status);
    if (io.saved) {
        srv_mode = 0;
    }
}

/* フォームのキー (内蔵版 store_srv_key と同じ)。 */
static void srv_key(int c) {
    if (c == '\t') {
        srv_field = (srv_field + 1) % 4;
        return;
    }
    if (c == '\n' || c == '\r') {
        if (srv_field == 3) {
            srv_save();
        } else {
            srv_field++;
        }
        return;
    }
    char *buf = NULL;
    size_t cap = 0;
    if (srv_field == 0) {
        buf = srv_host;
        cap = sizeof(srv_host);
    } else if (srv_field == 1) {
        buf = srv_port;
        cap = sizeof(srv_port);
    } else if (srv_field == 2) {
        buf = srv_base;
        cap = sizeof(srv_base);
    }
    if (buf == NULL) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        size_t n = g_strlen(buf);
        if (n > 0) {
            buf[n - 1] = '\0';
        }
        return;
    }
    if (c >= 32 && c < 127) {
        size_t n = g_strlen(buf);
        if (n + 1 < cap) {
            buf[n] = (char)c;
            buf[n + 1] = '\0';
        }
    }
}

static void on_key(int c) {
    if (srv_mode) {
        if (c == 0x1B) { /* Esc: フォームを取り消す */
            srv_mode = 0;
            return;
        }
        if (gate()) {
            return;
        }
        srv_key(c);
        return;
    }
    if (c == 0x1B) { /* Esc: 終わってターミナルへ戻る */
        gui_exit(0);
    }
    /* 入口ゲート (内蔵版 store_handle_key の先頭と同じ)。 */
    if (gate()) {
        return;
    }
    if (c == 'a' || c == 'A') {
        view_apps = !view_apps;
        gui_log(view_apps ? "store-ui: device apps"
                          : "store-ui: catalog");
        if (view_apps) {
            load_apps();
        }
        return;
    }
    if (view_apps) {
        if (c == KEY_UP) {
            if (app_sel > 0) {
                app_sel--;
            }
        } else if (c == KEY_DOWN) {
            if (app_sel + 1 < app_count) {
                app_sel++;
            }
        } else if (c == '\n' || c == '\r') {
            gui_store_io io;
            g_memset(&io, 0, sizeof(io));
            io.op = GUI_STORE_APP_TOGGLE;
            io.index = (uint32_t)app_sel;
            (void)gui_store(&io);
            if (!io.refused && app_sel < app_count) {
                app_states[app_sel] = (uint8_t)io.app_state;
            }
            set_status(io.status);
        }
        return;
    }
    if (c == 'o') {
        srv_open();
        return;
    }
    if (c == KEY_UP) {
        if (sel > 0) {
            sel--;
        }
        return;
    }
    if (c == KEY_DOWN) {
        if (sel + 1 < cat_count) {
            sel++;
        }
        return;
    }
    if (c == 'r') {
        gui_store_io io;
        store_op(&io, GUI_STORE_REFRESH);
        apply_io(&io);
        return;
    }
    if (c == 'i') {
        if (sel < cat_count) {
            gui_store_io io;
            g_memset(&io, 0, sizeof(io));
            io.op = GUI_STORE_INSTALL;
            io.index = (uint32_t)sel;
            (void)gui_store(&io);
            apply_io(&io);
        }
        return;
    }
    if (c == 'u') {
        if (sel < cat_count) {
            gui_store_io io;
            g_memset(&io, 0, sizeof(io));
            io.op = GUI_STORE_UNINSTALL;
            io.index = (uint32_t)sel;
            (void)gui_store(&io);
            apply_io(&io);
        }
        return;
    }
}

static void on_click(int x, int y) {
    /* 内蔵版はフォーム中と端末内アプリビューでは
     * クリックを扱わない。 */
    if (srv_mode || view_apps) {
        return;
    }
    int cell_h = (int)g_theme.cell_h;
    if (cat_count == 0) {
        int by = Y0 + 4 * cell_h;
        if (y >= by && y < by + cell_h + 6) {
            if (x >= btn_x[0] && x < btn_x[0] + btn_w[0]) {
                /* 内蔵版はこのボタンだけゲートを通さず
                 * 直接フォームを開く。 */
                srv_open();
                return;
            }
            if (x >= btn_x[1] && x < btn_x[1] + btn_w[1]) {
                /* 'r' キーと同じ経路 (ゲートを通る)。 */
                if (!gate()) {
                    gui_store_io io;
                    store_op(&io, GUI_STORE_REFRESH);
                    apply_io(&io);
                }
                return;
            }
        }
        return;
    }
    for (int i = 0; i < cat_count; i++) {
        if (x >= tile_btn_x[i] && x < tile_btn_x[i] + tile_btn_w[i] &&
            y >= tile_btn_y[i] && y < tile_btn_y[i] + cell_h) {
            sel = i;
            /* 内蔵版は '\n' を送る (入口ゲートだけが効く)。 */
            (void)gate();
            return;
        }
        int tx = X0 + (i % 3) * 240;
        int ty = Y0 + 2 * cell_h + (i / 3) * 76;
        if (x >= tx && x < tx + 228 && y >= ty && y < ty + 68) {
            sel = i;
            return;
        }
    }
}

/* FK_APP のアイコン (内蔵版 draw_file_icon と同じ)。 */
static void draw_app_icon(uint32_t x, uint32_t y, int s) {
    int u = s / 16;
    if (u < 1) {
        u = 1;
    }
    uint32_t page = rgb(0xF2F4F8);
    uint32_t edge = rgb(0x8A94A6);
    gui_fill(x + (uint32_t)(2 * u), y, (uint32_t)(12 * u),
             (uint32_t)s, page);
    gui_fill(x + (uint32_t)(2 * u), y, (uint32_t)(12 * u),
             (uint32_t)u, edge);
    gui_fill(x + (uint32_t)(2 * u), y + (uint32_t)(15 * u),
             (uint32_t)(12 * u), (uint32_t)u, edge);
    gui_fill(x + (uint32_t)(2 * u), y + (uint32_t)(2 * u),
             (uint32_t)(12 * u), (uint32_t)(12 * u),
             rgb(0x4CC2FF));
    gui_fill(x + (uint32_t)(2 * u), y + (uint32_t)(2 * u),
             (uint32_t)(12 * u), (uint32_t)(3 * u),
             rgb(0x2B7CD3));
    gui_fill(x + (uint32_t)(7 * u), y + (uint32_t)(8 * u),
             (uint32_t)(3 * u), (uint32_t)(3 * u), rgb(0xFFFFFF));
}

static void draw(void) {
    gui_theme_refresh();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int cell_h = (int)g_theme.cell_h;
    uint32_t title_px = g_theme.aa_body_px + 16;
    uint32_t caption_px = g_theme.aa_body_px * 3 / 4;
    gui_clear(bg);
    gui_text_aa_b(X0, Y0,
                  L("Prism Store - signed apps only",
                    "Prism Store - 署名済みアプリのみ"),
                  acc, (int32_t)bg, title_px, 1);
    if (srv_mode) {
        static const char *const labels_en[3] = {
            "Server host:", "Port:", "Base path:"};
        static const char *const labels_ja[3] = {
            "サーバーホスト:", "ポート:", "ベースパス:"};
        const char *bufs[3] = {srv_host, srv_port, srv_base};
        for (int f = 0; f < 3; f++) {
            gui_text_small(X0,
                           (uint32_t)(Y0 + (2 + f) * cell_h),
                           LANG_JA ? labels_ja[f] : labels_en[f],
                           srv_field == f ? acc : fg,
                           (int32_t)bg);
            char val[80];
            size_t vp = 0;
            while (bufs[f][vp] != '\0' && vp + 1 < sizeof(val)) {
                val[vp] = bufs[f][vp];
                vp++;
            }
            if (srv_field == f && vp + 1 < sizeof(val)) {
                val[vp++] = '_';
            }
            val[vp] = '\0';
            gui_text_small(X0 + 240,
                           (uint32_t)(Y0 + (2 + f) * cell_h), val,
                           fg, (int32_t)bg);
        }
        if (srv_field == 3) {
            gui_text_small(X0, (uint32_t)(Y0 + 6 * cell_h),
                           L("[ Save ]", "[ 保存 ]"), rgb(0xFFFFFF),
                           (int32_t)acc);
        } else {
            gui_text_small(X0, (uint32_t)(Y0 + 6 * cell_h),
                           L("[ Save ]", "[ 保存 ]"), fg,
                           (int32_t)bg);
        }
        gui_text_small(X0, (uint32_t)(Y0 + 8 * cell_h),
                       L("Tab = next field, Esc = cancel",
                         "Tab = 次の欄、Esc = 中止"),
                       dim, (int32_t)bg);
        if (status[0] != '\0') {
            gui_text_small(X0, (uint32_t)(Y0 + 22 * cell_h),
                           status, acc, (int32_t)bg);
        }
        return;
    }
    if (view_apps) {
        /* 端末内アプリの一覧 (標準アプリの管理)。 */
        for (int i = 0; i < app_count; i++) {
            char line[128];
            size_t p = 0;
            const char *nm = app_names[i];
            while (*nm != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *nm++;
            }
            const char *st = app_states[i] == 0
                ? L("  [system]", "  [システム]")
                : (app_states[i] == 2
                       ? L("  [removed]", "  [取り外し済み]")
                       : L("  [installed]", "  [導入済み]"));
            while (*st != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *st++;
            }
            line[p] = '\0';
            uint32_t py = (uint32_t)(Y0 + (i + 2) * cell_h);
            if (i == app_sel) {
                gui_text_small(X0, py, line, rgb(0xFFFFFF),
                               (int32_t)acc);
            } else if (gui_hover(X0, (int)py,
                                 (int)g_theme.surf_w - 16,
                                 cell_h)) {
                gui_fill(X0, py, g_theme.surf_w - 16,
                         (uint32_t)cell_h, g_theme.hover);
                gui_text_small(X0, py, line, fg,
                               (int32_t)g_theme.hover);
            } else {
                gui_text_small(X0, py, line, fg, (int32_t)bg);
            }
        }
        gui_text_small(
            X0, (uint32_t)(Y0 + (APP_MAX + 3) * cell_h),
            L("Enter = install / remove  A = store catalog",
              "Enter = 導入 / 取り外し  A = ストアカタログ"),
            dim, (int32_t)bg);
        if (status[0] != '\0') {
            gui_text_small(X0, (uint32_t)(Y0 + 22 * cell_h),
                           status, acc, (int32_t)bg);
        }
        return;
    }
    /* カタログはタイル表示: アイコン+名前+バージョン+
     * 導入ボタン。 */
    for (int i = 0; i < cat_count; i++) {
        uint32_t tx = (uint32_t)(X0 + (i % 3) * 240);
        uint32_t ty = (uint32_t)(Y0 + 2 * cell_h + (i / 3) * 76);
        int is_sel = i == sel;
        int inst = cat_inst[i] != 0;
        uint32_t tile_face = g_theme.card;
        if (is_sel) {
            tile_face = g_theme.title_bg;
        } else if (gui_hover((int)tx, (int)ty, 228, 68)) {
            tile_face = g_theme.hover;
        }
        gui_fill_round(tx, ty, 228, 68, UI_R_CTL, tile_face);
        gui_stroke_round(tx, ty, 228, 68, UI_R_CTL,
                         is_sel ? acc : g_theme.border);
        draw_app_icon(tx + 10, ty + 10, 32);
        gui_text_small(tx + 52, ty + 8, cat_names[i], fg,
                       (int32_t)tile_face);
        gui_text_aa(tx + 52, ty + 8 + (uint32_t)cell_h,
                    cat_vers[i], dim, (int32_t)tile_face,
                    caption_px);
        const char *ib = inst ? L("Installed", "導入済み")
                              : L("Install", "導入");
        uint32_t iw = gui_text_aa_w(ib, g_theme.aa_body_px) + 16;
        tile_btn_x[i] = (int)(tx + 228 - iw - 8);
        tile_btn_y[i] = (int)(ty + 38);
        tile_btn_w[i] = (int)iw;
        uint32_t btn_face = inst ? g_theme.title_bg : acc;
        gui_fill_round(tx + 228 - iw - 8, ty + 38, iw,
                       (uint32_t)(cell_h - 2), UI_R_CTL, btn_face);
        gui_text_small(tx + 228 - iw, ty + 37, ib,
                       inst ? dim : rgb(0xFFFFFF),
                       (int32_t)btn_face);
    }
    if (cat_count == 0) {
        /* 未設定時の案内とボタン。 */
        gui_text_small(X0, (uint32_t)(Y0 + 2 * cell_h),
                       L("No catalog yet. Set the server, then "
                         "fetch the catalog.",
                         "カタログがまだありません。サーバーを設定してからカタログを取得してください"),
                       fg, (int32_t)bg);
        static const char *const eb_en[2] = {"Server settings",
                                             "Fetch catalog"};
        static const char *const eb_ja[2] = {"サーバー設定",
                                             "カタログ取得"};
        uint32_t bx = X0;
        uint32_t by = (uint32_t)(Y0 + 4 * cell_h);
        for (int i = 0; i < 2; i++) {
            const char *s = LANG_JA ? eb_ja[i] : eb_en[i];
            uint32_t bw = gui_text_aa_w(s, g_theme.aa_body_px) +
                          18;
            btn_x[i] = (int)bx;
            btn_w[i] = (int)bw;
            uint32_t face = acc;
            if (i == 1) {
                face = gui_hover((int)bx, (int)by, (int)bw,
                                 cell_h + 6)
                           ? g_theme.hover
                           : g_theme.title_bg;
            }
            gui_fill_round(bx, by, bw, (uint32_t)(cell_h + 6),
                           UI_R_CTL, face);
            gui_text_small(bx + 9, by + 2, s,
                           i == 0 ? rgb(0xFFFFFF) : fg,
                           (int32_t)face);
            bx += bw + 10;
        }
    }
    if (status[0] != '\0') {
        gui_text_small(X0, (uint32_t)(Y0 + 22 * cell_h), status,
                       acc, (int32_t)bg);
    }
}

void app_main(void) {
    gui_log("store: isolated app started");
    load_catalog();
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
