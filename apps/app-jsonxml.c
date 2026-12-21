/* PrismOS — JSON・XML 整形ビューアー (分離ゲスト)
 *
 * 110 本プログラム第 23 弾。純ロジック型の分離
 * ゲストで、新規 GUI syscall は使わない。パーサは
 * kernel/jsonxml.c (自前実装) を取り込んで使い、
 * 日本語入力は IME 橋渡し (F9)、貼り付けとコピーは
 * クリップボード syscall、ファイルの読み書きは
 * ファイル syscall を使う。
 *
 * できること:
 *   入力欄へ直接編集 / 貼り付け、.json / .xml
 *   ファイルの一覧から開く、JSON / XML サンプル。
 *   整形表示 (インデントと色分け: キー・文字列・
 *   数値・タグ・属性)、ツリー表示 (折りたたみ /
 *   展開、クリックとキー操作)、圧縮表示の切替。
 *   構文エラーは行・列・理由を表示し、入力欄の
 *   該当箇所を赤く強調する。
 *   整形 / 圧縮結果のクリップボードコピーと、
 *   別名でのファイル書き出し (上書きは確認する)。
 *
 * 上限 (画面にも表示し、超過時は理由を出して拒否
 * する。黙って切り捨てない): 入力 32767 バイト、
 * ネスト 64 段、ノード 4096 個、出力 65535 バイト、
 * ファイル一覧 32 件まで。名前空間は接頭辞込みの
 * 名前として扱い解決しない。DTD と外部実体は
 * 読み込まず理由を表示する。開くと JSON サンプルが
 * 整形表示されている。
 */
#include "guilib.h"

#include "../kernel/jsonxml.h"
#include "../kernel/jsonxml.c"

#define INPUT_CAP 32768
#define OUTPUT_CAP 65536
#define MAX_FILES 32
#define SPAN_MAX 8192

#define K_CTRL_C 0xB2
#define K_CTRL_V 0xA2
#define K_CTRL_W 0xC6
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
/* Alt+英字は 0xD2 + (英字 - 'a')、Alt+数字は
 * 0xEC + 数字。 */
#define K_ALT_C 0xD4
#define K_ALT_J 0xDB
#define K_ALT_O 0xE0
#define K_ALT_S 0xE4
#define K_ALT_X 0xE9
#define K_ALT_1 0xED
#define K_ALT_2 0xEE
#define K_ALT_3 0xEF

enum { VIEW_PRETTY = 0, VIEW_TREE, VIEW_MINIFY };
enum { FOCUS_INPUT = 0, FOCUS_OUTPUT };
enum { DLG_NONE = 0, DLG_FILES, DLG_SAVE };

static char input_buf[INPUT_CAP];
static int input_len;
static int cursor_pos;
static int input_scroll_line;
static int input_hscroll;
static char output_buf[OUTPUT_CAP];
static int output_len;
static int output_truncated;
static int output_scroll_line;
static int output_hscroll;
static char clip_buf[GUI_TEXTCLIP_MAX + 1];

static jx_doc doc;
static int parse_ok;
static int view_mode = VIEW_PRETTY;
static int focus_pane = FOCUS_INPUT;
static int dialog = DLG_NONE;
static char status_note[160];
static char cur_name[64];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* ツリー表示。 */
static uint8_t collapsed[JX_MAX_NODES];
static int row_node[JX_MAX_NODES];
static int row_depth[JX_MAX_NODES];
static int row_count;
static int row_sel;
static int row_scroll;

/* 出力の色分け区間。 */
typedef struct {
    int start;
    int end;
    uint32_t color;
} span_t;
static span_t spans[SPAN_MAX];
static int span_count;

#define COL_KEY 0x2E86C1u
#define COL_STRING 0x1E8449u
#define COL_NUMBER 0xD35400u
#define COL_LITERAL 0x8E44ADu
#define COL_TAG 0x2E86C1u
#define COL_ATTR 0xB7950Bu
#define COL_ERROR 0xC0392Bu

/* ファイル一覧ダイアログ。 */
static char file_names[MAX_FILES][64];
static uint32_t file_sizes[MAX_FILES];
static int file_count;
static int file_sel;

/* 保存ダイアログ。 */
static char save_name[64];
static int save_confirm;

/* ログの重複防止 (変化したときだけ出す)。 */
static int logged_state = -2; /* 0 = 正常、1 = エラー */
static int logged_nodes = -1;
static int logged_err_line = -1;
static int logged_err_col = -1;
static int logged_err_detail = -1;
static int logged_format = -1;

/* 描画時に記録する配置 (クリック判定用)。 */
#define BTN_COUNT 6
static int geo_btn_x[BTN_COUNT];
static int geo_btn_w[BTN_COUNT];
static int geo_btn_y;
static int geo_btn_h;
static int geo_tab_x[3];
static int geo_tab_w[3];
static int geo_tab_y;
static int geo_tab_h;
static int geo_in_x;
static int geo_in_y;
static int geo_in_w;
static int geo_in_h;
static int geo_out_x;
static int geo_out_y;
static int geo_out_w;
static int geo_out_h;
static int geo_lines_vis;
static int geo_dlg_x;
static int geo_dlg_y;
static int geo_dlg_w;
static int geo_dlg_h;
static int geo_dlg_row_y;
#define GUTTER_W 40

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

static int line_start_of(int pos) {
    while (pos > 0 && input_buf[pos - 1] != '\n') {
        pos--;
    }
    return pos;
}

static int line_end_of(int pos) {
    while (pos < input_len && input_buf[pos] != '\n') {
        pos++;
    }
    return pos;
}

/* ---- エラー理由の文 ---- */

static const char *detail_text(int detail) {
    static const char *const en[] = {
        "",
        "input is empty",
        "input too large",
        "nesting too deep (max 64)",
        "too many nodes (max 4096)",
        "text pool full",
        "expected a value",
        "expected an object key string",
        "expected ':'",
        "expected ',' or a closing bracket",
        "extra content after the value",
        "bad or unclosed string",
        "bad escape in string",
        "bad unicode escape or surrogate",
        "bad number",
        "bad true/false/null",
        "raw control character",
        "bad XML name",
        "start and end tags do not match",
        "unclosed tag",
        "bad attribute",
        "duplicate attribute",
        "bad entity reference",
        "undefined entity (external entities are not "
        "loaded)",
        "DTD / external reference is not loaded",
        "bad comment",
        "bad CDATA section",
        "bad processing instruction",
        "text outside the root element",
        "more than one root element",
        "no root element",
        "bad numeric character reference",
        "unsupported encoding (UTF-8 only)",
        "bad markup",
    };
    static const char *const ja[] = {
        "",
        "入力が空です",
        "入力が大きすぎます",
        "ネストが深すぎます (最大 64 段)",
        "ノードが多すぎます (最大 4096 個)",
        "文字列プール不足",
        "値が来るはずの場所です",
        "オブジェクトのキー文字列がありません",
        "':' がありません",
        "',' か閉じ括弧がありません",
        "値の後ろに余分な内容があります",
        "文字列が閉じていないか不正です",
        "文字列のエスケープが不正です",
        "unicode エスケープかサロゲートが不正です",
        "数値の書き方が不正です",
        "true/false/null の綴りが不正です",
        "生の制御文字があります",
        "XML の名前が不正です",
        "開始タグと終了タグが一致しません",
        "タグが閉じていません",
        "属性の書き方が不正です",
        "属性が重複しています",
        "実体参照の書き方が不正です",
        "未定義の実体です (外部実体は読み込みません)",
        "DTD / 外部参照は読み込みません",
        "コメントの書き方が不正です",
        "CDATA の書き方が不正です",
        "処理命令の書き方が不正です",
        "ルート要素の外にテキストがあります",
        "ルート要素が複数あります",
        "ルート要素がありません",
        "数値文字参照が不正です",
        "対応外の文字コードです (UTF-8 のみ)",
        "マークアップが不正です",
    };
    int count = (int)(sizeof(en) / sizeof(en[0]));
    if (detail < 0 || detail >= count) {
        detail = 0;
    }
    return LANG_JA ? ja[detail] : en[detail];
}

/* ---- ツリー行の構築 ---- */

