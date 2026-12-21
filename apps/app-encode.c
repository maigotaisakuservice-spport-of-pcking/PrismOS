/* PrismOS — エンコード変換 (分離ゲスト)
 *
 * 110 本プログラム第 26 弾。純ロジック型の分離
 * ゲストで、新規 GUI syscall は使わない。変換は
 * kernel/enccore.c を取り込んで使い、ファイル
 * 読み書きはファイル syscall、IME は F9 橋渡し、
 * コピー / 貼り付けはクリップボード syscall を
 * 使う。文字コード変換表は既存の
 * shell/charset_tables.h (JIS X 0208) の流用。
 *
 * できること:
 *   Base64 / URL パーセント / 16進 のエンコードと
 *   デコード、UTF-8 ⇔ Shift_JIS、UTF-8 ⇔ EUC-JP、
 *   Shift_JIS ⇔ EUC-JP、改行コード変換
 *   (LF / CRLF / CR)。入力は直接編集・貼り付け・
 *   ファイルから開くことができ、変換結果は常に
 *   下のペインに出る。Alt+D で方向を切り替え、
 *   Alt+W で出力を入力へ移して逆変換できる。
 *   Ctrl+C は選択中のペインをコピー、F6 で変換
 *   結果をファイルへ保存する (上書きは確認)。
 *   開くとサンプル文の Base64 が表示されている。
 *
 * 文字コードの対応範囲 (画面にも表示):
 *   JIS X 0208 の範囲のみ (機種依存文字などの
 *   拡張は含まない)。半角カタカナは対応する。
 *   JIS X 0212 (EUC-JP の 0x8F 始まり) は未対応。
 *   変換できない文字は黙って落とさず、UTF-8 へは
 *   U+FFFD、Shift_JIS / EUC-JP へは '?' に置換
 *   して、置換した件数を画面に出す。
 *
 * 表示: ペインの中身が UTF-8 テキストでない場合
 * は、文字コード変換の行き先・戻り先に合わせて
 * UTF-8 換算で表示するか、\xNN 形式で表示する
 * (表示形式はペイン見出しに出す。データ自体は
 * バイト列のまま保持し、保存はそのまま書く)。
 * 入力が UTF-8 テキストでない間は編集できない
 * (変換して Alt+W で移すか、Alt+C で消す)。
 *
 * 上限 (画面にも表示し、超過時は理由を出して
 * 拒否する。黙って切り捨てない): 入力 16383
 * バイト、ファイル一覧 256 件、クリップボード
 * 1023 バイト。不正な Base64 等は位置を出して
 * 拒否する。保護ファイルは一覧に明示して開け
 * ず、保存先にもできない (ファイル syscall 側
 * でも拒否される)。
 */
#include "guilib.h"

#include "../kernel/enccore.h"
#include "../kernel/enccore.c"

#define INPUT_CAP 16384 /* 使えるのは 16383 バイト */
#define OUTPUT_CAP 49152
#define DISPLAY_CAP 32768
#define MAX_ENT 256
#define NAME_CAP 64
#define FILTER_CAP 96
#define GUTTER_W 40

#define K_CTRL_C 0xB2
#define K_CTRL_F 0xB5
#define K_CTRL_G 0xB6
#define K_CTRL_V 0xA2
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
/* Alt+英字は 0xD2 + (英字 - 'a')。 */
#define K_ALT_C (0xD2 + ('c' - 'a'))
#define K_ALT_D (0xD2 + ('d' - 'a'))
#define K_ALT_M (0xD2 + ('m' - 'a'))
#define K_ALT_O (0xD2 + ('o' - 'a'))
#define K_ALT_S (0xD2 + ('s' - 'a'))
#define K_ALT_W (0xD2 + ('w' - 'a'))

enum {
    MODE_BASE64 = 0,
    MODE_URL,
    MODE_HEX,
    MODE_UTF8_SJIS,
    MODE_UTF8_EUC,
    MODE_SJIS_EUC,
    MODE_NEWLINE,
    MODE_COUNT
};
enum { FOCUS_INPUT = 0, FOCUS_OUTPUT };
/* ペイン表示形式。 */
enum { DISP_TEXT = 0, DISP_PREVIEW, DISP_ESCAPED };
/* 保存プロンプトの状態。 */
enum { SAVE_NONE = 0, SAVE_NAME, SAVE_CONFIRM };

static uint8_t input_buf[INPUT_CAP];
static int input_len;
static int input_cursor;
static int input_scroll;
static int input_hscroll;
static char input_name[NAME_CAP];

static uint8_t output_buf[OUTPUT_CAP];
static int output_len;
static int output_scroll;
static int output_hscroll;
static int convert_error; /* ENC_ERR_* (0 = 成功) */
static int convert_err_pos;
static int convert_replaced;

static char disp_in[DISPLAY_CAP];
static int disp_in_len;
static int disp_in_kind;
static int disp_in_cut;
static char disp_out[DISPLAY_CAP];
static int disp_out_len;
static int disp_out_kind;
static int disp_out_cut;

static int mode = MODE_BASE64;
static int dir; /* 0 = 順方向、1 = 逆方向 (改行は
                   ENC_NL_* の行き先) */
static int focus_pane = FOCUS_INPUT;
static char status[224];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* ログの重複防止 (変換結果が変わったときだけ)。 */
static int logged_mode = -1;
static int logged_dir = -1;
static int logged_in = -1;
static int logged_out = -1;
static int logged_replaced = -1;
static uint32_t logged_hash;
static int logged_error = -1;
static int logged_err_pos = -1;

/* ファイル選択。 */
static int picker_open;
static char ent_name[MAX_ENT][NAME_CAP];
static uint32_t ent_size[MAX_ENT];
static int ent_count;
static int ent_total;
static int pick_sel;
static int pick_scroll;
static char pick_filter[FILTER_CAP];
static int filter_editing;

/* 保存プロンプト。 */
static int save_state;
static char save_name[NAME_CAP];
static int save_name_fresh; /* 打ち始めで置き換える */

/* 描画時に記録する配置 (クリック判定用)。 */
#define BTN_COUNT 6
static int geo_btn_x[BTN_COUNT];
static int geo_btn_w[BTN_COUNT];
static int geo_btn_y;
static int geo_btn_h;
static int geo_chip_x[MODE_COUNT];
static int geo_chip_w[MODE_COUNT];
static int geo_chip_y;
static int geo_chip_h;
static int geo_in_x;
static int geo_in_y;
static int geo_in_w;
static int geo_in_h;
static int geo_out_x;
static int geo_out_y;
static int geo_out_w;
static int geo_out_h;
static int geo_pane_vis;
static int geo_pick_x;
static int geo_pick_y;
static int geo_pick_w;
static int geo_pick_h;
static int geo_pick_row_y;
static int geo_pick_vis;

#define COL_ERR_FG 0xB03030u

/* ---- 小物 ---- */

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

static void append_hex32(char *dst, size_t cap, uint32_t v) {
    static const char HEX[] = "0123456789abcdef";
    char out[9];
    for (int i = 0; i < 8; i++) {
        out[i] = HEX[(v >> (28 - i * 4)) & 15];
    }
    out[8] = '\0';
    append_str(dst, cap, out);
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

static int contains_ci(const char *hay, const char *needle) {
    size_t hn = g_strlen(hay);
    size_t nn = g_strlen(needle);
    if (nn == 0) {
        return 1;
    }
    if (nn > hn) {
        return 0;
    }
    for (size_t i = 0; i + nn <= hn; i++) {
        size_t j = 0;
        while (j < nn) {
            char x = hay[i + j];
            char y = needle[j];
            if (x >= 'A' && x <= 'Z') {
                x = (char)(x - 'A' + 'a');
            }
            if (y >= 'A' && y <= 'Z') {
                y = (char)(y - 'A' + 'a');
            }
            if (x != y) {
                break;
            }
            j++;
        }
        if (j == nn) {
            return 1;
        }
    }
    return 0;
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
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

/* UI 表示用の保護判定。最終判定はシェル側の
 * ファイル syscall が行う (同じ一覧)。 */
static int name_protected(const char *name) {
    static const char *const names[] = {
        ".account", "settings.txt", "allowlist.txt",
        "audit.log", "remote.conf", "remote.lock",
        "mail.conf", "bio.db", "pqkem.key", "pqsign.key",
        "security.baseline", "fw.txt",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]);
         i++) {
        if (str_eq(name, names[i])) {
            return 1;
        }
    }
    size_t n = g_strlen(name);
    if (n >= 4 && str_eq(name + n - 4, ".key")) {
        return 1;
    }
    return 0;
}

