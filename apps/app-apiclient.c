/* PrismOS — APIクライアント (分離ゲスト)
 *
 * 110 本プログラム第 27 弾。メソッド (GET / POST /
 * PUT / PATCH / DELETE / HEAD / OPTIONS)・URL・
 * ヘッダ・本文を組み立てて送り、応答の状態・
 * ヘッダ・本文を表示する。JSON 本文は既存の
 * jsonxml で整形表示できる (Alt+J で生表示と
 * 切替)。リクエスト構築と応答解析は
 * kernel/apicore.c、送信そのものはシェル側の
 * 委譲 (GUI_APICLIENT = 61): 平文 TCP か TLS 1.2
 * (証明書ピンニング、ピンはブラウザと共有し初回
 * は trust-on-first-use で保存、CA 検証は無い)。
 * リダイレクトは追わない。プロキシは使わない。
 * 日本語入力は IME 橋渡し (F9)、貼り付けと
 * コピーはクリップボード syscall を使う。
 *
 * 秘密の扱い: 認証系ヘッダ (Authorization /
 * Cookie / X-Api-Key 等) と URL クエリの秘密値は、
 * 履歴 (apiclient-history.txt) と保存
 * (apiclient-saved.txt) へ既定では保存しない。
 * Alt+K で「秘密も保存する」に切り替えたときだけ
 * 平文で保存し、その状態は常時画面に出す。
 *
 * 上限 (画面にも表示し、超過時は理由を出して
 * 拒否する。黙って切り捨てない): URL 511
 * バイト、ヘッダ欄 2047 バイト、本文 4095
 * バイト、リクエスト全体 8192 バイト、応答
 * 32768 バイト (超えた分は切り捨てと表示)、
 * 履歴・保存は各 20 件 (古い順に落ちる)。
 * 送信中は画面が止まる (ブラウザの取得と同じ)。
 */
#include "guilib.h"

#include "../kernel/apicore.h"
#include "../kernel/apicore.c"
#include "../kernel/jsonxml.h"
#include "../kernel/jsonxml.c"

#define URL_CAP API_URL_MAX
#define HEADERS_CAP API_HEADERS_MAX
#define BODY_CAP API_BODY_MAX
#define REQ_CAP GUI_APICLIENT_REQ_MAX
#define RESP_CAP GUI_APICLIENT_RESP_MAX
#define STORE_CAP 49152
#define STORE_MAX_ENTRIES 20
#define HIST_FILE "apiclient-history.txt"
#define SAVED_FILE "apiclient-saved.txt"

#define K_CTRL_C 0xB2
#define K_CTRL_V 0xA2
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
/* Alt+英字は 0xD2 + (英字 - 'a')。 */
#define K_ALT_C (0xD2 + ('c' - 'a'))
#define K_ALT_D (0xD2 + ('d' - 'a'))
#define K_ALT_H (0xD2 + ('h' - 'a'))
#define K_ALT_J (0xD2 + ('j' - 'a'))
#define K_ALT_K (0xD2 + ('k' - 'a'))
#define K_ALT_L (0xD2 + ('l' - 'a'))
#define K_ALT_M (0xD2 + ('m' - 'a'))
#define K_ALT_N (0xD2 + ('n' - 'a'))
#define K_ALT_S (0xD2 + ('s' - 'a'))

enum { F_URL = 0, F_HEADERS, F_BODY, F_RESPONSE, F_COUNT };
enum { MODE_MAIN = 0, MODE_LIST, MODE_SAVE_NAME };
enum { LIST_HISTORY = 0, LIST_SAVED };

static char url_buf[URL_CAP];
static char headers_buf[HEADERS_CAP];
static char body_buf[BODY_CAP];
static char *field_bufs[F_RESPONSE] = {url_buf, headers_buf,
                                       body_buf};
static const int field_caps[F_RESPONSE] = {
    URL_CAP, HEADERS_CAP, BODY_CAP};
static int cursor_pos[F_RESPONSE];
static int field_scroll[F_RESPONSE];
static int field_hscroll[F_RESPONSE];
static int focus_field = F_URL;
static int method_id; /* 0 = GET */
static int include_secrets; /* 既定 0: 保存しない */
static int json_pretty = 1;

static char req_buf[REQ_CAP];
static char resp_raw[RESP_CAP];
static char resp_disp[RESP_CAP + 1024];
static int resp_disp_len;
static int resp_body_disp_off; /* resp_disp 内の本文位置 */
static int resp_status;        /* 0 = 応答なし */
static int resp_truncated;
static int resp_binary;
static int resp_scroll;
static int resp_hscroll;
static char resp_note[160];

static char hist_text[STORE_CAP];
static size_t hist_len;
static char saved_text[STORE_CAP];
static size_t saved_len;

static int ui_mode = MODE_MAIN;
static int list_kind = LIST_HISTORY;
static int list_sel;
static int list_scroll;
static char save_name[API_NAME_MAX];

static char status_note[192];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;
static char clip_buf[GUI_TEXTCLIP_MAX + 1];
static jx_doc jx;
static char pretty_buf[RESP_CAP];

/* 描画時に記録する配置 (クリック判定用)。 */
static int geo_method_x, geo_method_w, geo_top_y;
static int geo_send_x, geo_send_w;
static int geo_url_x, geo_url_y, geo_url_w, geo_url_h;
static int geo_hdr_y, geo_hdr_h;
static int geo_body_y, geo_body_h;
static int geo_resp_y, geo_resp_h;
static int geo_list_x, geo_list_y, geo_list_w;
static int geo_list_row_y, geo_list_row_h, geo_list_vis;
#define GUTTER_W 40

static void draw(void);

/* ---- 小物 ---- */

static void copy_str(char *dst, size_t cap,
                     const char *src) {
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

static void append_str(char *dst, size_t cap,
                       const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_num(char *dst, size_t cap, int v) {
    char rev[16];
    int n = 0;
    if (v < 0) {
        append_str(dst, cap, "-");
        v = -v;
    }
    if (v == 0) {
        append_str(dst, cap, "0");
        return;
    }
    while (v > 0 && n < 15) {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    char out[16];
    int i = 0;
    while (n > 0) {
        out[i++] = rev[--n];
    }
    out[i] = '\0';
    append_str(dst, cap, out);
}

static void set_note(const char *en, const char *ja) {
    copy_str(status_note, sizeof(status_note), L(en, ja));
}

static int u8_step(const char *s, int len) {
    if (len <= 0) {
        return 0;
    }
    uint8_t c = (uint8_t)s[0];
    int need = c < 0x80 ? 1
               : (c & 0xE0) == 0xC0 ? 2
               : (c & 0xF0) == 0xE0 ? 3
               : (c & 0xF8) == 0xF0 ? 4
                                    : 1;
    if (need > len) {
        return 1;
    }
    for (int i = 1; i < need; i++) {
        if (((uint8_t)s[i] & 0xC0) != 0x80) {
            return 1;
        }
    }
    return need;
}

static int u8_prev(const char *s, int pos) {
    if (pos <= 0) {
        return 0;
    }
    int p = pos - 1;
    while (p > 0 && ((uint8_t)s[p] & 0xC0) == 0x80) {
        p--;
    }
    return p;
}

static int field_len(int f) {
    return (int)g_strlen(field_bufs[f]);
}

static void clamp_cursor(int f) {
    int len = field_len(f);
    if (cursor_pos[f] > len) {
        cursor_pos[f] = len;
    }
    if (cursor_pos[f] < 0) {
        cursor_pos[f] = 0;
    }
}

static int line_start_of(const char *buf, int pos) {
    while (pos > 0 && buf[pos - 1] != '\n') {
        pos--;
    }
    return pos;
}

static int line_end_of(const char *buf, int pos) {
    int len = (int)g_strlen(buf);
    while (pos < len && buf[pos] != '\n') {
        pos++;
    }
    return pos;
}

/* ---- 永続化 (履歴・保存) ---- */

static void load_stores(void) {
    long n = gui_file_read(HIST_FILE, hist_text,
                           STORE_CAP - 1);
    hist_len = n > 0 ? (size_t)n : 0;
    hist_text[hist_len] = '\0';
    n = gui_file_read(SAVED_FILE, saved_text,
                      STORE_CAP - 1);
    saved_len = n > 0 ? (size_t)n : 0;
    saved_text[saved_len] = '\0';
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line),
               "apiclient: loaded history=");
    append_num(line, sizeof(line),
               api_store_count(hist_text, hist_len));
    append_str(line, sizeof(line), " saved=");
    append_num(line, sizeof(line),
               api_store_count(saved_text, saved_len));
    gui_log(line);
}

static int persist_store(const char *file, const char *text,
                         size_t len) {
    return gui_file_write(file, text, len) == 0;
}

static void current_entry(api_entry *e, const char *name,
                          int status) {
    g_memset(e, 0, sizeof(*e));
    copy_str(e->name, sizeof(e->name), name);
    e->method = method_id;
    copy_str(e->url, sizeof(e->url), url_buf);
    copy_str(e->headers, sizeof(e->headers), headers_buf);
    copy_str(e->body, sizeof(e->body), body_buf);
    e->body_len = g_strlen(body_buf);
    e->status = status;
}

/* 履歴へ足して保存する。秘密を落とした件数を返す
 * (保存失敗は -1)。 */
static int record_history(int status) {
    static api_entry e;
    current_entry(&e, "", status);
    int dropped = include_secrets
                      ? 0
                      : api_headers_secret_count(headers_buf);
    if (api_store_append(hist_text, STORE_CAP - 1,
                         &hist_len, &e, include_secrets,
                         STORE_MAX_ENTRIES) != 0) {
        return -1;
    }
    hist_text[hist_len] = '\0';
    if (!persist_store(HIST_FILE, hist_text, hist_len)) {
        return -1;
    }
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line),
               "apiclient: history saved count=");
    append_num(line, sizeof(line),
               api_store_count(hist_text, hist_len));
    append_str(line, sizeof(line), " dropped_secret=");
    append_num(line, sizeof(line), dropped);
    append_str(line, sizeof(line), " status=");
    append_num(line, sizeof(line), status);
    gui_log(line);
    return dropped;
}