static int node_child_count(int node, int content_only) {
    int n = 0;
    for (int ch = doc.nodes[node].first_child; ch >= 0;
         ch = doc.nodes[ch].next_sibling) {
        int k = doc.nodes[ch].kind;
        if (content_only && k == JX_ATTR) {
            continue;
        }
        if (content_only && k == JX_TEXT) {
            uint32_t len = 0;
            const char *s = jx_node_str(&doc, ch, &len);
            int ws = 1;
            for (uint32_t i = 0; i < len; i++) {
                if (s[i] != ' ' && s[i] != '\t' &&
                    s[i] != '\n' && s[i] != '\r') {
                    ws = 0;
                    break;
                }
            }
            if (ws) {
                continue;
            }
        }
        n++;
    }
    return n;
}

/* 行が折りたたみ可能か (子を持つ容器か)。 */
static int row_collapsible(int node) {
    int k = doc.nodes[node].kind;
    if (k == JX_OBJECT || k == JX_ARRAY) {
        return doc.nodes[node].first_child >= 0;
    }
    if (k == JX_MEMBER) {
        int val = doc.nodes[node].first_child;
        if (val < 0) {
            return 0;
        }
        int vk = doc.nodes[val].kind;
        return (vk == JX_OBJECT || vk == JX_ARRAY) &&
               doc.nodes[val].first_child >= 0;
    }
    if (k == JX_ELEMENT) {
        return node_child_count(node, 1) > 0;
    }
    return 0;
}

static void emit_row(int node, int depth) {
    if (row_count >= JX_MAX_NODES) {
        return;
    }
    row_node[row_count] = node;
    row_depth[row_count] = depth;
    row_count++;
    if (!row_collapsible(node) || collapsed[node]) {
        return;
    }
    int k = doc.nodes[node].kind;
    if (k == JX_MEMBER) {
        int val = doc.nodes[node].first_child;
        for (int ch = doc.nodes[val].first_child; ch >= 0;
             ch = doc.nodes[ch].next_sibling) {
            emit_row(ch, depth + 1);
        }
        return;
    }
    for (int ch = doc.nodes[node].first_child; ch >= 0;
         ch = doc.nodes[ch].next_sibling) {
        int ck = doc.nodes[ch].kind;
        if (k == JX_ELEMENT && ck == JX_ATTR) {
            continue;
        }
        if (k == JX_ELEMENT && ck == JX_TEXT &&
            node_child_count(ch, 0) == 0) {
            /* 空白だけのテキスト行は出さない。 */
            uint32_t len = 0;
            const char *s = jx_node_str(&doc, ch, &len);
            int ws = 1;
            for (uint32_t i = 0; i < len; i++) {
                if (s[i] != ' ' && s[i] != '\t' &&
                    s[i] != '\n' && s[i] != '\r') {
                    ws = 0;
                    break;
                }
            }
            if (ws) {
                continue;
            }
        }
        emit_row(ch, depth + 1);
    }
}

static void rebuild_rows(void) {
    row_count = 0;
    if (!parse_ok || doc.root < 0) {
        row_sel = 0;
        row_scroll = 0;
        return;
    }
    if (doc.nodes[doc.root].kind == JX_DOCUMENT) {
        for (int ch = doc.nodes[doc.root].first_child;
             ch >= 0; ch = doc.nodes[ch].next_sibling) {
            emit_row(ch, 0);
        }
    } else {
        emit_row(doc.root, 0);
    }
    if (row_sel >= row_count) {
        row_sel = row_count > 0 ? row_count - 1 : 0;
    }
    if (row_sel < 0) {
        row_sel = 0;
    }
}

/* ---- 出力の色分け ---- */

static void add_span(int start, int end, uint32_t color) {
    if (end <= start || span_count >= SPAN_MAX) {
        return;
    }
    spans[span_count].start = start;
    spans[span_count].end = end;
    spans[span_count].color = color;
    span_count++;
}

static void colorize_json(void) {
    int i = 0;
    while (i < output_len) {
        char c = output_buf[i];
        if (c == '"') {
            int j = i + 1;
            while (j < output_len) {
                if (output_buf[j] == '\\') {
                    j += 2;
                    continue;
                }
                if (output_buf[j] == '"') {
                    j++;
                    break;
                }
                j++;
            }
            if (j > output_len) {
                j = output_len;
            }
            /* 後ろに ':' があればキー。 */
            int k = j;
            while (k < output_len &&
                   (output_buf[k] == ' ' ||
                    output_buf[k] == '\t')) {
                k++;
            }
            add_span(i, j,
                     k < output_len && output_buf[k] == ':'
                         ? COL_KEY
                         : COL_STRING);
            i = j;
        } else if ((c >= '0' && c <= '9') ||
                   (c == '-' && i + 1 < output_len &&
                    output_buf[i + 1] >= '0' &&
                    output_buf[i + 1] <= '9')) {
            int j = i + 1;
            while (j < output_len) {
                char d = output_buf[j];
                if ((d >= '0' && d <= '9') || d == '.' ||
                    d == 'e' || d == 'E' || d == '+' ||
                    d == '-') {
                    j++;
                } else {
                    break;
                }
            }
            add_span(i, j, COL_NUMBER);
            i = j;
        } else if ((c >= 'a' && c <= 'z')) {
            int j = i;
            while (j < output_len && output_buf[j] >= 'a' &&
                   output_buf[j] <= 'z') {
                j++;
            }
            add_span(i, j, COL_LITERAL);
            i = j;
        } else {
            i++;
        }
    }
}

static void colorize_xml(void) {
    int i = 0;
    while (i < output_len) {
        if (output_buf[i] != '<') {
            i++;
            continue;
        }
        /* コメント / CDATA / 処理命令 / DOCTYPE。 */
        if (i + 3 < output_len && output_buf[i + 1] == '!' &&
            output_buf[i + 2] == '-' &&
            output_buf[i + 3] == '-') {
            int j = i + 4;
            while (j + 2 < output_len &&
                   !(output_buf[j] == '-' &&
                     output_buf[j + 1] == '-' &&
                     output_buf[j + 2] == '>')) {
                j++;
            }
            j = j + 3 <= output_len ? j + 3 : output_len;
            add_span(i, j, 0x808080u);
            i = j;
            continue;
        }
        /* タグの中身: 名前・属性名・属性値。 */
        int j = i + 1;
        if (j < output_len && output_buf[j] == '/') {
            j++;
        }
        int name_start = j;
        while (j < output_len) {
            char c = output_buf[j];
            if (c == ' ' || c == '\t' || c == '\n' ||
                c == '>' || c == '/' || c == '?' ||
                c == '=') {
                break;
            }
            j++;
        }
        add_span(i, j > name_start ? j : i + 1, COL_TAG);
        while (j < output_len && output_buf[j] != '>') {
            char c = output_buf[j];
            if (c == '"') {
                int k = j + 1;
                while (k < output_len && output_buf[k] != '"') {
                    k++;
                }
                if (k < output_len) {
                    k++;
                }
                add_span(j, k, COL_STRING);
                j = k;
            } else if (c == ' ' || c == '\t' || c == '\n' ||
                       c == '/' || c == '?' || c == '=') {
                j++;
            } else {
                int k = j;
                while (k < output_len) {
                    char d = output_buf[k];
                    if (d == ' ' || d == '\t' || d == '\n' ||
                        d == '>' || d == '/' || d == '=' ||
                        d == '"') {
                        break;
                    }
                    k++;
                }
                add_span(j, k, COL_ATTR);
                j = k;
            }
        }
        if (j < output_len) {
            add_span(j, j + 1, COL_TAG);
            j++;
        }
        i = j;
    }
}

static void colorize_output(void) {
    span_count = 0;
    if (!parse_ok) {
        return;
    }
    if (doc.format == JX_FMT_XML) {
        colorize_xml();
    } else {
        colorize_json();
    }
}

/* ---- 評価 ---- */

static void log_eval(void) {
    if (!parse_ok) {
        if (logged_state != 1 ||
            logged_err_line != doc.err_line ||
            logged_err_col != doc.err_col ||
            logged_err_detail != doc.err_detail) {
            char line[128];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       "jsonxml: error line ");
            append_num(line, sizeof(line), doc.err_line);
            append_str(line, sizeof(line), " col ");
            append_num(line, sizeof(line), doc.err_col);
            append_str(line, sizeof(line), " code ");
            append_num(line, sizeof(line), doc.err_detail);
            gui_log(line);
            logged_state = 1;
            logged_err_line = doc.err_line;
            logged_err_col = doc.err_col;
            logged_err_detail = doc.err_detail;
            logged_nodes = -1;
        }
        return;
    }
    if (logged_state != 0 || logged_nodes != doc.node_count ||
        logged_format != doc.format) {
        char line[128];
        line[0] = '\0';
        append_str(line, sizeof(line), "jsonxml: ok ");
        append_str(line, sizeof(line),
                   doc.format == JX_FMT_XML ? "xml" : "json");
        append_str(line, sizeof(line), " nodes ");
        append_num(line, sizeof(line), doc.node_count);
        gui_log(line);
        logged_state = 0;
        logged_nodes = doc.node_count;
        logged_format = doc.format;
        logged_err_line = -1;
    }
}

