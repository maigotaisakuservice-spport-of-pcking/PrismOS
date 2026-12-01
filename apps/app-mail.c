/* メール (分離版・委譲型)。
 * メッセージ実体・フォルダ対応表・設定・ネットワーク
 * 送受信はシェル側に残し、このゲストはフォルダ選択・
 * 一覧・閲覧・作成・設定フォームの編集などの UI 状態
 * だけを持つ (GUI_MAIL システムコール経由)。パスワード
 * はゲストへ渡らない: 設定取得では保存済みかどうか
 * だけが返り、保存時に新しいパスワードが空ならシェル
 * 側が既存値を保持する。作成画面の日本語入力はメモ等
 * と同じ IME ブリッジ (シェル側エンジン) を使う。
 * 描画と操作は内蔵版 (draw_mail / draw_mail_setup と
 * そのキー・クリック処理) の写し。 */
#include "guilib.h"

#define X0 8
#define Y0 8
#define FOLDER_W 128
#define LIST_ROW 40

static int cell_h(void) { return (int)g_theme.cell_h; }
static int surf_w(void) { return (int)g_theme.surf_w; }
static int surf_h(void) { return (int)g_theme.surf_h; }
static int text_rows(void) {
    return (surf_h() - 16) / cell_h();
}
static int px_body(void) { return (int)g_theme.aa_body_px; }
static int px_caption(void) { return px_body() * 3 / 4; }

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

static int str_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return a[i] == b[i];
}

/* UTF-8 の 1 コードポイントを取り出す (文書と同じ)。 */
static size_t u8_decode(const char *s, uint32_t *cp) {
    const uint8_t *u = (const uint8_t *)s;
    if (u[0] < 0x80) {
        *cp = u[0];
        return 1;
    }
    if ((u[0] & 0xE0) == 0xC0 && u[1] != 0) {
        *cp = ((uint32_t)(u[0] & 0x1F) << 6) | (u[1] & 0x3F);
        return 2;
    }
    if ((u[0] & 0xF0) == 0xE0 && u[1] != 0 && u[2] != 0) {
        *cp = ((uint32_t)(u[0] & 0x0F) << 12) |
              ((uint32_t)(u[1] & 0x3F) << 6) | (u[2] & 0x3F);
        return 3;
    }
    if ((u[0] & 0xF8) == 0xF0 && u[1] != 0 && u[2] != 0 &&
        u[3] != 0) {
        *cp = ((uint32_t)(u[0] & 0x07) << 18) |
              ((uint32_t)(u[1] & 0x3F) << 12) |
              ((uint32_t)(u[2] & 0x3F) << 6) | (u[3] & 0x3F);
        return 4;
    }
    *cp = u[0];
    return 1;
}

/* 幅に収まるようコードポイント境界で切り詰める
 * (内蔵版の aa_truncate と同じ作法、省略記号なし)。 */
static void truncate_w(char *s, int max_w, int px, int bold) {
    if (max_w < 0) {
        max_w = 0;
    }
    int w = 0;
    size_t i = 0;
    while (s[i] != '\0') {
        uint32_t cp;
        size_t n = u8_decode(s + i, &cp);
        char tmp[8];
        for (size_t k = 0; k < n; k++) {
            tmp[k] = s[i + k];
        }
        tmp[n] = '\0';
        int cw = (int)gui_text_aa_w_b(tmp, (uint32_t)px, bold);
        if (w + cw > max_w) {
            break;
        }
        w += cw;
        i += n;
    }
    s[i] = '\0';
}

/* ---- UI 状態 (ゲスト保持) ---- */
static int loaded;
static int configured;
static int setup_mode;
static int setup_field; /* 0..12 (内蔵版と同じ並び) */
static char s_from[96];
static char s_smtp_host[64];
static char s_smtp_port[8];
static char s_pop3_host[64];
static char s_pop3_port[8];
static char s_imap_host[64];
static char s_imap_port[8];
static char s_user[64];
static char s_pass[64]; /* 入力中だけ保持 (保存で送る) */
static int s_tls;       /* bit0 SMTP, bit1 POP3, bit2 IMAP */
static int pass_stored;
static char setup_status[96];
static int save_btn_x, save_btn_w, save_btn_y;

static char folder[24];
static char folders[GUI_MAIL_FOLDERS][24];
static int folder_count;
static char filter_s[48];
static int list_count;
static int selected;
static int viewing; /* -1 = 一覧 */
static int view_scroll;
static int list_top;

static int composing;
static int c_field; /* 0 To, 1 件名， 2 本文， 3 添付, 4 送信 */
static char c_to[96];
static char c_subject[96];
static char c_attach[32];
static char c_body[4096];
static size_t c_body_len;

static int move_mode;
static char move_buf[24];
static size_t move_len;
static int search_mode;
static char search_buf[48];
static size_t search_len;

static char status[96];

/* 閲覧テキストのキャッシュ (位置が変わったら取り直す)。 */
static char view_text[GUI_MAIL_TEXT_MAX + 1];
static int view_index; /* -1 = 無効 */
static char view_name[64];

/* 描画中に記録するツールバーの当たり判定。 */
static int btn_x[5];
static int btn_w[5];

/* ---- IME (メモと同じブリッジの使い方) ---- */
static gui_ime_io ime;
static int ime_panel_x, ime_panel_y, ime_panel_w;
static int ime_panel_rows;

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

/* IME にキーを渡す。確定文字列は作成中の項目へ足す
 * (内蔵版の mail_insert_text と同じ: 件名と本文だけ)。 */
static void insert_text(const char *s) {
    if (c_field == 1) {
        size_t cur = g_strlen(c_subject);
        while (*s != '\0' && cur + 1 < sizeof(c_subject)) {
            c_subject[cur++] = *s++;
        }
        c_subject[cur] = '\0';
    } else if (c_field == 2) {
        while (*s != '\0' && c_body_len + 1 < sizeof(c_body)) {
            c_body[c_body_len++] = *s++;
        }
        c_body[c_body_len] = '\0';
    }
}

static int ime_feed_key(int c) {
    if (!ime.on) {
        return 0;
    }
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        insert_text(ime.commit);
    }
    int used = ime.consumed != 0;
    ime_query();
    return used;
}

/* ---- GUI_MAIL の呼び出し ---- */
static void mail_io_init(gui_mail_io *io, uint32_t op) {
    g_memset(io, 0, sizeof(*io));
    io->op = op;
    copy_str(io->folder, sizeof(io->folder), folder);
    copy_str(io->filter, sizeof(io->filter), filter_s);
}

