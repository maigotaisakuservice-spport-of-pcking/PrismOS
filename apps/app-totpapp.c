/* PrismOS - 認証アプリ (分離版、第39弾 44/110)
 * 委譲型ゲスト (GUI_TOTPAPP = 75)。シークレット入力と
 * マスターパスワード入力はシェルが横取りし、この
 * ゲストはマスク済みの長さと非秘密フィールド
 * (発行者・アカウント・桁数・周期・方式・残り秒)
 * だけを受け取る。コード自体もシェルが重ね描きし、
 * ゲストへは渡らない。保管は保管庫と同じマスター
 * パスワードで封じた totp.dat (保護ファイル)。 */
#include "guilib.h"
#define KEY_UP 0x90
#define KEY_DOWN 0x91
static gui_totpapp_io vio;
static uint32_t rows;
static int sel;
static int logged;
static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}
static void append_u32(char *d, size_t cap, uint32_t v) {
    char rev[12]; int n = 0;
    if (!v) { append(d, cap, "0"); return; }
    while (v) { rev[n++] = (char)('0' + v % 10u); v /= 10u; }
    char t[12]; int p = 0;
    while (n) t[p++] = rev[--n];
    t[p] = '\0'; append(d, cap, t);
}
static void append_masked(char *d, size_t cap, uint32_t n) {
    for (uint32_t i = 0; i < n && i < 48; i++)
        append(d, cap, "*");
}
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_TOTPAPP_LIST;
    if (gui_totpapp(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "totpapp: rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Authenticator", "認証アプリ"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch), vio.status,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    if (vio.state <= 2) {
        /* 作成・確認・解錠: マスター入力はシェル側。 */
        char buf[96]; buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Master password: ", "マスターパスワード: "));
        append_masked(buf, sizeof(buf), vio.input_len);
        gui_text_small(8, (uint32_t)(8 + 3 * ch), buf,
                       g_theme.text, (int32_t)g_theme.window_bg);
        gui_text_small(8, (uint32_t)(8 + 5 * ch),
            L("Same master password as the Password Manager.",
              "パスワードマネージャーと同じマスター"
              "パスワードです"),
            g_theme.dim, (int32_t)g_theme.window_bg);
        gui_text_small(8, (uint32_t)(8 + 6 * ch),
            L("Enter = OK, Esc = exit. Input is handled by "
              "the shell; this app never sees it.",
              "Enter = 決定、Esc = 閉じる。入力はシェル側で"
              "処理され、このアプリには届きません"),
            g_theme.dim, (int32_t)g_theme.window_bg);
        return;
    }
    if (vio.state == 4) {
        /* 手入力: 発行者・アカウント・シークレット。 */
        const char *labels[3] = {
            L("Issuer: ", "発行者: "),
            L("Account: ", "アカウント: "),
            L("Secret (Base32): ", "シークレット (Base32): ")};
        for (int f = 0; f < 3; f++) {
            char buf[192]; buf[0] = '\0';
            append(buf, sizeof(buf),
                   (int)vio.field == f ? "> " : "  ");
            append(buf, sizeof(buf), labels[f]);
            if (f == 0) append(buf, sizeof(buf), vio.issuer);
            else if (f == 1) append(buf, sizeof(buf), vio.account);
            else append_masked(buf, sizeof(buf), vio.input_len);
            gui_text_small(8, (uint32_t)(8 + (3 + f) * ch), buf,
                           (int)vio.field == f ? g_theme.accent
                                               : g_theme.text,
                           (int32_t)g_theme.window_bg);
        }
        gui_text_small(8, (uint32_t)(8 + 7 * ch),
            L("Tab/Enter = next, Enter on secret = save, "
              "Ctrl+V = paste, Esc = cancel.",
              "Tab/Enter = 次へ、シークレットで Enter = 保存、"
              "Ctrl+V = 貼り付け、Esc = 取消"),
            g_theme.dim, (int32_t)g_theme.window_bg);
        gui_text_small(8, (uint32_t)(8 + 8 * ch),
            L("The secret is handled by the shell; this app "
              "never sees it.",
              "シークレットはシェル側で処理され、この"
              "アプリには届きません"),
            g_theme.dim, (int32_t)g_theme.window_bg);
        return;
    }
    if (vio.state == 5) {
        char buf[96]; buf[0] = '\0';
        append(buf, sizeof(buf), "otpauth URI: ");
        append_masked(buf, sizeof(buf), vio.input_len);
        gui_text_small(8, (uint32_t)(8 + 3 * ch), buf,
                       g_theme.text, (int32_t)g_theme.window_bg);
        gui_text_small(8, (uint32_t)(8 + 5 * ch),
            L("Type or paste (Ctrl+V) an otpauth:// URI, "
              "Enter = save, Esc = cancel.",
              "otpauth:// URI を入力または貼り付け (Ctrl+V)、"
              "Enter = 保存、Esc = 取消"),
            g_theme.dim, (int32_t)g_theme.window_bg);
        gui_text_small(8, (uint32_t)(8 + 6 * ch),
            L("The URI contains the secret, so it is masked "
              "and handled by the shell only.",
              "URI にはシークレットが含まれるためマスクされ、"
              "シェル側でのみ処理されます"),
            g_theme.dim, (int32_t)g_theme.window_bg);
        return;
    }
    if (vio.state == 6) {
        gui_text_small(8, (uint32_t)(8 + 3 * ch),
            L("Y = delete, other key = cancel.",
              "Y = 削除、他のキー = 取消"),
            g_theme.text, (int32_t)g_theme.window_bg);
        return;
    }
    /* 解錠中: 一覧。コードと残り秒はシェルが右側へ
     * 重ね描きする (行位置は 4 行目から 1 行 1 項目)。 */
    gui_text_small(8, (uint32_t)(8 + 2 * ch),
        L("N = add (Base32), U = add (otpauth URI), "
          "C = copy code, D = delete, L = lock, Esc = exit. "
          "Codes are drawn by the shell.",
          "N = 追加 (Base32)、U = 追加 (otpauth URI)、"
          "C = コードをコピー、D = 削除、L = ロック、"
          "Esc = 閉じる。コードはシェルが描画します"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    for (uint32_t i = 0; i < rows && i < 16; i++) {
        gui_totpapp_io g;
        g_memset(&g, 0, sizeof(g));
        g.op = GUI_TOTPAPP_GET; g.index = i;
        if (gui_totpapp(&g) != 0 || g.result != 0) break;
        char buf[96]; buf[0] = '\0';
        append(buf, sizeof(buf), (int)i == sel ? "> " : "  ");
        append(buf, sizeof(buf),
               g.issuer[0] ? g.issuer : g.account);
        if (g.issuer[0] && g.account[0]) {
            append(buf, sizeof(buf), " / ");
            append(buf, sizeof(buf), g.account);
        }
        /* 右側のコード欄 (44 文字目から) と重ならない
         * よう、名前は 40 文字で切る。 */
        if (g_strlen(buf) > 40) buf[40] = '\0';
        char meta[40]; meta[0] = '\0';
        append(meta, sizeof(meta), "  [");
        append(meta, sizeof(meta),
               g.algo ? "SHA256 " : "SHA1 ");
        append_u32(meta, sizeof(meta), g.digits);
        append(meta, sizeof(meta), "/");
        append_u32(meta, sizeof(meta), g.period);
        append(meta, sizeof(meta), "s]");
        if (g_strlen(buf) + g_strlen(meta) <= 43)
            append(buf, sizeof(buf), meta);
        gui_text_small(8, (uint32_t)(8 + (4 + (int)i) * ch), buf,
                       (int)i == sel ? g_theme.accent : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    if (rows == 0)
        gui_text_small(8, (uint32_t)(8 + 4 * ch),
                       L("(no entries yet. N or U to add)",
                         "(項目がありません。N または U で追加)"),
                       g_theme.dim, (int32_t)g_theme.window_bg);
}
static void do_op(uint32_t op, uint32_t index) {
    gui_totpapp_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = op; g.index = index;
    (void)gui_totpapp(&g);
}
void app_main(void) {
    gui_log("totpapp: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("totpapp: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (c == 0x1B) gui_exit(0);
            else if (c == KEY_UP && sel > 0) sel--;
            else if (c == KEY_DOWN && sel + 1 < (int)rows) sel++;
            else if (c == 'n' || c == 'N')
                do_op(GUI_TOTPAPP_BEGIN_ADD, 0);
            else if (c == 'u' || c == 'U')
                do_op(GUI_TOTPAPP_BEGIN_ADD, 1);
            else if (c == 'c' || c == 'C')
                do_op(GUI_TOTPAPP_COPY, (uint32_t)sel);
            else if (c == 'd' || c == 'D')
                do_op(GUI_TOTPAPP_DELETE, (uint32_t)sel);
            else if (c == 'l' || c == 'L')
                do_op(GUI_TOTPAPP_LOCK, 0);
        }
        if (ev.type == GUI_EV_CLICK) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 4;
            if (row >= 0 && row < (int)rows) sel = row;
        }
        draw();
    }
}
