/* PrismOS - 証明書マネージャー (分離版、第39弾 45/110)
 * 委譲型ゲスト (GUI_CERTMGR = 76)。ピン・鍵・証明書
 * ファイルの列挙、X.509 解析、ピン削除の実行と権限
 * 判定はすべてシェル側。このゲストは表示用に整形済み
 * の行だけを受け取る。秘密鍵の中身はシェルからも
 * 渡らない (存在と用途だけ)。 */
#include "guilib.h"
static gui_certmgr_io vio;
static uint32_t rows;
static int sel;
static int top;
static int detail; /* 0 = 一覧、1 = 詳細 */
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
static void scan(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_CERTMGR_LIST;
    if (gui_certmgr(&vio) == 0) rows = vio.rows;
    if (sel >= (int)rows) sel = rows ? (int)rows - 1 : 0;
    if (sel < 0) sel = 0;
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "certmgr: rows=");
        append_u32(log, sizeof(log), rows);
        gui_log(log);
    }
}
static const char *kind_label(uint32_t kind) {
    switch (kind) {
    case GUI_CERTMGR_KIND_PIN:
        return L("[pin] ", "[ピン] ");
    case GUI_CERTMGR_KIND_MAILPIN:
        return L("[mail pin] ", "[メールピン] ");
    case GUI_CERTMGR_KIND_PUBKEY:
        return L("[public key] ", "[公開鍵] ");
    case GUI_CERTMGR_KIND_PRIVKEY:
        return L("[private key] ", "[秘密鍵] ");
    case GUI_CERTMGR_KIND_UPDATEKEY:
        return L("[built-in] ", "[組み込み] ");
    default:
        return L("[certificate] ", "[証明書] ");
    }
}
static void draw_list(void) {
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Certificate Manager",
                           "証明書マネージャー"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch), vio.status,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 2 * ch),
        L("Enter = details, D = delete pin (admin only), "
          "Esc = exit. Pins are trust-on-first-use.",
          "Enter = 詳細、D = ピン削除 (管理者のみ)、"
          "Esc = 閉じる。ピンは初回接続時に信頼する方式"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    int page = 16;
    if (sel < top) top = sel;
    if (sel >= top + page) top = sel - page + 1;
    for (int i = 0; i < page && top + i < (int)rows; i++) {
        gui_certmgr_io g;
        g_memset(&g, 0, sizeof(g));
        g.op = GUI_CERTMGR_GET;
        g.index = (uint32_t)(top + i);
        if (gui_certmgr(&g) != 0 || g.result != 0) break;
        char buf[256]; buf[0] = '\0';
        append(buf, sizeof(buf), top + i == sel ? "> " : "  ");
        append(buf, sizeof(buf), kind_label(g.kind));
        append(buf, sizeof(buf), g.name);
        append(buf, sizeof(buf), "  ");
        append(buf, sizeof(buf), g.summary);
        gui_text_small(8, (uint32_t)(8 + (4 + i) * ch), buf,
                       top + i == sel ? g_theme.accent
                                      : g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    if (rows == 0)
        gui_text_small(8, (uint32_t)(8 + 4 * ch),
                       L("(nothing)", "(項目がありません)"),
                       g_theme.dim, (int32_t)g_theme.window_bg);
}
static void draw_detail(void) {
    int ch = (int)g_theme.cell_h;
    gui_certmgr_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = GUI_CERTMGR_DETAIL;
    g.index = (uint32_t)sel;
    g.detail_line = 0;
    if (gui_certmgr(&g) != 0 || g.result != 0) {
        detail = 0;
        draw_list();
        return;
    }
    gui_text_small(8, 8, L("Certificate Manager - details",
                           "証明書マネージャー - 詳細"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    uint32_t lines = g.detail_rows;
    for (uint32_t i = 0; i < lines && i < 20; i++) {
        gui_certmgr_io d;
        g_memset(&d, 0, sizeof(d));
        d.op = GUI_CERTMGR_DETAIL;
        d.index = (uint32_t)sel;
        d.detail_line = i;
        if (gui_certmgr(&d) != 0 || d.result != 0) break;
        gui_text_small(8, (uint32_t)(8 + (2 + (int)i) * ch),
                       d.text, g_theme.text,
                       (int32_t)g_theme.window_bg);
    }
    gui_text_small(8, (uint32_t)(8 + 23 * ch),
        L("D = delete pin (admin only), Esc = back.",
          "D = ピン削除 (管理者のみ)、Esc = 戻る"),
        g_theme.dim, (int32_t)g_theme.window_bg);
}
static void draw_confirm(void) {
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Certificate Manager",
                           "証明書マネージャー"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 2 * ch), vio.status,
                   g_theme.text, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 4 * ch),
        L("After deletion the next connection will pin the "
          "certificate it sees (trust on first use).",
          "削除後は次回接続時に提示された証明書を"
          "新たにピン留めします (初回信頼方式)"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 6 * ch),
        L("Y = delete, N / Esc = cancel.",
          "Y = 削除、N / Esc = 取消"),
        g_theme.dim, (int32_t)g_theme.window_bg);
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    if (vio.state == 1) draw_confirm();
    else if (detail) draw_detail();
    else draw_list();
}
static void do_op(uint32_t op) {
    gui_certmgr_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = op;
    g.index = (uint32_t)sel;
    (void)gui_certmgr(&g);
}
void app_main(void) {
    gui_log("certmgr: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("certmgr: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            scan();
            if (vio.state == 1) {
                if (c == 'y' || c == 'Y') {
                    do_op(GUI_CERTMGR_CONFIRM_DELETE);
                    detail = 0;
                } else if (c == 'n' || c == 'N' || c == 0x1B) {
                    do_op(GUI_CERTMGR_CANCEL_DELETE);
                }
            } else if (detail) {
                if (c == 0x1B) detail = 0;
                else if (c == 'd' || c == 'D')
                    do_op(GUI_CERTMGR_BEGIN_DELETE);
            } else {
                if (c == 0x1B) gui_exit(0);
                else if (c == KEY_UP && sel > 0) sel--;
                else if (c == KEY_DOWN && sel + 1 < (int)rows)
                    sel++;
                else if (c == KEY_PGUP) {
                    sel -= 16;
                    if (sel < 0) sel = 0;
                } else if (c == KEY_PGDN) {
                    sel += 16;
                    if (sel >= (int)rows)
                        sel = rows ? (int)rows - 1 : 0;
                } else if (c == '\n' || c == '\r') detail = 1;
                else if (c == 'd' || c == 'D')
                    do_op(GUI_CERTMGR_BEGIN_DELETE);
            }
        }
        if (ev.type == GUI_EV_CLICK && !detail &&
            vio.state != 1) {
            int row = (ev.y - 8) / (int)g_theme.cell_h - 4;
            if (row >= 0 && top + row < (int)rows)
                sel = top + row;
        }
        draw();
    }
}