static int name_valid_new(const char *name) {
    size_t n = g_strlen(name);
    if (n == 0 || n > 31) {
        return 0;
    }
    if (name[0] == '.' || name[0] == '/' ||
        name[n - 1] == '/') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        int ok = (c >= 'A' && c <= 'Z') ||
                 (c >= 'a' && c <= 'z') ||
                 (c >= '0' && c <= '9') || c == '.' ||
                 c == '-' || c == '_' || c == '/';
        if (!ok) {
            return 0;
        }
        if (c == '.' && i + 1 < n && name[i + 1] == '.') {
            return 0;
        }
        if (c == '/' && i + 1 < n &&
            (name[i + 1] == '/' || name[i + 1] == '.')) {
            return 0;
        }
    }
    return 1;
}

/* UTF-8 テキストとして編集・コピーできるか
 * (制御文字は改行・タブ・復帰だけ許す)。 */
static int bytes_are_text(const uint8_t *buf, int len) {
    if (!enc_utf8_valid(buf, (size_t)len)) {
        return 0;
    }
    for (int i = 0; i < len; i++) {
        uint8_t c = buf[i];
        if (c < 0x20 && c != '\n' && c != '\t' &&
            c != '\r') {
            return 0;
        }
        if (c == 0x7F) {
            return 0;
        }
    }
    return 1;
}

static int input_editable(void) {
    return disp_in_kind == DISP_TEXT;
}

static uint32_t fnv1a(const uint8_t *buf, int len) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < len; i++) {
        h ^= buf[i];
        h *= 16777619u;
    }
    return h;
}

/* ---- 変換の定義 ---- */

static const char *mode_log_name(int m) {
    static const char *const names[MODE_COUNT] = {
        "base64", "url", "hex", "utf8-sjis",
        "utf8-euc", "sjis-euc", "newline"};
    return names[m];
}

static const char *mode_chip_label(int m) {
    static const char *const en[MODE_COUNT] = {
        "Base64", "URL", "Hex", "UTF-8/SJIS",
        "UTF-8/EUC", "SJIS/EUC", "Newline"};
    static const char *const ja[MODE_COUNT] = {
        "Base64", "URL", "16進", "UTF-8/SJIS",
        "UTF-8/EUC", "SJIS/EUC", "改行"};
    return LANG_JA ? ja[m] : en[m];
}

/* 現在の変換の説明 (要約行用)。 */
static void describe_conversion(char *dst, size_t cap) {
    dst[0] = '\0';
    switch (mode) {
    case MODE_BASE64:
        append_str(dst, cap,
                   dir == 0 ? L("Base64 encode",
                                "Base64 エンコード")
                            : L("Base64 decode",
                                "Base64 デコード"));
        break;
    case MODE_URL:
        append_str(dst, cap,
                   dir == 0 ? L("URL percent-encode",
                                "URL パーセント符号化")
                            : L("URL percent-decode",
                                "URL パーセント復号"));
        break;
    case MODE_HEX:
        append_str(dst, cap,
                   dir == 0 ? L("Bytes to hex",
                                "バイト列から16進")
                            : L("Hex to bytes",
                                "16進からバイト列"));
        break;
    case MODE_UTF8_SJIS:
        append_str(dst, cap,
                   dir == 0 ? "UTF-8 -> Shift_JIS"
                            : "Shift_JIS -> UTF-8");
        break;
    case MODE_UTF8_EUC:
        append_str(dst, cap,
                   dir == 0 ? "UTF-8 -> EUC-JP"
                            : "EUC-JP -> UTF-8");
        break;
    case MODE_SJIS_EUC:
        append_str(dst, cap,
                   dir == 0 ? "Shift_JIS -> EUC-JP"
                            : "EUC-JP -> Shift_JIS");
        break;
    default:
        append_str(dst, cap,
                   L("Newline to ", "改行コードを "));
        append_str(dst, cap,
                   dir == ENC_NL_CRLF ? "CRLF"
                   : dir == ENC_NL_CR ? "CR"
                                      : "LF");
        append_str(dst, cap, L("", " へ"));
        break;
    }
}

static int mode_is_charset(int m) {
    return m == MODE_UTF8_SJIS || m == MODE_UTF8_EUC ||
           m == MODE_SJIS_EUC;
}

/* 文字コード変換で、入力側 / 出力側がどの文字
 * コードか (0 = UTF-8、1 = Shift_JIS、2 = EUC-JP、
 * -1 = 文字コード変換でない)。表示の換算に使う。 */
static int side_charset(int output_side) {
    int from = -1;
    int to = -1;
    if (mode == MODE_UTF8_SJIS) {
        from = dir == 0 ? 0 : 1;
        to = dir == 0 ? 1 : 0;
    } else if (mode == MODE_UTF8_EUC) {
        from = dir == 0 ? 0 : 2;
        to = dir == 0 ? 2 : 0;
    } else if (mode == MODE_SJIS_EUC) {
        from = dir == 0 ? 1 : 2;
        to = dir == 0 ? 2 : 1;
    }
    return output_side ? to : from;
}

static int run_conversion(enc_result *res) {
    const uint8_t *in = input_buf;
    size_t n = (size_t)input_len;
    uint8_t *out = output_buf;
    size_t cap = OUTPUT_CAP - 1;
    switch (mode) {
    case MODE_BASE64:
        return dir == 0
                   ? enc_base64_encode(in, n, out, cap, res)
                   : enc_base64_decode(in, n, out, cap,
                                       res);
    case MODE_URL:
        return dir == 0
                   ? enc_url_encode(in, n, out, cap, res)
                   : enc_url_decode(in, n, out, cap, res);
    case MODE_HEX:
        return dir == 0
                   ? enc_hex_encode(in, n, out, cap, res)
                   : enc_hex_decode(in, n, out, cap, res);
    case MODE_UTF8_SJIS:
        return dir == 0
                   ? enc_utf8_to_sjis(in, n, out, cap, res)
                   : enc_sjis_to_utf8(in, n, out, cap, res);
    case MODE_UTF8_EUC:
        return dir == 0
                   ? enc_utf8_to_euc(in, n, out, cap, res)
                   : enc_euc_to_utf8(in, n, out, cap, res);
    case MODE_SJIS_EUC:
        return dir == 0
                   ? enc_sjis_to_euc(in, n, out, cap, res)
                   : enc_euc_to_sjis(in, n, out, cap, res);
    default:
        return enc_newline_convert(in, n, out, cap, dir,
                                   res);
    }
}

/* ---- 表示テキストの構築 ---- */

/* バイト列を表示用 UTF-8 テキストにする。
 * charset は換算表示に使う文字コード
 * (side_charset の値)。 */
static void build_display(const uint8_t *buf, int len,
                          int charset, char *disp,
                          int *disp_len, int *disp_kind,
                          int *disp_cut) {
    *disp_cut = 0;
    if (bytes_are_text(buf, len)) {
        *disp_kind = DISP_TEXT;
        int n = len;
        if (n > DISPLAY_CAP - 1) {
            n = DISPLAY_CAP - 1;
            while (n > 0 &&
                   ((uint8_t)buf[n] & 0xC0) == 0x80) {
                n--;
            }
            *disp_cut = 1;
        }
        for (int i = 0; i < n; i++) {
            disp[i] = (char)buf[i];
        }
        disp[n] = '\0';
        *disp_len = n;
        return;
    }
    if (charset == 1 || charset == 2) {
        /* Shift_JIS / EUC-JP として UTF-8 換算表示。 */
        enc_result r;
        int rc = charset == 1
                     ? enc_sjis_to_utf8(
                           buf, (size_t)len,
                           (uint8_t *)disp,
                           DISPLAY_CAP - 1, &r)
                     : enc_euc_to_utf8(
                           buf, (size_t)len,
                           (uint8_t *)disp,
                           DISPLAY_CAP - 1, &r);
        if (rc == ENC_ERR_OUTPUT_FULL) {
            *disp_cut = 1;
        }
        int n = (int)r.out_len;
        /* 換算結果に制御文字が残る場合は \xNN 表示へ
         * 落とす (NUL 等をそのまま描かない)。 */
        int clean = 1;
        for (int i = 0; i < n; i++) {
            uint8_t c = (uint8_t)disp[i];
            if ((c < 0x20 && c != '\n' && c != '\t' &&
                 c != '\r') ||
                c == 0x7F) {
                clean = 0;
                break;
            }
        }
        if (clean) {
            *disp_kind = DISP_PREVIEW;
            disp[n] = '\0';
            *disp_len = n;
            return;
        }
    }
    /* \xNN 形式。妥当な UTF-8 の並びと印字可能
     * ASCII・改行・タブはそのまま出す。 */
    static const char HEX[] = "0123456789abcdef";
    *disp_kind = DISP_ESCAPED;
    int w = 0;
    int i = 0;
    while (i < len) {
        uint8_t c = buf[i];
        int step = 0;
        if (c >= 0x20 && c <= 0x7E) {
            step = 1;
        } else if (c == '\n' || c == '\t') {
            step = 1;
        } else if (c >= 0xC2) {
            int need = u8_step((const char *)buf + i,
                               len - i);
            if (need > 1 &&
                enc_utf8_valid(buf + i, (size_t)need)) {
                step = need;
            }
        }
        if (step > 0) {
            if (w + step > DISPLAY_CAP - 1) {
                *disp_cut = 1;
                break;
            }
            for (int k = 0; k < step; k++) {
                disp[w++] = (char)buf[i + k];
            }
            i += step;
        } else {
            if (w + 4 > DISPLAY_CAP - 1) {
                *disp_cut = 1;
                break;
            }
            disp[w++] = '\\';
            disp[w++] = 'x';
            disp[w++] = HEX[c >> 4];
            disp[w++] = HEX[c & 15];
            i++;
        }
    }
    disp[w] = '\0';
    *disp_len = w;
}

