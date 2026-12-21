/* PrismOS — ボードゲーム (分離ゲスト)
 *
 * 110 本プログラム第 56 弾 (110/110)。将棋・囲碁・
 * チェスの 3 ゲーム。合法手判定・勝敗判定は
 * kernel/boardcore の本物のルール実装で、対人 2 人と
 * 簡易 AI 対戦 (チェス/将棋は深さ 2 探索、囲碁は
 * 1 手読み評価。強くないことを画面に明記)。
 *
 * 操作: Tab=ゲーム切替、m=AI/2人、n=新規、u=待った、
 * 矢印=カーソル、Enter=選択/着手、座標入力も可
 * (チェス e2e4、将棋 7g7f / P*5e、囲碁 d4)。
 * 将棋: h=持ち駒選択、p=成り切替。囲碁: s=パス。
 */
#include "guilib.h"
#include "../kernel/boardcore.h"
#include "../kernel/boardcore.c"

static chess_state chess;
static shogi_state shogi;
static go_state go;
static int game; /* 0 チェス 1 将棋 2 囲碁 */
static int mode_ai;
static int cursor_x, cursor_y;
static int selected;   /* 選択中のマス、-1 なし */
static int hand_sel;   /* 将棋の持ち駒 (1..7)、0 なし */
static int promote_pref;
static char input[16];
static int last_from, last_to;

typedef struct {
    chess_state chess;
    shogi_state shogi;
    go_state go;
} snapshot;
static snapshot undo_stack[64];
static int undo_count;

static void cat_str(char *b, size_t cap, const char *s) {
    size_t p = g_strlen(b);
    while (*s != '\0' && p + 1 < cap) b[p++] = *s++;
    b[p] = '\0';
}
static void cat_num(char *b, size_t cap, int v) {
    size_t p = g_strlen(b);
    if (v < 0 && p + 13 < cap) {
        b[p++] = '-';
        b[p] = '\0';
        v = -v;
    }
    if (p + 12 < cap) {
        char *e = g_append_u32(b + p, (uint32_t)v);
        *e = '\0';
    }
}

static const char *game_name(void) {
    if (game == 1) return L("Shogi", "将棋");
    if (game == 2) return L("Go (9x9)", "囲碁 (9路盤)");
    return L("Chess", "チェス");
}
static int result_now(void) {
    if (game == 0) return chess_result(&chess);
    if (game == 1) return shogi_result(&shogi);
    return go_finished(&go) ? (go_score2(&go) > 0 ? 1 : -1)
                            : 0;
}
static int turn_now(void) {
    if (game == 0) return chess.turn;
    if (game == 1) return shogi.turn;
    return go.turn;
}
static int moves_now(void) {
    if (game == 0) return chess.moves;
    if (game == 1) return shogi.moves;
    return go.moves;
}