static void refresh_list(void) {
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_LIST);
    if (gui_mail(&io) == 0) {
        list_count = (int)io.count;
        copy_str(status, sizeof(status), io.status);
    }
    if (selected >= list_count) {
        selected = list_count - 1;
    }
    if (selected < 0) {
        selected = 0;
    }
    if (viewing >= list_count) {
        viewing = -1;
    }
    /* フォルダ一覧も取り直す (移動で新しいフォルダが
     * できていることがある。内蔵版は描画のたびに数える)。 */
    {
        gui_mail_io st;
        mail_io_init(&st, GUI_MAIL_GET_STATE);
        if (gui_mail(&st) == 0) {
            int nn = (int)st.count;
            if (nn > GUI_MAIL_FOLDERS) {
                nn = GUI_MAIL_FOLDERS;
            }
            folder_count = nn;
            for (int i = 0; i < nn; i++) {
                copy_str(folders[i], sizeof(folders[i]),
                         st.folders[i]);
            }
        }
    }
}

static void setup_open(void);

/* 起動時の初期同期: フォルダ一覧と設定状態を取り、
 * シェル側が設定フォームを開いていれば追随する。 */
static void sync_initial(void) {
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_GET_STATE);
    io.folder[0] = '\0';
    if (gui_mail(&io) == 0) {
        configured = io.configured != 0;
        folder_count = (int)io.count;
        if (folder_count > GUI_MAIL_FOLDERS) {
            folder_count = GUI_MAIL_FOLDERS;
        }
        for (int i = 0; i < folder_count; i++) {
            copy_str(folders[i], sizeof(folders[i]),
                     io.folders[i]);
        }
        copy_str(folder, sizeof(folder), io.folder);
        copy_str(status, sizeof(status), io.status);
        if (io.setup_mode) {
            setup_open();
        }
    }
    refresh_list();
}

static void setup_open(void) {
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_SETUP_GET);
    if (gui_mail(&io) != 0) {
        return;
    }
    copy_str(s_from, sizeof(s_from), io.s_from);
    copy_str(s_smtp_host, sizeof(s_smtp_host), io.s_smtp_host);
    copy_str(s_smtp_port, sizeof(s_smtp_port), io.s_smtp_port);
    copy_str(s_pop3_host, sizeof(s_pop3_host), io.s_pop3_host);
    copy_str(s_pop3_port, sizeof(s_pop3_port), io.s_pop3_port);
    copy_str(s_imap_host, sizeof(s_imap_host), io.s_imap_host);
    copy_str(s_imap_port, sizeof(s_imap_port), io.s_imap_port);
    copy_str(s_user, sizeof(s_user), io.s_user);
    s_pass[0] = '\0'; /* パスワードは受け取らない */
    s_tls = (int)io.tls;
    pass_stored = io.pass_stored != 0;
    configured = io.configured != 0;
    copy_str(setup_status, sizeof(setup_status), io.status);
    setup_field = 0;
    setup_mode = 1;
}

static void setup_save(void) {
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_SETUP_SAVE);
    copy_str(io.s_from, sizeof(io.s_from), s_from);
    copy_str(io.s_smtp_host, sizeof(io.s_smtp_host),
             s_smtp_host);
    copy_str(io.s_smtp_port, sizeof(io.s_smtp_port),
             s_smtp_port);
    copy_str(io.s_pop3_host, sizeof(io.s_pop3_host),
             s_pop3_host);
    copy_str(io.s_pop3_port, sizeof(io.s_pop3_port),
             s_pop3_port);
    copy_str(io.s_imap_host, sizeof(io.s_imap_host),
             s_imap_host);
    copy_str(io.s_imap_port, sizeof(io.s_imap_port),
             s_imap_port);
    copy_str(io.s_user, sizeof(io.s_user), s_user);
    copy_str(io.s_pass, sizeof(io.s_pass), s_pass);
    io.tls = (uint32_t)s_tls;
    if (gui_mail(&io) != 0) {
        return;
    }
    copy_str(setup_status, sizeof(setup_status), io.status);
    configured = io.configured != 0;
    if (io.saved) {
        setup_mode = 0;
        s_pass[0] = '\0';
        sync_initial();
    }
}

static void setup_cancel(void) {
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_SETUP_CANCEL);
    (void)gui_mail(&io);
    setup_mode = 0;
    s_pass[0] = '\0';
}

static void do_receive(void) {
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_RECEIVE);
    if (gui_mail(&io) == 0) {
        copy_str(status, sizeof(status), io.status);
    }
    refresh_list();
}

static void do_send(void) {
    static char bodybuf[GUI_MAIL_BODY_MAX + 1];
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_SEND);
    copy_str(io.to, sizeof(io.to), c_to);
    copy_str(io.subject, sizeof(io.subject), c_subject);
    copy_str(io.attach, sizeof(io.attach), c_attach);
    size_t bl = c_body_len;
    if (bl > GUI_MAIL_BODY_MAX) {
        bl = GUI_MAIL_BODY_MAX;
    }
    for (size_t i = 0; i < bl; i++) {
        bodybuf[i] = c_body[i];
    }
    bodybuf[bl] = '\0';
    io.buf = (uint64_t)(uintptr_t)bodybuf;
    io.len = (uint32_t)bl;
    io.cap = (uint32_t)bl;
    if (gui_mail(&io) != 0) {
        return;
    }
    copy_str(status, sizeof(status), io.status);
    if (io.sent) {
        composing = 0;
        refresh_list();
    }
}

static void do_reply(int forward) {
    static char bodybuf[GUI_MAIL_TEXT_MAX + 1];
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_REPLY);
    io.index = (uint32_t)viewing;
    io.forward = forward ? 1u : 0u;
    io.buf = (uint64_t)(uintptr_t)bodybuf;
    io.cap = GUI_MAIL_TEXT_MAX;
    if (gui_mail(&io) != 0) {
        return;
    }
    copy_str(c_to, sizeof(c_to), io.to);
    copy_str(c_subject, sizeof(c_subject), io.subject);
    size_t n = io.len;
    if (n > sizeof(c_body) - 1) {
        n = sizeof(c_body) - 1;
    }
    for (size_t i = 0; i < n; i++) {
        c_body[i] = bodybuf[i];
    }
    c_body_len = n;
    c_body[c_body_len] = '\0';
    c_attach[0] = '\0';
    c_field = (int)io.field;
    composing = 1;
    viewing = -1;
}

static void do_move(void) {
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_MOVE);
    io.index = (uint32_t)selected;
    copy_str(io.name, sizeof(io.name), move_buf);
    if (gui_mail(&io) == 0) {
        copy_str(status, sizeof(status), io.status);
    }
    refresh_list();
}