static void evaluate(void) {
    input_buf[input_len] = '\0';
    int rc = jx_parse(&doc, input_buf, (size_t)input_len,
                      JX_FMT_AUTO);
    parse_ok = rc == JX_OK;
    output_len = 0;
    output_buf[0] = '\0';
    output_truncated = 0;
    if (parse_ok) {
        int n = view_mode == VIEW_MINIFY
                    ? jx_format_minified(&doc, output_buf,
                                         OUTPUT_CAP)
                    : jx_format_pretty(&doc, output_buf,
                                       OUTPUT_CAP);
        if (n < 0) {
            output_truncated = 1;
            output_len = (int)g_strlen(output_buf);
        } else {
            output_len = n;
        }
    }
    rebuild_rows();
    colorize_output();
    log_eval();
}

static void set_input(const char *text) {
    int n = (int)g_strlen(text);
    if (n >= INPUT_CAP) {
        n = INPUT_CAP - 1;
    }
    for (int i = 0; i < n; i++) {
        input_buf[i] = text[i];
    }
    input_len = n;
    input_buf[n] = '\0';
    cursor_pos = 0;
    input_scroll_line = 0;
    input_hscroll = 0;
    output_scroll_line = 0;
    output_hscroll = 0;
    row_sel = 0;
    row_scroll = 0;
    for (int i = 0; i < JX_MAX_NODES; i++) {
        collapsed[i] = 0;
    }
    status_note[0] = '\0';
}

static void load_json_sample(void) {
    set_input(
        "{\"name\":\"PrismOS\",\"release\":\"27H1\","
        "\"apps\":47,\"price\":1200,"
        "\"features\":[\"json\",\"xml\",\"tree\"],"
        "\"nested\":{\"ok\":true,\"nothing\":null}}");
    cur_name[0] = '\0';
    evaluate();
    gui_log("jsonxml: sample json");
}

static void load_xml_sample(void) {
    set_input(
        "<library><book id=\"1\"><title>Prism Guide"
        "</title><price>1200</price></book>"
        "<book id=\"2\"><title>Tree Notes</title>"
        "<price>800</price></book><!-- sample -->"
        "</library>");
    cur_name[0] = '\0';
    evaluate();
    gui_log("jsonxml: sample xml");
}

static void set_view(int v) {
    if (view_mode == v) {
        return;
    }
    view_mode = v;
    output_scroll_line = 0;
    output_hscroll = 0;
    evaluate();
    gui_log(v == VIEW_TREE
                ? "jsonxml: view tree"
                : v == VIEW_MINIFY ? "jsonxml: view minify"
                                   : "jsonxml: view pretty");
    if (v == VIEW_TREE) {
        char line[64];
        line[0] = '\0';
        append_str(line, sizeof(line), "jsonxml: tree rows ");
        append_num(line, sizeof(line), row_count);
        gui_log(line);
    }
}

/* ---- 編集 ---- */

/* カーソル位置へ挿入する。入らない分は拒否して
 * 理由を出す (貼り付け等では入る分だけ入れる)。 */
static void insert_bytes(const char *s, int n,
                         int partial_ok) {
    if (cursor_pos > input_len) {
        cursor_pos = input_len;
    }
    if (input_len + n >= INPUT_CAP) {
        if (!partial_ok) {
            set_note("Input is full (max 32767 bytes)",
                     "入力が上限です (最大 32767 バイト)");
            return;
        }
        int room = INPUT_CAP - 1 - input_len;
        if (room <= 0) {
            set_note("Input is full (max 32767 bytes)",
                     "入力が上限です (最大 32767 バイト)");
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
        set_note("Pasted text was cut at the input limit",
                 "貼り付けが入力上限で切れました");
        if (n == 0) {
            return;
        }
    } else {
        status_note[0] = '\0';
    }
    for (int i = input_len; i >= cursor_pos; i--) {
        input_buf[i + n] = input_buf[i];
    }
    for (int i = 0; i < n; i++) {
        input_buf[cursor_pos + i] = s[i];
    }
    input_len += n;
    cursor_pos += n;
    input_buf[input_len] = '\0';
    evaluate();
}

static void insert_str(const char *s, int partial_ok) {
    insert_bytes(s, (int)g_strlen(s), partial_ok);
}

static void backspace(void) {
    if (cursor_pos <= 0) {
        return;
    }
    int prev = u8_prev(input_buf, cursor_pos);
    int n = cursor_pos - prev;
    for (int i = prev; i + n <= input_len; i++) {
        input_buf[i] = input_buf[i + n];
    }
    input_len -= n;
    cursor_pos = prev;
    input_buf[input_len] = '\0';
    status_note[0] = '\0';
    evaluate();
}

static void move_vertical(int dir) {
    int ls = line_start_of(cursor_pos);
    int col = cursor_pos - ls;
    if (dir < 0) {
        if (ls == 0) {
            return;
        }
        int prev_end = ls - 1;
        int prev_start = line_start_of(prev_end);
        int target = prev_start + col;
        if (target > prev_end) {
            target = prev_end;
        }
        cursor_pos = target;
    } else {
        int le = line_end_of(cursor_pos);
        if (le >= input_len) {
            return;
        }
        int next_start = le + 1;
        int next_end = line_end_of(next_start);
        int target = next_start + col;
        if (target > next_end) {
            target = next_end;
        }
        cursor_pos = target;
    }
    /* UTF-8 の途中なら文字頭へ寄せる。 */
    while (cursor_pos > 0 && cursor_pos < input_len &&
           ((uint8_t)input_buf[cursor_pos] & 0xC0) == 0x80) {
        cursor_pos--;
    }
}

/* ---- コピー / 貼り付け ---- */

static void copy_output(void) {
    if (!parse_ok) {
        set_note("Nothing to copy (fix the error first)",
                 "コピーできません (先にエラーを直して"
                 "ください)");
        return;
    }
    /* ツリー表示中は整形結果をコピーする。 */
    static char buf[OUTPUT_CAP];
    int n = view_mode == VIEW_MINIFY
                ? jx_format_minified(&doc, buf, OUTPUT_CAP)
                : jx_format_pretty(&doc, buf, OUTPUT_CAP);
    if (n < 0) {
        n = (int)g_strlen(buf);
    }
    int truncated = 0;
    if (n > GUI_TEXTCLIP_MAX) {
        n = GUI_TEXTCLIP_MAX;
        truncated = 1;
    }
    if (gui_textclip_set(buf, (size_t)n, 0) != 0) {
        set_note("Copy failed", "コピーに失敗しました");
        return;
    }
    gui_log("jsonxml: copied");
    if (truncated) {
        set_note("Copied (cut at clipboard limit)",
                 "コピーしました "
                 "(クリップボード上限で切断)");
    } else {
        set_note("Copied", "コピーしました");
    }
}

static void paste_into_input(void) {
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
        if ((uint8_t)c < 0x20 && c != '\n' && c != '\t') {
            continue;
        }
        clip_buf[w++] = c;
    }
    clip_buf[w] = '\0';
    focus_pane = FOCUS_INPUT;
    insert_bytes(clip_buf, w, 1);
    gui_log("jsonxml: pasted");
}

/* ---- ファイル ---- */

static void refresh_files(void) {
    file_count = 0;
    const char *suffixes[2] = {".json", ".xml"};
    for (int s = 0; s < 2; s++) {
        for (int i = 0; file_count < MAX_FILES; i++) {
            gui_file_ent ent;
            g_memset(&ent, 0, sizeof(ent));
            if (gui_file_list(suffixes[s], (uint32_t)i,
                              &ent) != 0) {
                break;
            }
            copy_str(file_names[file_count], 64, ent.name);
            file_sizes[file_count] = ent.size;
            file_count++;
        }
    }
    if (file_sel >= file_count) {
        file_sel = file_count > 0 ? file_count - 1 : 0;
    }
    if (file_sel < 0) {
        file_sel = 0;
    }
    char line[64];
    line[0] = '\0';
    append_str(line, sizeof(line), "jsonxml: listed ");
    append_num(line, sizeof(line), file_count);
    gui_log(line);
}