static void log_state(const char *what) {
    char b[320];
    b[0] = '\0';
    cat_str(b, sizeof(b), "boardgames: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " game ");
    cat_num(b, sizeof(b), game);
    cat_str(b, sizeof(b), " ai ");
    cat_num(b, sizeof(b), mode_ai);
    cat_str(b, sizeof(b), " turn ");
    cat_num(b, sizeof(b), turn_now());
    cat_str(b, sizeof(b), " moves ");
    cat_num(b, sizeof(b), moves_now());
    cat_str(b, sizeof(b), " result ");
    cat_num(b, sizeof(b), result_now());
    cat_str(b, sizeof(b), " last ");
    cat_num(b, sizeof(b), last_from);
    cat_str(b, sizeof(b), "->");
    cat_num(b, sizeof(b), last_to);
    if (game == 2) {
        cat_str(b, sizeof(b), " captures ");
        cat_num(b, sizeof(b), go.captures[0]);
        cat_str(b, sizeof(b), "/");
        cat_num(b, sizeof(b), go.captures[1]);
        cat_str(b, sizeof(b), " score2 ");
        cat_num(b, sizeof(b), go_score2(&go));
    }
    if (game == 1) {
        cat_str(b, sizeof(b), " hand ");
        for (int i = 0; i < SHOGI_HAND; i++) {
            cat_num(b, sizeof(b), shogi.hand[0][i]);
        }
        cat_str(b, sizeof(b), "/");
        for (int i = 0; i < SHOGI_HAND; i++) {
            cat_num(b, sizeof(b), shogi.hand[1][i]);
        }
    }
    gui_log(b);
}

static void push_undo(void) {
    if (undo_count >= 64) {
        for (int i = 1; i < 64; i++) {
            undo_stack[i - 1] = undo_stack[i];
        }
        undo_count = 63;
    }
    undo_stack[undo_count].chess = chess;
    undo_stack[undo_count].shogi = shogi;
    undo_stack[undo_count].go = go;
    undo_count++;
}
static void do_undo(void) {
    if (undo_count <= 0) return;
    /* AI 対戦では自分の手番まで戻す。 */
    int steps = mode_ai && undo_count >= 2 ? 2 : 1;
    undo_count -= steps;
    chess = undo_stack[undo_count].chess;
    shogi = undo_stack[undo_count].shogi;
    go = undo_stack[undo_count].go;
    selected = -1;
    hand_sel = 0;
    log_state("undo");
}

static void new_game(void) {
    chess_init(&chess);
    shogi_init(&shogi);
    go_init(&go);
    selected = -1;
    hand_sel = 0;
    last_from = -1;
    last_to = -1;
    undo_count = 0;
    input[0] = '\0';
    cursor_x = game == 0 ? 4 : 4;
    cursor_y = game == 0 ? 1 : 4;
    log_state("new");
}

static void ai_move(void) {
    if (!mode_ai || result_now() != 0) return;
    if (turn_now() > 0) return; /* 人間は先手側 */
    push_undo();
    if (game == 0) {
        chess_move m = chess_ai_move(&chess, 2);
        if (m.from >= 0) {
            last_from = m.from;
            last_to = m.to;
            chess_apply(&chess, m);
        }
    } else if (game == 1) {
        shogi_move m = shogi_ai_move(&shogi, 2);
        if (m.from >= -1 && m.to >= 0) {
            last_from = m.from;
            last_to = m.to;
            shogi_apply(&shogi, m);
        }
    } else {
        int pos = go_ai_move(&go);
        last_from = -1;
        last_to = pos;
        if (pos >= 0) {
            (void)go_play(&go, pos);
        } else {
            go_pass(&go);
        }
    }
    log_state("ai-moved");
}

/* ---- 着手 ---- */
static int human_turn(void) {
    return !mode_ai || turn_now() > 0;
}

static void after_human(void) {
    selected = -1;
    hand_sel = 0;
    log_state("moved");
    ai_move();
}

static int try_chess_move(int from, int to, int promo) {
    chess_move m;
    m.from = from;
    m.to = to;
    m.promo = promo;
    if (!chess_is_legal(&chess, m)) {
        /* 昇格指定なしで合法ならクイーン昇格を試す。 */
        if (promo == 0) {
            m.promo = 5;
            if (!chess_is_legal(&chess, m)) return 0;
        } else {
            return 0;
        }
    }
    push_undo();
    last_from = from;
    last_to = to;
    chess_apply(&chess, m);
    after_human();
    return 1;
}

static int try_shogi_move(shogi_move m) {
    if (!shogi_is_legal(&shogi, m)) {
        /* 成り/不成の反対を試す。 */
        m.promote = m.promote ? 0 : 1;
        if (!shogi_is_legal(&shogi, m)) return 0;
    }
    push_undo();
    last_from = m.from;
    last_to = m.to;
    shogi_apply(&shogi, m);
    after_human();
    return 1;
}

static int try_go_move(int pos) {
    push_undo();
    int cap = go_play(&go, pos);
    if (cap < 0) {
        undo_count--;
        return 0;
    }
    last_from = -1;
    last_to = pos;
    after_human();
    return 1;
}

static int cursor_pos(void) {
    if (game == 0) return cursor_y * 8 + cursor_x;
    if (game == 1) return cursor_y * 9 + cursor_x;
    return cursor_y * 9 + cursor_x;
}

static void cursor_action(void) {
    if (result_now() != 0 || !human_turn()) return;
    int pos = cursor_pos();
    if (game == 0) {
        if (selected < 0) {
            if (chess.sq[pos] * chess.turn > 0) {
                selected = pos;
                log_state("selected");
            }
        } else if (pos == selected) {
            selected = -1;
        } else if (!try_chess_move(selected, pos, 0)) {
            if (chess.sq[pos] * chess.turn > 0) {
                selected = pos;
            } else {
                gui_log("boardgames: illegal move");
            }
        }
    } else if (game == 1) {
        if (hand_sel > 0) {
            shogi_move m;
            m.from = -1;
            m.to = pos;
            m.piece = hand_sel;
            m.promote = 0;
            if (!try_shogi_move(m)) {
                gui_log("boardgames: illegal drop");
            }
            return;
        }
        if (selected < 0) {
            if (shogi.sq[pos] * shogi.turn > 0) {
                selected = pos;
                log_state("selected");
            }
        } else if (pos == selected) {
            selected = -1;
        } else {
            shogi_move m;
            m.from = selected;
            m.to = pos;
            int p = shogi.sq[selected];
            m.piece = p < 0 ? -p : p;
            m.promote = promote_pref;
            if (!try_shogi_move(m)) {
                if (shogi.sq[pos] * shogi.turn > 0) {
                    selected = pos;
                } else {
                    gui_log("boardgames: illegal move");
                }
            }
        }
    } else {
        if (!try_go_move(pos)) {
            gui_log("boardgames: illegal move");
        }
    }
}

/* ---- 座標入力 ---- */
static int parse_input(void) {
    const char *s = input;
    size_t n = g_strlen(s);
    if (game == 0 && n >= 4) {
        int f0 = s[0] - 'a', r0 = s[1] - '1';
        int f1 = s[2] - 'a', r1 = s[3] - '1';
        if (f0 < 0 || f0 > 7 || f1 < 0 || f1 > 7 ||
            r0 < 0 || r0 > 7 || r1 < 0 || r1 > 7) {
            return 0;
        }
        int promo = 0;
        if (n >= 5) {
            if (s[4] == 'q') promo = 5;
            else if (s[4] == 'r') promo = 4;
            else if (s[4] == 'b') promo = 3;
            else if (s[4] == 'n') promo = 2;
        }
        return try_chess_move(r0 * 8 + f0, r1 * 8 + f1, promo);
    }
    if (game == 1 && n >= 4) {
        /* 打ち: P*5e など */
        if (s[1] == '*') {
            static const char letters[] = "PLNSGBR";
            int piece = 0;
            for (int i = 0; i < 7; i++) {
                if (s[0] == letters[i] ||
                    s[0] == letters[i] + 32) {
                    piece = i + 1;
                }
            }
            int file = s[2] - '0';
            int rank = s[3] - 'a' + 1;
            if (piece == 0 || file < 1 || file > 9 ||
                rank < 1 || rank > 9) {
                return 0;
            }
            shogi_move m;
            m.from = -1;
            m.to = (rank - 1) * 9 + (9 - file);
            m.piece = piece;
            m.promote = 0;
            return try_shogi_move(m);
        }
        int f0 = s[0] - '0', r0 = s[1] - 'a' + 1;
        int f1 = s[2] - '0', r1 = s[3] - 'a' + 1;
        if (f0 < 1 || f0 > 9 || f1 < 1 || f1 > 9 ||
            r0 < 1 || r0 > 9 || r1 < 1 || r1 > 9) {
            return 0;
        }
        int from = (r0 - 1) * 9 + (9 - f0);
        int p = shogi.sq[from];
        shogi_move m;
        m.from = from;
        m.to = (r1 - 1) * 9 + (9 - f1);
        m.piece = p < 0 ? -p : p;
        m.promote = (n >= 5 && s[4] == '+') ? 1
                                            : promote_pref;
        return try_shogi_move(m);
    }
    if (game == 2 && n >= 2) {
        int col = s[0] - 'a';
        int row_num = s[1] - '0';
        if (col < 0 || col > 8 || row_num < 1 ||
            row_num > 9) {
            return 0;
        }
        int row = 9 - row_num;
        return try_go_move(row * 9 + col);
    }
    return 0;
}

/* ---- 描画 ---- */
static void draw_chess(int bx, int by, int cell) {
    const gui_theme *th = &g_theme;
    static const char *names = " PNBRQK";
    for (int r = 7; r >= 0; r--) {
        for (int f = 0; f < 8; f++) {
            int x = bx + f * cell;
            int y = by + (7 - r) * cell;
            int light = (f + r) % 2 == 1;
            uint32_t col = light ? 0xE8D0A8 : 0xA87B4F;
            int pos = r * 8 + f;
            if (pos == selected) col = th->accent;
            if (pos == last_to) col = 0x7FB069;
            gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)cell,
                     (uint32_t)cell, col);
            int p = chess.sq[pos];
            if (p != 0) {
                char label[2] = {
                    names[p < 0 ? -p : p], '\0'};
                gui_text_aa((uint32_t)(x + cell / 2 - 9),
                            (uint32_t)(y + 6), label,
                            p > 0 ? 0xFFFFFF : 0x1A1A1A, -1,
                            26);
            }
            if (f == cursor_x && r == cursor_y) {
                gui_stroke_round((uint32_t)x, (uint32_t)y,
                                 (uint32_t)cell,
                                 (uint32_t)cell, 2,
                                 th->accent);
            }
        }
    }
}