/* ---- 応答表示の組み立て ---- */

static void build_response_display(const api_response *r,
                                   size_t raw_len,
                                   int truncated,
                                   int pin_state,
                                   int https) {
    resp_status = r->status;
    resp_truncated = truncated;
    resp_binary = 0;
    resp_scroll = 0;
    resp_hscroll = 0;
    size_t body_len = raw_len - r->body_off;
    const char *body = resp_raw + r->body_off;
    /* chunked はその場で復号する (resp_raw の本文部
     * だけを書き換える)。 */
    static char body_work[RESP_CAP];
    size_t bl = body_len;
    if (bl >= sizeof(body_work)) {
        bl = sizeof(body_work) - 1;
    }
    for (size_t i = 0; i < bl; i++) {
        body_work[i] = body[i];
    }
    body_work[bl] = '\0';
    int chunked_ok = 1;
    if (r->chunked) {
        size_t dec = 0;
        if (api_decode_chunked(body_work, bl, &dec) == 0) {
            bl = dec;
            body_work[bl] = '\0';
        } else {
            chunked_ok = 0;
        }
    }
    if (r->content_length >= 0 &&
        bl > (size_t)r->content_length) {
        bl = (size_t)r->content_length;
        body_work[bl] = '\0';
    }
    for (size_t i = 0; i < bl; i++) {
        uint8_t c = (uint8_t)body_work[i];
        if (c == 0 || (c < 0x20 && c != '\n' && c != '\t' &&
                       c != '\r')) {
            resp_binary = 1;
        }
    }
    /* JSON 整形 (content-type か先頭文字で判定)。
     * 失敗したら生表示に戻し、その旨を出す。 */
    const char *disp_body = body_work;
    size_t disp_len = bl;
    int pretty_used = 0;
    int pretty_failed = 0;
    if (json_pretty && !resp_binary && bl > 0) {
        size_t i = 0;
        while (i < bl && (body_work[i] == ' ' ||
                          body_work[i] == '\n' ||
                          body_work[i] == '\r' ||
                          body_work[i] == '\t')) {
            i++;
        }
        int looks_json =
            i < bl && (body_work[i] == '{' ||
                       body_work[i] == '[');
        int type_json = 0;
        const char *ct = r->content_type;
        for (size_t k = 0; ct[k] != '\0'; k++) {
            if ((ct[k] == 'j' || ct[k] == 'J') &&
                (ct[k + 1] == 's' || ct[k + 1] == 'S') &&
                (ct[k + 2] == 'o' || ct[k + 2] == 'O') &&
                (ct[k + 3] == 'n' || ct[k + 3] == 'N')) {
                type_json = 1;
            }
        }
        if (looks_json || type_json) {
            if (jx_parse(&jx, body_work, bl, JX_FMT_JSON) ==
                JX_OK) {
                int pn = jx_format_pretty(
                    &jx, pretty_buf, sizeof(pretty_buf));
                if (pn >= 0) {
                    disp_body = pretty_buf;
                    disp_len = (size_t)pn;
                    pretty_used = 1;
                } else {
                    pretty_failed = 1;
                }
            } else {
                pretty_failed = 1;
            }
        }
    }
    /* 表示テキスト: ヘッダ部 (CR を除く) + 空行 +
     * 本文。制御文字は '.' に置き換える。 */
    size_t w = 0;
    for (size_t i = 0; i < r->header_len &&
                       w + 1 < sizeof(resp_disp);
         i++) {
        char c = resp_raw[i];
        if (c == '\r') {
            continue;
        }
        resp_disp[w++] = c;
    }
    if (w == 0 || resp_disp[w - 1] != '\n') {
        if (w + 1 < sizeof(resp_disp)) {
            resp_disp[w++] = '\n';
        }
    }
    if (w + 1 < sizeof(resp_disp)) {
        resp_disp[w++] = '\n';
    }
    resp_body_disp_off = (int)w;
    for (size_t i = 0; i < disp_len &&
                       w + 1 < sizeof(resp_disp);
         i++) {
        uint8_t c = (uint8_t)disp_body[i];
        if (c == '\r') {
            continue;
        }
        if (c == 0 || (c < 0x20 && c != '\n' &&
                       c != '\t')) {
            resp_disp[w++] = '.';
        } else {
            resp_disp[w++] = (char)c;
        }
    }
    resp_disp[w] = '\0';
    resp_disp_len = (int)w;
    resp_note[0] = '\0';
    append_str(resp_note, sizeof(resp_note), "HTTP ");
    append_num(resp_note, sizeof(resp_note), r->status);
    append_str(resp_note, sizeof(resp_note), "  ");
    append_num(resp_note, sizeof(resp_note), (int)bl);
    append_str(resp_note, sizeof(resp_note),
               L(" body bytes", " バイト (本文)"));
    if (pretty_used) {
        append_str(resp_note, sizeof(resp_note),
                   L("  [JSON pretty]", "  [JSON整形]"));
    } else if (pretty_failed) {
        append_str(resp_note, sizeof(resp_note),
                   L("  [JSON parse failed: raw shown]",
                     "  [JSON解析失敗: 生表示]"));
    }
    if (!chunked_ok) {
        append_str(resp_note, sizeof(resp_note),
                   L("  [chunked decode failed: raw]",
                     "  [chunked復号失敗: 生表示]"));
    }
    if (resp_binary) {
        append_str(resp_note, sizeof(resp_note),
                   L("  [binary: controls as .]",
                     "  [バイナリ: 制御文字は .]"));
    }
    if (truncated) {
        append_str(resp_note, sizeof(resp_note),
                   L("  [truncated at 32768 bytes or "
                     "cut short]",
                     "  [32768バイト上限または途中切断]"));
    }
    if (https && pin_state == 2) {
        append_str(resp_note, sizeof(resp_note),
                   L("  [new cert pin saved]",
                     "  [証明書ピンを新規保存]"));
    } else if (https && pin_state == 1) {
        append_str(resp_note, sizeof(resp_note),
                   L("  [cert pin matched]",
                     "  [証明書ピン一致]"));
    }
    char line[160];
    line[0] = '\0';
    append_str(line, sizeof(line),
               "apiclient: response status=");
    append_num(line, sizeof(line), r->status);
    append_str(line, sizeof(line), " body=");
    append_num(line, sizeof(line), (int)bl);
    append_str(line, sizeof(line), " pretty=");
    append_num(line, sizeof(line), pretty_used);
    append_str(line, sizeof(line), " truncated=");
    append_num(line, sizeof(line), truncated);
    append_str(line, sizeof(line), " pin=");
    append_num(line, sizeof(line), https ? pin_state : 0);
    gui_log(line);
}