static void recompute(void) {
    enc_result r;
    int rc = run_conversion(&r);
    convert_error = rc;
    convert_err_pos = (int)r.err_pos;
    convert_replaced = (int)r.replaced;
    output_len = rc == ENC_OK ? (int)r.out_len : 0;
    output_buf[output_len] = '\0';
    input_buf[input_len] = '\0';
    build_display(input_buf, input_len, side_charset(0),
                  disp_in, &disp_in_len, &disp_in_kind,
                  &disp_in_cut);
    build_display(output_buf, output_len, side_charset(1),
                  disp_out, &disp_out_len, &disp_out_kind,
                  &disp_out_cut);
    if (rc == ENC_OK) {
        uint32_t h = fnv1a(output_buf, output_len);
        if (mode != logged_mode || dir != logged_dir ||
            input_len != logged_in ||
            output_len != logged_out ||
            convert_replaced != logged_replaced ||
            h != logged_hash || logged_error != 0) {
            logged_mode = mode;
            logged_dir = dir;
            logged_in = input_len;
            logged_out = output_len;
            logged_replaced = convert_replaced;
            logged_hash = h;
            logged_error = 0;
            logged_err_pos = -1;
            char line[192];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "encode: converted mode=");
            append_str(line, sizeof(line),
                       mode_log_name(mode));
            append_str(line, sizeof(line), " dir=");
            append_num(line, sizeof(line), dir);
            append_str(line, sizeof(line), " in=");
            append_num(line, sizeof(line), input_len);
            append_str(line, sizeof(line), " out=");
            append_num(line, sizeof(line), output_len);
            append_str(line, sizeof(line), " replaced=");
            append_num(line, sizeof(line),
                       convert_replaced);
            append_str(line, sizeof(line), " hash=");
            append_hex32(line, sizeof(line), h);
            gui_log(line);
        }
    } else {
        if (mode != logged_mode || dir != logged_dir ||
            input_len != logged_in ||
            logged_error != rc ||
            logged_err_pos != convert_err_pos) {
            logged_mode = mode;
            logged_dir = dir;
            logged_in = input_len;
            logged_error = rc;
            logged_err_pos = convert_err_pos;
            char line[192];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "encode: convert error mode=");
            append_str(line, sizeof(line),
                       mode_log_name(mode));
            append_str(line, sizeof(line), " dir=");
            append_num(line, sizeof(line), dir);
            append_str(line, sizeof(line), " pos=");
            append_num(line, sizeof(line),
                       convert_err_pos);
            gui_log(line);
        }
    }
}

static void set_input(const char *name, const uint8_t *data,
                      int len) {
    if (len > INPUT_CAP - 1) {
        len = INPUT_CAP - 1;
    }
    for (int i = 0; i < len; i++) {
        input_buf[i] = data[i];
    }
    input_len = len;
    input_cursor = 0;
    input_scroll = 0;
    input_hscroll = 0;
    output_scroll = 0;
    output_hscroll = 0;
    copy_str(input_name, NAME_CAP, name);
    recompute();
}

static void load_sample(void) {
    static const char sample[] =
        "こんにちは、PrismOS!\n"
        "エンコード変換のサンプルです。\n";
    mode = MODE_BASE64;
    dir = 0;
    set_input("sample", (const uint8_t *)sample,
              (int)g_strlen(sample));
    focus_pane = FOCUS_INPUT;
    gui_log("encode: sample");
    set_status("Sample shown (Alt+M = conversion, "
               "Alt+D = direction)",
               "サンプル表示中 (Alt+M = 変換切替、"
               "Alt+D = 方向切替)");
}

/* ---- 編集 ---- */

/* カーソル位置へ挿入する。入らない分は理由を
 * 出して拒否する (貼り付け等では入る分だけ)。 */
static void insert_bytes(const char *s, int n,
                         int partial_ok) {
    if (!input_editable()) {
        set_status("Input is not UTF-8 text; convert "
                   "and swap (Alt+W) or clear (Alt+C)",
                   "入力が UTF-8 テキストでないため"
                   "編集できません (Alt+W で移すか"
                   "Alt+C で消去)");
        gui_log("encode: edit refused (not text)");
        return;
    }
    if (input_cursor > input_len) {
        input_cursor = input_len;
    }
    int cut_note = 0;
    if (input_len + n > INPUT_CAP - 1) {
        if (!partial_ok) {
            set_status("Input is full (max 16383 bytes)",
                       "入力が上限です "
                       "(16383 バイトまで)");
            gui_log("encode: insert refused (too large)");
            return;
        }
        int room = INPUT_CAP - 1 - input_len;
        if (room <= 0) {
            set_status("Input is full (max 16383 bytes)",
                       "入力が上限です "
                       "(16383 バイトまで)");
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
        cut_note = 1;
        if (n == 0) {
            set_status("Input is full (max 16383 bytes)",
                       "入力が上限です "
                       "(16383 バイトまで)");
            return;
        }
    }
    for (int i = input_len; i >= input_cursor; i--) {
        input_buf[i + n] = input_buf[i];
    }
    for (int i = 0; i < n; i++) {
        input_buf[input_cursor + i] = (uint8_t)s[i];
    }
    input_len += n;
    input_cursor += n;
    if (cut_note) {
        set_status("Pasted text was cut at the limit",
                   "貼り付けが上限で切れました");
        gui_log("encode: paste cut at limit");
    }
    recompute();
}

static void insert_str(const char *s, int partial_ok) {
    insert_bytes(s, (int)g_strlen(s), partial_ok);
}

static void backspace_input(void) {
    if (!input_editable() || input_cursor <= 0) {
        return;
    }
    int prev =
        u8_prev((const char *)input_buf, input_cursor);
    int n = input_cursor - prev;
    for (int i = prev; i + n <= input_len; i++) {
        input_buf[i] = input_buf[i + n];
    }
    input_len -= n;
    input_cursor = prev;
    recompute();
}

static int line_start_of(const char *buf, int pos) {
    while (pos > 0 && buf[pos - 1] != '\n') {
        pos--;
    }
    return pos;
}

static int line_end_of(const char *buf, int len, int pos) {
    while (pos < len && buf[pos] != '\n') {
        pos++;
    }
    return pos;
}

static void move_vertical(int dir_v) {
    const char *buf = (const char *)input_buf;
    int ls = line_start_of(buf, input_cursor);
    int col = input_cursor - ls;
    if (dir_v < 0) {
        if (ls == 0) {
            return;
        }
        int prev_end = ls - 1;
        int prev_start = line_start_of(buf, prev_end);
        int target = prev_start + col;
        if (target > prev_end) {
            target = prev_end;
        }
        input_cursor = target;
    } else {
        int le = line_end_of(buf, input_len, input_cursor);
        if (le >= input_len) {
            return;
        }
        int next_start = le + 1;
        int next_end =
            line_end_of(buf, input_len, next_start);
        int target = next_start + col;
        if (target > next_end) {
            target = next_end;
        }
        input_cursor = target;
    }
    while (input_cursor > 0 && input_cursor < input_len &&
           (input_buf[input_cursor] & 0xC0) == 0x80) {
        input_cursor--;
    }
}

/* ---- コピー / 貼り付け ---- */

static void copy_pane(int output_side) {
    const uint8_t *buf = output_side ? output_buf : input_buf;
    int len = output_side ? output_len : input_len;
    if (!output_side && !input_editable()) {
        set_status("Input is not UTF-8 text; cannot copy "
                   "it as text (save it with F6)",
                   "入力が UTF-8 テキストでないため"
                   "コピーできません (F6 で保存)");
        gui_log("encode: copy refused (not text)");
        return;
    }
    if (output_side && convert_error != ENC_OK) {
        set_status("Nothing to copy (conversion error)",
                   "変換エラーのためコピーできません");
        gui_log("encode: copy refused (error)");
        return;
    }
    if (!bytes_are_text(buf, len)) {
        set_status("Result is not UTF-8 text; cannot "
                   "copy it as text (save it with F6)",
                   "結果が UTF-8 テキストでないため"
                   "コピーできません (F6 で保存)");
        gui_log("encode: copy refused (not text)");
        return;
    }
    int n = len;
    int truncated = 0;
    if (n > GUI_TEXTCLIP_MAX) {
        n = GUI_TEXTCLIP_MAX;
        while (n > 0 && (buf[n] & 0xC0) == 0x80) {
            n--;
        }
        truncated = 1;
    }
    if (gui_textclip_set((const char *)buf, (size_t)n, 0) !=
        0) {
        set_status("Copy failed", "コピーに失敗しました");
        return;
    }
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "encode: copied ");
    append_str(line, sizeof(line),
               output_side ? "output" : "input");
    append_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), n);
    gui_log(line);
    if (truncated) {
        set_status("Copied (cut at clipboard limit "
                   "1023 bytes)",
                   "コピーしました (クリップボード"
                   "上限 1023 バイトで切断)");
    } else {
        set_status("Copied", "コピーしました");
    }
}