static const char *shogi_label(int piece) {
    static const char *labels[] = {
        "", "歩", "香", "桂", "銀", "金", "角", "飛", "王",
        "と", "成香", "成桂", "成銀", "", "馬", "龍"};
    if (piece < 0 || piece > 15) return "";
    return labels[piece];
}

static void draw_shogi(int bx, int by, int cell) {
    const gui_theme *th = &g_theme;
    for (int r = 0; r < 9; r++) {
        for (int c = 0; c < 9; c++) {
            int x = bx + c * cell;
            int y = by + r * cell;
            int pos = r * 9 + c;
            uint32_t col = 0xE8C88A;
            if (pos == selected) col = th->accent;
            if (pos == last_to) col = 0xB7D98A;
            gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)cell,
                     (uint32_t)cell, col);
            gui_stroke_round((uint32_t)x, (uint32_t)y,
                             (uint32_t)cell, (uint32_t)cell, 0,
                             0x8A6D3B);
            int p = shogi.sq[pos];
            if (p != 0) {
                gui_text_small(
                    (uint32_t)(x + 4), (uint32_t)(y + 10),
                    shogi_label(p < 0 ? -p : p),
                    p > 0 ? 0x1A1A1A : 0x8A2A2A,
                    (int32_t)col);
            }
            if (c == cursor_x && r == cursor_y) {
                gui_stroke_round((uint32_t)x, (uint32_t)y,
                                 (uint32_t)cell,
                                 (uint32_t)cell, 2,
                                 th->accent);
            }
        }
    }
    /* 持ち駒 */
    int y = by + 9 * cell + 10;
    char line[256];
    line[0] = '\0';
    cat_str(line, sizeof(line), L("Sente hand: ", "先手持駒: "));
    for (int i = 0; i < SHOGI_HAND; i++) {
        if (shogi.hand[0][i] > 0) {
            cat_str(line, sizeof(line), shogi_label(i + 1));
            cat_num(line, sizeof(line), shogi.hand[0][i]);
            cat_str(line, sizeof(line), " ");
        }
    }
    cat_str(line, sizeof(line), L("  Gote hand: ", "  後手持駒: "));
    for (int i = 0; i < SHOGI_HAND; i++) {
        if (shogi.hand[1][i] > 0) {
            cat_str(line, sizeof(line), shogi_label(i + 1));
            cat_num(line, sizeof(line), shogi.hand[1][i]);
            cat_str(line, sizeof(line), " ");
        }
    }
    if (hand_sel > 0) {
        cat_str(line, sizeof(line), L("  drop: ", "  打つ: "));
        cat_str(line, sizeof(line), shogi_label(hand_sel));
    }
    gui_text_small((uint32_t)bx, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
}