/* ---- 送信 ---- */

static const char *url_error_text(int rc, int ja) {
    switch (rc) {
    case API_ERR_SCHEME:
        return ja ? "URL は http:// か https:// で"
                    "始めてください"
                  : "URL must start with http:// or "
                    "https://";
    case API_ERR_HOST:
        return ja ? "ホスト名が読めません (ASCII の"
                    "英数字・-・. のみ)"
                  : "Bad host name (ASCII letters, "
                    "digits, - and . only)";
    case API_ERR_PORT:
        return ja ? "ポートは 1〜65535 で指定して"
                    "ください"
                  : "Port must be 1-65535";
    case API_ERR_USERINFO:
        return ja ? "URL への資格情報埋め込み "
                    "(user:pass@) は未対応です。"
                    "Authorization ヘッダを使って"
                    "ください"
                  : "Credentials in the URL "
                    "(user:pass@) are not supported; "
                    "use an Authorization header";
    case API_ERR_IPV6:
        return ja ? "[IPv6] リテラルは未対応です"
                  : "[IPv6] literals are not supported";
    case API_ERR_TOO_LONG:
        return ja ? "URL が長すぎます (511 バイトまで)"
                  : "URL too long (511 bytes max)";
    default:
        return ja ? "URL に使えない文字があります"
                  : "URL contains unusable characters";
    }
}

static void do_send(void) {
    api_url u;
    int rc = api_url_parse(url_buf, &u);
    if (rc != 0) {
        copy_str(status_note, sizeof(status_note),
                 url_error_text(rc, LANG_JA));
        gui_log("apiclient: bad url refused");
        return;
    }
    int err_line = 0;
    int req_len = api_build_request(
        method_id, &u, headers_buf, body_buf,
        g_strlen(body_buf), req_buf, REQ_CAP, &err_line);
    if (req_len < 0) {
        status_note[0] = '\0';
        if (req_len == API_ERR_MANAGED) {
            append_str(status_note, sizeof(status_note),
                       L("Header line ",
                         "ヘッダ "));
            append_num(status_note, sizeof(status_note),
                       err_line);
            append_str(
                status_note, sizeof(status_note),
                L(": Host / Content-Length / "
                  "Connection / Transfer-Encoding are "
                  "set automatically; remove it",
                  " 行目: Host・Content-Length・"
                  "Connection・Transfer-Encoding は"
                  "自動で付くので消してください"));
        } else if (req_len == API_ERR_TOO_BIG) {
            set_note("Request over 8192 bytes; shorten "
                     "headers or body",
                     "リクエストが 8192 バイトを超え"
                     "ます。ヘッダか本文を短くして"
                     "ください");
        } else {
            append_str(status_note, sizeof(status_note),
                       L("Header line ", "ヘッダ "));
            append_num(status_note, sizeof(status_note),
                       err_line);
            append_str(status_note, sizeof(status_note),
                       L(" is not 'Name: value'",
                         " 行目が「名前: 値」の形では"
                         "ありません"));
        }
        gui_log("apiclient: request build refused");
        return;
    }
    set_note("Sending... (screen pauses until the "
             "response arrives)",
             "送信中… (応答が来るまで画面は止まります)");
    draw();
    static gui_apiclient_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_APICLIENT_SEND;
    io.https = (uint32_t)u.https;
    io.port = (uint32_t)u.port;
    io.method = (uint32_t)method_id;
    io.req_buf = (uint64_t)(uintptr_t)req_buf;
    io.req_len = (uint32_t)req_len;
    io.resp_buf = (uint64_t)(uintptr_t)resp_raw;
    io.resp_cap = RESP_CAP;
    copy_str(io.host, sizeof(io.host), u.host);
    int call_rc = gui_apiclient(&io);
    /* 認証ヘッダを含む作業バッファは消す。 */
    g_memset(req_buf, 0, sizeof(req_buf));
    if (call_rc != 0) {
        set_note("Send delegation failed",
                 "送信の委譲に失敗しました");
        gui_log("apiclient: delegation failed");
        return;
    }
    if (io.result != GUI_APICLIENT_OK) {
        copy_str(status_note, sizeof(status_note),
                 io.error[0] != '\0'
                     ? io.error
                     : L("Send failed", "送信失敗"));
        char line[96];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   "apiclient: send failed result=");
        append_num(line, sizeof(line), (int)io.result);
        gui_log(line);
        resp_status = 0;
        resp_disp[0] = '\0';
        resp_disp_len = 0;
        resp_note[0] = '\0';
        int dropped = record_history(0);
        if (dropped > 0) {
            append_str(status_note, sizeof(status_note),
                       L(" (secret headers not saved "
                         "to history)",
                         " (認証ヘッダは履歴に保存して"
                         "いません)"));
        }
        return;
    }
    api_response r;
    if (api_parse_response(resp_raw, io.resp_len, &r) !=
        0) {
        set_note("Response could not be parsed as HTTP "
                 "(raw bytes shown)",
                 "応答を HTTP として解析できません"
                 "でした (生バイトを表示)");
        resp_status = 0;
        size_t w = 0;
        for (uint32_t i = 0; i < io.resp_len &&
                             w + 1 < sizeof(resp_disp);
             i++) {
            uint8_t c = (uint8_t)resp_raw[i];
            resp_disp[w++] =
                (c == 0 || (c < 0x20 && c != '\n' &&
                            c != '\t' && c != '\r'))
                    ? '.'
                    : (char)c;
        }
        resp_disp[w] = '\0';
        resp_disp_len = (int)w;
        resp_body_disp_off = 0;
        resp_note[0] = '\0';
        append_str(resp_note, sizeof(resp_note),
                   L("unparsable response, ",
                     "解析できない応答、"));
        append_num(resp_note, sizeof(resp_note),
                   (int)io.resp_len);
        append_str(resp_note, sizeof(resp_note),
                   L(" bytes", " バイト"));
        gui_log("apiclient: unparsable response");
        (void)record_history(0);
        return;
    }
    build_response_display(&r, io.resp_len,
                           (int)io.truncated,
                           (int)io.pin_state, u.https);
    int dropped = record_history(r.status);
    status_note[0] = '\0';
    append_str(status_note, sizeof(status_note),
               L("Done. ", "完了。"));
    append_str(status_note, sizeof(status_note), resp_note);
    if (dropped > 0) {
        append_str(status_note, sizeof(status_note),
                   L(" Secret headers were not saved "
                     "to history.",
                     " 認証ヘッダは履歴に保存してい"
                     "ません。"));
    } else if (dropped < 0) {
        append_str(status_note, sizeof(status_note),
                   L(" History could not be saved.",
                     " 履歴を保存できませんでした。"));
    }
    focus_field = F_RESPONSE;
}

/* ---- 編集 ---- */

static void insert_bytes(int f, const char *s, int n,
                         int partial_ok) {
    char *buf = field_bufs[f];
    int cap = field_caps[f];
    int len = field_len(f);
    clamp_cursor(f);
    int cur = cursor_pos[f];
    if (len + n >= cap) {
        if (!partial_ok) {
            set_note("Field is full (limit shown in "
                     "the label)",
                     "入力欄が上限です (上限はラベルに"
                     "表示)");
            return;
        }
        int room = cap - 1 - len;
        if (room <= 0) {
            set_note("Field is full (limit shown in "
                     "the label)",
                     "入力欄が上限です (上限はラベルに"
                     "表示)");
            return;
        }
        int cut = 0;
        while (cut < room && cut < n) {
            int step = u8_step(s + cut, n - cut);
            if (cut + step > room) {
                break;
            }
            cut += step;
        }
        n = cut;
        set_note("Pasted text was cut at the field "
                 "limit",
                 "貼り付けが入力欄の上限で切れました");
        if (n == 0) {
            return;
        }
    }
    for (int i = len; i >= cur; i--) {
        buf[i + n] = buf[i];
    }
    for (int i = 0; i < n; i++) {
        buf[cur + i] = s[i];
    }
    cursor_pos[f] = cur + n;
}

static void insert_str(int f, const char *s) {
    insert_bytes(f, s, (int)g_strlen(s), 1);
}

static void backspace_field(int f) {
    char *buf = field_bufs[f];
    clamp_cursor(f);
    int cur = cursor_pos[f];
    if (cur == 0) {
        return;
    }
    int prev = u8_prev(buf, cur);
    int len = field_len(f);
    for (int i = cur; i <= len; i++) {
        buf[i - (cur - prev)] = buf[i];
    }
    cursor_pos[f] = prev;
}