static void do_delete(void) {
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_DELETE);
    io.index = (uint32_t)selected;
    if (gui_mail(&io) == 0) {
        copy_str(status, sizeof(status), io.status);
    }
    view_index = -1;
    refresh_list();
}

/* 閲覧テキストを取り直す (位置が変わったときだけ)。 */
static void fetch_view(void) {
    static char vbuf[GUI_MAIL_TEXT_MAX + 1];
    if (viewing < 0) {
        view_index = -1;
        return;
    }
    if (view_index == viewing) {
        return;
    }
    gui_mail_io io;
    mail_io_init(&io, GUI_MAIL_GET_VIEW);
    io.index = (uint32_t)viewing;
    io.buf = (uint64_t)(uintptr_t)vbuf;
    io.cap = GUI_MAIL_TEXT_MAX;
    if (gui_mail(&io) != 0) {
        return;
    }
    size_t n = io.len;
    if (n > GUI_MAIL_TEXT_MAX) {
        n = GUI_MAIL_TEXT_MAX;
    }
    for (size_t i = 0; i < n; i++) {
        view_text[i] = vbuf[i];
    }
    view_text[n] = '\0';
    copy_str(view_name, sizeof(view_name), io.name);
    view_index = viewing;
}

/* ---- 描画 ---- */

/* 1 コードポイントの AA アドバンス (px, 太字指定)。 */
static int cp_adv(const char *s, size_t n, int px, int bold) {
    char tmp[8];
    if (n > 4) {
        n = 4;
    }
    for (size_t k = 0; k < n; k++) {
        tmp[k] = s[k];
    }
    tmp[n] = '\0';
    return (int)gui_text_aa_w_b(tmp, (uint32_t)px, bold);
}

/* text の pos から 1 表示行を取り出す (内蔵版の折り返し
 * と同じ: 実アドバンスで測り、収まらなければ手前で
 * 切る)。行のバイト数を返し、次の開始位置を *next に
 * 入れる (改行は消費しない)。 */
static size_t wrap_span(const char *text, size_t len, size_t pos,
                        int wrap_w, int px, int bold,
                        size_t *next) {
    size_t ls = pos;
    int x = 0;
    int has = 0;
    while (pos < len && text[pos] != '\n') {
        uint32_t cp;
        size_t nb = u8_decode(text + pos, &cp);
        int adv = cp_adv(text + pos, nb, px, bold);
        if (x + adv > wrap_w && has) {
            break;
        }
        x += adv;
        has = 1;
        pos += nb;
    }
    *next = pos;
    return pos - ls;
}

static void draw_line_range(int x, int y, const char *s, size_t n,
                            uint32_t fg, int32_t bg, int px,
                            int bold) {
    char buf[512];
    if (n > sizeof(buf) - 1) {
        n = sizeof(buf) - 1;
    }
    for (size_t i = 0; i < n; i++) {
        buf[i] = s[i];
    }
    buf[n] = '\0';
    gui_text_aa_b((uint32_t)x, (uint32_t)y, buf, fg, bg,
                  (uint32_t)px, bold);
}

/* IME 候補パネル (メモと同じ描画)。 */
static void draw_ime_panel(void) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active) {
        return;
    }
    int pxb = px_body();
    int ncand = (int)ime.cand_count;
    uint32_t w = gui_text_aa_w(ime.display, (uint32_t)pxb) +
                 (uint32_t)(8 * (int)g_theme.cell_w);
    for (int i = 0; i < ncand; i++) {
        uint32_t cw = gui_text_aa_w(ime.cand[i], (uint32_t)pxb) +
                      (uint32_t)(8 * (int)g_theme.cell_w);
        if (cw > w) {
            w = cw;
        }
    }
    uint32_t maxw = g_theme.surf_w > 24 ? g_theme.surf_w - 24 : w;
    if (w > maxw) {
        w = maxw;
    }
    int rows = 1 + ncand;
    uint32_t h = (uint32_t)(rows * cell_h()) + 8;
    int px = X0;
    int py = Y0 + (text_rows() - 1) * cell_h() - (int)h - 2;
    if (py < 0) {
        py = 0;
    }
    uint32_t panel = g_theme.title_bg;
    uint32_t acc = g_theme.accent;
    gui_fill((uint32_t)px, (uint32_t)py, w, h, panel);
    gui_fill((uint32_t)px, (uint32_t)py, w, 2, acc);
    gui_fill((uint32_t)px, (uint32_t)(py + (int)h - 2), w, 2, acc);
    gui_fill((uint32_t)px, (uint32_t)py, 2, h, acc);
    gui_fill((uint32_t)(px + (int)w - 2), (uint32_t)py, 2, h, acc);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime.display, 0xFFFFFF, (int32_t)panel);
    uint32_t dw = gui_text_aa_w(ime.display, (uint32_t)pxb);
    gui_fill((uint32_t)(px + 8),
             (uint32_t)(py + 4 + cell_h() - 3), dw, 2, acc);
    for (int i = 0; i < ncand; i++) {
        int ry = py + 4 + (i + 1) * cell_h();
        int sel = i == (int)ime.cand_index;
        if (sel) {
            gui_fill((uint32_t)(px + 3), (uint32_t)ry, w - 6,
                     (uint32_t)cell_h(), acc);
        }
        char line[96];
        size_t lp = 0;
        line[lp++] = (char)('1' + i);
        line[lp++] = ' ';
        size_t cp = 0;
        while (ime.cand[i][cp] != '\0' && lp + 1 < sizeof(line)) {
            line[lp++] = ime.cand[i][cp++];
        }
        line[lp] = '\0';
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry, line,
                       sel ? 0xFFFFFFu : g_theme.text,
                       sel ? (int32_t)acc : (int32_t)panel);
    }
    ime_panel_x = px;
    ime_panel_y = py;
    ime_panel_w = (int)w;
    ime_panel_rows = ncand;
}

static const char *setup_label(int f) {
    switch (f) {
    case 0:
        return L("From address", "差出人アドレス");
    case 1:
        return L("SMTP host", "SMTP ホスト");
    case 2:
        return L("SMTP port", "SMTP ポート");
    case 3:
        return L("POP3 host", "POP3 ホスト");
    case 4:
        return L("POP3 port", "POP3 ポート");
    case 5:
        return L("IMAP host (optional)", "IMAP ホスト (任意)");
    case 6:
        return L("IMAP port", "IMAP ポート");
    case 7:
        return L("User name", "ユーザ名");
    case 8:
        return L("Password", "パスワード");
    case 9:
        return L("SMTP TLS", "SMTP TLS");
    case 10:
        return L("POP3 TLS", "POP3 TLS");
    default:
        return L("IMAP TLS", "IMAP TLS");
    }
}