static void open_selected_file(void) {
    if (file_count == 0) {
        return;
    }
    const char *name = file_names[file_sel];
    if (file_sizes[file_sel] >= INPUT_CAP) {
        set_note("File too large (max 32767 bytes)",
                 "ファイルが大きすぎます "
                 "(最大 32767 バイト)");
        dialog = DLG_NONE;
        return;
    }
    static char buf[INPUT_CAP];
    long n = gui_file_read(name, buf, INPUT_CAP - 1);
    if (n < 0) {
        set_note("Could not read the file",
                 "ファイルを読み込めませんでした");
        dialog = DLG_NONE;
        return;
    }
    buf[n] = '\0';
    set_input(buf);
    copy_str(cur_name, sizeof(cur_name), name);
    dialog = DLG_NONE;
    focus_pane = FOCUS_INPUT;
    evaluate();
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "jsonxml: opened file ");
    append_str(line, sizeof(line), name);
    gui_log(line);
    set_note("File opened", "ファイルを開きました");
}

static void open_save_dialog(void) {
    if (!parse_ok) {
        set_note("Nothing to save (fix the error first)",
                 "保存できません (先にエラーを直して"
                 "ください)");
        return;
    }
    if (cur_name[0] != '\0') {
        copy_str(save_name, sizeof(save_name), cur_name);
    } else {
        copy_str(save_name, sizeof(save_name),
                 doc.format == JX_FMT_XML ? "output.xml"
                                          : "output.json");
    }
    save_confirm = 0;
    dialog = DLG_SAVE;
}

static void do_save(void) {
    if (save_name[0] == '\0') {
        set_note("Enter a file name",
                 "ファイル名を入れてください");
        return;
    }
    if (!save_confirm) {
        /* 既存ファイルなら上書き確認へ。 */
        char probe[2];
        long n = gui_file_read(save_name, probe, 1);
        if (n >= 0) {
            save_confirm = 1;
            return;
        }
    }
    static char buf[OUTPUT_CAP];
    int n = view_mode == VIEW_MINIFY
                ? jx_format_minified(&doc, buf, OUTPUT_CAP)
                : jx_format_pretty(&doc, buf, OUTPUT_CAP);
    if (n < 0) {
        set_note("Output too large to save "
                 "(max 65535 bytes)",
                 "出力が大きすぎて保存できません "
                 "(最大 65535 バイト)");
        dialog = DLG_NONE;
        return;
    }
    /* 末尾に改行を足す。 */
    if (n + 1 < OUTPUT_CAP) {
        buf[n++] = '\n';
        buf[n] = '\0';
    }
    if (gui_file_write(save_name, buf, (size_t)n) != 0) {
        set_note("Could not write the file",
                 "ファイルへ書き出せませんでした");
        dialog = DLG_NONE;
        return;
    }
    copy_str(cur_name, sizeof(cur_name), save_name);
    dialog = DLG_NONE;
    char line[96];
    line[0] = '\0';
    append_str(line, sizeof(line), "jsonxml: saved ");
    append_str(line, sizeof(line), save_name);
    gui_log(line);
    set_note("Saved", "保存しました");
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
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        if (dialog == DLG_SAVE) {
            append_str(save_name, sizeof(save_name),
                       ime.commit);
        } else {
            insert_str(ime.commit, 1);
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

static void draw_button(int idx, int x, int y, int w, int h,
                        const char *label, int on) {
    geo_btn_x[idx] = x;
    geo_btn_w[idx] = w;
    uint32_t face = on ? g_theme.accent : g_theme.card;
    if (!on && dialog == DLG_NONE &&
        gui_hover(x, y, w, h)) {
        face = g_theme.hover;
    }
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                   (uint32_t)h, 4, face);
    gui_stroke_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                     (uint32_t)h, 4, g_theme.border);
    uint32_t tw =
        gui_text_aa_w(label, g_theme.aa_body_px);
    gui_text_small((uint32_t)(x + (w - (int)tw) / 2),
                   (uint32_t)(y + 3), label,
                   on ? 0xFFFFFFu : g_theme.text,
                   (int32_t)face);
}

/* 入力欄 1 行。エラー位置は赤背景、カーソル位置を
 * 返す。 */
static int draw_input_line(int x0, int y, int width,
                           int start, int end, int hscroll,
                           int cursor_at) {
    int px = (int)g_theme.aa_body_px;
    int ch = (int)g_theme.cell_h;
    int x = x0 - hscroll;
    int cursor_x = -1;
    int err_pos = parse_ok ? -1 : doc.err_pos;
    int p = start;
    while (p < end) {
        int step = u8_step(input_buf + p, end - p);
        int w = char_width(input_buf + p, step, px);
        if (p == cursor_at) {
            cursor_x = x;
        }
        if (x + w > x0 && x < x0 + width) {
            uint32_t fg = g_theme.text;
            int32_t bg = -1;
            if (err_pos >= p && err_pos < p + step) {
                gui_fill((uint32_t)x, (uint32_t)y,
                         (uint32_t)(w > 8 ? w : 8),
                         (uint32_t)ch, COL_ERROR);
                fg = 0xFFFFFFu;
                bg = (int32_t)COL_ERROR;
            }
            char tmp[8];
            int n = step < 7 ? step : 7;
            for (int i = 0; i < n; i++) {
                tmp[i] = input_buf[p + i];
            }
            tmp[n] = '\0';
            if (step == 1 && input_buf[p] == '\t') {
                /* 空白として描かない。 */
            } else if (step == 1 &&
                       (uint8_t)input_buf[p] < 0x20) {
                gui_text_small((uint32_t)x, (uint32_t)y, ".",
                               g_theme.dim, bg);
            } else {
                gui_text_small((uint32_t)x, (uint32_t)y, tmp,
                               fg, bg);
            }
        }
        x += w;
        p += step;
    }
    if (cursor_at == end) {
        cursor_x = x;
    }
    /* エラー位置が行末 (EOF 等) のときも示す。 */
    if (err_pos == end && x >= x0 && x < x0 + width) {
        gui_fill((uint32_t)x, (uint32_t)y, 8, (uint32_t)ch,
                 COL_ERROR);
    }
    return cursor_x;
}

static void draw_input(int x, int y, int w, int h,
                       int lines_vis) {
    draw_box(x, y, w, h, focus_pane == FOCUS_INPUT &&
                              dialog == DLG_NONE);
    int ch = (int)g_theme.cell_h;
    int px = (int)g_theme.aa_body_px;
    /* カーソル行が見えるようスクロールを合わせる。 */
    int cursor_line = 0;
    for (int p = 0; p < cursor_pos && p < input_len; p++) {
        if (input_buf[p] == '\n') {
            cursor_line++;
        }
    }
    if (focus_pane == FOCUS_INPUT) {
        if (cursor_line < input_scroll_line) {
            input_scroll_line = cursor_line;
        }
        if (cursor_line >= input_scroll_line + lines_vis) {
            input_scroll_line = cursor_line - lines_vis + 1;
        }
        int ls = line_start_of(cursor_pos);
        int cur_w = width_until(input_buf, ls, cursor_pos,
                                px);
        int inner_w = w - GUTTER_W - 12;
        if (cur_w - input_hscroll > inner_w - 4) {
            input_hscroll = cur_w - inner_w + 4;
        }
        if (cur_w - input_hscroll < 0) {
            input_hscroll = cur_w;
        }
        if (input_hscroll < 0) {
            input_hscroll = 0;
        }
    }
    int pos = 0;
    int line = 0;
    while (line < input_scroll_line && pos < input_len) {
        if (input_buf[pos] == '\n') {
            line++;
        }
        pos++;
    }
    for (int row = 0; row < lines_vis; row++) {
        int le = pos;
        while (le < input_len && input_buf[le] != '\n') {
            le++;
        }
        int ty = y + 4 + row * ch;
        /* 行番号。 */
        char num[12];
        num[0] = '\0';
        append_num(num, sizeof(num), line + 1);
        uint32_t nw = gui_text_aa_w(num, g_theme.aa_body_px);
        gui_text_small(
            (uint32_t)(x + GUTTER_W - 6 - (int)nw),
            (uint32_t)ty, num, g_theme.dim, -1);
        int cursor_x = draw_input_line(
            x + GUTTER_W, ty, w - GUTTER_W - 8, pos, le,
            input_hscroll,
            focus_pane == FOCUS_INPUT &&
                    cursor_pos >= pos && cursor_pos <= le
                ? cursor_pos
                : -1);
        if (focus_pane == FOCUS_INPUT &&
            cursor_x >= x + GUTTER_W &&
            cursor_x < x + w - 4 && cursor_pos >= pos &&
            cursor_pos <= le) {
            gui_fill((uint32_t)cursor_x, (uint32_t)ty, 2,
                     (uint32_t)ch, g_theme.accent);
        }
        if (le >= input_len) {
            break;
        }
        pos = le + 1;
        line++;
    }
}