static void draw_go(int bx, int by, int cell) {
    const gui_theme *th = &g_theme;
    gui_fill((uint32_t)(bx - 10), (uint32_t)(by - 10),
             (uint32_t)(8 * cell + 20),
             (uint32_t)(8 * cell + 20), 0xDCB35C);
    for (int i = 0; i < 9; i++) {
        gui_line(bx, by + i * cell, bx + 8 * cell,
                 by + i * cell, 0x5A4632);
        gui_line(bx + i * cell, by, bx + i * cell,
                 by + 8 * cell, 0x5A4632);
    }
    for (int r = 0; r < 9; r++) {
        for (int c = 0; c < 9; c++) {
            int pos = r * 9 + c;
            int x = bx + c * cell;
            int y = by + r * cell;
            int p = go.sq[pos];
            if (p != 0) {
                gui_fill_round(
                    (uint32_t)(x - cell / 2 + 2),
                    (uint32_t)(y - cell / 2 + 2),
                    (uint32_t)(cell - 4),
                    (uint32_t)(cell - 4),
                    (uint32_t)(cell / 2),
                    p > 0 ? 0x1A1A1A : 0xF5F5F5);
            }
            if (pos == last_to) {
                gui_stroke_round(
                    (uint32_t)(x - 6), (uint32_t)(y - 6), 12,
                    12, 6, th->accent);
            }
            if (c == cursor_x && r == cursor_y) {
                gui_stroke_round(
                    (uint32_t)(x - cell / 2),
                    (uint32_t)(y - cell / 2),
                    (uint32_t)cell, (uint32_t)cell, 2,
                    th->accent);
            }
        }
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    char title[160];
    title[0] = '\0';
    cat_str(title, sizeof(title),
            L("Board Games - ", "ボードゲーム - "));
    cat_str(title, sizeof(title), game_name());
    cat_str(title, sizeof(title),
            mode_ai ? L(" (vs AI)", " (AI対戦)")
                    : L(" (2 players)", " (2人対戦)"));
    gui_text_small(12, 8, title, th->accent,
                   (int32_t)th->window_bg);
    gui_text_small(
        12, 36,
        L("Simple AI (depth 2 search / 1-ply Go). "
          "Not strong.",
          "簡易AI (深さ2探索 / 囲碁は1手読み)。"
          "強くはありません。"),
        th->dim, (int32_t)th->window_bg);
    int bx = 60;
    int by = 80;
    if (game == 0) {
        draw_chess(bx, by, 52);
    } else if (game == 1) {
        draw_shogi(bx, by, 46);
    } else {
        draw_go(bx + 30, by + 30, 48);
    }
    /* 状態欄 */
    int x = 560;
    int y = 90;
    char line[256];
    int res = result_now();
    line[0] = '\0';
    if (res != 0) {
        if (res == 2) {
            cat_str(line, sizeof(line), L("Draw", "引き分け"));
        } else if (game == 2) {
            cat_str(line, sizeof(line),
                    res > 0 ? L("Black wins", "黒の勝ち")
                            : L("White wins", "白の勝ち"));
            cat_str(line, sizeof(line), " (");
            int sc = go_score2(&go);
            cat_num(line, sizeof(line),
                    (sc < 0 ? -sc : sc) / 2);
            cat_str(line, sizeof(line), ".");
            cat_num(line, sizeof(line),
                    (sc < 0 ? -sc : sc) % 2 * 5);
            cat_str(line, sizeof(line), ")");
        } else {
            cat_str(line, sizeof(line),
                    res > 0
                        ? (game == 0 ? L("White wins", "白の勝ち")
                                     : L("Sente wins",
                                         "先手の勝ち"))
                        : (game == 0 ? L("Black wins", "黒の勝ち")
                                     : L("Gote wins",
                                         "後手の勝ち")));
        }
    } else {
        cat_str(line, sizeof(line), L("Turn: ", "手番: "));
        if (game == 0) {
            cat_str(line, sizeof(line),
                    chess.turn > 0 ? L("White", "白")
                                   : L("Black", "黒"));
            if (chess_in_check(&chess, chess.turn)) {
                cat_str(line, sizeof(line),
                        L(" (check)", " (チェック)"));
            }
        } else if (game == 1) {
            cat_str(line, sizeof(line),
                    shogi.turn > 0 ? L("Sente", "先手")
                                   : L("Gote", "後手"));
            if (shogi_in_check(&shogi, shogi.turn)) {
                cat_str(line, sizeof(line),
                        L(" (check)", " (王手)"));
            }
        } else {
            cat_str(line, sizeof(line),
                    go.turn > 0 ? L("Black", "黒")
                                : L("White", "白"));
        }
    }
    gui_text_aa((uint32_t)x, (uint32_t)y, line, th->text, -1,
                26);
    y += 44;
    line[0] = '\0';
    cat_str(line, sizeof(line), L("Moves: ", "手数: "));
    cat_num(line, sizeof(line), moves_now());
    if (game == 2) {
        cat_str(line, sizeof(line),
                L("  Captures B/W: ", "  取った石 黒/白: "));
        cat_num(line, sizeof(line), go.captures[0]);
        cat_str(line, sizeof(line), "/");
        cat_num(line, sizeof(line), go.captures[1]);
    }
    gui_text_small((uint32_t)x, (uint32_t)y, line, th->text,
                   (int32_t)th->window_bg);
    y += cell_h + 16;
    if (input[0] != '\0') {
        line[0] = '\0';
        cat_str(line, sizeof(line), L("Move: ", "入力: "));
        cat_str(line, sizeof(line), input);
        cat_str(line, sizeof(line), "_");
        gui_text_small((uint32_t)x, (uint32_t)y, line,
                       th->accent, (int32_t)th->window_bg);
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Tab game, m AI/2P, n new, u undo, arrows+Enter, "
          "or type move (e2e4 / 7g7f / P*5e / d4), "
          "h hand, p promote, s pass",
          "Tab=切替、m=AI/2人、n=新規、u=待った、"
          "矢印+Enter、座標入力 (e2e4 / 7g7f / P*5e / d4)、"
          "h=持駒、p=成り、s=パス"),
        th->dim, (int32_t)th->window_bg);
}

