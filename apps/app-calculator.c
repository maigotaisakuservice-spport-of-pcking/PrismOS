/* PrismOS — 電卓 (分離版)
 *
 * 110 本プログラムの第 8 弾で、最初から分離ゲスト
 * として作る。時計・トランプと同じ純ロジック型で、
 * 演算は kernel/calc.c (固定小数点、小数部 6 桁、
 * 整数部 12 桁まで) をそのまま使う。浮動小数点は
 * 使わないため、0.1 + 0.2 は正確に 0.3 になる。
 * 三角関数は入れていない (固定小数点 6 桁では
 * 精度を保証できないため)。平方根・二乗・逆数・
 * パーセント・円周率と自然対数の底は入っている。
 *
 * 式をそのまま入力して評価する方式 (括弧と優先
 * 順位あり)。結果は履歴に残り、コピーボタンで
 * クリップボードへ置ける。
 */
#include "guilib.h"
#include "../kernel/calc.h"
#include "../kernel/calc.c"

#define EXPR_CAP 96
#define HIST_N 6
#define HIST_LEN 64

static char expr[EXPR_CAP];
static char status[96];
static char history[HIST_N][HIST_LEN];
static int hist_n;
static int just_evaluated;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }
static int cell_h(void) { return (int)g_theme.cell_h; }

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void append_str(char *dst, size_t cap, const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

/* 式の末尾へ文字列を足す。評価直後に数字を入れたら
 * 新しい式として始める (演算子なら結果から続ける)。 */
static void insert_text(const char *s, int is_digit) {
    if (just_evaluated && is_digit) {
        expr[0] = '\0';
    }
    just_evaluated = 0;
    append_str(expr, sizeof(expr), s);
}

static void push_history(const char *line) {
    if (hist_n == HIST_N) {
        for (int i = 1; i < HIST_N; i++) {
            copy_str(history[i - 1], HIST_LEN, history[i]);
        }
        hist_n = HIST_N - 1;
    }
    copy_str(history[hist_n], HIST_LEN, line);
    hist_n++;
}

static void evaluate(void) {
    if (expr[0] == '\0') {
        return;
    }
    int64_t v = 0;
    int rc = calc_eval(expr, &v);
    if (rc != CALC_OK) {
        if (rc == CALC_ERR_DIV0) {
            set_status("Cannot divide by zero",
                       "0 では割れません");
        } else if (rc == CALC_ERR_OVERFLOW) {
            set_status("Result is too large (12 digits max)",
                       "結果が大きすぎます (整数部 12 桁まで)");
        } else if (rc == CALC_ERR_DOMAIN) {
            set_status("Square root of a negative number",
                       "負の数の平方根は求められません");
        } else {
            set_status("Check the expression", "式を確認してください");
        }
        char log[48];
        copy_str(log, sizeof(log), "calculator: error ");
        char num[12];
        num[0] = '\0';
        char *q = num;
        if (rc < 0) {
            *q++ = '-';
            q = g_append_u32(q, (uint32_t)(-rc));
        } else {
            q = g_append_u32(q, (uint32_t)rc);
        }
        append_str(log, sizeof(log), num);
        gui_log(log);
        return;
    }
    char result[32];
    calc_format(v, result, sizeof(result));
    char line[HIST_LEN];
    copy_str(line, sizeof(line), expr);
    append_str(line, sizeof(line), " = ");
    append_str(line, sizeof(line), result);
    push_history(line);
    copy_str(expr, sizeof(expr), result);
    just_evaluated = 1;
    set_status("Enter = evaluate, Copy = copy result",
               "Enter = 計算、コピー = 結果をコピー");
    char log[64];
    copy_str(log, sizeof(log), "calculator: result ");
    append_str(log, sizeof(log), result);
    gui_log(log);
}

static void backspace(void) {
    size_t n = g_strlen(expr);
    if (n > 0) {
        expr[n - 1] = '\0';
    }
    just_evaluated = 0;
}

static void clear_all(void) {
    expr[0] = '\0';
    just_evaluated = 0;
    set_status("Type an expression or use the buttons",
               "式を入力するかボタンを使ってください");
}

static void toggle_sign(void) {
    if (expr[0] == '\0') {
        insert_text("-", 0);
        return;
    }
    if (expr[0] == '-' && expr[1] == '(') {
        /* -(...) を外す。 */
        size_t n = g_strlen(expr);
        if (n >= 3 && expr[n - 1] == ')') {
            char tmp[EXPR_CAP];
            copy_str(tmp, sizeof(tmp), expr + 2);
            tmp[g_strlen(tmp) - 1] = '\0';
            copy_str(expr, sizeof(expr), tmp);
            just_evaluated = 0;
            return;
        }
    }
    char tmp[EXPR_CAP];
    copy_str(tmp, sizeof(tmp), "-(");
    append_str(tmp, sizeof(tmp), expr);
    append_str(tmp, sizeof(tmp), ")");
    copy_str(expr, sizeof(expr), tmp);
    just_evaluated = 0;
}

static void copy_result(void) {
    if (expr[0] == '\0') {
        return;
    }
    if (gui_textclip_set(expr, g_strlen(expr), 1) == 0) {
        set_status("Copied to the clipboard",
                   "クリップボードにコピーしました");
        gui_log("calculator: copied");
    } else {
        set_status("Copy failed", "コピーできませんでした");
    }
}

/* ボタン定義。insert が NULL のものは特別動作。 */
typedef struct {
    const char *label;
    const char *insert;
    int action; /* 0 挿入 1 全消去 2 後退 3 評価
                   4 符号 5 コピー */
    int is_digit;
} calc_btn;

static const calc_btn BUTTONS[6][5] = {
    {{"C", NULL, 1, 0},
     {"Del", NULL, 2, 0},
     {"(", "(", 0, 0},
     {")", ")", 0, 0},
     {"/", "/", 0, 0}},
    {{"7", "7", 0, 1},
     {"8", "8", 0, 1},
     {"9", "9", 0, 1},
     {"*", "*", 0, 0},
     {"%", "%", 0, 0}},
    {{"4", "4", 0, 1},
     {"5", "5", 0, 1},
     {"6", "6", 0, 1},
     {"-", "-", 0, 0},
     {"sqrt", "sqrt(", 0, 1}},
    {{"1", "1", 0, 1},
     {"2", "2", 0, 1},
     {"3", "3", 0, 1},
     {"+", "+", 0, 0},
     {"^2", "^2", 0, 0}},
    {{"+/-", NULL, 4, 0},
     {"0", "0", 0, 1},
     {".", ".", 0, 1},
     {"=", NULL, 3, 0},
     {"1/x", "inv(", 0, 1}},
    {{"pi", "pi", 0, 1},
     {"e", "e", 0, 1},
     {"Copy", NULL, 5, 0},
     {"Ans", NULL, 6, 0},
     {"Hist", NULL, 7, 0}},
};

static int btn_x0;
static int btn_y0;
static int btn_w;
static int btn_h;
#define BTN_GAP 6

static void press_button(const calc_btn *b) {
    switch (b->action) {
    case 0:
        insert_text(b->insert, b->is_digit);
        break;
    case 1:
        clear_all();
        break;
    case 2:
        backspace();
        break;
    case 3:
        evaluate();
        break;
    case 4:
        toggle_sign();
        break;
    case 5:
        copy_result();
        break;
    case 6: {
        /* 直前の結果 (履歴の最後の右辺) を挿入。 */
        if (hist_n > 0) {
            const char *line = history[hist_n - 1];
            const char *eq = NULL;
            for (const char *s = line; *s != '\0'; s++) {
                if (s[0] == ' ' && s[1] == '=' && s[2] == ' ') {
                    eq = s + 3;
                }
            }
            if (eq != NULL) {
                insert_text(eq, 1);
            }
        }
        break;
    }
    case 7:
        hist_n = 0;
        set_status("History cleared", "履歴を消しました");
        break;
    default:
        break;
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(col_bg());
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    int w = (int)g_theme.surf_w;
    int row = 0;
    gui_text_small(8, (uint32_t)(8 + row * ch),
                   L("Calculator", "電卓"), acc, (int32_t)bg);
    row++;
    /* 履歴 (古い順)。 */
    for (int i = 0; i < HIST_N; i++) {
        const char *s = i < hist_n ? history[i] : "";
        gui_text_small(8, (uint32_t)(8 + row * ch), s, dim,
                       (int32_t)bg);
        row++;
    }
    /* 式の表示 (下地付き、右寄せ)。 */
    int expr_y = 8 + row * ch;
    gui_fill(8, (uint32_t)expr_y, (uint32_t)(w - 16),
             (uint32_t)(ch + 14), col_title());
    {
        const char *s = expr[0] != '\0' ? expr : "0";
        uint32_t tw = gui_text_aa_w(s, 28);
        int tx = w - 16 - (int)tw;
        if (tx < 12) {
            tx = 12;
        }
        gui_text_aa((uint32_t)tx, (uint32_t)(expr_y + 4), s,
                    fg, (int32_t)col_title(), 28);
    }
    row += 2;
    gui_text_small(8, (uint32_t)(8 + row * ch), status, dim,
                   (int32_t)bg);
    row++;
    /* ボタン格子。 */
    btn_x0 = 8;
    btn_y0 = 8 + row * ch + 4;
    btn_w = (w - 16 - BTN_GAP * 4) / 5;
    btn_h = ch + 12;
    for (int r = 0; r < 6; r++) {
        for (int c = 0; c < 5; c++) {
            const calc_btn *b = &BUTTONS[r][c];
            int x = btn_x0 + c * (btn_w + BTN_GAP);
            int y = btn_y0 + r * (btn_h + BTN_GAP);
            const char *label = b->label;
            if (b->action == 5) {
                label = L("Copy", "コピー");
            } else if (b->action == 7) {
                label = L("Hist", "履歴消去");
            }
            uint32_t face = b->action == 3 ? acc : col_title();
            uint32_t bfg = b->action == 3 ? 0xFFFFFF : fg;
            if (b->action != 3 &&
                gui_hover(x, y, btn_w, btn_h)) {
                face = col_hover();
            }
            gui_fill_round((uint32_t)x, (uint32_t)y,
                           (uint32_t)btn_w, (uint32_t)btn_h, 6,
                           face);
            uint32_t tw = gui_text_aa_w(label,
                                        g_theme.aa_body_px);
            gui_text_small(
                (uint32_t)(x + (btn_w - (int)tw) / 2),
                (uint32_t)(y + (btn_h - ch) / 2 + 2), label,
                bfg, (int32_t)face);
        }
    }
    int hint_y = btn_y0 + 6 * (btn_h + BTN_GAP) + 4;
    gui_text_small(
        8, (uint32_t)hint_y,
        L("Fixed-point decimal, 6 fraction digits. "
          "Esc = exit",
          "固定小数点 (小数部 6 桁)。Esc = 閉じる"),
        dim, (int32_t)bg);
}

static void on_key(uint32_t c) {
    if (c == '\n' || c == '\r' || c == '=') {
        evaluate();
        return;
    }
    if (c == '\b' || c == 0x7F) {
        backspace();
        return;
    }
    if (c >= '0' && c <= '9') {
        char s[2] = {(char)c, '\0'};
        insert_text(s, 1);
        return;
    }
    if (c == '.' || c == '(' || c == ')') {
        char s[2] = {(char)c, '\0'};
        insert_text(s, 1);
        return;
    }
    if (c == '+' || c == '-' || c == '*' || c == '/' ||
        c == '%' || c == '^') {
        char s[2] = {(char)c, '\0'};
        insert_text(s, 0);
        return;
    }
    /* 関数名・定数の直接入力 (sqrt / inv / sq / pi / e)。 */
    if ((c >= 'a' && c <= 'z')) {
        char s[2] = {(char)c, '\0'};
        insert_text(s, 1);
        return;
    }
}

static void on_click(int x, int y) {
    if (x < btn_x0 || y < btn_y0) {
        return;
    }
    int c = (x - btn_x0) / (btn_w + BTN_GAP);
    int r = (y - btn_y0) / (btn_h + BTN_GAP);
    if (c < 0 || c >= 5 || r < 0 || r >= 6) {
        return;
    }
    /* 隙間を押した場合は無視する。 */
    int lx = (x - btn_x0) % (btn_w + BTN_GAP);
    int ly = (y - btn_y0) % (btn_h + BTN_GAP);
    if (lx >= btn_w || ly >= btn_h) {
        return;
    }
    press_button(&BUTTONS[r][c]);
}

void app_main(void) {
    gui_log("calculator: isolated app started");
    clear_all();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("calculator: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("calculator: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key(ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