static const char *setup_placeholder(int f) {
    switch (f) {
    case 1:
    case 3:
    case 5:
        return L("mail.example.jp", "mail.example.jp");
    case 2:
        return "587";
    case 4:
        return "995";
    case 6:
        return "993";
    case 7:
        return L("user name", "ユーザ名");
    case 8:
        return L("password", "パスワード");
    default:
        return L("you@example.jp", "you@example.jp");
    }
}

static char *setup_buf(int f, size_t *cap) {
    switch (f) {
    case 0:
        *cap = sizeof(s_from);
        return s_from;
    case 1:
        *cap = sizeof(s_smtp_host);
        return s_smtp_host;
    case 2:
        *cap = sizeof(s_smtp_port);
        return s_smtp_port;
    case 3:
        *cap = sizeof(s_pop3_host);
        return s_pop3_host;
    case 4:
        *cap = sizeof(s_pop3_port);
        return s_pop3_port;
    case 5:
        *cap = sizeof(s_imap_host);
        return s_imap_host;
    case 6:
        *cap = sizeof(s_imap_port);
        return s_imap_port;
    case 7:
        *cap = sizeof(s_user);
        return s_user;
    default:
        *cap = sizeof(s_pass);
        return s_pass;
    }
}

static void draw_setup(void) {
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = cell_h();
    int rows = text_rows();
    gui_text_small(X0, Y0, L("Mail - Account setup", "メール - アカウント設定"),
                   acc, (int32_t)bg);
    gui_text_small(X0, Y0 + ch,
                   L("Enter the settings from your mail provider. Ports: 0 = default.", "プロバイダの案内どおりに入力してください。ポート 0 = 標準"),
                   dim, (int32_t)bg);
    int labw = 0;
    for (int f = 0; f < 12; f++) {
        int w = (int)gui_text_aa_w(setup_label(f),
                                   (uint32_t)px_body());
        if (w > labw) {
            labw = w;
        }
    }
    int fx = X0 + labw + 16;
    for (int f = 0; f < 12; f++) {
        int ry = Y0 + (3 + f) * ch;
        int foc = setup_field == f;
        gui_text_small(X0, ry, setup_label(f),
                       foc ? acc : dim, (int32_t)bg);
        if (f != 5 && f != 6) {
            gui_text_small(X0 + labw + 2, ry, "*", acc,
                           (int32_t)bg);
        }
        if (f >= 9) {
            int on = (s_tls >> (f - 9)) & 1;
            gui_fill_round((uint32_t)fx, (uint32_t)ry, 40, 20,
                           10, on ? acc : 0x3A4763u);
            gui_fill_round((uint32_t)(fx + (on ? 23 : 3)),
                           (uint32_t)(ry + 3), 14, 14, 7,
                           on ? 0xFFFFFFu : 0xC8D2E0u);
            gui_text_small(fx + 48, ry, on ? "on" : "off", fg,
                           (int32_t)bg);
            continue;
        }
        size_t cap;
        char *val0 = setup_buf(f, &cap);
        char val[160];
        size_t vp = 0;
        if (f == 8) {
            /* パスワードは伏せ字 (内蔵版と同じ)。 */
            while (val0[vp] != '\0' && vp + 1 < sizeof(val)) {
                val[vp++] = '*';
            }
        } else {
            while (val0[vp] != '\0' && vp + 1 < sizeof(val)) {
                val[vp] = val0[vp];
                vp++;
            }
        }
        if (foc && vp + 1 < sizeof(val)) {
            val[vp++] = '_';
        }
        val[vp] = '\0';
        int fw = surf_w() - fx - 24;
        if (fw > 430) {
            fw = 430;
        }
        if (fw < 40) {
            fw = 40;
        }
        gui_fill((uint32_t)fx, (uint32_t)ry, (uint32_t)fw,
                 (uint32_t)(ch - 2), bg);
        uint32_t bc = foc ? acc : dim;
        gui_fill((uint32_t)fx, (uint32_t)ry, (uint32_t)fw, 1, bc);
        gui_fill((uint32_t)fx, (uint32_t)(ry + ch - 3),
                 (uint32_t)fw, 1, bc);
        gui_fill((uint32_t)fx, (uint32_t)ry, 1,
                 (uint32_t)(ch - 2), bc);
        gui_fill((uint32_t)(fx + fw - 1), (uint32_t)ry, 1,
                 (uint32_t)(ch - 2), bc);
        if (vp == (size_t)(foc ? 1 : 0)) {
            gui_text_small(fx + 8, ry, setup_placeholder(f), dim,
                           (int32_t)bg);
        } else {
            gui_text_small(fx + 8, ry, val, fg, (int32_t)bg);
        }
    }
    {
        const char *sl = L("Save settings", "設定を保存");
        int sy = Y0 + 16 * ch;
        int bw = (int)gui_text_aa_w(sl, (uint32_t)px_body()) + 24;
        int foc = setup_field == 12;
        uint32_t face = foc ? acc
                            : (gui_hover(X0, sy, bw, ch + 4)
                                   ? g_theme.hover
                                   : g_theme.title_bg);
        gui_fill((uint32_t)X0, (uint32_t)sy, (uint32_t)bw,
                 (uint32_t)(ch + 4), face);
        gui_text_small(X0 + 12, sy + 2, sl,
                       foc ? 0xFFFFFFu : fg, (int32_t)face);
        save_btn_x = X0;
        save_btn_w = bw;
        save_btn_y = sy;
    }
    if (setup_status[0] != '\0') {
        gui_text_small(X0, Y0 + 17 * ch, setup_status,
                       0xC0392Bu, (int32_t)bg);
    }
    gui_text_small(X0, Y0 + (rows - 1) * ch,
                   L("Enter on TLS rows toggles, Esc = cancel", "TLS の行は Enter で切替、Esc = 中止"),
                   dim, (int32_t)bg);
}

/* 作成画面の 1 欄 (内蔵版 mail_draw_field の写し)。 */
static void compose_field(int row, const char *label,
                          const char *value, int active) {
    char line[256];
    size_t p = 0;
    while (*label != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *label++;
    }
    if (p + 1 < sizeof(line)) {
        line[p++] = ' ';
    }
    while (*value != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *value++;
    }
    if (active && p + 1 < sizeof(line)) {
        line[p++] = '_';
    }
    line[p] = '\0';
    gui_text_small(X0, Y0 + row * cell_h(), line,
                   active ? 0xFFFFFFu : g_theme.text,
                   active ? (int32_t)g_theme.accent : -1);
}