static void paste_into_input(void) {
    static char clip_buf[GUI_TEXTCLIP_MAX + 1];
    long n = gui_textclip_get(clip_buf, sizeof(clip_buf));
    if (n <= 0) {
        set_status("Clipboard is empty",
                   "クリップボードが空です");
        return;
    }
    clip_buf[n] = '\0';
    if (!input_editable()) {
        /* 編集できない入力は貼り付けで置き換える。 */
        set_input("(pasted)", (const uint8_t *)clip_buf,
                  (int)n);
        gui_log("encode: pasted (replaced)");
        set_status("Pasted (replaced the input)",
                   "貼り付けました (入力を置き換え)");
        return;
    }
    insert_bytes(clip_buf, (int)n, 1);
    gui_log("encode: pasted");
}

/* ---- ファイル選択 ---- */

static void refresh_files(void) {
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_GET_STATE;
    int count = 0;
    if (gui_files(&io) == 0) {
        count = (int)io.count;
    }
    ent_total = count;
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
        e.name[sizeof(e.name) - 1] = '\0';
        copy_str(ent_name[ent_count], NAME_CAP, e.name);
        ent_size[ent_count] =
            e.size > 0xFFFFFFFFu ? 0xFFFFFFFFu
                                 : (uint32_t)e.size;
        ent_count++;
    }
    for (int i = 1; i < ent_count; i++) {
        char nm[NAME_CAP];
        copy_str(nm, sizeof(nm), ent_name[i]);
        uint32_t sz = ent_size[i];
        int j = i - 1;
        while (j >= 0) {
            int k = 0;
            while (ent_name[j][k] != '\0' &&
                   ent_name[j][k] == nm[k]) {
                k++;
            }
            if ((uint8_t)ent_name[j][k] <= (uint8_t)nm[k]) {
                break;
            }
            copy_str(ent_name[j + 1], NAME_CAP, ent_name[j]);
            ent_size[j + 1] = ent_size[j];
            j--;
        }
        copy_str(ent_name[j + 1], NAME_CAP, nm);
        ent_size[j + 1] = sz;
    }
    if (pick_sel >= ent_count) {
        pick_sel = ent_count > 0 ? ent_count - 1 : 0;
    }
    char line[64];
    line[0] = '\0';
    append_str(line, sizeof(line), "encode: listed ");
    append_num(line, sizeof(line), ent_count);
    gui_log(line);
}

static int pick_visible_count(void) {
    int n = 0;
    for (int i = 0; i < ent_count; i++) {
        if (contains_ci(ent_name[i], pick_filter)) {
            n++;
        }
    }
    return n;
}

static int pick_ent_at(int k) {
    int seen = 0;
    for (int i = 0; i < ent_count; i++) {
        if (!contains_ci(ent_name[i], pick_filter)) {
            continue;
        }
        if (seen == k) {
            return i;
        }
        seen++;
    }
    return -1;
}

static void open_picker(void) {
    picker_open = 1;
    filter_editing = 0;
    pick_filter[0] = '\0';
    pick_sel = 0;
    pick_scroll = 0;
    refresh_files();
    set_status("Choose a file to load into the input",
               "入力へ読み込むファイルを選んでください");
}

static void open_selected_file(void) {
    int ei = pick_ent_at(pick_sel);
    if (ei < 0) {
        return;
    }
    const char *name = ent_name[ei];
    if (name_protected(name)) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("encode: protected file refused");
        return;
    }
    if (ent_size[ei] > (uint32_t)(INPUT_CAP - 1)) {
        set_status("File is over the 16383-byte limit; "
                   "not opened",
                   "上限 16383 バイトを超えるため"
                   "開きませんでした");
        gui_log("encode: open refused (too large)");
        return;
    }
    static uint8_t read_buf[INPUT_CAP];
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)read_buf;
    io.cap = INPUT_CAP - 1;
    copy_str(io.name, sizeof(io.name), name);
    int rc = gui_files(&io);
    if (rc == -13) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("encode: protected file refused");
        return;
    }
    if (rc != 0 || io.result != 0) {
        set_status("Could not read the file",
                   "ファイルを読み取れませんでした");
        gui_log("encode: read failed");
        return;
    }
    if (io.total > (uint64_t)(INPUT_CAP - 1)) {
        set_status("File is over the 16383-byte limit; "
                   "not opened",
                   "上限 16383 バイトを超えるため"
                   "開きませんでした");
        gui_log("encode: open refused (too large)");
        return;
    }
    int len = (int)io.len;
    set_input(name, read_buf, len);
    picker_open = 0;
    focus_pane = FOCUS_INPUT;
    char line[192];
    line[0] = '\0';
    append_str(line, sizeof(line), "encode: opened ");
    append_str(line, sizeof(line), name);
    append_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), len);
    gui_log(line);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Opened into the input: ",
                 "入力へ開きました: "));
    append_str(status, sizeof(status), name);
}

/* ---- 保存 ---- */

static int save_name_exists(const char *name) {
    for (int i = 0; i < ent_count; i++) {
        if (str_eq(ent_name[i], name)) {
            return 1;
        }
    }
    return 0;
}

static void request_save(void) {
    if (convert_error != ENC_OK) {
        set_status("Nothing to save (conversion error)",
                   "変換エラーのため保存できません");
        gui_log("encode: save refused (error)");
        return;
    }
    refresh_files();
    if (input_name[0] != '\0' &&
        !str_eq(input_name, "sample") &&
        !str_eq(input_name, "(pasted)") &&
        !str_eq(input_name, "(empty)")) {
        copy_str(save_name, sizeof(save_name), input_name);
    } else {
        copy_str(save_name, sizeof(save_name),
                 "encode-out.txt");
    }
    save_name_fresh = 1;
    save_state = SAVE_NAME;
    gui_log("encode: save name asked");
    set_status("Save the result as (Enter = save, "
               "Ctrl+G = cancel)",
               "変換結果の保存名 (Enter = 保存、"
               "Ctrl+G = 取消)");
}

static void do_save(void) {
    if (name_protected(save_name)) {
        set_status("Protected file: cannot save to it",
                   "保護ファイルへは保存できません");
        gui_log("encode: protected save refused");
        save_state = SAVE_NONE;
        return;
    }
    if (gui_file_write(save_name, output_buf,
                       (size_t)output_len) != 0) {
        set_status("Save failed (name or size problem)",
                   "保存に失敗しました (名前か大きさ)");
        gui_log("encode: save failed");
        save_state = SAVE_NONE;
        return;
    }
    char line[192];
    line[0] = '\0';
    append_str(line, sizeof(line), "encode: saved ");
    append_str(line, sizeof(line), save_name);
    append_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), output_len);
    gui_log(line);
    status[0] = '\0';
    append_str(status, sizeof(status),
               L("Saved ", "保存しました: "));
    append_str(status, sizeof(status), save_name);
    save_state = SAVE_NONE;
}

