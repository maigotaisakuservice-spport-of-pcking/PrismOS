/* PrismOS - パスワード生成器 (分離版、第38弾 42/110)
 * 委譲型ゲスト (GUI_PWGEN = 73)。生成したパスワードは
 * シェル側にだけあり、表示はシェルの重ね描き。この
 * ゲストは長さ・文字種・エントロピー概算と、保管庫へ
 * 保存するときのサービス名・ID (非秘密) だけを扱う。 */
#include "guilib.h"
static gui_pwgen_io vio;
static int logged;
static char service[48];
static char id[64];
static int field; /* 0 = service, 1 = id */
static int editing; /* サービス名・ID の入力中 */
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
    vio.op = GUI_PWGEN_STATE;
    (void)gui_pwgen(&vio);
    if (!logged) {
        logged = 1;
        char log[64]; log[0] = '\0';
        append(log, sizeof(log), "pwgen: len=");
        append_u32(log, sizeof(log), vio.len);
        append(log, sizeof(log), " entropy=");
        append_u32(log, sizeof(log), vio.entropy_bits);
        gui_log(log);
    }
}
static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    scan();
    int ch = (int)g_theme.cell_h;
    gui_text_small(8, 8, L("Password Generator",
                           "パスワード生成器"),
                   g_theme.accent, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + ch), vio.status,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    char buf[256];
    buf[0] = '\0';
    append(buf, sizeof(buf), L("Length: ", "長さ: "));
    append_u32(buf, sizeof(buf), vio.len);
    append(buf, sizeof(buf), L("  (+/- to change, 8-64)",
                               "  (+/- で変更、8-64)"));
    gui_text_small(8, (uint32_t)(8 + 3 * ch), buf,
                   g_theme.text, (int32_t)g_theme.window_bg);
    const char *names[4] = {
        L("1 lower-case", "1 小文字"), L("2 UPPER-CASE", "2 大文字"),
        L("3 digits", "3 数字"), L("4 symbols", "4 記号")};
    buf[0] = '\0';
    for (int i = 0; i < 4; i++) {
        append(buf, sizeof(buf),
               (vio.classes & (1u << i)) ? "[x] " : "[ ] ");
        append(buf, sizeof(buf), names[i]);
        append(buf, sizeof(buf), "   ");
    }
    gui_text_small(8, (uint32_t)(8 + 4 * ch), buf,
                   g_theme.text, (int32_t)g_theme.window_bg);
    buf[0] = '\0';
    append(buf, sizeof(buf), L("Charset size: ", "文字集合: "));
    append_u32(buf, sizeof(buf), vio.rows);
    append(buf, sizeof(buf),
           L(", entropy about ", " 種、エントロピー約 "));
    append_u32(buf, sizeof(buf), vio.entropy_bits);
    append(buf, sizeof(buf),
           L(" bits (length x log2(charset))",
             " ビット (長さ x log2(文字集合))"));
    gui_text_small(8, (uint32_t)(8 + 5 * ch), buf,
                   g_theme.dim, (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 7 * ch),
        L("G = generate, C = copy (no history), E = type "
          "service/ID, V = save to vault, Esc = exit",
          "G = 生成、C = コピー(履歴なし)、E = サービス名・ID入力、"
          "V = 保管庫へ保存、Esc = 閉じる"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    buf[0] = '\0';
    append(buf, sizeof(buf), field == 0 ? "> " : "  ");
    append(buf, sizeof(buf), L("Service: ", "サービス名: "));
    append(buf, sizeof(buf), service);
    gui_text_small(8, (uint32_t)(8 + 9 * ch), buf,
                   field == 0 ? g_theme.accent : g_theme.text,
                   (int32_t)g_theme.window_bg);
    buf[0] = '\0';
    append(buf, sizeof(buf), field == 1 ? "> " : "  ");
    append(buf, sizeof(buf), L("ID: ", "ID: "));
    append(buf, sizeof(buf), id);
    gui_text_small(8, (uint32_t)(8 + 10 * ch), buf,
                   field == 1 ? g_theme.accent : g_theme.text,
                   (int32_t)g_theme.window_bg);
    gui_text_small(8, (uint32_t)(8 + 11 * ch),
        vio.vault_state == 3
            ? L("Vault is unlocked: V saves there.",
                "保管庫は解錠中です。V で保存できます")
            : L("Vault is locked: unlock the Password "
                "Manager before saving.",
                "保管庫はロック中です。保存前にパスワード"
                "マネージャーを解錠してください"),
        g_theme.dim, (int32_t)g_theme.window_bg);
    /* 生成結果はシェルがこの下の行へ重ね描きする */
}
static void do_op(uint32_t op, uint32_t index) {
    gui_pwgen_io g;
    g_memset(&g, 0, sizeof(g));
    g.op = op; g.index = index;
    if (op == GUI_PWGEN_SAVE_VAULT) {
        size_t i;
        for (i = 0; service[i] && i + 1 < sizeof(g.service); i++)
            g.service[i] = service[i];
        g.service[i] = '\0';
        for (i = 0; id[i] && i + 1 < sizeof(g.id); i++)
            g.id[i] = id[i];
        g.id[i] = '\0';
    }
    (void)gui_pwgen(&g);
}
void app_main(void) {
    gui_log("pwgen: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("pwgen: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_MOVE) continue;
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            if (editing) {
                if (c == 0x1B || c == '\n' || c == '\r') {
                    editing = 0;
                } else if (c == '\t') {
                    field = 1 - field;
                } else if (c == 0x7F || c == 0x08) {
                    char *b = field == 0 ? service : id;
                    size_t n = g_strlen(b);
                    if (n > 0) b[n - 1] = '\0';
                } else if (c >= 32 && c < 127) {
                    char *b = field == 0 ? service : id;
                    size_t cap = field == 0 ? sizeof(service)
                                            : sizeof(id);
                    size_t n = g_strlen(b);
                    if (n + 1 < cap) {
                        b[n] = (char)c; b[n + 1] = '\0';
                    }
                }
                draw();
                continue;
            }
            if (c == 0x1B) gui_exit(0);
            else if (c == 'e' || c == 'E') editing = 1;
            else if (c == 'g' || c == 'G') do_op(GUI_PWGEN_GENERATE, 0);
            else if (c == 'c' || c == 'C') do_op(GUI_PWGEN_COPY, 0);
            else if (c == 'v' || c == 'V') do_op(GUI_PWGEN_SAVE_VAULT, 0);
            else if (c == '+' || c == '=') do_op(GUI_PWGEN_SET_LEN, 1);
            else if (c == '-' || c == '_')
                do_op(GUI_PWGEN_SET_LEN, (uint32_t)-1);
            else if (c >= '1' && c <= '4')
                do_op(GUI_PWGEN_TOGGLE, (uint32_t)(c - '1'));
        }
        draw();
    }
}