/* 出力 1 行 (色分け付き)。 */
static void draw_output_line(int x0, int y, int width,
                             int start, int end,
                             int hscroll) {
    int px = (int)g_theme.aa_body_px;
    int x = x0 - hscroll;
    int p = start;
    int span_idx = 0;
    while (span_idx < span_count &&
           spans[span_idx].end <= start) {
        span_idx++;
    }
    while (p < end) {
        int step = u8_step(output_buf + p, end - p);
        int w = char_width(output_buf + p, step, px);
        if (x + w > x0 && x < x0 + width) {
            uint32_t fg = g_theme.text;
            while (span_idx < span_count &&
                   spans[span_idx].end <= p) {
                span_idx++;
            }
            if (span_idx < span_count &&
                spans[span_idx].start <= p &&
                p < spans[span_idx].end) {
                fg = spans[span_idx].color;
            }
            char tmp[8];
            int n = step < 7 ? step : 7;
            for (int i = 0; i < n; i++) {
                tmp[i] = output_buf[p + i];
            }
            tmp[n] = '\0';
            if (step == 1 && output_buf[p] == '\t') {
                /* 空白として描かない。 */
            } else if (step == 1 &&
                       (uint8_t)output_buf[p] < 0x20) {
                gui_text_small((uint32_t)x, (uint32_t)y, ".",
                               g_theme.dim, -1);
            } else {
                gui_text_small((uint32_t)x, (uint32_t)y, tmp,
                               fg, -1);
            }
        }
        x += w;
        p += step;
    }
}

static void draw_output_text(int x, int y, int w, int h,
                             int lines_vis) {
    draw_box(x, y, w, h, focus_pane == FOCUS_OUTPUT &&
                              dialog == DLG_NONE);
    int ch = (int)g_theme.cell_h;
    if (!parse_ok) {
        gui_text_small(
            (uint32_t)(x + 8), (uint32_t)(y + 6),
            L("Fix the error to see the result",
              "エラーを直すと結果が表示されます"),
            g_theme.dim, -1);
        return;
    }
    int pos = 0;
    int line = 0;
    while (line < output_scroll_line && pos < output_len) {
        if (output_buf[pos] == '\n') {
            line++;
        }
        pos++;
    }
    for (int row = 0; row < lines_vis; row++) {
        int le = pos;
        while (le < output_len && output_buf[le] != '\n') {
            le++;
        }
        draw_output_line(x + 6, y + 4 + row * ch, w - 12,
                         pos, le, output_hscroll);
        if (le >= output_len) {
            break;
        }
        pos = le + 1;
    }
}

/* ツリー行のラベルを作る。 */
static void row_label(int node, char *dst, size_t cap) {
    dst[0] = '\0';
    int k = doc.nodes[node].kind;
    uint32_t n = 0;
    const char *s = jx_node_str(&doc, node, &n);
    char tmp[96];
    if (k == JX_MEMBER) {
        append_str(dst, cap, "\"");
        int m = n < 40 ? (int)n : 40;
        for (int i = 0; i < m; i++) {
            tmp[i] = s[i];
        }
        tmp[m] = '\0';
        append_str(dst, cap, tmp);
        append_str(dst, cap, "\": ");
        int val = doc.nodes[node].first_child;
        if (val >= 0) {
            char sub[128];
            row_label(val, sub, sizeof(sub));
            append_str(dst, cap, sub);
        }
        return;
    }
    switch (k) {
    case JX_OBJECT:
        append_str(dst, cap, "{ } ");
        append_num(dst, cap, node_child_count(node, 0));
        append_str(dst, cap, L(" items", " 件"));
        return;
    case JX_ARRAY:
        append_str(dst, cap, "[ ] ");
        append_num(dst, cap, node_child_count(node, 0));
        append_str(dst, cap, L(" items", " 件"));
        return;
    case JX_STRING: {
        append_str(dst, cap, "\"");
        int m = n < 48 ? (int)n : 48;
        int wpos = 0;
        for (int i = 0; i < m; i++) {
            char c = s[i];
            tmp[wpos++] = (uint8_t)c < 0x20 ? ' ' : c;
        }
        tmp[wpos] = '\0';
        append_str(dst, cap, tmp);
        if (n > 48) {
            append_str(dst, cap, "...");
        }
        append_str(dst, cap, "\"");
        return;
    }
    case JX_NUMBER: {
        int m = n < 48 ? (int)n : 48;
        for (int i = 0; i < m; i++) {
            tmp[i] = s[i];
        }
        tmp[m] = '\0';
        append_str(dst, cap, tmp);
        return;
    }
    case JX_BOOL:
        append_str(dst, cap,
                   doc.nodes[node].flag ? "true" : "false");
        return;
    case JX_NULL:
        append_str(dst, cap, "null");
        return;
    case JX_ELEMENT: {
        append_str(dst, cap, "<");
        int m = n < 40 ? (int)n : 40;
        for (int i = 0; i < m; i++) {
            tmp[i] = s[i];
        }
        tmp[m] = '\0';
        append_str(dst, cap, tmp);
        for (int ch = doc.nodes[node].first_child; ch >= 0;
             ch = doc.nodes[ch].next_sibling) {
            if (doc.nodes[ch].kind != JX_ATTR) {
                continue;
            }
            uint32_t kn = 0;
            const char *ks = jx_node_str(&doc, ch, &kn);
            uint32_t vn = 0;
            const char *vs = jx_node_aux(&doc, ch, &vn);
            append_str(dst, cap, " ");
            int km = kn < 24 ? (int)kn : 24;
            for (int i = 0; i < km; i++) {
                tmp[i] = ks[i];
            }
            tmp[km] = '\0';
            append_str(dst, cap, tmp);
            append_str(dst, cap, "=\"");
            int vm = vn < 24 ? (int)vn : 24;
            for (int i = 0; i < vm; i++) {
                tmp[i] = vs[i];
            }
            tmp[vm] = '\0';
            append_str(dst, cap, tmp);
            append_str(dst, cap, "\"");
        }
        append_str(dst, cap, ">");
        return;
    }
    case JX_TEXT:
    case JX_CDATA: {
        if (k == JX_CDATA) {
            append_str(dst, cap, "<![CDATA[");
        }
        int wpos = 0;
        for (uint32_t i = 0; i < n && wpos < 56; i++) {
            char c = s[i];
            tmp[wpos++] =
                (c == '\n' || c == '\t' || c == '\r') ? ' '
                                                      : c;
        }
        tmp[wpos] = '\0';
        append_str(dst, cap, tmp);
        if (k == JX_CDATA) {
            append_str(dst, cap, "]]>");
        }
        return;
    }
    case JX_COMMENT:
        append_str(dst, cap, "<!-- ");
        {
            int wpos = 0;
            for (uint32_t i = 0; i < n && wpos < 48; i++) {
                char c = s[i];
                tmp[wpos++] = c == '\n' ? ' ' : c;
            }
            tmp[wpos] = '\0';
            append_str(dst, cap, tmp);
        }
        append_str(dst, cap, " -->");
        return;
    case JX_PI: {
        append_str(dst, cap, "<?");
        int m = n < 32 ? (int)n : 32;
        for (int i = 0; i < m; i++) {
            tmp[i] = s[i];
        }
        tmp[m] = '\0';
        append_str(dst, cap, tmp);
        append_str(dst, cap, "?>");
        return;
    }
    case JX_DOCTYPE: {
        append_str(dst, cap, "<!DOCTYPE ");
        int m = n < 32 ? (int)n : 32;
        for (int i = 0; i < m; i++) {
            tmp[i] = s[i];
        }
        tmp[m] = '\0';
        append_str(dst, cap, tmp);
        append_str(dst, cap, ">");
        return;
    }
    default:
        append_str(dst, cap, "?");
        return;
    }
}