static void confirm_save_name(void) {
    if (name_protected(save_name)) {
        set_status("Protected file: cannot save to it",
                   "保護ファイルへは保存できません");
        gui_log("encode: protected save refused");
        return;
    }
    if (!name_valid_new(save_name)) {
        set_status("Invalid name (letters, digits, . - _ / "
                   "up to 31 chars)",
                   "使えない名前です (英数字と . - _ /、"
                   "31 文字まで)");
        gui_log("encode: save refused (name)");
        return;
    }
    if (save_name_exists(save_name)) {
        save_state = SAVE_CONFIRM;
        status[0] = '\0';
        append_str(status, sizeof(status),
                   L("Overwrite ", "上書きしますか: "));
        append_str(status, sizeof(status), save_name);
        append_str(status, sizeof(status),
                   L("? (y = save, n = cancel)",
                     " (y = 保存、n = 取消)"));
        gui_log("encode: save confirm asked");
        return;
    }
    do_save();
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

static int ime_wanted(void) {
    if (picker_open) {
        return filter_editing;
    }
    if (save_state != SAVE_NONE) {
        return 0;
    }
    return focus_pane == FOCUS_INPUT && input_editable();
}

static void ime_commit_text(const char *s) {
    if (picker_open) {
        append_str(pick_filter, sizeof(pick_filter), s);
        pick_sel = 0;
        pick_scroll = 0;
    } else if (focus_pane == FOCUS_INPUT) {
        insert_str(s, 1);
    }
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0' && ime_wanted()) {
        ime_commit_text(ime.commit);
    }
    return ime.consumed != 0;
}

static int ime_try_feed(int c) {
    if (!ime.on || !ime_wanted()) {
        return 0;
    }
    if (ime.active || (c >= 32 && c <= 126) || c == '\b' ||
        c == 0x7F) {
        return ime_feed_key(c);
    }
    return 0;
}

/* ---- 変換切替・方向・入替 ---- */

static void set_mode(int m) {
    if (m == mode) {
        return;
    }
    mode = m;
    dir = 0;
    output_scroll = 0;
    output_hscroll = 0;
    recompute();
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "encode: mode ");
    append_str(line, sizeof(line), mode_log_name(mode));
    gui_log(line);
    char desc[96];
    describe_conversion(desc, sizeof(desc));
    copy_str(status, sizeof(status), desc);
}

static void toggle_dir(void) {
    if (mode == MODE_NEWLINE) {
        dir = (dir + 1) % 3;
    } else {
        dir = dir == 0 ? 1 : 0;
    }
    output_scroll = 0;
    output_hscroll = 0;
    recompute();
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "encode: dir ");
    append_num(line, sizeof(line), dir);
    gui_log(line);
    char desc[96];
    describe_conversion(desc, sizeof(desc));
    copy_str(status, sizeof(status), desc);
}

/* 出力を入力へ移し、方向を逆にする (往復確認や
 * 続けての変換に使う)。 */
static void swap_output_to_input(void) {
    if (convert_error != ENC_OK) {
        set_status("Nothing to swap (conversion error)",
                   "変換エラーのため移せません");
        gui_log("encode: swap refused (error)");
        return;
    }
    if (output_len > INPUT_CAP - 1) {
        set_status("Result is over the 16383-byte input "
                   "limit; cannot swap it in",
                   "結果が入力上限 16383 バイトを超える"
                   "ため移せません");
        gui_log("encode: swap refused (too large)");
        return;
    }
    static uint8_t tmp[INPUT_CAP];
    for (int i = 0; i < output_len; i++) {
        tmp[i] = output_buf[i];
    }
    int len = output_len;
    if (mode != MODE_NEWLINE) {
        dir = dir == 0 ? 1 : 0;
    }
    set_input("(result)", tmp, len);
    focus_pane = FOCUS_INPUT;
    gui_log("encode: swapped output to input");
    set_status("Result moved to the input "
               "(direction flipped)",
               "結果を入力へ移しました (方向は逆転)");
}

static void clear_input(void) {
    set_input("(empty)", input_buf, 0);
    focus_pane = FOCUS_INPUT;
    gui_log("encode: cleared");
    set_status("Input cleared", "入力を消しました");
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

static void draw_button(int idx, int x, int y,
                        const char *label, int on) {
    int ch = (int)g_theme.cell_h;
    uint32_t bw = gui_text_aa_w(label, g_theme.aa_body_px) +
                  18;
    geo_btn_x[idx] = x;
    geo_btn_w[idx] = (int)bw;
    uint32_t face = on ? g_theme.accent : g_theme.card;
    if (!on && !picker_open && save_state == SAVE_NONE &&
        gui_hover(x, y, (int)bw, ch + 4)) {
        face = g_theme.hover;
    }
    gui_fill_round((uint32_t)x, (uint32_t)y, bw,
                   (uint32_t)(ch + 4), 6, face);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2),
                   label, on ? 0xFFFFFF : g_theme.text,
                   (int32_t)face);
}

/* 1 行分のテキスト。cursor_at の位置の x を返す
 * (無ければ -1)。 */
static int draw_text_span(int x0, int y, int width,
                          const char *buf, int start,
                          int end, int hscroll,
                          uint32_t fg, int cursor_at) {
    int px = (int)g_theme.aa_body_px;
    int ch = (int)g_theme.cell_h;
    (void)ch;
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
                               tmp, fg, -1);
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

/* テキストペイン 1 つ。scroll / hscroll は表示側で
 * そろえて書き戻す。 */
static void draw_pane(int x, int y, int w, int h,
                      const char *disp, int disp_len,
                      int *scroll, int *hscroll,
                      int focused, int cursor_at,
                      int follow_cursor) {
    int ch = (int)g_theme.cell_h;
    int px = (int)g_theme.aa_body_px;
    draw_box(x, y, w, h, focused && !picker_open &&
                              save_state == SAVE_NONE);
    int lines_vis = (h - 8) / ch;
    if (lines_vis < 1) {
        lines_vis = 1;
    }
    geo_pane_vis = lines_vis;
    if (follow_cursor && cursor_at >= 0) {
        int cursor_line = 0;
        for (int p = 0; p < cursor_at && p < disp_len;
             p++) {
            if (disp[p] == '\n') {
                cursor_line++;
            }
        }
        if (cursor_line < *scroll) {
            *scroll = cursor_line;
        }
        if (cursor_line >= *scroll + lines_vis) {
            *scroll = cursor_line - lines_vis + 1;
        }
        int ls = line_start_of(disp, cursor_at);
        int cur_w = width_until(disp, ls, cursor_at, px);
        int inner_w = w - GUTTER_W - 12;
        if (cur_w - *hscroll > inner_w - 4) {
            *hscroll = cur_w - inner_w + 4;
        }
        if (cur_w - *hscroll < 0) {
            *hscroll = cur_w;
        }
        if (*hscroll < 0) {
            *hscroll = 0;
        }
    }
    if (*scroll < 0) {
        *scroll = 0;
    }
    int pos = 0;
    int line = 0;
    while (line < *scroll && pos < disp_len) {
        if (disp[pos] == '\n') {
            line++;
        }
        pos++;
    }
    for (int row = 0; row < lines_vis; row++) {
        int le = pos;
        while (le < disp_len && disp[le] != '\n') {
            le++;
        }
        int ty = y + 4 + row * ch;
        char num[12];
        num[0] = '\0';
        append_num(num, sizeof(num), line + 1);
        uint32_t nw =
            gui_text_aa_w(num, g_theme.aa_body_px);
        gui_text_small(
            (uint32_t)(x + GUTTER_W - 6 - (int)nw),
            (uint32_t)ty, num, g_theme.dim, -1);
        int cursor_x = draw_text_span(
            x + GUTTER_W, ty, w - GUTTER_W - 8, disp, pos,
            le, *hscroll, g_theme.text,
            cursor_at >= pos && cursor_at <= le
                ? cursor_at
                : -1);
        if (cursor_at >= 0 && cursor_x >= x + GUTTER_W &&
            cursor_x < x + w - 4 && cursor_at >= pos &&
            cursor_at <= le) {
            gui_fill((uint32_t)cursor_x, (uint32_t)ty, 2,
                     (uint32_t)ch, g_theme.accent);
        }
        if (le >= disp_len) {
            break;
        }
        pos = le + 1;
        line++;
    }
}

static const char *disp_kind_note(int kind) {
    if (kind == DISP_PREVIEW) {
        return L("shown as UTF-8", "表示はUTF-8換算");
    }
    if (kind == DISP_ESCAPED) {
        return L("shown as \\xNN", "表示は\\xNN形式");
    }
    return NULL;
}