static void draw_compose(void) {
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = cell_h();
    int rows = text_rows();
    gui_text_small(X0, Y0, L("Mail - Compose", "メール - 作成"),
                   acc, (int32_t)bg);
    compose_field(2, L("To:", "宛先:"), c_to, c_field == 0);
    compose_field(3, L("Subject:", "件名:"), c_subject,
                  c_field == 1);
    compose_field(4, L("Attach:", "添付:"), c_attach,
                  c_field == 3);
    gui_text_small(X0, Y0 + 5 * ch, L("Body:", "本文:"),
                   c_field == 2 ? acc : dim, (int32_t)bg);
    {
        int wrap_w = surf_w() - 16;
        if (wrap_w < 40) {
            wrap_w = 40;
        }
        int row = 6;
        size_t pos = 0;
        size_t len = c_body_len;
        while (pos < len && row < rows - 3) {
            size_t next;
            size_t n = wrap_span(c_body, len, pos, wrap_w,
                                 px_body(), 0, &next);
            if (n > 0) {
                draw_line_range(X0, Y0 + row * ch, c_body + pos,
                                n, fg, (int32_t)bg, px_body(), 0);
            }
            pos = next;
            if (pos < len && c_body[pos] == '\n') {
                pos++;
            }
            row++;
        }
    }
    if (c_field == 4) {
        gui_text_small(X0, Y0 + (rows - 3) * ch,
                       L("[ Send ]", "[ 送信 ]"), 0xFFFFFF,
                       (int32_t)acc);
    } else {
        gui_text_small(X0, Y0 + (rows - 3) * ch,
                       L("[ Send ]", "[ 送信 ]"), fg,
                       (int32_t)bg);
    }
    gui_text_small(X0, Y0 + (rows - 1) * ch,
                   L("Tab = next field, Enter = newline / send, Esc = cancel", "Tab = 次の欄、Enter = 改行/送信、Esc = 中止"),
                   dim, (int32_t)bg);
}

static void draw_viewing(void) {
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = cell_h();
    int rows = text_rows();
    char header[96];
    size_t p = 0;
    const char *h = L("Viewing: ", "表示中: ");
    while (*h != '\0' && p + 1 < sizeof(header)) {
        header[p++] = *h++;
    }
    const char *nm = view_name;
    while (*nm != '\0' && p + 1 < sizeof(header)) {
        header[p++] = *nm++;
    }
    header[p] = '\0';
    gui_text_small(X0, Y0, header, acc, (int32_t)bg);
    int wrap_w = surf_w() - 16;
    if (wrap_w < 40) {
        wrap_w = 40;
    }
    size_t len = g_strlen(view_text);
    int row = 2;
    size_t pos = 0;
    int vline = 0;
    int more = 0;
    while (pos < len) {
        size_t next;
        size_t n = wrap_span(view_text, len, pos, wrap_w,
                             px_body(), 0, &next);
        if (vline >= view_scroll) {
            if (row >= rows - 1) {
                more = 1;
                break;
            }
            if (n > 0) {
                draw_line_range(X0, Y0 + row * ch,
                                view_text + pos, n, fg,
                                (int32_t)bg, px_body(), 0);
            }
            row++;
        }
        vline++;
        pos = next;
        if (pos < len && view_text[pos] == '\n') {
            pos++;
        }
    }
    if (more) {
        gui_text_aa(X0, Y0 + row * ch, "...", dim, (int32_t)bg,
                    (uint32_t)px_body());
    }
    gui_text_small(X0, Y0 + (rows - 1) * ch,
                   L("Up/Down = scroll, Esc = back to list", "上下 = スクロール、Esc = 一覧へ戻る"),
                   dim, (int32_t)bg);
}