static void draw_tree(int x, int y, int w, int h,
                      int lines_vis) {
    draw_box(x, y, w, h, focus_pane == FOCUS_OUTPUT &&
                              dialog == DLG_NONE);
    int ch = (int)g_theme.cell_h;
    if (!parse_ok) {
        gui_text_small(
            (uint32_t)(x + 8), (uint32_t)(y + 6),
            L("Fix the error to see the tree",
              "エラーを直すとツリーが表示されます"),
            g_theme.dim, -1);
        return;
    }
    if (row_sel < row_scroll) {
        row_scroll = row_sel;
    }
    if (row_sel >= row_scroll + lines_vis) {
        row_scroll = row_sel - lines_vis + 1;
    }
    if (row_scroll < 0) {
        row_scroll = 0;
    }
    for (int row = 0; row < lines_vis; row++) {
        int idx = row_scroll + row;
        if (idx >= row_count) {
            break;
        }
        int node = row_node[idx];
        int ty = y + 4 + row * ch;
        int tx = x + 8 + row_depth[idx] * 18;
        if (idx == row_sel && focus_pane == FOCUS_OUTPUT) {
            gui_fill_round((uint32_t)(x + 3), (uint32_t)ty,
                           (uint32_t)(w - 6), (uint32_t)ch, 3,
                           g_theme.accent);
        }
        uint32_t fg = idx == row_sel &&
                              focus_pane == FOCUS_OUTPUT
                          ? 0xFFFFFFu
                          : g_theme.text;
        if (row_collapsible(node)) {
            gui_text_small((uint32_t)tx, (uint32_t)ty,
                           collapsed[node] ? "+" : "-",
                           fg, -1);
        }
        char label[192];
        row_label(node, label, sizeof(label));
        gui_text_small((uint32_t)(tx + 14), (uint32_t)ty,
                       label, fg, -1);
    }
}

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    uint32_t w = gui_text_aa_w(ime.display,
                               g_theme.aa_body_px);
    int rows = (int)ime.cand_count;
    for (int i = 0; i < rows; i++) {
        uint32_t cw = gui_text_aa_w(ime.cand[i],
                                    g_theme.aa_body_px);
        if (cw + 40 > w) {
            w = cw + 40;
        }
    }
    w += 24;
    uint32_t h = (uint32_t)((rows + 1) * ch + 8);
    int px = 16;
    int py = bottom_y - (int)h - 8;
    if (py < 0) {
        py = 0;
    }
    uint32_t panel = g_theme.card;
    uint32_t acc = g_theme.accent;
    gui_fill((uint32_t)px, (uint32_t)py, w, h, panel);
    gui_fill((uint32_t)px, (uint32_t)py, w, 2, acc);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime.display, g_theme.text,
                   (int32_t)panel);
    for (int i = 0; i < rows; i++) {
        int ry = py + 4 + (i + 1) * ch;
        int chosen = (int)ime.cand_index == i;
        if (chosen) {
            gui_fill((uint32_t)(px + 2), (uint32_t)ry,
                     w - 4, (uint32_t)ch, acc);
        }
        char line[96];
        line[0] = '\0';
        append_num(line, sizeof(line), i + 1);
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

static void draw_dialog(int w, int h) {
    int ch = (int)g_theme.cell_h;
    int dw = w * 56 / 100;
    if (dw < 320) {
        dw = w - 32;
    }
    int dh;
    if (dialog == DLG_FILES) {
        int rows = file_count > 0 ? file_count : 1;
        if (rows > 12) {
            rows = 12;
        }
        dh = (rows + 3) * ch + 24;
    } else {
        dh = 5 * ch + 32;
    }
    int dx = (w - dw) / 2;
    int dy = (h - dh) / 2;
    geo_dlg_x = dx;
    geo_dlg_y = dy;
    geo_dlg_w = dw;
    geo_dlg_h = dh;
    gui_fill_round((uint32_t)dx, (uint32_t)dy, (uint32_t)dw,
                   (uint32_t)dh, 6, g_theme.card);
    gui_stroke_round((uint32_t)dx, (uint32_t)dy,
                     (uint32_t)dw, (uint32_t)dh, 6,
                     g_theme.accent);
    if (dialog == DLG_FILES) {
        gui_text_small(
            (uint32_t)(dx + 12), (uint32_t)(dy + 8),
            L("Open a .json / .xml file",
              ".json / .xml ファイルを開く"),
            g_theme.accent, -1);
        geo_dlg_row_y = dy + 8 + ch + 6;
        if (file_count == 0) {
            gui_text_small(
                (uint32_t)(dx + 12),
                (uint32_t)geo_dlg_row_y,
                L("No .json / .xml files found",
                  ".json / .xml ファイルがありません"),
                g_theme.dim, -1);
        }
        int first = 0;
        if (file_sel >= 12) {
            first = file_sel - 11;
        }
        for (int i = 0; i < 12; i++) {
            int idx = first + i;
            if (idx >= file_count) {
                break;
            }
            int ry = geo_dlg_row_y + i * ch;
            if (idx == file_sel) {
                gui_fill_round((uint32_t)(dx + 6),
                               (uint32_t)ry,
                               (uint32_t)(dw - 12),
                               (uint32_t)ch, 3,
                               g_theme.accent);
            }
            char line[96];
            line[0] = '\0';
            append_str(line, sizeof(line), file_names[idx]);
            append_str(line, sizeof(line), "  (");
            append_num(line, sizeof(line),
                       (int)file_sizes[idx]);
            append_str(line, sizeof(line), " bytes)");
            gui_text_small(
                (uint32_t)(dx + 12), (uint32_t)ry, line,
                idx == file_sel ? 0xFFFFFFu : g_theme.text,
                -1);
        }
        gui_text_small(
            (uint32_t)(dx + 12),
            (uint32_t)(dy + dh - ch - 8),
            L("Up/Down: select, Enter: open, Esc: cancel",
              "上下: 選択、Enter: 開く、Esc: 取消"),
            g_theme.dim, -1);
    } else if (dialog == DLG_SAVE) {
        gui_text_small(
            (uint32_t)(dx + 12), (uint32_t)(dy + 8),
            view_mode == VIEW_MINIFY
                ? L("Save minified result as",
                    "圧縮結果を別名で保存")
                : L("Save formatted result as",
                    "整形結果を別名で保存"),
            g_theme.accent, -1);
        int fy = dy + 8 + ch + 6;
        draw_box(dx + 12, fy, dw - 24, ch + 8, 1);
        char shown[80];
        shown[0] = '\0';
        append_str(shown, sizeof(shown), save_name);
        append_str(shown, sizeof(shown), "_");
        gui_text_small((uint32_t)(dx + 18),
                       (uint32_t)(fy + 4), shown,
                       g_theme.text, -1);
        int ty = fy + ch + 16;
        if (save_confirm) {
            char line[160];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       L("Overwrite ", "上書きしますか: "));
            append_str(line, sizeof(line), save_name);
            append_str(line, sizeof(line),
                       L("?  Enter: yes, Esc: no",
                         "  Enter: はい、Esc: いいえ"));
            gui_text_small((uint32_t)(dx + 12),
                           (uint32_t)ty, line, COL_ERROR,
                           -1);
        } else {
            gui_text_small(
                (uint32_t)(dx + 12), (uint32_t)ty,
                L("Enter: save, Esc: cancel",
                  "Enter: 保存、Esc: 取消"),
                g_theme.dim, -1);
        }
    }
}

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    int ch = (int)g_theme.cell_h;
    gui_clear(g_theme.window_bg);

    /* 見出しとボタン列。 */
    gui_text_small(8, 6,
                   L("JSON/XML Viewer",
                     "JSON・XMLビューアー"),
                   g_theme.accent, -1);
    const char *btn_labels[BTN_COUNT] = {
        L("JSON sample", "JSONサンプル"),
        L("XML sample", "XMLサンプル"),
        L("Open", "開く"),
        L("Paste", "貼り付け"),
        L("Copy", "コピー"),
        L("Save", "保存"),
    };
    int btn_w[BTN_COUNT] = {104, 104, 64, 76, 64, 64};
    geo_btn_y = 4;
    geo_btn_h = ch + 4;
    int bx = w - 8;
    for (int i = BTN_COUNT - 1; i >= 0; i--) {
        bx -= btn_w[i];
        draw_button(i, bx, geo_btn_y, btn_w[i], geo_btn_h,
                    btn_labels[i], 0);
        bx -= 6;
    }

    int left_w = w * 48 / 100;
    int right_x = left_w + 12;
    int right_w = w - right_x - 8;
    int label_y = 6 + ch + 4;
    char in_label[128];
    in_label[0] = '\0';
    append_str(in_label, sizeof(in_label),
               L("Input (max 32767 bytes, ",
                 "入力 (最大 32767 バイト、"));
    append_num(in_label, sizeof(in_label), input_len);
    append_str(in_label, sizeof(in_label),
               L(" bytes)", " バイト)"));
    if (cur_name[0] != '\0') {
        append_str(in_label, sizeof(in_label), "  ");
        append_str(in_label, sizeof(in_label), cur_name);
    }
    gui_text_small(8, (uint32_t)label_y, in_label,
                   focus_pane == FOCUS_INPUT
                       ? g_theme.accent
                       : g_theme.dim,
                   -1);

    /* 表示切替タブ (右ペイン上)。 */
    const char *tab_labels[3] = {
        L("Pretty", "整形"),
        L("Tree", "ツリー"),
        L("Minify", "圧縮"),
    };
    int tab_w[3] = {72, 72, 72};
    geo_tab_y = label_y - 2;
    geo_tab_h = ch + 4;
    int tx = right_x;
    for (int i = 0; i < 3; i++) {
        geo_tab_x[i] = tx;
        geo_tab_w[i] = tab_w[i];
        uint32_t face = view_mode == i ? g_theme.accent
                                       : g_theme.card;
        if (view_mode != i && dialog == DLG_NONE &&
            gui_hover(tx, geo_tab_y, tab_w[i], geo_tab_h)) {
            face = g_theme.hover;
        }
        gui_fill_round((uint32_t)tx, (uint32_t)geo_tab_y,
                       (uint32_t)tab_w[i],
                       (uint32_t)geo_tab_h, 4, face);
        gui_stroke_round((uint32_t)tx, (uint32_t)geo_tab_y,
                         (uint32_t)tab_w[i],
                         (uint32_t)geo_tab_h, 4,
                         g_theme.border);
        uint32_t tw = gui_text_aa_w(tab_labels[i],
                                    g_theme.aa_body_px);
        gui_text_small(
            (uint32_t)(tx + (tab_w[i] - (int)tw) / 2),
            (uint32_t)(geo_tab_y + 3), tab_labels[i],
            view_mode == i ? 0xFFFFFFu : g_theme.text,
            (int32_t)face);
        tx += tab_w[i] + 6;
    }

    int pane_y = label_y + ch + 6;
    int status_y = h - 3 * ch - 10;
    int pane_h = status_y - pane_y - 6;
    if (pane_h < 4 * ch) {
        pane_h = 4 * ch;
    }
    int lines_vis = (pane_h - 8) / ch;
    if (lines_vis < 1) {
        lines_vis = 1;
    }
    geo_lines_vis = lines_vis;
    geo_in_x = 8;
    geo_in_y = pane_y;
    geo_in_w = left_w - 8;
    geo_in_h = pane_h;
    geo_out_x = right_x;
    geo_out_y = pane_y;
    geo_out_w = right_w;
    geo_out_h = pane_h;
    draw_input(geo_in_x, geo_in_y, geo_in_w, geo_in_h,
               lines_vis);
    if (view_mode == VIEW_TREE) {
        draw_tree(geo_out_x, geo_out_y, geo_out_w,
                  geo_out_h, lines_vis);
    } else {
        draw_output_text(geo_out_x, geo_out_y, geo_out_w,
                         geo_out_h, lines_vis);
    }

    /* 状態行。 */
    char status[256];
    status[0] = '\0';
    uint32_t status_color = g_theme.dim;
    if (!parse_ok) {
        append_str(status, sizeof(status),
                   L("Error at line ", "エラー: "));
        append_num(status, sizeof(status), doc.err_line);
        append_str(status, sizeof(status),
                   L(", column ", " 行 "));
        append_num(status, sizeof(status), doc.err_col);
        append_str(status, sizeof(status),
                   L(": ", " 列: "));
        append_str(status, sizeof(status),
                   detail_text(doc.err_detail));
        status_color = COL_ERROR;
    } else {
        append_str(status, sizeof(status),
                   doc.format == JX_FMT_XML ? "XML, "
                                            : "JSON, ");
        append_num(status, sizeof(status), doc.node_count);
        append_str(status, sizeof(status),
                   L(" nodes", " ノード"));
        if (output_truncated) {
            append_str(status, sizeof(status),
                       L(" (output cut at 65535 bytes)",
                         " (出力は 65535 バイトで切断)"));
            status_color = COL_ERROR;
        }
    }
    if (status_note[0] != '\0') {
        append_str(status, sizeof(status), "  ");
        append_str(status, sizeof(status), status_note);
    }
    gui_text_small(8, (uint32_t)status_y, status,
                   status_color, -1);

    /* 上限と操作の説明。 */
    gui_text_small(
        8, (uint32_t)(status_y + ch + 2),
        L("Limits: input 32767 bytes, depth 64, nodes "
          "4096. Namespaces kept as prefixed names; "
          "DTD/external entities are not loaded.",
          "上限: 入力 32767 バイト、深さ 64、ノード "
          "4096。名前空間は接頭辞込みの名前のまま、"
          "DTD・外部実体は読み込みません。"),
        g_theme.dim, -1);
    gui_text_small(
        8, (uint32_t)(status_y + 2 * ch + 4),
        L("Tab: pane, Alt+1/2/3: view, Alt+J/X: sample, "
          "Alt+O: open, Alt+S: save, Ctrl+C/V: copy/paste, "
          "F9: IME, Esc: close",
          "Tab: ペイン、Alt+1/2/3: 表示、Alt+J/X: "
          "サンプル、Alt+O: 開く、Alt+S: 保存、"
          "Ctrl+C/V: コピー/貼付、F9: 日本語入力、"
          "Esc: 閉じる"),
        g_theme.dim, -1);

    if (dialog != DLG_NONE) {
        draw_dialog(w, h);
    }
    draw_ime_panel(h);
}