static void draw_picker(int w, int h) {
    int ch = (int)g_theme.cell_h;
    int pw = w - 80;
    if (pw > 660) {
        pw = 660;
    }
    int ph = h - 80;
    if (ph > 440) {
        ph = 440;
    }
    int px = (w - pw) / 2;
    int py = (h - ph) / 2;
    geo_pick_x = px;
    geo_pick_y = py;
    geo_pick_w = pw;
    geo_pick_h = ph;
    gui_fill_round((uint32_t)px, (uint32_t)py,
                   (uint32_t)pw, (uint32_t)ph, 8,
                   g_theme.window_bg);
    gui_stroke_round((uint32_t)px, (uint32_t)py,
                     (uint32_t)pw, (uint32_t)ph, 8,
                     g_theme.accent);
    gui_text_small((uint32_t)(px + 12), (uint32_t)(py + 8),
                   L("Open a file into the input",
                     "入力へファイルを開く"),
                   g_theme.accent, -1);
    int fy = py + 8 + ch + 4;
    char fline[FILTER_CAP + 96];
    fline[0] = '\0';
    append_str(fline, sizeof(fline),
               filter_editing
                   ? L("Filter (Enter = apply, "
                       "Ctrl+G = clear): ",
                       "絞り込み (Enter = 適用、"
                       "Ctrl+G = 解除): ")
                   : L("Filter (Ctrl+F): ",
                       "絞り込み (Ctrl+F): "));
    append_str(fline, sizeof(fline), pick_filter);
    if (filter_editing) {
        append_str(fline, sizeof(fline), "_");
    }
    gui_text_small((uint32_t)(px + 12), (uint32_t)fy, fline,
                   filter_editing ? g_theme.text
                                  : g_theme.dim,
                   -1);
    int row_y = fy + ch + 6;
    geo_pick_row_y = row_y;
    int row_h = ch + 6;
    int vis = (py + ph - 8 - (ch + 6) - row_y) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_pick_vis = vis;
    int total = pick_visible_count();
    if (pick_sel >= total) {
        pick_sel = total > 0 ? total - 1 : 0;
    }
    if (pick_sel < pick_scroll) {
        pick_scroll = pick_sel;
    }
    if (pick_sel >= pick_scroll + vis) {
        pick_scroll = pick_sel - vis + 1;
    }
    if (total == 0) {
        gui_text_small((uint32_t)(px + 12),
                       (uint32_t)row_y,
                       L("No matching files",
                         "該当ファイルがありません"),
                       g_theme.dim, -1);
    }
    for (int k = pick_scroll;
         k < total && k < pick_scroll + vis; k++) {
        int ei = pick_ent_at(k);
        if (ei < 0) {
            break;
        }
        int ry = row_y + (k - pick_scroll) * row_h;
        if (k == pick_sel) {
            gui_fill_round((uint32_t)(px + 8),
                           (uint32_t)(ry - 2),
                           (uint32_t)(pw - 16),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        int prot = name_protected(ent_name[ei]);
        gui_text_small((uint32_t)(px + 16), (uint32_t)ry,
                       ent_name[ei],
                       prot ? g_theme.dim : g_theme.text,
                       -1);
        char info[160];
        info[0] = '\0';
        append_num(info, sizeof(info), (int)ent_size[ei]);
        append_str(info, sizeof(info), " B");
        if (prot) {
            append_str(info, sizeof(info),
                       L("  (protected: cannot open)",
                         "  (保護ファイル: 開けません)"));
        } else if (ent_size[ei] >
                   (uint32_t)(INPUT_CAP - 1)) {
            append_str(info, sizeof(info),
                       L("  (over 16383 B: cannot open)",
                         "  (16383 B 超: 開けません)"));
        }
        gui_text_small((uint32_t)(px + pw / 2),
                       (uint32_t)ry, info,
                       prot ? COL_ERR_FG : g_theme.dim, -1);
    }
    gui_text_small(
        (uint32_t)(px + 12),
        (uint32_t)(py + ph - ch - 8),
        L("Enter = open, Ctrl+F = filter, r = refresh, "
          "Ctrl+G = cancel",
          "Enter = 開く、Ctrl+F = 絞り込み、"
          "r = 更新、Ctrl+G = 取消"),
        g_theme.dim, -1);
}

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active || !ime_wanted()) {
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

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    int ch = (int)g_theme.cell_h;
    gui_clear(g_theme.window_bg);
    gui_text_small(8, 10,
                   L("Encoding Converter", "エンコード変換"),
                   g_theme.accent, -1);
    const char *labels[BTN_COUNT] = {
        L("Direction", "方向"),
        L("Swap in", "入力へ移す"),
        L("Open", "開く"),
        L("Save (F6)", "保存 (F6)"),
        L("Copy", "コピー"),
        L("Paste", "貼り付け")};
    int widths[BTN_COUNT];
    int total_w = 0;
    for (int i = 0; i < BTN_COUNT; i++) {
        widths[i] =
            (int)gui_text_aa_w(labels[i],
                               g_theme.aa_body_px) +
            18;
        total_w += widths[i] + 6;
    }
    int bx = w - 8 - total_w + 6;
    geo_btn_y = 6;
    geo_btn_h = ch + 4;
    for (int i = 0; i < BTN_COUNT; i++) {
        draw_button(i, bx, 6, labels[i], 0);
        bx += widths[i] + 6;
    }
    /* 変換の種類チップ。 */
    int y = 6 + ch + 12;
    geo_chip_y = y;
    geo_chip_h = ch + 4;
    int cx = 8;
    for (int i = 0; i < MODE_COUNT; i++) {
        const char *label = mode_chip_label(i);
        uint32_t cw =
            gui_text_aa_w(label, g_theme.aa_body_px) + 18;
        geo_chip_x[i] = cx;
        geo_chip_w[i] = (int)cw;
        int on = i == mode;
        uint32_t face = on ? g_theme.accent : g_theme.card;
        if (!on && !picker_open &&
            save_state == SAVE_NONE &&
            gui_hover(cx, y, (int)cw, ch + 4)) {
            face = g_theme.hover;
        }
        gui_fill_round((uint32_t)cx, (uint32_t)y, cw,
                       (uint32_t)(ch + 4), 6, face);
        gui_text_small((uint32_t)(cx + 9),
                       (uint32_t)(y + 2), label,
                       on ? 0xFFFFFF : g_theme.text,
                       (int32_t)face);
        cx += (int)cw + 6;
    }
    y += ch + 12;
    /* 要約行。 */
    char summary[448];
    describe_conversion(summary, sizeof(summary));
    append_str(summary, sizeof(summary), "   |   ");
    append_str(summary, sizeof(summary), L("in ", "入力 "));
    append_num(summary, sizeof(summary), input_len);
    append_str(summary, sizeof(summary),
               L(" B -> out ", " B -> 出力 "));
    if (convert_error == ENC_OK) {
        append_num(summary, sizeof(summary), output_len);
        append_str(summary, sizeof(summary), " B");
    } else {
        append_str(summary, sizeof(summary),
                   L("error", "エラー"));
    }
    if (mode_is_charset(mode)) {
        append_str(summary, sizeof(summary),
                   L("   |   JIS X 0208 + halfwidth kana, "
                     "no X 0212",
                     "   |   JIS X 0208・半角カナ対応、"
                     "X 0212 未対応"));
        if (convert_error == ENC_OK &&
            convert_replaced > 0) {
            append_str(summary, sizeof(summary),
                       L("   |   replaced ",
                         "   |   置換 "));
            append_num(summary, sizeof(summary),
                       convert_replaced);
            append_str(summary, sizeof(summary),
                       L(" chars", " 文字"));
        }
    }
    append_str(summary, sizeof(summary),
               L("   |   limit in 16383 B, clipboard "
                 "1023 B",
                 "   |   上限 入力 16383 B・"
                 "クリップボード 1023 B"));
    gui_text_small(8, (uint32_t)y, summary,
                   convert_error == ENC_OK ? g_theme.text
                                           : COL_ERR_FG,
                   -1);
    y += ch + 6;
    int status_h = 2 * ch + 14;
    int avail = h - status_h - y;
    int label_h = ch + 4;
    int pane_h = (avail - 2 * label_h) / 2;
    if (pane_h < 3 * ch) {
        pane_h = 3 * ch;
    }
    /* 入力ペイン。 */
    char label[256];
    label[0] = '\0';
    append_str(label, sizeof(label), L("Input: ", "入力: "));
    append_str(label, sizeof(label), input_name);
    append_str(label, sizeof(label), "  (");
    append_num(label, sizeof(label), input_len);
    append_str(label, sizeof(label), " B");
    const char *note = disp_kind_note(disp_in_kind);
    if (note != NULL) {
        append_str(label, sizeof(label), ", ");
        append_str(label, sizeof(label), note);
    }
    if (disp_in_cut) {
        append_str(label, sizeof(label),
                   L(", display cut", "、表示は途中まで"));
    }
    append_str(label, sizeof(label), ")");
    if (focus_pane == FOCUS_INPUT) {
        append_str(label, sizeof(label),
                   input_editable()
                       ? L("  [editing]", "  [編集中]")
                       : L("  [not editable]",
                           "  [編集不可]"));
    }
    gui_text_small(8, (uint32_t)y, label,
                   focus_pane == FOCUS_INPUT
                       ? g_theme.accent
                       : g_theme.dim,
                   -1);
    geo_in_x = 8;
    geo_in_y = y + label_h;
    geo_in_w = w - 16;
    geo_in_h = pane_h;
    draw_pane(geo_in_x, geo_in_y, geo_in_w, geo_in_h,
              disp_in, disp_in_len, &input_scroll,
              &input_hscroll, focus_pane == FOCUS_INPUT,
              focus_pane == FOCUS_INPUT &&
                      input_editable()
                  ? input_cursor
                  : -1,
              focus_pane == FOCUS_INPUT &&
                  input_editable());
    /* 出力ペイン。 */
    int oy = y + label_h + pane_h;
    label[0] = '\0';
    append_str(label, sizeof(label),
               L("Result: ", "変換結果: "));
    if (convert_error == ENC_OK) {
        append_num(label, sizeof(label), output_len);
        append_str(label, sizeof(label), " B");
        note = disp_kind_note(disp_out_kind);
        if (note != NULL) {
            append_str(label, sizeof(label), " (");
            append_str(label, sizeof(label), note);
            append_str(label, sizeof(label), ")");
        }
        if (disp_out_cut) {
            append_str(label, sizeof(label),
                       L(" (display cut)",
                         " (表示は途中まで)"));
        }
    } else {
        append_str(label, sizeof(label),
                   L("invalid input at byte ",
                     "不正な入力 (位置 "));
        append_num(label, sizeof(label), convert_err_pos);
        append_str(label, sizeof(label), ")");
    }
    if (focus_pane == FOCUS_OUTPUT) {
        append_str(label, sizeof(label),
                   L("  [selected]", "  [選択中]"));
    }
    gui_text_small(8, (uint32_t)oy, label,
                   convert_error != ENC_OK
                       ? COL_ERR_FG
                       : focus_pane == FOCUS_OUTPUT
                             ? g_theme.accent
                             : g_theme.dim,
                   -1);
    geo_out_x = 8;
    geo_out_y = oy + label_h;
    geo_out_w = w - 16;
    geo_out_h = pane_h;
    if (convert_error == ENC_OK) {
        draw_pane(geo_out_x, geo_out_y, geo_out_w,
                  geo_out_h, disp_out, disp_out_len,
                  &output_scroll, &output_hscroll,
                  focus_pane == FOCUS_OUTPUT, -1, 0);
    } else {
        draw_box(geo_out_x, geo_out_y, geo_out_w,
                 geo_out_h, focus_pane == FOCUS_OUTPUT);
        char msg[256];
        msg[0] = '\0';
        append_str(msg, sizeof(msg),
                   L("Cannot convert: invalid input at "
                     "byte ",
                     "変換できません: 不正な入力 "
                     "(位置 "));
        append_num(msg, sizeof(msg), convert_err_pos);
        append_str(msg, sizeof(msg),
                   L("). Fix the input or change the "
                     "conversion.",
                     ")。入力を直すか変換を変えて"
                     "ください。"));
        gui_text_small((uint32_t)(geo_out_x + 8),
                       (uint32_t)(geo_out_y + 6), msg,
                       COL_ERR_FG, -1);
    }
    /* 状態行。 */
    int sy = h - status_h;
    gui_fill(0, (uint32_t)sy, (uint32_t)w,
             (uint32_t)status_h, g_theme.card);
    char line1[384];
    line1[0] = '\0';
    if (save_state == SAVE_NAME) {
        append_str(line1, sizeof(line1),
                   L("Save as: ", "保存名: "));
        append_str(line1, sizeof(line1), save_name);
        append_str(line1, sizeof(line1), "_");
        if (ent_total > MAX_ENT) {
            append_str(line1, sizeof(line1),
                       L("  (file list over 256: "
                         "overwrite check may miss)",
                         "  (一覧 256 件超: 上書き確認が"
                         "漏れる場合あり)"));
        }
    } else if (status[0] != '\0') {
        append_str(line1, sizeof(line1), status);
        append_str(line1, sizeof(line1), "   ");
        append_str(line1, sizeof(line1),
                   focus_pane == FOCUS_INPUT
                       ? L("[Input]", "[入力]")
                       : L("[Result]", "[変換結果]"));
        if (ime.on) {
            append_str(line1, sizeof(line1), "  [IME]");
        }
    }
    gui_text_small(12, (uint32_t)(sy + 5), line1,
                   g_theme.text, -1);
    gui_text_small(
        12, (uint32_t)(sy + 7 + ch),
        L("Alt+M conversion, Alt+D direction, Alt+W "
          "swap in, Alt+O open, F6 save, Tab, Ctrl+C/V, "
          "Alt+C clear, Alt+S sample, F9 IME, Esc",
          "Alt+M 変換、Alt+D 方向、Alt+W 入力へ、"
          "Alt+O 開く、F6 保存、Tab、Ctrl+C/V、"
          "Alt+C 消去、Alt+S サンプル、F9 日本語、Esc"),
        0xC05030, -1);
    if (picker_open) {
        draw_picker(w, h);
    }
    draw_ime_panel(sy);
}

/* ---- キー ---- */

static void on_key_picker(int c) {
    if (filter_editing) {
        if (c == K_CTRL_G) {
            if (ime.active) {
                g_memset(&ime, 0, sizeof(ime));
                ime.op = GUI_IME_CANCEL;
                (void)gui_ime(&ime);
                return;
            }
            pick_filter[0] = '\0';
            pick_sel = 0;
            pick_scroll = 0;
            filter_editing = 0;
            set_status("Filter cleared",
                       "絞り込みを解除しました");
            return;
        }
        if ((c == '\n' || c == '\r') && !ime.active) {
            filter_editing = 0;
            pick_sel = 0;
            pick_scroll = 0;
            char line[64];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "encode: filter matches ");
            append_num(line, sizeof(line),
                       pick_visible_count());
            gui_log(line);
            set_status("Filter applied (Enter opens)",
                       "絞り込みました (Enter で開く)");
            return;
        }
        if (ime_try_feed(c)) {
            return;
        }
        if (c == '\b' || c == 0x7F) {
            int n = (int)g_strlen(pick_filter);
            if (n > 0) {
                pick_filter[u8_prev(pick_filter, n)] =
                    '\0';
                pick_sel = 0;
                pick_scroll = 0;
            }
            return;
        }
        if (c >= 32 && c <= 126) {
            char s[2] = {(char)c, '\0'};
            append_str(pick_filter, sizeof(pick_filter), s);
            pick_sel = 0;
            pick_scroll = 0;
        }
        return;
    }
    int total = pick_visible_count();
    switch (c) {
    case KEY_DOWN:
        if (pick_sel + 1 < total) {
            pick_sel++;
        }
        return;
    case KEY_UP:
        if (pick_sel > 0) {
            pick_sel--;
        }
        return;
    case KEY_PGDN:
        pick_sel += geo_pick_vis > 1 ? geo_pick_vis - 1 : 1;
        if (pick_sel >= total) {
            pick_sel = total > 0 ? total - 1 : 0;
        }
        return;
    case KEY_PGUP:
        pick_sel -= geo_pick_vis > 1 ? geo_pick_vis - 1 : 1;
        if (pick_sel < 0) {
            pick_sel = 0;
        }
        return;
    case K_HOME:
        pick_sel = 0;
        return;
    case K_END:
        pick_sel = total > 0 ? total - 1 : 0;
        return;
    case '\n':
    case '\r':
        open_selected_file();
        return;
    case K_CTRL_F:
        filter_editing = 1;
        return;
    case K_CTRL_G:
        picker_open = 0;
        set_status("Open cancelled",
                   "開くのを取り消しました");
        gui_log("encode: open cancelled");
        return;
    case 'r':
    case 'R':
        refresh_files();
        set_status("List refreshed", "一覧を更新しました");
        return;
    default:
        return;
    }
}