static void cycle_hand(void) {
    if (game != 1) return;
    int hi = shogi.turn > 0 ? 0 : 1;
    for (int k = 1; k <= SHOGI_HAND; k++) {
        int piece = (hand_sel + k) % (SHOGI_HAND + 1);
        if (piece == 0) {
            hand_sel = 0;
            log_state("hand-none");
            return;
        }
        if (shogi.hand[hi][piece - 1] > 0) {
            hand_sel = piece;
            selected = -1;
            log_state("hand");
            return;
        }
    }
    hand_sel = 0;
}

static void on_key(int c) {
    int max_xy = game == 0 ? 7 : 8;
    if (c == '\t' && input[0] == '\0') {
        game = (game + 1) % 3;
        new_game();
        return;
    }
    if (c == KEY_UP) {
        if (game == 0) {
            if (cursor_y < max_xy) cursor_y++;
        } else if (cursor_y > 0) {
            cursor_y--;
        }
        return;
    }
    if (c == KEY_DOWN) {
        if (game == 0) {
            if (cursor_y > 0) cursor_y--;
        } else if (cursor_y < max_xy) {
            cursor_y++;
        }
        return;
    }
    if (c == KEY_LEFT) {
        if (cursor_x > 0) cursor_x--;
        return;
    }
    if (c == KEY_RIGHT) {
        if (cursor_x < max_xy) cursor_x++;
        return;
    }
    if (c == '\r' || c == '\n') {
        if (input[0] != '\0') {
            if (!human_turn() || result_now() != 0 ||
                !parse_input()) {
                gui_log("boardgames: illegal move");
            }
            input[0] = '\0';
        } else {
            cursor_action();
        }
        return;
    }
    if (c == 0x7F || c == 0x08) {
        size_t n = g_strlen(input);
        if (n > 0) input[n - 1] = '\0';
        return;
    }
    if (input[0] == '\0') {
        if (c == 'm' || c == 'M') {
            mode_ai = !mode_ai;
            log_state("mode");
            ai_move();
            return;
        }
        if (c == 'n' || c == 'N') {
            new_game();
            return;
        }
        if (c == 'u' || c == 'U') {
            do_undo();
            return;
        }
        if ((c == 'h' || c == 'H') && game == 1) {
            cycle_hand();
            return;
        }
        if ((c == 'p' || c == 'P') && game == 1) {
            promote_pref = !promote_pref;
            log_state("promote-pref");
            return;
        }
        if ((c == 's' || c == 'S') && game == 2) {
            if (human_turn() && result_now() == 0) {
                push_undo();
                last_from = -1;
                last_to = -1;
                go_pass(&go);
                after_human();
            }
            return;
        }
    }
    /* 座標入力として蓄積。 */
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '*' || c == '+') {
        size_t n = g_strlen(input);
        if (n + 1 < sizeof(input)) {
            input[n] = (char)c;
            input[n + 1] = '\0';
        }
    }
}

void app_main(void) {
    gui_log("boardgames: isolated app started");
    game = 0;
    mode_ai = 1;
    promote_pref = 1;
    new_game();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("boardgames: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