static void delete_field(int f) {
    char *buf = field_bufs[f];
    clamp_cursor(f);
    int cur = cursor_pos[f];
    int len = field_len(f);
    if (cur >= len) {
        return;
    }
    int step = u8_step(buf + cur, len - cur);
    for (int i = cur + step; i <= len; i++) {
        buf[i - step] = buf[i];
    }
}

static void move_vertical(int f, int dir) {
    char *buf = field_bufs[f];
    clamp_cursor(f);
    int cur = cursor_pos[f];
    int ls = line_start_of(buf, cur);
    int col = 0;
    for (int p = ls; p < cur;) {
        p += u8_step(buf + p, cur - p);
        col++;
    }
    int target;
    if (dir < 0) {
        if (ls == 0) {
            return;
        }
        target = line_start_of(buf, ls - 1);
    } else {
        int le = line_end_of(buf, cur);
        if (buf[le] != '\n') {
            return;
        }
        target = le + 1;
    }
    int le = line_end_of(buf, target);
    int p = target;
    for (int i = 0; i < col && p < le; i++) {
        p += u8_step(buf + p, le - p);
    }
    cursor_pos[f] = p;
}

static void paste_into_focus(void) {
    if (focus_field >= F_RESPONSE) {
        set_note("Select the URL, headers or body "
                 "field to paste",
                 "貼り付け先の欄 (URL・ヘッダ・本文) "
                 "を選んでください");
        return;
    }
    long n = gui_textclip_get(clip_buf, sizeof(clip_buf));
    if (n <= 0) {
        set_note("Clipboard is empty",
                 "クリップボードが空です");
        return;
    }
    int w = 0;
    for (long i = 0; i < n; i++) {
        char c = clip_buf[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n' && focus_field == F_URL) {
            c = ' ';
        }
        if ((uint8_t)c < 0x20 && c != '\n' && c != '\t') {
            continue;
        }
        clip_buf[w++] = c;
    }
    clip_buf[w] = '\0';
    insert_bytes(focus_field, clip_buf, w, 1);
    gui_log("apiclient: pasted");
}

static void copy_response_body(void) {
    if (resp_disp_len == 0) {
        set_note("No response to copy yet",
                 "コピーできる応答がまだありません");
        return;
    }
    const char *body = resp_disp + resp_body_disp_off;
    size_t len = g_strlen(body);
    int truncated = 0;
    if (len > GUI_TEXTCLIP_MAX) {
        len = GUI_TEXTCLIP_MAX;
        truncated = 1;
    }
    if (gui_textclip_set(body, len, 0) != 0) {
        set_note("Copy failed", "コピーに失敗しました");
        return;
    }
    gui_log("apiclient: response body copied");
    set_note(truncated ? "Response body copied (cut at "
                         "the clipboard limit)"
                       : "Response body copied",
             truncated ? "応答本文をコピーしました "
                         "(クリップボード上限で切断)"
                       : "応答本文をコピーしました");
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = (uint32_t)c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        if (ui_mode == MODE_SAVE_NAME) {
            append_str(save_name, sizeof(save_name),
                       ime.commit);
        } else if (focus_field < F_RESPONSE) {
            insert_str(focus_field, ime.commit);
        }
    }
    return ime.consumed != 0;
}

static int ime_try_feed(int c) {
    if (!ime.on) {
        return 0;
    }
    if (ime.active || (c >= 32 && c <= 126) || c == '\b' ||
        c == 0x7F) {
        return ime_feed_key(c);
    }
    return 0;
}

/* 画面モードをシェルへ知らせる (Esc の転送判定)。
 * 通常画面の Esc はターミナルへ戻り、一覧・
 * 保存名入力の Esc はここへ届いて取り消しになる。 */
static void set_ui_mode(int mode) {
    ui_mode = mode;
    static gui_apiclient_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_APICLIENT_REPORT_MODE;
    io.mode = (uint32_t)mode;
    (void)gui_apiclient(&io);
}

/* ---- 一覧 (履歴・保存) と保存 ---- */

static const char *list_text(void) {
    return list_kind == LIST_HISTORY ? hist_text
                                     : saved_text;
}

static size_t list_len(void) {
    return list_kind == LIST_HISTORY ? hist_len
                                     : saved_len;
}

static int list_count(void) {
    return api_store_count(list_text(), list_len());
}

static void open_list(int kind) {
    list_kind = kind;
    set_ui_mode(MODE_LIST);
    list_sel = 0;
    list_scroll = 0;
    char line[64];
    line[0] = '\0';
    append_str(line, sizeof(line), "apiclient: list ");
    append_str(line, sizeof(line),
               kind == LIST_HISTORY ? "history"
                                    : "saved");
    append_str(line, sizeof(line), " count=");
    append_num(line, sizeof(line), list_count());
    gui_log(line);
}

static void load_entry(const api_entry *e) {
    method_id = e->method;
    copy_str(url_buf, sizeof(url_buf), e->url);
    copy_str(headers_buf, sizeof(headers_buf), e->headers);
    copy_str(body_buf, sizeof(body_buf), e->body);
    cursor_pos[F_URL] = field_len(F_URL);
    cursor_pos[F_HEADERS] = field_len(F_HEADERS);
    cursor_pos[F_BODY] = field_len(F_BODY);
    field_scroll[F_URL] = 0;
    field_scroll[F_HEADERS] = 0;
    field_scroll[F_BODY] = 0;
    focus_field = F_URL;
    set_ui_mode(MODE_MAIN);
}

static void list_load_selected(void) {
    int count = list_count();
    if (count == 0 || list_sel >= count) {
        return;
    }
    /* 一覧は新しい順。保存形式は古い順。 */
    int index = count - 1 - list_sel;
    static api_entry e;
    if (api_store_get(list_text(), list_len(), index,
                      &e) != 0) {
        set_note("That entry could not be read",
                 "その項目を読めませんでした");
        return;
    }
    load_entry(&e);
    char line[128];
    line[0] = '\0';
    append_str(line, sizeof(line), "apiclient: loaded ");
    append_str(line, sizeof(line),
               list_kind == LIST_HISTORY ? "history"
                                         : "saved");
    append_str(line, sizeof(line), " method=");
    append_str(line, sizeof(line),
               API_METHOD_NAMES[e.method]);
    append_str(line, sizeof(line), " status=");
    append_num(line, sizeof(line), e.status);
    gui_log(line);
    status_note[0] = '\0';
    append_str(status_note, sizeof(status_note),
               L("Loaded ", "読み込みました: "));
    append_str(status_note, sizeof(status_note),
               API_METHOD_NAMES[e.method]);
    append_str(status_note, sizeof(status_note), " ");
    append_str(status_note, sizeof(status_note), e.url);
    if (e.has_secret) {
        append_str(status_note, sizeof(status_note),
                   L(" (includes secret headers)",
                     " (認証ヘッダを含みます)"));
    }
}

static void list_delete_selected(void) {
    int count = list_count();
    if (count == 0 || list_sel >= count) {
        return;
    }
    int index = count - 1 - list_sel;
    size_t new_len = 0;
    if (list_kind == LIST_HISTORY) {
        if (api_store_delete(hist_text, hist_len, index,
                             &new_len) != 0) {
            return;
        }
        hist_len = new_len;
        hist_text[hist_len] = '\0';
        (void)persist_store(HIST_FILE, hist_text,
                            hist_len);
    } else {
        if (api_store_delete(saved_text, saved_len, index,
                             &new_len) != 0) {
            return;
        }
        saved_len = new_len;
        saved_text[saved_len] = '\0';
        (void)persist_store(SAVED_FILE, saved_text,
                            saved_len);
    }
    if (list_sel >= list_count() && list_sel > 0) {
        list_sel--;
    }
    gui_log(list_kind == LIST_HISTORY
                ? "apiclient: history entry deleted"
                : "apiclient: saved entry deleted");
    set_note("Entry deleted", "項目を削除しました");
}

static void request_save(void) {
    set_ui_mode(MODE_SAVE_NAME);
    save_name[0] = '\0';
    gui_log("apiclient: save name asked");
}

