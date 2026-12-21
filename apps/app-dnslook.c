/* PrismOS - DNSルックアップ (分離版、第42弾 55/110)
 * 委譲型ゲスト。処理はシェル側が行い、ここでは
 * 結果だけを表示する。 */
#include "guilib.h"

static gui_dnslook_io sio;
static char field0[96];
static char field1[96];
static int focus;
static int have_result;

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

static void do_op(uint32_t op) {
    g_memset(&sio, 0, sizeof(sio));
    sio.op = op;
    append(sio.target, sizeof(sio.target), field0);
    append(sio.name, sizeof(sio.name), field1);
    if (gui_dnslook(&sio) != 0) {
        sio.status[0] = '\0';
        append(sio.status, sizeof(sio.status),
               L("Delegation failed.", "委譲に失敗しました"));
        have_result = 0;
        return;
    }
    have_result = 1;
    if (sio.result == 0 && op != GUI_DNSLOOK_STATUS) {
        char log[192];
        log[0] = '\0';
        append(log, sizeof(log), "dnslook: guest ok ");
        append_u32(log, sizeof(log), sio.answers);
        gui_log(log);
    }
}

static void draw(void) {
    gui_theme_refresh();
    uint32_t bg = g_theme.window_bg;
    uint32_t fg = g_theme.text;
    uint32_t dim = g_theme.dim;
    uint32_t accent = g_theme.accent;
    int ch = (int)g_theme.cell_h;
    int sh = (int)g_theme.surf_h;
    gui_clear(bg);
    gui_text_small(8, 8, L("DNS Lookup", "DNSルックアップ"),
                   fg, (int32_t)bg);
    char line[256];

    line[0] = '\0';
    append(line, sizeof(line), focus == 0 ? "> " : "  ");
    append(line, sizeof(line), L("Name: ", "名前: "));
    append(line, sizeof(line), field0);
    if (focus == 0) append(line, sizeof(line), "_");
    gui_text_small(8, (uint32_t)(8 + 3 * ch), line,
                   focus == 0 ? accent : fg, (int32_t)bg);

    line[0] = '\0';
    append(line, sizeof(line), focus == 1 ? "> " : "  ");
    append(line, sizeof(line), L("Type/server: ", "種別/サーバー: "));
    append(line, sizeof(line), field1);
    if (focus == 1) append(line, sizeof(line), "_");
    gui_text_small(8, (uint32_t)(8 + 4 * ch), line,
                   focus == 1 ? accent : fg, (int32_t)bg);

    gui_text_small(8, (uint32_t)(8 + 5 * ch),
                   L("Types: A AAAA CNAME MX TXT NS PTR SOA SRV. An IP address means reverse lookup.", "対応: A AAAA CNAME MX TXT NS PTR SOA SRV。IP入力で逆引き。"), dim, (int32_t)bg);

    gui_text_small(8, (uint32_t)(8 + 6 * ch),
                   L("Tab = field, Enter = query, F6 = save, Ctrl+C = copy, Esc = back.", "Tab = 欄切替、Enter = 照会、F6 = 保存、Ctrl+C = コピー、Esc = 戻る"), dim, (int32_t)bg);

    int y = 8 + 8 * ch;
    if (have_result) {
        const char *p = sio.text;
        while (*p && y < sh - 2 * ch) {
            char row[160];
            int n = 0;
            while (*p && *p != '\n' && n < 159) {
                row[n++] = *p++;
            }
            row[n] = '\0';
            if (*p == '\n') p++;
            gui_text_small(8, (uint32_t)y, row, fg,
                           (int32_t)bg);
            y += ch;
        }
    }
    gui_text_small(8, (uint32_t)(sh - ch), sio.status,
                   accent, (int32_t)bg);
}

static void edit_field(char *buf, size_t cap, int c) {
    size_t n = g_strlen(buf);
    if (c == 0x08 || c == 0x7F) {
        if (n > 0) buf[n - 1] = '\0';
    } else if (c >= 0x20 && c < 0x7F && n + 1 < cap) {
        buf[n] = (char)c;
        buf[n + 1] = '\0';
    }
}

void app_main(void) {
    gui_log("dnslook: isolated app started");
    field0[0] = '\0';
    append(field0, sizeof(field0), "");
    field1[0] = '\0';
    append(field1, sizeof(field1), "A");
    focus = 0;
    have_result = 0;
    g_memset(&sio, 0, sizeof(sio));
    sio.op = GUI_DNSLOOK_STATUS;
    (void)gui_dnslook(&sio);
    have_result = 1;
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("dnslook: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            char *fields[2] = {field0, field1};
            if (c == '\t') {
                focus = (focus + 1) % 2;
            } else if (c == '\n' || c == '\r') {
                do_op(GUI_DNSLOOK_QUERY);
            } else if (c == KEY_F6) {
                do_op(GUI_DNSLOOK_SAVE);
            } else if (c == 0xB2) {
                do_op(GUI_DNSLOOK_COPY);
            } else {
                edit_field(fields[focus], 96, c);
            }
        }
        draw();
    }
}