/* ---- キー ---- */

static void toggle_row(int idx) {
    if (idx < 0 || idx >= row_count) {
        return;
    }
    int node = row_node[idx];
    if (!row_collapsible(node)) {
        return;
    }
    collapsed[node] = !collapsed[node];
    rebuild_rows();
    char line[80];
    line[0] = '\0';
    append_str(line, sizeof(line),
               collapsed[node] ? "jsonxml: collapsed rows "
                               : "jsonxml: expanded rows ");
    append_num(line, sizeof(line), row_count);
    gui_log(line);
}

static int output_line_count(void) {
    int n = 1;
    for (int i = 0; i < output_len; i++) {
        if (output_buf[i] == '\n') {
            n++;
        }
    }
    return n;
}

static void on_key_dialog(int c) {
    if (dialog == DLG_FILES) {
        if (c == KEY_UP && file_sel > 0) {
            file_sel--;
        } else if (c == KEY_DOWN &&
                   file_sel + 1 < file_count) {
            file_sel++;
        } else if (c == '\n' || c == '\r') {
            open_selected_file();
        } else if (c == 0x1B) {
            dialog = DLG_NONE;
        }
        return;
    }
    /* DLG_SAVE */
    if (save_confirm) {
        if (c == '\n' || c == '\r') {
            do_save();
        } else if (c == 0x1B) {
            save_confirm = 0;
            dialog = DLG_NONE;
        }
        return;
    }
    if (c == '\n' || c == '\r') {
        if (!ime.active) {
            do_save();
        }
        return;
    }
    if (c == 0x1B) {
        dialog = DLG_NONE;
        return;
    }
    if (ime_try_feed(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        int n = (int)g_strlen(save_name);
        if (n > 0) {
            int prev = u8_prev(save_name, n);
            save_name[prev] = '\0';
        }
        return;
    }
    if (c >= 32 && c <= 126) {
        char s[2] = {(char)c, '\0'};
        append_str(save_name, sizeof(save_name), s);
    }
}

static void on_key(int c) {
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (dialog != DLG_NONE) {
        on_key_dialog(c);
        return;
    }
    if (c == K_ALT_1) {
        set_view(VIEW_PRETTY);
        return;
    }
    if (c == K_ALT_2) {
        set_view(VIEW_TREE);
        return;
    }
    if (c == K_ALT_3) {
        set_view(VIEW_MINIFY);
        return;
    }
    if (c == K_ALT_J) {
        load_json_sample();
        return;
    }
    if (c == K_ALT_X) {
        load_xml_sample();
        return;
    }
    if (c == K_ALT_O) {
        refresh_files();
        dialog = DLG_FILES;
        return;
    }
    if (c == K_ALT_S) {
        open_save_dialog();
        return;
    }
    if (c == K_ALT_C || c == K_CTRL_C) {
        copy_output();
        return;
    }
    if (c == K_CTRL_V) {
        paste_into_input();
        return;
    }
    if (c == '\t' || c == K_SHIFT_TAB) {
        focus_pane = focus_pane == FOCUS_INPUT
                         ? FOCUS_OUTPUT
                         : FOCUS_INPUT;
        return;
    }
    if (focus_pane == FOCUS_OUTPUT) {
        if (view_mode == VIEW_TREE) {
            if (c == KEY_UP && row_sel > 0) {
                row_sel--;
            } else if (c == KEY_DOWN &&
                       row_sel + 1 < row_count) {
                row_sel++;
            } else if (c == KEY_PGDN) {
                row_sel += geo_lines_vis > 0
                               ? geo_lines_vis
                               : 10;
                if (row_sel >= row_count) {
                    row_sel = row_count > 0
                                  ? row_count - 1
                                  : 0;
                }
            } else if (c == KEY_PGUP) {
                row_sel -= geo_lines_vis > 0
                               ? geo_lines_vis
                               : 10;
                if (row_sel < 0) {
                    row_sel = 0;
                }
            } else if (c == KEY_LEFT) {
                int node = row_sel < row_count
                               ? row_node[row_sel]
                               : -1;
                if (node >= 0 && row_collapsible(node) &&
                    !collapsed[node]) {
                    toggle_row(row_sel);
                }
            } else if (c == KEY_RIGHT) {
                int node = row_sel < row_count
                               ? row_node[row_sel]
                               : -1;
                if (node >= 0 && row_collapsible(node) &&
                    collapsed[node]) {
                    toggle_row(row_sel);
                }
            } else if (c == '\n' || c == '\r' || c == ' ') {
                toggle_row(row_sel);
            }
        } else {
            int max_scroll = output_line_count() -
                             (geo_lines_vis > 0
                                  ? geo_lines_vis
                                  : 1);
            if (max_scroll < 0) {
                max_scroll = 0;
            }
            if (c == KEY_DOWN &&
                output_scroll_line < max_scroll) {
                output_scroll_line++;
            } else if (c == KEY_UP &&
                       output_scroll_line > 0) {
                output_scroll_line--;
            } else if (c == KEY_PGDN) {
                output_scroll_line += geo_lines_vis > 0
                                          ? geo_lines_vis
                                          : 10;
                if (output_scroll_line > max_scroll) {
                    output_scroll_line = max_scroll;
                }
            } else if (c == KEY_PGUP) {
                output_scroll_line -= geo_lines_vis > 0
                                          ? geo_lines_vis
                                          : 10;
                if (output_scroll_line < 0) {
                    output_scroll_line = 0;
                }
            } else if (c == KEY_RIGHT) {
                output_hscroll += 40;
            } else if (c == KEY_LEFT) {
                output_hscroll -= 40;
                if (output_hscroll < 0) {
                    output_hscroll = 0;
                }
            } else if (c == K_HOME) {
                output_scroll_line = 0;
                output_hscroll = 0;
            }
        }
        return;
    }
    /* 入力ペイン。 */
    if (c == K_CTRL_W) {
        set_input("");
        evaluate();
        return;
    }
    if (c == KEY_LEFT) {
        cursor_pos = u8_prev(input_buf, cursor_pos);
        return;
    }
    if (c == KEY_RIGHT) {
        if (cursor_pos < input_len) {
            cursor_pos += u8_step(input_buf + cursor_pos,
                                  input_len - cursor_pos);
        }
        return;
    }
    if (c == KEY_UP) {
        move_vertical(-1);
        return;
    }
    if (c == KEY_DOWN) {
        move_vertical(1);
        return;
    }
    if (c == KEY_PGDN || c == KEY_PGUP) {
        int dir = c == KEY_PGDN ? 1 : -1;
        int steps = geo_lines_vis > 0 ? geo_lines_vis : 10;
        for (int i = 0; i < steps; i++) {
            move_vertical(dir);
        }
        return;
    }
    if (c == K_HOME) {
        cursor_pos = line_start_of(cursor_pos);
        return;
    }
    if (c == K_END) {
        cursor_pos = line_end_of(cursor_pos);
        return;
    }
    if (ime_try_feed(c)) {
        return;
    }
    if (c == '\b' || c == 0x7F) {
        backspace();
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
            if (ime.commit[0] != '\0') {
                if (dialog == DLG_SAVE) {
                    append_str(save_name,
                               sizeof(save_name),
                               ime.commit);
                } else if (dialog == DLG_NONE) {
                    insert_str(ime.commit, 1);
                }
            }
        }
        return;
    }
    if (dialog == DLG_FILES) {
        if (x >= geo_dlg_x && x < geo_dlg_x + geo_dlg_w &&
            y >= geo_dlg_row_y) {
            int first = file_sel >= 12 ? file_sel - 11 : 0;
            int idx = first + (y - geo_dlg_row_y) / ch;
            if (idx >= 0 && idx < file_count) {
                if (idx == file_sel) {
                    open_selected_file();
                } else {
                    file_sel = idx;
                }
            }
        }
        return;
    }
    if (dialog != DLG_NONE) {
        return;
    }
    /* ボタン列。 */
    if (y >= geo_btn_y && y < geo_btn_y + geo_btn_h) {
        for (int i = 0; i < BTN_COUNT; i++) {
            if (x >= geo_btn_x[i] &&
                x < geo_btn_x[i] + geo_btn_w[i]) {
                switch (i) {
                case 0: load_json_sample(); break;
                case 1: load_xml_sample(); break;
                case 2:
                    refresh_files();
                    dialog = DLG_FILES;
                    break;
                case 3: paste_into_input(); break;
                case 4: copy_output(); break;
                case 5: open_save_dialog(); break;
                }
                return;
            }
        }
    }
    /* 表示切替タブ。 */
    if (y >= geo_tab_y && y < geo_tab_y + geo_tab_h) {
        for (int i = 0; i < 3; i++) {
            if (x >= geo_tab_x[i] &&
                x < geo_tab_x[i] + geo_tab_w[i]) {
                set_view(i);
                focus_pane = FOCUS_OUTPUT;
                return;
            }
        }
    }
    /* 入力ペイン: カーソル移動。 */
    if (x >= geo_in_x && x < geo_in_x + geo_in_w &&
        y >= geo_in_y && y < geo_in_y + geo_in_h) {
        focus_pane = FOCUS_INPUT;
        int row = (y - geo_in_y - 4) / ch;
        if (row < 0) {
            row = 0;
        }
        int target_line = input_scroll_line + row;
        int pos = 0;
        int line = 0;
        while (line < target_line && pos < input_len) {
            if (input_buf[pos] == '\n') {
                line++;
            }
            pos++;
        }
        int le = pos;
        while (le < input_len && input_buf[le] != '\n') {
            le++;
        }
        int px = (int)g_theme.aa_body_px;
        int target = x - (geo_in_x + GUTTER_W) +
                     input_hscroll;
        int cx = 0;
        int p = pos;
        while (p < le) {
            int step = u8_step(input_buf + p, le - p);
            int w = char_width(input_buf + p, step, px);
            if (cx + w / 2 > target) {
                break;
            }
            cx += w;
            p += step;
        }
        cursor_pos = p;
        return;
    }
    /* 出力ペイン。 */
    if (x >= geo_out_x && x < geo_out_x + geo_out_w &&
        y >= geo_out_y && y < geo_out_y + geo_out_h) {
        focus_pane = FOCUS_OUTPUT;
        if (view_mode == VIEW_TREE) {
            int row = (y - geo_out_y - 4) / ch;
            int idx = row_scroll + row;
            if (idx >= 0 && idx < row_count) {
                int node = row_node[idx];
                int marker_x = geo_out_x + 8 +
                               row_depth[idx] * 18;
                if (x >= marker_x && x < marker_x + 14 &&
                    row_collapsible(node)) {
                    row_sel = idx;
                    toggle_row(idx);
                } else {
                    row_sel = idx;
                }
            }
        }
        return;
    }
}

void app_main(void) {
    gui_log("jsonxml: isolated app started");
    load_json_sample();
    ime_query();
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("jsonxml: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("jsonxml: fault did NOT happen "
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