static void do_save_named(void) {
    if (save_name[0] == '\0') {
        set_note("Type a name, then Enter (Esc = "
                 "cancel)",
                 "名前を入力して Enter (Esc = 中止)");
        return;
    }
    /* 同名の保存があれば置き換える。 */
    int count = api_store_count(saved_text, saved_len);
    for (int i = count - 1; i >= 0; i--) {
        static api_entry old;
        if (api_store_get(saved_text, saved_len, i,
                          &old) == 0 &&
            g_strlen(old.name) == g_strlen(save_name)) {
            int same = 1;
            for (size_t k = 0; save_name[k] != '\0'; k++) {
                if (old.name[k] != save_name[k]) {
                    same = 0;
                }
            }
            if (same) {
                size_t nl = 0;
                if (api_store_delete(saved_text, saved_len,
                                     i, &nl) == 0) {
                    saved_len = nl;
                    saved_text[saved_len] = '\0';
                }
            }
        }
    }
    static api_entry e;
    current_entry(&e, save_name, 0);
    int dropped = include_secrets
                      ? 0
                      : api_headers_secret_count(headers_buf);
    if (api_store_append(saved_text, STORE_CAP - 1,
                         &saved_len, &e, include_secrets,
                         STORE_MAX_ENTRIES) != 0) {
        set_note("Could not save (store full)",
                 "保存できませんでした (保存領域が"
                 "いっぱいです)");
        set_ui_mode(MODE_MAIN);
        return;
    }
    saved_text[saved_len] = '\0';
    int ok = persist_store(SAVED_FILE, saved_text,
                           saved_len);
    set_ui_mode(MODE_MAIN);
    char line[160];
    line[0] = '\0';
    append_str(line, sizeof(line), "apiclient: saved ");
    append_str(line, sizeof(line), save_name);
    append_str(line, sizeof(line), " count=");
    append_num(line, sizeof(line),
               api_store_count(saved_text, saved_len));
    append_str(line, sizeof(line), " dropped_secret=");
    append_num(line, sizeof(line), dropped);
    append_str(line, sizeof(line), " secrets_included=");
    append_num(line, sizeof(line), include_secrets);
    gui_log(line);
    status_note[0] = '\0';
    append_str(status_note, sizeof(status_note),
               ok ? L("Saved as ", "保存しました: ")
                  : L("Save failed for ",
                      "保存に失敗しました: "));
    append_str(status_note, sizeof(status_note),
               save_name);
    if (dropped > 0) {
        append_str(status_note, sizeof(status_note),
                   L(" (secret headers not saved)",
                     " (認証ヘッダは保存していません)"));
    } else if (include_secrets &&
               api_headers_secret_count(headers_buf) >
                   0) {
        append_str(status_note, sizeof(status_note),
                   L(" (secret headers saved in plain "
                     "text!)",
                     " (認証ヘッダを平文で保存しました!)"));
    }
}

/* ---- 描画 ---- */

static int char_width(const char *s, int step, int px) {
    if (step == 1 && s[0] == '\t') {
        return (int)gui_text_aa_w("    ", (uint32_t)px);
    }
    char tmp[8];
    int n = step < 7 ? step : 7;
    for (int i = 0; i < n; i++) {
        tmp[i] = s[i];
    }
    tmp[n] = '\0';
    if (step == 1 && (uint8_t)s[0] < 0x20) {
        return (int)gui_text_aa_w(".", (uint32_t)px);
    }
    int w = (int)gui_text_aa_w(tmp, (uint32_t)px);
    return w > 0 ? w : px / 2;
}

static int width_until(const char *buf, int start, int end,
                       int px) {
    int x = 0;
    int p = start;
    while (p < end) {
        int step = u8_step(buf + p, end - p);
        x += char_width(buf + p, step, px);
        p += step;
    }
    return x;
}

static void draw_box(int x, int y, int w, int h,
                     int focused) {
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                   (uint32_t)h, 4, g_theme.card);
    gui_stroke_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                     (uint32_t)h, 4,
                     focused ? g_theme.accent
                             : g_theme.border);
}

static int draw_span(int x0, int y, int width,
                     const char *buf, int start, int end,
                     int hscroll, int cursor_at) {
    int px = (int)g_theme.aa_body_px;
    int x = x0 - hscroll;
    int cursor_x = -1;
    int p = start;
    while (p < end) {
        int step = u8_step(buf + p, end - p);
        int w = char_width(buf + p, step, px);
        if (p == cursor_at) {
            cursor_x = x;
        }
        if (x + w > x0 && x < x0 + width) {
            char tmp[8];
            int n = step < 7 ? step : 7;
            for (int i = 0; i < n; i++) {
                tmp[i] = buf[p + i];
            }
            tmp[n] = '\0';
            if (step == 1 && buf[p] == '\t') {
                /* 空白として描かない。 */
            } else if (step == 1 &&
                       (uint8_t)buf[p] < 0x20) {
                gui_text_small((uint32_t)x, (uint32_t)y,
                               ".", g_theme.dim, -1);
            } else {
                gui_text_small((uint32_t)x, (uint32_t)y,
                               tmp, g_theme.text, -1);
            }
        }
        x += w;
        p += step;
    }
    if (cursor_at == end) {
        cursor_x = x;
    }
    return cursor_x;
}

/* 複数行ペイン。scroll / hscroll はカーソル追従で
 * 書き戻す。gutter が真なら行番号を出す。 */
static void draw_pane(int x, int y, int w, int h,
                      const char *buf, int len,
                      int *scroll, int *hscroll,
                      int focused, int cursor_at,
                      int gutter) {
    int ch = (int)g_theme.cell_h;
    int px = (int)g_theme.aa_body_px;
    draw_box(x, y, w, h, focused);
    int lines_vis = (h - 8) / ch;
    if (lines_vis < 1) {
        lines_vis = 1;
    }
    int gx = gutter ? GUTTER_W : 8;
    if (cursor_at >= 0) {
        int cursor_line = 0;
        for (int p = 0; p < cursor_at && p < len; p++) {
            if (buf[p] == '\n') {
                cursor_line++;
            }
        }
        if (cursor_line < *scroll) {
            *scroll = cursor_line;
        }
        if (cursor_line >= *scroll + lines_vis) {
            *scroll = cursor_line - lines_vis + 1;
        }
        int ls = line_start_of(buf, cursor_at);
        int cur_w = width_until(buf, ls, cursor_at, px);
        int inner_w = w - gx - 12;
        if (cur_w - *hscroll > inner_w - 4) {
            *hscroll = cur_w - inner_w + 4;
        }
        if (cur_w - *hscroll < 0) {
            *hscroll = cur_w;
        }
    }
    if (*scroll < 0) {
        *scroll = 0;
    }
    if (*hscroll < 0) {
        *hscroll = 0;
    }
    int pos = 0;
    int line = 0;
    while (line < *scroll && pos < len) {
        if (buf[pos] == '\n') {
            line++;
        }
        pos++;
    }
    for (int row = 0; row < lines_vis; row++) {
        int le = pos;
        while (le < len && buf[le] != '\n') {
            le++;
        }
        int ty = y + 4 + row * ch;
        if (gutter) {
            char num[12];
            num[0] = '\0';
            append_num(num, sizeof(num), line + 1);
            uint32_t nw =
                gui_text_aa_w(num, g_theme.aa_body_px);
            gui_text_small(
                (uint32_t)(x + GUTTER_W - 6 - (int)nw),
                (uint32_t)ty, num, g_theme.dim, -1);
        }
        int cursor_x = draw_span(
            x + gx, ty, w - gx - 8, buf, pos, le,
            *hscroll,
            cursor_at >= pos && cursor_at <= le
                ? cursor_at
                : -1);
        if (cursor_at >= 0 && cursor_x >= x + gx &&
            cursor_x < x + w - 4 && cursor_at >= pos &&
            cursor_at <= le) {
            gui_fill((uint32_t)cursor_x, (uint32_t)ty, 2,
                     (uint32_t)ch, g_theme.accent);
        }
        if (le >= len) {
            break;
        }
        pos = le + 1;
        line++;
    }
}