static void draw_list(void) {
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = cell_h();
    int rows = text_rows();
    {
        char hdr[128];
        size_t p = 0;
        const char *pre = L("Mail [", "メール [");
        while (*pre != '\0' && p + 1 < sizeof(hdr)) {
            hdr[p++] = *pre++;
        }
        const char *f = folder;
        while (*f != '\0' && p + 1 < sizeof(hdr)) {
            hdr[p++] = *f++;
        }
        const char *post =
            L("] - Up/Down, Enter read, c compose, r receive, f folder, m move, d trash/delete, o settings", "] - 上下、Enter 読む、c 作成、r 受信、f フォルダ、m 移動、d ゴミ箱/削除、o 設定");
        while (*post != '\0' && p + 1 < sizeof(hdr)) {
            hdr[p++] = *post++;
        }
        hdr[p] = '\0';
        gui_text_small(X0, Y0, hdr, dim, (int32_t)bg);
    }
    if (move_mode) {
        char line[64];
        size_t p = 0;
        const char *pre = L("Move to folder: ", "フォルダへ移動: ");
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        const char *b = move_buf;
        while (*b != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *b++;
        }
        line[p] = '\0';
        gui_text_small(X0, Y0 + ch, line, acc, (int32_t)bg);
    } else {
        static const char *const mb_en[5] = {
            "Compose", "Receive", "Move", "Delete", "Settings"};
        static const char *const mb_ja[5] = {
            "作成", "受信", "移動", "削除", "設定"};
        int bx = X0;
        int by = Y0 + ch + 1;
        for (int i = 0; i < 5; i++) {
            const char *s = LANG_JA ? mb_ja[i] : mb_en[i];
            int bw = (int)gui_text_aa_w(s, (uint32_t)px_body()) +
                     16;
            btn_x[i] = bx;
            btn_w[i] = bw;
            uint32_t face =
                gui_hover(bx, by, bw, ch - 2) ? g_theme.hover
                                              : g_theme.title_bg;
            gui_fill_round((uint32_t)bx, (uint32_t)by,
                           (uint32_t)bw, (uint32_t)(ch - 2), 4,
                           face);
            gui_stroke_round((uint32_t)bx, (uint32_t)by,
                             (uint32_t)bw, (uint32_t)(ch - 2), 4,
                             g_theme.border);
            gui_text_small(bx + 8, by - 1, s, fg, (int32_t)face);
            bx += bw + 8;
        }
    }
    int top = Y0 + 2 * ch;
    int bottom = Y0 + (rows - 1) * ch;
    int vis = (bottom - top) / LIST_ROW;
    if (vis < 1) {
        vis = 1;
    }
    /* 左: フォルダペイン */
    for (int i = 0; i < folder_count; i++) {
        int py = top + i * LIST_ROW;
        if (py + LIST_ROW > bottom) {
            break;
        }
        int cur = str_eq(folders[i], folder);
        uint32_t face = bg;
        if (cur) {
            gui_fill(X0, (uint32_t)py, FOLDER_W, LIST_ROW, acc);
            face = acc;
        } else if (gui_hover(X0, py, FOLDER_W, LIST_ROW)) {
            gui_fill(X0, (uint32_t)py, FOLDER_W, LIST_ROW,
                     g_theme.hover);
            face = g_theme.hover;
        }
        gui_text_small(X0 + 8, py + 10, folders[i],
                       cur ? 0xFFFFFFu : fg, (int32_t)face);
    }
    gui_fill(X0 + FOLDER_W, (uint32_t)top, 1,
             (uint32_t)(bottom - top), g_theme.border);
    int total_w = surf_w() - 16 - FOLDER_W - 16;
    int lx = X0 + FOLDER_W + 8;
    int lw = total_w * 2 / 5;
    int pvx = lx + lw + 8;
    if (list_count == 0) {
        gui_text_small(lx, top, L("(no mail)", "(メールなし)"),
                       fg, (int32_t)bg);
        if (!configured) {
            gui_text_small(lx, top + 2 * ch,
                           L("No mail server configured.", "メールサーバが未設定です"),
                           fg, (int32_t)bg);
            gui_text_small(lx, top + 3 * ch,
                           L("Use the Settings button to set up your account.", "「設定」ボタンからアカウントを設定してください"),
                           fg, (int32_t)bg);
        }
    }
    if (selected < list_top) {
        list_top = selected;
    }
    if (selected >= list_top + vis) {
        list_top = selected - vis + 1;
    }
    if (list_top < 0) {
        list_top = 0;
    }
    /* 中央: 一覧ペイン */
    for (int vi = 0; vi < vis; vi++) {
        int i = list_top + vi;
        if (i >= list_count) {
            break;
        }
        gui_mail_io io;
        mail_io_init(&io, GUI_MAIL_GET_ENTRY);
        io.index = (uint32_t)i;
        if (gui_mail(&io) != 0) {
            continue;
        }
        char from[160];
        char subject[192];
        copy_str(from, sizeof(from), io.from);
        copy_str(subject, sizeof(subject), io.subject);
        int py = top + vi * LIST_ROW;
        int sel = i == selected;
        uint32_t face = bg;
        if (sel) {
            gui_fill((uint32_t)lx, (uint32_t)py, (uint32_t)lw,
                     LIST_ROW, acc);
            face = acc;
        } else if (gui_hover(lx, py, lw, LIST_ROW)) {
            gui_fill((uint32_t)lx, (uint32_t)py, (uint32_t)lw,
                     LIST_ROW, g_theme.hover);
            face = g_theme.hover;
        }
        truncate_w(from, lw - 16, px_body(), 1);
        gui_text_aa_b(lx + 8, py + 1, from,
                      sel ? 0xFFFFFFu : fg, (int32_t)face,
                      (uint32_t)px_body(), 1);
        truncate_w(subject, lw - 16, px_caption(), 0);
        gui_text_aa(lx + 8, py + 21, subject,
                    sel ? 0xFFFFFFu : dim, (int32_t)face,
                    (uint32_t)px_caption());
    }
    gui_fill((uint32_t)(lx + lw), (uint32_t)top, 1,
             (uint32_t)(bottom - top), g_theme.border);
    /* 右: プレビューペイン */
    if (list_count > 0 && selected >= 0 &&
        selected < list_count) {
        int pvw = (X0 + surf_w() - 16) - pvx;
        if (pvw > 80) {
            static char pbody[GUI_MAIL_TEXT_MAX + 1];
            gui_mail_io io;
            mail_io_init(&io, GUI_MAIL_GET_PREVIEW);
            io.index = (uint32_t)selected;
            io.buf = (uint64_t)(uintptr_t)pbody;
            io.cap = GUI_MAIL_TEXT_MAX;
            if (gui_mail(&io) == 0) {
                size_t bn = io.len;
                if (bn > GUI_MAIL_TEXT_MAX) {
                    bn = GUI_MAIL_TEXT_MAX;
                }
                pbody[bn] = '\0';
                char subject[192];
                char from[160];
                char date[64];
                copy_str(subject, sizeof(subject), io.subject);
                copy_str(from, sizeof(from), io.from);
                copy_str(date, sizeof(date), io.date);
                int py = top;
                /* 件名 (太字、最大 2 行)。 */
                {
                    const char *s = subject;
                    int lines = 0;
                    while (*s != '\0' && lines < 2 &&
                           py + ch <= bottom) {
                        size_t adv_span;
                        size_t n = wrap_span(
                            s, g_strlen(s), 0, pvw, px_body(), 1,
                            &adv_span);
                        if (n > 0) {
                            draw_line_range(pvx, py, s, n, fg,
                                            (int32_t)bg,
                                            px_body(), 1);
                        }
                        s += adv_span;
                        py += ch;
                        lines++;
                    }
                    if (subject[0] == '\0') {
                        py += ch;
                    }
                }
                {
                    char meta[160];
                    size_t mp = 0;
                    const char *srcs[2] = {from, date};
                    for (int q = 0; q < 2; q++) {
                        const char *t = srcs[q];
                        if (t[0] == '\0') {
                            continue;
                        }
                        if (mp > 0 && mp + 3 < sizeof(meta)) {
                            meta[mp++] = ' ';
                            meta[mp++] = ' ';
                        }
                        while (*t != '\0' &&
                               mp + 1 < sizeof(meta)) {
                            meta[mp++] = *t++;
                        }
                    }
                    meta[mp] = '\0';
                    truncate_w(meta, pvw, px_caption(), 0);
                    gui_text_aa(pvx, py, meta, dim, (int32_t)bg,
                                (uint32_t)px_caption());
                    py += ch;
                }
                gui_fill((uint32_t)pvx, (uint32_t)(py + 2),
                         (uint32_t)pvw, 1, g_theme.border);
                py += 8;
                {
                    size_t blen = g_strlen(pbody);
                    size_t pos = 0;
                    while (pos < blen && py + ch <= bottom) {
                        size_t next;
                        size_t n = wrap_span(pbody, blen, pos,
                                             pvw, px_body(), 0,
                                             &next);
                        if (n > 0) {
                            draw_line_range(pvx, py, pbody + pos,
                                            n, fg, (int32_t)bg,
                                            px_body(), 0);
                        }
                        pos = next;
                        if (pos < blen && pbody[pos] == '\n') {
                            pos++;
                        }
                        py += ch;
                    }
                }
            }
        }
    } else if (list_count == 0) {
        gui_text_small(pvx, top + 2 * ch,
                       L("No mail in this folder.", "このフォルダにメールはありません"),
                       dim, (int32_t)bg);
        gui_text_small(pvx, top + 3 * ch,
                       L("Use Compose to write one.", "「作成」ボタンからメールを書けます"),
                       dim, (int32_t)bg);
    }
    /* フッタ */
    int fy = Y0 + (rows - 1) * ch;
    if (search_mode) {
        char line[80];
        size_t p = 0;
        const char *pre = L("Search: ", "検索: ");
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        const char *b = search_buf;
        while (*b != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *b++;
        }
        if (p + 1 < sizeof(line)) {
            line[p++] = '_';
        }
        line[p] = '\0';
        gui_text_small(X0, fy, line, acc, (int32_t)bg);
    } else if (filter_s[0] != '\0') {
        char line[128];
        size_t p = 0;
        const char *pre = L("Filter: ", "絞り込み: ");
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        const char *b = filter_s;
        while (*b != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *b++;
        }
        const char *post =
            L("  (/ to change, Esc clears)", "  (/ で変更、Esc で解除)");
        while (*post != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *post++;
        }
        line[p] = '\0';
        gui_text_small(X0, fy, line, acc, (int32_t)bg);
    } else if (status[0] != '\0') {
        gui_text_small(X0, fy, status, acc, (int32_t)bg);
    }
}