static void on_key_save(int c) {
    if (save_state == SAVE_CONFIRM) {
        if (c == 'y' || c == 'Y') {
            do_save();
        } else {
            save_state = SAVE_NONE;
            set_status("Save cancelled",
                       "保存を取り消しました");
            gui_log("encode: save cancelled");
        }
        return;
    }
    /* SAVE_NAME */
    if (c == K_CTRL_G) {
        save_state = SAVE_NONE;
        set_status("Save cancelled",
                   "保存を取り消しました");
        gui_log("encode: save cancelled");
        return;
    }
    if (c == '\n' || c == '\r') {
        confirm_save_name();
        return;
    }
    if (c == '\b' || c == 0x7F) {
        save_name_fresh = 0;
        int n = (int)g_strlen(save_name);
        if (n > 0) {
            save_name[n - 1] = '\0';
        }
        return;
    }
    if (c >= 32 && c <= 126) {
        if (save_name_fresh) {
            save_name[0] = '\0';
            save_name_fresh = 0;
        }
        char s[2] = {(char)c, '\0'};
        append_str(save_name, sizeof(save_name), s);
    }
}

static void on_key_input(int c) {
    switch (c) {
    case KEY_LEFT:
        if (input_editable()) {
            input_cursor = u8_prev(
                (const char *)input_buf, input_cursor);
        } else if (input_hscroll > 0) {
            input_hscroll -= 40;
            if (input_hscroll < 0) {
                input_hscroll = 0;
            }
        }
        return;
    case KEY_RIGHT:
        if (input_editable()) {
            if (input_cursor < input_len) {
                input_cursor += u8_step(
                    (const char *)input_buf +
                        input_cursor,
                    input_len - input_cursor);
            }
        } else {
            input_hscroll += 40;
        }
        return;
    case KEY_UP:
        if (input_editable()) {
            move_vertical(-1);
        } else if (input_scroll > 0) {
            input_scroll--;
        }
        return;
    case KEY_DOWN:
        if (input_editable()) {
            move_vertical(1);
        } else {
            input_scroll++;
        }
        return;
    case KEY_PGDN:
    case KEY_PGUP: {
        int dir_v = c == KEY_PGDN ? 1 : -1;
        if (input_editable()) {
            int steps = geo_pane_vis > 0 ? geo_pane_vis
                                         : 10;
            for (int i = 0; i < steps; i++) {
                move_vertical(dir_v);
            }
        } else {
            input_scroll += dir_v * (geo_pane_vis > 0
                                         ? geo_pane_vis
                                         : 10);
            if (input_scroll < 0) {
                input_scroll = 0;
            }
        }
        return;
    }
    case K_HOME:
        if (input_editable()) {
            input_cursor = line_start_of(
                (const char *)input_buf, input_cursor);
        } else {
            input_scroll = 0;
            input_hscroll = 0;
        }
        return;
    case K_END:
        if (input_editable()) {
            input_cursor = line_end_of(
                (const char *)input_buf, input_len,
                input_cursor);
        }
        return;
    default:
        break;
    }
    if (ime_try_feed(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        backspace_input();
        return;
    }
    if (c == '\n' || c == '\r') {
        if (ime.active) {
            return;
        }
        insert_str("\n", 0);
        return;
    }
    if (c >= 32 && c <= 126) {
        char s[2] = {(char)c, '\0'};
        insert_str(s, 0);
    }
}

static void on_key_output(int c) {
    int vis = geo_pane_vis > 1 ? geo_pane_vis - 1 : 1;
    switch (c) {
    case KEY_DOWN:
        output_scroll++;
        return;
    case KEY_UP:
        if (output_scroll > 0) {
            output_scroll--;
        }
        return;
    case KEY_PGDN:
        output_scroll += vis;
        return;
    case KEY_PGUP:
        output_scroll -= vis;
        if (output_scroll < 0) {
            output_scroll = 0;
        }
        return;
    case K_HOME:
        output_scroll = 0;
        output_hscroll = 0;
        return;
    case KEY_RIGHT:
        output_hscroll += 40;
        return;
    case KEY_LEFT:
        output_hscroll -= 40;
        if (output_hscroll < 0) {
            output_hscroll = 0;
        }
        return;
    default:
        return;
    }
}

static void on_key(int c) {
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (picker_open) {
        on_key_picker(c);
        return;
    }
    if (save_state != SAVE_NONE) {
        on_key_save(c);
        return;
    }
    switch (c) {
    case K_ALT_M:
        set_mode((mode + 1) % MODE_COUNT);
        return;
    case K_ALT_D:
        toggle_dir();
        return;
    case K_ALT_W:
        swap_output_to_input();
        return;
    case K_ALT_O:
        open_picker();
        return;
    case K_ALT_C:
        clear_input();
        return;
    case K_ALT_S:
        load_sample();
        return;
    case KEY_F6:
        request_save();
        return;
    case K_CTRL_C:
        copy_pane(focus_pane == FOCUS_OUTPUT);
        return;
    case K_CTRL_V:
        paste_into_input();
        focus_pane = FOCUS_INPUT;
        return;
    case '\t':
        focus_pane = focus_pane == FOCUS_INPUT
                         ? FOCUS_OUTPUT
                         : FOCUS_INPUT;
        return;
    case K_SHIFT_TAB:
        focus_pane = focus_pane == FOCUS_INPUT
                         ? FOCUS_OUTPUT
                         : FOCUS_INPUT;
        return;
    default:
        break;
    }
    if (focus_pane == FOCUS_OUTPUT) {
        on_key_output(c);
    } else {
        on_key_input(c);
    }
}

/* ---- クリック ---- */

static void on_click(int x, int y) {
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && ime_wanted()) {
                ime_commit_text(ime.commit);
            }
        }
        return;
    }
    if (picker_open) {
        int row_h = ch + 6;
        if (x >= geo_pick_x && x < geo_pick_x + geo_pick_w &&
            y >= geo_pick_row_y) {
            int k = pick_scroll +
                    (y - geo_pick_row_y) / row_h;
            if (k >= 0 && k < pick_visible_count()) {
                if (k == pick_sel) {
                    open_selected_file();
                } else {
                    pick_sel = k;
                }
            }
        }
        return;
    }
    if (save_state != SAVE_NONE) {
        return;
    }
    if (y >= geo_btn_y && y < geo_btn_y + geo_btn_h) {
        for (int i = 0; i < BTN_COUNT; i++) {
            if (x >= geo_btn_x[i] &&
                x < geo_btn_x[i] + geo_btn_w[i]) {
                switch (i) {
                case 0: toggle_dir(); break;
                case 1: swap_output_to_input(); break;
                case 2: open_picker(); break;
                case 3: request_save(); break;
                case 4:
                    copy_pane(focus_pane ==
                              FOCUS_OUTPUT);
                    break;
                default:
                    paste_into_input();
                    focus_pane = FOCUS_INPUT;
                    break;
                }
                return;
            }
        }
    }
    if (y >= geo_chip_y && y < geo_chip_y + geo_chip_h) {
        for (int i = 0; i < MODE_COUNT; i++) {
            if (x >= geo_chip_x[i] &&
                x < geo_chip_x[i] + geo_chip_w[i]) {
                set_mode(i);
                return;
            }
        }
    }
    if (x >= geo_in_x && x < geo_in_x + geo_in_w &&
        y >= geo_in_y && y < geo_in_y + geo_in_h) {
        focus_pane = FOCUS_INPUT;
        if (input_editable()) {
            int row = (y - geo_in_y - 4) / ch;
            if (row < 0) {
                row = 0;
            }
            int target_line = input_scroll + row;
            const char *buf = (const char *)input_buf;
            int pos = 0;
            int line = 0;
            while (line < target_line && pos < input_len) {
                if (buf[pos] == '\n') {
                    line++;
                }
                pos++;
            }
            int le = line_end_of(buf, input_len, pos);
            int px = (int)g_theme.aa_body_px;
            int target = x - (geo_in_x + GUTTER_W) +
                         input_hscroll;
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
            input_cursor = p;
        }
        char line[64];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   "encode: focus input cursor ");
        append_num(line, sizeof(line), input_cursor);
        gui_log(line);
        return;
    }
    if (x >= geo_out_x && x < geo_out_x + geo_out_w &&
        y >= geo_out_y && y < geo_out_y + geo_out_h) {
        focus_pane = FOCUS_OUTPUT;
        gui_log("encode: focus output");
        return;
    }
}

void app_main(void) {
    gui_log("encode: isolated app started");
    load_sample();
    ime_query();
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("encode: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("encode: fault did NOT happen "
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