static void draw_button(int x, int y, int w, int h,
                        const char *label, int on) {
    uint32_t face = on ? g_theme.accent : g_theme.card;
    if (!on && ui_mode == MODE_MAIN &&
        gui_hover(x, y, w, h)) {
        face = g_theme.hover;
    }
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                   (uint32_t)h, 6, face);
    uint32_t tw =
        gui_text_aa_w(label, g_theme.aa_body_px);
    int tx = x + ((w - (int)tw) / 2);
    if (tx < x + 4) {
        tx = x + 4;
    }
    gui_text_small((uint32_t)tx,
                   (uint32_t)(y + (h - (int)g_theme.cell_h) /
                                  2),
                   label, on ? 0xFFFFFF : g_theme.text,
                   (int32_t)face);
}

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    int px_body = (int)g_theme.aa_body_px;
    uint32_t w = gui_text_aa_w(ime.display,
                               (uint32_t)px_body) +
                 96;
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        uint32_t cw = gui_text_aa_w(ime.cand[i],
                                    (uint32_t)px_body) +
                      96;
        if (cw > w) {
            w = cw;
        }
    }
    uint32_t maxw = g_theme.surf_w > 24
                        ? g_theme.surf_w - 24
                        : w;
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
    gui_fill((uint32_t)px, (uint32_t)(py + (int)h - 2), w,
             2, acc);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime.display, 0xFFFFFF, (int32_t)panel);
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        int ry = py + 4 + (int)(i + 1) * ch;
        int chosen = (int)i == (int)ime.cand_index;
        if (chosen) {
            gui_fill((uint32_t)(px + 2), (uint32_t)ry,
                     w - 4, (uint32_t)ch, acc);
        }
        char line[96];
        line[0] = '\0';
        append_num(line, sizeof(line), (int)i + 1);
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), ime.cand[i]);
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry,
                       line,
                       chosen ? 0xFFFFFF : g_theme.text,
                       (int32_t)(chosen ? acc : panel));
    }
    ime_panel_x = px;
    ime_panel_y = py;
    ime_panel_w = (int)w;
    ime_panel_rows = rows;
}

static void draw_list(int w, int h) {
    int ch = (int)g_theme.cell_h;
    int pw = w - 80;
    if (pw > 760) {
        pw = 760;
    }
    int ph = h - 70;
    if (ph > 460) {
        ph = 460;
    }
    int px = (w - pw) / 2;
    int py = (h - ph) / 2;
    geo_list_x = px;
    geo_list_y = py;
    geo_list_w = pw;
    gui_fill_round((uint32_t)px, (uint32_t)py,
                   (uint32_t)pw, (uint32_t)ph, 8,
                   g_theme.window_bg);
    gui_stroke_round((uint32_t)px, (uint32_t)py,
                     (uint32_t)pw, (uint32_t)ph, 8,
                     g_theme.accent);
    char title[128];
    title[0] = '\0';
    append_str(title, sizeof(title),
               list_kind == LIST_HISTORY
                   ? L("History (newest first)",
                       "履歴 (新しい順)")
                   : L("Saved requests (newest first)",
                       "保存したリクエスト (新しい順)"));
    append_str(title, sizeof(title), "  ");
    append_num(title, sizeof(title), list_count());
    append_str(title, sizeof(title),
               L(" / 20", " / 20 件"));
    gui_text_small((uint32_t)(px + 12),
                   (uint32_t)(py + 8), title,
                   g_theme.accent, -1);
    int row_h = ch + 6;
    int row_y = py + 8 + ch + 6;
    int vis = (ph - (row_y - py) - ch - 16) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_list_row_y = row_y;
    geo_list_row_h = row_h;
    geo_list_vis = vis;
    int count = list_count();
    if (list_sel < list_scroll) {
        list_scroll = list_sel;
    }
    if (list_sel >= list_scroll + vis) {
        list_scroll = list_sel - vis + 1;
    }
    if (count == 0) {
        gui_text_small(
            (uint32_t)(px + 12), (uint32_t)row_y,
            list_kind == LIST_HISTORY
                ? L("(no history yet - send a request)",
                    "(履歴はまだありません。"
                    "リクエストを送ると残ります)")
                : L("(nothing saved yet - F6 saves)",
                    "(保存はまだありません。"
                    "F6 で保存できます)"),
            g_theme.dim, -1);
    }
    for (int row = 0; row < vis; row++) {
        int sel = list_scroll + row;
        if (sel >= count) {
            break;
        }
        int index = count - 1 - sel;
        static api_entry e;
        if (api_store_get(list_text(), list_len(), index,
                          &e) != 0) {
            continue;
        }
        int ry = row_y + row * row_h;
        if (sel == list_sel) {
            gui_fill_round((uint32_t)(px + 6),
                           (uint32_t)ry,
                           (uint32_t)(pw - 12),
                           (uint32_t)row_h, 4,
                           g_theme.accent);
        }
        char line[640];
        line[0] = '\0';
        if (list_kind == LIST_SAVED && e.name[0] != '\0') {
            append_str(line, sizeof(line), e.name);
            append_str(line, sizeof(line), "  ");
        }
        append_str(line, sizeof(line),
                   API_METHOD_NAMES[e.method]);
        append_str(line, sizeof(line), " ");
        append_str(line, sizeof(line), e.url);
        if (e.status != 0) {
            append_str(line, sizeof(line), "  -> ");
            append_num(line, sizeof(line), e.status);
        }
        if (e.has_secret) {
            append_str(line, sizeof(line),
                       L("  [secret]", "  [認証情報あり]"));
        }
        gui_text_small((uint32_t)(px + 12),
                       (uint32_t)(ry + 3), line,
                       sel == list_sel ? 0xFFFFFF
                                       : g_theme.text,
                       -1);
    }
    gui_text_small(
        (uint32_t)(px + 12),
        (uint32_t)(py + ph - ch - 8),
        L("Up/Down select, Enter load, Alt+D delete, "
          "Esc back",
          "上下 = 選択、Enter = 読み込み、"
          "Alt+D = 削除、Esc = 戻る"),
        g_theme.dim, -1);
}

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    int ch = (int)g_theme.cell_h;
    gui_clear(g_theme.window_bg);
    int status_h = ch * 2 + 16;
    int y = 8;
    /* 上段: メソッド / URL / 送信。 */
    geo_top_y = y;
    int top_h = ch + 8;
    geo_method_x = 8;
    geo_method_w = 92;
    char mlabel[32];
    mlabel[0] = '\0';
    append_str(mlabel, sizeof(mlabel),
               API_METHOD_NAMES[method_id]);
    append_str(mlabel, sizeof(mlabel), " v");
    draw_button(geo_method_x, y, geo_method_w, top_h,
                mlabel, 0);
    geo_send_w = 92;
    geo_send_x = w - 8 - geo_send_w;
    draw_button(geo_send_x, y, geo_send_w, top_h,
                L("Send", "送信"), 1);
    geo_url_x = geo_method_x + geo_method_w + 8;
    geo_url_w = geo_send_x - 8 - geo_url_x;
    geo_url_y = y;
    geo_url_h = top_h;
    draw_pane(geo_url_x, geo_url_y, geo_url_w, geo_url_h,
              url_buf, field_len(F_URL),
              &field_scroll[F_URL],
              &field_hscroll[F_URL],
              focus_field == F_URL && ui_mode == MODE_MAIN,
              focus_field == F_URL ? cursor_pos[F_URL]
                                   : -1,
              0);
    y += top_h + 6;
    /* ヘッダ欄。 */
    char label[256];
    label[0] = '\0';
    append_str(label, sizeof(label),
               L("Headers (one per line, Name: value; "
                 "max 2047 bytes)",
                 "ヘッダ (1 行 1 件「名前: 値」、"
                 "2047 バイトまで)"));
    int secret_n = api_headers_secret_count(headers_buf);
    if (secret_n > 0) {
        append_str(label, sizeof(label),
                   include_secrets
                       ? L("  [secret headers WILL be "
                           "saved in plain text]",
                           "  [認証ヘッダも平文で"
                           "保存されます]")
                       : L("  [secret headers are not "
                           "saved]",
                           "  [認証ヘッダは保存され"
                           "ません]"));
    }
    gui_text_small(8, (uint32_t)y, label,
                   focus_field == F_HEADERS
                       ? g_theme.accent
                       : g_theme.dim,
                   -1);
    y += ch + 2;
    geo_hdr_y = y;
    geo_hdr_h = ch * 3 + 8;
    draw_pane(8, geo_hdr_y, w - 16, geo_hdr_h,
              headers_buf, field_len(F_HEADERS),
              &field_scroll[F_HEADERS],
              &field_hscroll[F_HEADERS],
              focus_field == F_HEADERS &&
                  ui_mode == MODE_MAIN,
              focus_field == F_HEADERS
                  ? cursor_pos[F_HEADERS]
                  : -1,
              1);
    y += geo_hdr_h + 6;
    /* 本文欄。 */
    gui_text_small(
        8, (uint32_t)y,
        L("Body (max 4095 bytes; Content-Length is "
          "set automatically)",
          "本文 (4095 バイトまで。Content-Length は"
          "自動で付きます)"),
        focus_field == F_BODY ? g_theme.accent
                              : g_theme.dim,
        -1);
    y += ch + 2;
    geo_body_y = y;
    geo_body_h = ch * 3 + 8;
    draw_pane(8, geo_body_y, w - 16, geo_body_h, body_buf,
              field_len(F_BODY), &field_scroll[F_BODY],
              &field_hscroll[F_BODY],
              focus_field == F_BODY &&
                  ui_mode == MODE_MAIN,
              focus_field == F_BODY ? cursor_pos[F_BODY]
                                    : -1,
              1);
    y += geo_body_h + 6;
    /* 応答欄。 */
    label[0] = '\0';
    append_str(label, sizeof(label),
               L("Response", "応答"));
    if (resp_note[0] != '\0') {
        append_str(label, sizeof(label), ": ");
        append_str(label, sizeof(label), resp_note);
    } else {
        append_str(
            label, sizeof(label),
            L(" (Alt+S or Enter in the URL field to "
              "send; redirects are not followed)",
              " (Alt+S、または URL 欄で Enter で送信。"
              "リダイレクトは追いません)"));
    }
    gui_text_small(8, (uint32_t)y, label,
                   focus_field == F_RESPONSE
                       ? g_theme.accent
                       : g_theme.dim,
                   -1);
    y += ch + 2;
    geo_resp_y = y;
    geo_resp_h = h - status_h - y - 6;
    if (geo_resp_h < ch * 2) {
        geo_resp_h = ch * 2;
    }
    if (resp_disp_len > 0) {
        draw_pane(8, geo_resp_y, w - 16, geo_resp_h,
                  resp_disp, resp_disp_len, &resp_scroll,
                  &resp_hscroll,
                  focus_field == F_RESPONSE &&
                      ui_mode == MODE_MAIN,
                  -1, 1);
    } else {
        draw_box(8, geo_resp_y, w - 16, geo_resp_h,
                 focus_field == F_RESPONSE &&
                     ui_mode == MODE_MAIN);
        gui_text_small(
            16, (uint32_t)(geo_resp_y + 6),
            L("HTTPS: TLS 1.2 with certificate "
              "pinning (first use stores the pin, "
              "shared with the browser; no CA "
              "validation). HTTP is plain text.",
              "HTTPS は TLS 1.2・証明書ピンニング"
              " (初回にピンを保存しブラウザと共有。"
              "CA 検証は無し)。HTTP は平文です。"),
            g_theme.dim, -1);
    }
    /* 状態行。 */
    int sy = h - status_h;
    gui_fill(0, (uint32_t)sy, (uint32_t)w,
             (uint32_t)status_h, g_theme.card);
    char line1[512];
    line1[0] = '\0';
    if (ui_mode == MODE_SAVE_NAME) {
        append_str(line1, sizeof(line1),
                   L("Save as: ", "保存名: "));
        append_str(line1, sizeof(line1), save_name);
        append_str(line1, sizeof(line1), "_");
        if (secret_n > 0 && !include_secrets) {
            append_str(line1, sizeof(line1),
                       L("  (secret headers will not "
                         "be saved)",
                         "  (認証ヘッダは保存され"
                         "ません)"));
        } else if (secret_n > 0 && include_secrets) {
            append_str(line1, sizeof(line1),
                       L("  (secret headers WILL be "
                         "saved in plain text!)",
                         "  (認証ヘッダも平文で保存"
                         "されます!)"));
        }
        append_str(line1, sizeof(line1),
                   L("  Enter = save, Esc = cancel",
                     "  Enter = 保存、Esc = 中止"));
    } else if (status_note[0] != '\0') {
        append_str(line1, sizeof(line1), status_note);
    } else {
        append_str(
            line1, sizeof(line1),
            include_secrets
                ? L("Secrets: SAVED in plain text "
                    "(Alt+K to stop)",
                    "認証情報: 平文で保存します "
                    "(Alt+K で停止)")
                : L("Secrets: not saved to history "
                    "or saved requests (Alt+K to "
                    "include)",
                    "認証情報: 履歴・保存には残し"
                    "ません (Alt+K で含める)"));
    }
    if (ime.on) {
        append_str(line1, sizeof(line1), "  [IME]");
    }
    gui_text_small(12, (uint32_t)(sy + 5), line1,
                   include_secrets && secret_n > 0
                       ? 0xC05030
                       : g_theme.text,
                   -1);
    gui_text_small(
        12, (uint32_t)(sy + 7 + ch),
        L("Alt+S send, Alt+M method, Tab field, "
          "Alt+H history, Alt+L saved, F6 save, "
          "Alt+J JSON, Alt+K secrets, Ctrl+C/V, "
          "F9 IME, Esc",
          "Alt+S 送信、Alt+M メソッド、Tab 欄移動、"
          "Alt+H 履歴、Alt+L 保存一覧、F6 保存、"
          "Alt+J JSON、Alt+K 認証情報、Ctrl+C/V、"
          "F9 日本語、Esc"),
        g_theme.dim, -1);
    if (ui_mode == MODE_LIST) {
        draw_list(w, h);
    }
    draw_ime_panel(sy);
}