static void draw(void) {
    gui_theme_refresh();
    if (!loaded) {
        loaded = 1;
        viewing = -1;
        view_index = -1;
        sync_initial();
    }
    gui_clear(g_theme.window_bg);
    ime_panel_rows = 0;
    if (composing) {
        ime_query();
    }
    if (setup_mode) {
        draw_setup();
    } else if (composing) {
        draw_compose();
        draw_ime_panel();
    } else if (viewing >= 0 && viewing < list_count) {
        fetch_view();
        draw_viewing();
    } else {
        draw_list();
    }
    /* 提示はターン終了時にシェル側が行う (他の分離
     * アプリと同じ)。 */
}

/* ---- キー処理 (キーコードは guiabi.h の KEY_*) ---- */

/* バッファ末尾の 1 コードポイントを消す。 */
static void buf_erase_cp(char *buf, size_t *len) {
    size_t n = *len;
    if (n == 0) {
        return;
    }
    n--;
    while (n > 0 && (buf[n] & 0xC0) == 0x80) {
        n--;
    }
    buf[n] = '\0';
    *len = n;
}

static void setup_toggle_tls(int f) {
    s_tls ^= 1 << (f - 9);
}

static void setup_key(int c) {
    if (c == '\t' || c == KEY_DOWN) {
        setup_field = (setup_field + 1) % 13;
        return;
    }
    if (c == KEY_UP) {
        setup_field = (setup_field + 12) % 13;
        return;
    }
    if (c == '\n' || c == '\r') {
        if (setup_field == 12) {
            setup_save();
        } else if (setup_field >= 9) {
            setup_toggle_tls(setup_field);
        } else {
            setup_field++;
        }
        return;
    }
    if (c == ' ' && setup_field >= 9 && setup_field <= 11) {
        setup_toggle_tls(setup_field);
        return;
    }
    if (setup_field > 8) {
        return;
    }
    size_t cap;
    char *buf = setup_buf(setup_field, &cap);
    size_t len = g_strlen(buf);
    if (c == '\b' || c == 0x7F) {
        if (len > 0) {
            buf[len - 1] = '\0';
        }
        return;
    }
    if (c >= 32 && c < 127 && len + 1 < cap) {
        buf[len] = (char)c;
        buf[len + 1] = '\0';
    }
}

/* 貼り付け (内蔵版と同じく項目ごとに ASCII のみ通す。
 * 本文だけ改行も通す)。 */
static void compose_paste(void) {
    static char clip[GUI_TEXTCLIP_MAX + 1];
    long n = gui_textclip_get(clip, sizeof(clip) - 1);
    if (n <= 0) {
        return;
    }
    clip[n] = '\0';
    for (long i = 0; i < n; i++) {
        int ch = (uint8_t)clip[i];
        if (c_field == 0) {
            size_t l = g_strlen(c_to);
            if (ch >= 32 && ch < 127 && l + 1 < sizeof(c_to)) {
                c_to[l] = (char)ch;
                c_to[l + 1] = '\0';
            }
        } else if (c_field == 1) {
            size_t l = g_strlen(c_subject);
            if (ch >= 32 && ch < 127 &&
                l + 1 < sizeof(c_subject)) {
                c_subject[l] = (char)ch;
                c_subject[l + 1] = '\0';
            }
        } else if (c_field == 2) {
            if (((ch >= 32 && ch < 127) || ch == '\n') &&
                c_body_len + 1 < sizeof(c_body)) {
                c_body[c_body_len++] = (char)ch;
                c_body[c_body_len] = '\0';
            }
        } else if (c_field == 3) {
            size_t l = g_strlen(c_attach);
            if (ch >= 32 && ch < 127 &&
                l + 1 < sizeof(c_attach)) {
                c_attach[l] = (char)ch;
                c_attach[l + 1] = '\0';
            }
        }
    }
    gui_log("mail: pasted");
}