/* ---- キー ---- */

static void cycle_method(void) {
    method_id = (method_id + 1) % API_METHOD_COUNT;
    char line[64];
    line[0] = '\0';
    append_str(line, sizeof(line), "apiclient: method ");
    append_str(line, sizeof(line),
               API_METHOD_NAMES[method_id]);
    gui_log(line);
    status_note[0] = '\0';
    append_str(status_note, sizeof(status_note),
               L("Method: ", "メソッド: "));
    append_str(status_note, sizeof(status_note),
               API_METHOD_NAMES[method_id]);
}

static void toggle_secrets(void) {
    include_secrets = !include_secrets;
    gui_log(include_secrets
                ? "apiclient: secrets will be saved"
                : "apiclient: secrets not saved");
    set_note(include_secrets
                 ? "Secret headers WILL be saved in "
                   "plain text from now on"
                 : "Secret headers will not be saved",
             include_secrets
                 ? "今後、認証ヘッダも平文で保存します"
                 : "認証ヘッダは保存しません");
}

static void toggle_json(void) {
    json_pretty = !json_pretty;
    gui_log(json_pretty ? "apiclient: json pretty on"
                        : "apiclient: json pretty off");
    set_note(json_pretty ? "JSON pretty printing on "
                           "(applies to the next "
                           "response)"
                         : "JSON pretty printing off "
                           "(raw body)",
             json_pretty ? "JSON 整形オン (次の応答"
                           "から)"
                         : "JSON 整形オフ (生表示)");
}

static void on_key_list(int c) {
    int count = list_count();
    switch (c) {
    case KEY_UP:
        if (list_sel > 0) {
            list_sel--;
        }
        return;
    case KEY_DOWN:
        if (list_sel + 1 < count) {
            list_sel++;
        }
        return;
    case KEY_PGUP:
        list_sel -= 10;
        if (list_sel < 0) {
            list_sel = 0;
        }
        return;
    case KEY_PGDN:
        list_sel += 10;
        if (list_sel >= count) {
            list_sel = count > 0 ? count - 1 : 0;
        }
        return;
    case '\n':
    case '\r':
        list_load_selected();
        return;
    case K_ALT_D:
        list_delete_selected();
        return;
    case 0x1B:
        set_ui_mode(MODE_MAIN);
        return;
    default:
        return;
    }
}

static void on_key_save_name(int c) {
    if (c == 0x1B) {
        if (ime.active) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_CANCEL;
            (void)gui_ime(&ime);
            return;
        }
        set_ui_mode(MODE_MAIN);
        set_note("Save cancelled", "保存を中止しました");
        gui_log("apiclient: save cancelled");
        return;
    }
    if ((c == '\n' || c == '\r') && !ime.active) {
        do_save_named();
        return;
    }
    if (ime_try_feed(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        int n = (int)g_strlen(save_name);
        if (n > 0) {
            save_name[u8_prev(save_name, n)] = '\0';
        }
        return;
    }
    if (c >= 32 && c <= 126) {
        char s[2] = {(char)c, '\0'};
        append_str(save_name, sizeof(save_name), s);
    }
}

static void on_key_field(int c) {
    int f = focus_field;
    if (f >= F_RESPONSE) {
        /* 応答欄はスクロールだけ。 */
        switch (c) {
        case KEY_UP:
            if (resp_scroll > 0) {
                resp_scroll--;
            }
            return;
        case KEY_DOWN:
            resp_scroll++;
            return;
        case KEY_PGUP:
            resp_scroll -= 10;
            if (resp_scroll < 0) {
                resp_scroll = 0;
            }
            return;
        case KEY_PGDN:
            resp_scroll += 10;
            return;
        case KEY_LEFT:
            resp_hscroll -= 40;
            if (resp_hscroll < 0) {
                resp_hscroll = 0;
            }
            return;
        case KEY_RIGHT:
            resp_hscroll += 40;
            return;
        default:
            return;
        }
    }
    if (ime_try_feed(c)) {
        return;
    }
    switch (c) {
    case '\b':
    case 0x7F:
        backspace_field(f);
        return;
    case KEY_LEFT:
        clamp_cursor(f);
        if (cursor_pos[f] > 0) {
            cursor_pos[f] =
                u8_prev(field_bufs[f], cursor_pos[f]);
        }
        return;
    case KEY_RIGHT: {
        clamp_cursor(f);
        int len = field_len(f);
        if (cursor_pos[f] < len) {
            cursor_pos[f] += u8_step(
                field_bufs[f] + cursor_pos[f],
                len - cursor_pos[f]);
        }
        return;
    }
    case KEY_UP:
        move_vertical(f, -1);
        return;
    case KEY_DOWN:
        move_vertical(f, 1);
        return;
    case K_HOME:
        cursor_pos[f] =
            line_start_of(field_bufs[f], cursor_pos[f]);
        return;
    case K_END:
        cursor_pos[f] =
            line_end_of(field_bufs[f], cursor_pos[f]);
        return;
    case '\n':
    case '\r':
        if (f == F_URL) {
            do_send();
        } else {
            insert_str(f, "\n");
        }
        return;
    default:
        break;
    }
    if (c >= 32 && c <= 126) {
        char s[2] = {(char)c, '\0'};
        insert_bytes(f, s, 1, 0);
    }
}

static void on_key(int c) {
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (ui_mode == MODE_LIST) {
        on_key_list(c);
        return;
    }
    if (ui_mode == MODE_SAVE_NAME) {
        on_key_save_name(c);
        return;
    }
    switch (c) {
    case K_ALT_S:
        do_send();
        return;
    case K_ALT_M:
        cycle_method();
        return;
    case K_ALT_H:
        open_list(LIST_HISTORY);
        return;
    case K_ALT_L:
        open_list(LIST_SAVED);
        return;
    case K_ALT_N:
    case KEY_F6:
        request_save();
        return;
    case K_ALT_J:
        toggle_json();
        return;
    case K_ALT_K:
        toggle_secrets();
        return;
    case K_ALT_C:
        if (focus_field < F_RESPONSE) {
            field_bufs[focus_field][0] = '\0';
            cursor_pos[focus_field] = 0;
            field_scroll[focus_field] = 0;
            field_hscroll[focus_field] = 0;
            gui_log("apiclient: field cleared");
            set_note("Field cleared", "欄を消しました");
        }
        return;
    case K_CTRL_C:
        copy_response_body();
        return;
    case K_CTRL_V:
        paste_into_focus();
        return;
    case '\t':
        focus_field = (focus_field + 1) % F_COUNT;
        return;
    case K_SHIFT_TAB:
        focus_field =
            (focus_field + F_COUNT - 1) % F_COUNT;
        return;
    case 0x1B:
        if (ime.active) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_CANCEL;
            (void)gui_ime(&ime);
            return;
        }
        gui_exit(0);
        return;
    default:
        break;
    }
    on_key_field(c);
}

/* ---- クリック ---- */

static int in_rect(int x, int y, int rx, int ry, int rw,
                   int rh) {
    return x >= rx && x < rx + rw && y >= ry &&
           y < ry + rh;
}

static void focus_click(int f, int x, int y, int pane_x,
                        int pane_y, int gutter) {
    focus_field = f;
    int ch = (int)g_theme.cell_h;
    int row = (y - pane_y - 4) / ch;
    if (row < 0) {
        row = 0;
    }
    const char *buf = field_bufs[f];
    int len = field_len(f);
    int target_line = field_scroll[f] + row;
    int pos = 0;
    int line = 0;
    while (line < target_line && pos < len) {
        if (buf[pos] == '\n') {
            line++;
        }
        pos++;
    }
    int le = line_end_of(buf, pos);
    int px = (int)g_theme.aa_body_px;
    int gx = gutter ? GUTTER_W : 8;
    int target = x - (pane_x + gx) + field_hscroll[f];
    int cx = 0;
    int p = pos;
    while (p < le) {
        int step = u8_step(buf + p, le - p);
        int wdt = char_width(buf + p, step, px);
        if (cx + wdt / 2 > target) {
            break;
        }
        cx += wdt;
        p += step;
    }
    cursor_pos[f] = p;
    char log_line[64];
    log_line[0] = '\0';
    append_str(log_line, sizeof(log_line),
               "apiclient: focus field ");
    append_num(log_line, sizeof(log_line), f);
    append_str(log_line, sizeof(log_line), " cursor ");
    append_num(log_line, sizeof(log_line), p);
    gui_log(log_line);
}

static void on_click(int x, int y) {
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w &&
        y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0') {
                if (ui_mode == MODE_SAVE_NAME) {
                    append_str(save_name,
                               sizeof(save_name),
                               ime.commit);
                } else if (focus_field < F_RESPONSE) {
                    insert_str(focus_field, ime.commit);
                }
            }
        }
        return;
    }
    if (ui_mode == MODE_LIST) {
        if (x >= geo_list_x &&
            x < geo_list_x + geo_list_w &&
            y >= geo_list_row_y) {
            int k = list_scroll +
                    (y - geo_list_row_y) / geo_list_row_h;
            if (k >= 0 && k < list_count()) {
                if (k == list_sel) {
                    list_load_selected();
                } else {
                    list_sel = k;
                }
            }
        }
        return;
    }
    if (ui_mode == MODE_SAVE_NAME) {
        return;
    }
    int top_h = ch + 8;
    if (in_rect(x, y, geo_method_x, geo_top_y,
                geo_method_w, top_h)) {
        cycle_method();
        return;
    }
    if (in_rect(x, y, geo_send_x, geo_top_y, geo_send_w,
                top_h)) {
        do_send();
        return;
    }
    int w = (int)g_theme.surf_w;
    if (in_rect(x, y, geo_url_x, geo_url_y, geo_url_w,
                geo_url_h)) {
        focus_click(F_URL, x, y, geo_url_x, geo_url_y, 0);
        return;
    }
    if (in_rect(x, y, 8, geo_hdr_y, w - 16, geo_hdr_h)) {
        focus_click(F_HEADERS, x, y, 8, geo_hdr_y, 1);
        return;
    }
    if (in_rect(x, y, 8, geo_body_y, w - 16,
                geo_body_h)) {
        focus_click(F_BODY, x, y, 8, geo_body_y, 1);
        return;
    }
    if (in_rect(x, y, 8, geo_resp_y, w - 16,
                geo_resp_h)) {
        focus_field = F_RESPONSE;
        gui_log("apiclient: focus response");
        return;
    }
}

static void load_sample(void) {
    method_id = 0;
    copy_str(url_buf, sizeof(url_buf),
             "http://example.com/");
    copy_str(headers_buf, sizeof(headers_buf),
             "Accept: application/json");
    body_buf[0] = '\0';
    cursor_pos[F_URL] = field_len(F_URL);
    cursor_pos[F_HEADERS] = field_len(F_HEADERS);
    cursor_pos[F_BODY] = 0;
    focus_field = F_URL;
}

void app_main(void) {
    gui_log("apiclient: isolated app started");
    load_sample();
    load_stores();
    ime_query();
    set_note("Type a URL and press Alt+S to send. "
             "History and saved requests survive "
             "restarts.",
             "URL を入れて Alt+S で送信。履歴と保存は"
             "再起動後も残ります。");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("apiclient: faulting now (on "
                    "purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("apiclient: fault did NOT happen "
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