static void compose_key(int c) {
    if (c == '\t') {
        c_field = (c_field + 1) % 5;
        return;
    }
    if ((c_field == 1 || c_field == 2) && ime_feed_key(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (c_field == 0) {
            size_t l = g_strlen(c_to);
            if (l > 0) {
                c_to[l - 1] = '\0';
            }
        } else if (c_field == 1) {
            /* 件名は IME で日本語が入るためコードポイント
             * 単位で消す (内蔵版はバイト単位で、UTF-8 が
             * 壊れることがあった点だけ意図的に変えた)。 */
            size_t l = g_strlen(c_subject);
            buf_erase_cp(c_subject, &l);
        } else if (c_field == 2) {
            buf_erase_cp(c_body, &c_body_len);
        } else if (c_field == 3) {
            size_t l = g_strlen(c_attach);
            if (l > 0) {
                c_attach[l - 1] = '\0';
            }
        }
        return;
    }
    if (c == '\n' || c == '\r') {
        if (c_field == 4) {
            do_send();
        } else if (c_field == 2) {
            if (c_body_len + 1 < sizeof(c_body)) {
                c_body[c_body_len++] = '\n';
                c_body[c_body_len] = '\0';
            }
        } else {
            c_field++;
        }
        return;
    }
    if (c >= 32 && c < 127) {
        if (c_field == 0) {
            size_t l = g_strlen(c_to);
            if (l + 1 < sizeof(c_to)) {
                c_to[l] = (char)c;
                c_to[l + 1] = '\0';
            }
        } else if (c_field == 1) {
            size_t l = g_strlen(c_subject);
            if (l + 1 < sizeof(c_subject)) {
                c_subject[l] = (char)c;
                c_subject[l + 1] = '\0';
            }
        } else if (c_field == 2) {
            if (c_body_len + 1 < sizeof(c_body)) {
                c_body[c_body_len++] = (char)c;
                c_body[c_body_len] = '\0';
            }
        } else if (c_field == 3) {
            size_t l = g_strlen(c_attach);
            if (l + 1 < sizeof(c_attach)) {
                c_attach[l] = (char)c;
                c_attach[l + 1] = '\0';
            }
        }
    }
}

static void start_compose(void) {
    composing = 1;
    c_field = 0;
    c_to[0] = '\0';
    c_subject[0] = '\0';
    c_attach[0] = '\0';
    c_body_len = 0;
    c_body[0] = '\0';
}

static void cycle_folder(void) {
    if (folder_count <= 0) {
        return;
    }
    int cur = 0;
    for (int i = 0; i < folder_count; i++) {
        if (str_eq(folders[i], folder)) {
            cur = i;
            break;
        }
    }
    copy_str(folder, sizeof(folder),
             folders[(cur + 1) % folder_count]);
    selected = 0;
    viewing = -1;
    list_top = 0;
    view_index = -1;
    refresh_list();
}

static void list_key(int c) {
    if (viewing >= 0) {
        if (c == 'r' || c == 'R') {
            do_reply(0);
        } else if (c == 'f' || c == 'F') {
            do_reply(1);
        } else if (c == KEY_UP) {
            if (view_scroll > 0) {
                view_scroll--;
            }
        } else if (c == KEY_DOWN) {
            view_scroll++;
        }
        return;
    }
    if (search_mode) {
        if (c == '\n' || c == '\r') {
            copy_str(filter_s, sizeof(filter_s), search_buf);
            search_mode = 0;
            selected = 0;
            refresh_list();
        } else if (c == '\b' || c == 0x7F) {
            if (search_len > 0) {
                search_buf[--search_len] = '\0';
            }
        } else if (c >= 32 && c < 127 &&
                   search_len + 1 < sizeof(search_buf)) {
            search_buf[search_len++] = (char)c;
            search_buf[search_len] = '\0';
        }
        return;
    }
    if (move_mode) {
        if (c == '\n' || c == '\r') {
            if (list_count > 0 && move_len > 0) {
                do_move();
            }
            move_mode = 0;
        } else if (c == '\b' || c == 0x7F) {
            if (move_len > 0) {
                move_buf[--move_len] = '\0';
            }
        } else if (c >= 32 && c < 127 &&
                   move_len + 1 < sizeof(move_buf)) {
            move_buf[move_len++] = (char)c;
            move_buf[move_len] = '\0';
        }
        return;
    }
    if (c == KEY_UP) {
        if (selected > 0) {
            selected--;
        }
    } else if (c == KEY_DOWN) {
        if (selected + 1 < list_count) {
            selected++;
        }
    } else if (c == '\n' || c == '\r') {
        if (list_count > 0) {
            viewing = selected;
            view_scroll = 0;
            view_index = -1;
        }
    } else if (c == 'o') {
        setup_open();
    } else if (c == 'c') {
        start_compose();
    } else if (c == 'r') {
        do_receive();
    } else if (c == '/') {
        search_mode = 1;
        search_len = 0;
        search_buf[0] = '\0';
    } else if (c == 'f') {
        cycle_folder();
    } else if (c == 'm') {
        if (list_count > 0 && !str_eq(folder, "Sent")) {
            move_mode = 1;
            move_len = 0;
            move_buf[0] = '\0';
        }
    } else if (c == 'd') {
        if (list_count > 0) {
            do_delete();
        }
    }
}

static void on_key(int c) {
    if (c == KEY_F9) {
        /* IME のオン/オフ (エンジンはシェル側)。 */
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        ime_query();
        return;
    }
    if (c == 0x1B) {
        if (composing && ime.active) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_CANCEL;
            (void)gui_ime(&ime);
            ime_query();
            return;
        }
        if (setup_mode) {
            setup_cancel();
            return;
        }
        if (composing) {
            composing = 0;
            return;
        }
        if (viewing >= 0) {
            viewing = -1;
            return;
        }
        /* 一覧・検索・移動モードの Esc は内蔵版の実効
         * 挙動どおりアプリを終わる (外側の Esc 処理が
         * 常に先に効くため、検索の取り消しにはならない)。 */
        gui_exit(0);
        return;
    }
    if (c == 0xA2) {
        if (composing) {
            compose_paste();
        }
        return;
    }
    if (setup_mode) {
        setup_key(c);
        return;
    }
    if (composing) {
        compose_key(c);
        return;
    }
    list_key(c);
}

/* ---- クリック ---- */
static void on_click(int x, int y) {
    /* IME 候補パネルの行クリックで選択 (メモと同じ)。 */
    if (composing && ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / cell_h();
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            ime_query();
        }
        return;
    }
    if (setup_mode) {
        int row = (y - Y0) / cell_h();
        if (row == 16) {
            setup_field = 12;
            setup_save();
            return;
        }
        int f = row - 3;
        if (f >= 0 && f < 12) {
            setup_field = f;
            if (f >= 9) {
                setup_toggle_tls(f);
            }
        }
        return;
    }
    if (composing || viewing >= 0 || move_mode) {
        return;
    }
    /* ツールバー (キーの c/r/m/d/o と同じ経路)。 */
    int by = Y0 + cell_h() + 1;
    if (y >= by && y < by + cell_h()) {
        static const char tkeys[5] = {'c', 'r', 'm', 'd', 'o'};
        for (int i = 0; i < 5; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                on_key(tkeys[i]);
                return;
            }
        }
    }
    int top = Y0 + 2 * cell_h();
    int bottom = Y0 + (text_rows() - 1) * cell_h();
    if (y < top || y >= bottom) {
        return;
    }
    if (x >= X0 && x < X0 + FOLDER_W) {
        int idx = (y - top) / LIST_ROW;
        if (idx >= 0 && idx < folder_count &&
            !str_eq(folders[idx], folder)) {
            copy_str(folder, sizeof(folder), folders[idx]);
            selected = 0;
            viewing = -1;
            list_top = 0;
            view_index = -1;
            refresh_list();
        }
        return;
    }
    int total_w = surf_w() - 16 - FOLDER_W - 16;
    int lx = X0 + FOLDER_W + 8;
    int lw = total_w * 2 / 5;
    if (x >= lx && x < lx + lw) {
        int idx = list_top + (y - top) / LIST_ROW;
        if (idx >= 0 && idx < list_count) {
            if (idx == selected) {
                viewing = idx;
                view_scroll = 0;
                view_index = -1;
            } else {
                selected = idx;
            }
        }
    }
}

void app_main(void) {
    gui_log("mail: isolated app started");
    viewing = -1;
    view_index = -1;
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
