/* ボードゲーム (将棋・囲碁・チェス) の単体テスト。 */
#include <stdio.h>
#include <string.h>
#include "boardcore.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static int sq(const char *s) {
    return (s[1] - '1') * 8 + (s[0] - 'a');
}
static void cmove(chess_state *s, const char *from,
                  const char *to, int promo) {
    chess_move m;
    m.from = sq(from);
    m.to = sq(to);
    m.promo = promo;
    CHECK(chess_is_legal(s, m));
    chess_apply(s, m);
}

static void test_chess(void) {
    chess_state s;
    chess_init(&s);
    chess_move moves[256];
    CHECK(chess_legal_moves(&s, moves, 256) == 20);
    CHECK(chess_result(&s) == 0);
    /* フールズメイト: f3 e5 g4 Qh4# */
    cmove(&s, "f2", "f3", 0);
    cmove(&s, "e7", "e5", 0);
    cmove(&s, "g2", "g4", 0);
    cmove(&s, "d8", "h4", 0);
    CHECK(chess_in_check(&s, 1));
    CHECK(chess_result(&s) == -1);
    /* キャスリングとアンパッサンと昇格。 */
    chess_init(&s);
    cmove(&s, "e2", "e4", 0);
    cmove(&s, "a7", "a6", 0);
    cmove(&s, "g1", "f3", 0);
    cmove(&s, "a6", "a5", 0);
    cmove(&s, "f1", "c4", 0);
    cmove(&s, "a5", "a4", 0);
    cmove(&s, "e1", "g1", 0); /* O-O */
    CHECK(s.sq[sq("g1")] == 6 && s.sq[sq("f1")] == 4);
    chess_init(&s);
    cmove(&s, "e2", "e4", 0);
    cmove(&s, "a7", "a6", 0);
    cmove(&s, "e4", "e5", 0);
    cmove(&s, "d7", "d5", 0);
    cmove(&s, "e5", "d6", 0); /* アンパッサン */
    CHECK(s.sq[sq("d6")] == 1 && s.sq[sq("d5")] == 0);
    /* 昇格: 空盤に近い局面を手作り。 */
    chess_init(&s);
    for (int i = 0; i < 64; i++) s.sq[i] = 0;
    s.sq[sq("e1")] = 6;
    s.sq[sq("e8")] = -6;
    s.sq[sq("a7")] = 1;
    s.castling = 0;
    s.ep = -1;
    s.turn = 1;
    cmove(&s, "a7", "a8", 5);
    CHECK(s.sq[sq("a8")] == 5);
    /* ステイルメイト。 */
    chess_init(&s);
    for (int i = 0; i < 64; i++) s.sq[i] = 0;
    s.sq[sq("a1")] = -6;
    s.sq[sq("b3")] = 6;
    s.sq[sq("c2")] = 5;
    s.castling = 0;
    s.ep = -1;
    s.turn = -1;
    CHECK(chess_result(&s) == 2);
    /* AI は合法手を返し、詰みを逃さない (深さ 2)。 */
    chess_init(&s);
    cmove(&s, "f2", "f3", 0);
    cmove(&s, "e7", "e5", 0);
    cmove(&s, "g2", "g4", 0);
    chess_move ai = chess_ai_move(&s, 2);
    CHECK(ai.from >= 0 && chess_is_legal(&s, ai));
    chess_apply(&s, ai);
    CHECK(chess_result(&s) == -1);
}

static int ssq(int file, int rank) {
    /* file 9..1, rank 1..9 (a=1) */
    return (rank - 1) * 9 + (9 - file);
}
static void smove(shogi_state *s, int ff, int fr, int tf,
                  int tr, int promote) {
    shogi_move m;
    m.from = ssq(ff, fr);
    m.to = ssq(tf, tr);
    m.piece = s->sq[m.from] < 0 ? -s->sq[m.from]
                                : s->sq[m.from];
    m.promote = promote;
    CHECK(shogi_is_legal(s, m));
    shogi_apply(s, m);
}

static void test_shogi(void) {
    shogi_state s;
    shogi_init(&s);
    static shogi_move moves[768];
    CHECK(shogi_legal_moves(&s, moves, 768) == 30);
    CHECK(shogi_result(&s) == 0);
    /* 7六歩 3四歩 2六歩 8四歩 2五歩 8五歩 2四歩 同歩 同飛 */
    smove(&s, 7, 7, 7, 6, 0);
    smove(&s, 3, 3, 3, 4, 0);
    smove(&s, 2, 7, 2, 6, 0);
    smove(&s, 8, 3, 8, 4, 0);
    smove(&s, 2, 6, 2, 5, 0);
    smove(&s, 8, 4, 8, 5, 0);
    smove(&s, 2, 5, 2, 4, 0);
    smove(&s, 2, 3, 2, 4, 0);
    CHECK(s.hand[1][0] == 1); /* 後手が歩を取った */
    smove(&s, 2, 8, 2, 4, 0);
    CHECK(s.hand[0][0] == 1); /* 先手が歩を取った */
    /* 二歩は打てない。 */
    shogi_move drop;
    drop.from = -1;
    drop.to = ssq(7, 5);
    drop.piece = 1;
    drop.promote = 0;
    s.turn = 1;
    CHECK(!shogi_is_legal(&s, drop));
    drop.to = ssq(2, 6);
    CHECK(shogi_is_legal(&s, drop));
    /* 成りと詰み: 手作り局面。後手玉 1一、先手金 1三、
     * 先手飛 2一。金打 1二で詰み... ではなく金移動。 */
    shogi_init(&s);
    for (int i = 0; i < 81; i++) s.sq[i] = 0;
    for (int i = 0; i < SHOGI_HAND; i++) {
        s.hand[0][i] = 0;
        s.hand[1][i] = 0;
    }
    s.sq[ssq(1, 1)] = -8; /* 後手玉 */
    s.sq[ssq(2, 1)] = 7;  /* 先手飛 (1一を利かす) */
    s.sq[ssq(9, 9)] = 8;  /* 先手玉 */
    s.sq[ssq(2, 3)] = 4;  /* 先手銀 (1二を守る) */
    s.hand[0][4] = 1;     /* 金 */
    s.turn = 1;
    shogi_move gold;
    gold.from = -1;
    gold.to = ssq(1, 2);
    gold.piece = 5;
    gold.promote = 0;
    CHECK(shogi_is_legal(&s, gold));
    shogi_apply(&s, gold);
    CHECK(shogi_in_check(&s, -1));
    CHECK(shogi_result(&s) == 1);
    /* 打ち歩詰めは反則。 */
    shogi_init(&s);
    for (int i = 0; i < 81; i++) s.sq[i] = 0;
    for (int i = 0; i < SHOGI_HAND; i++) {
        s.hand[0][i] = 0;
        s.hand[1][i] = 0;
    }
    s.sq[ssq(1, 1)] = -8;
    s.sq[ssq(3, 1)] = 7;
    s.sq[ssq(9, 9)] = 8;
    s.sq[ssq(2, 3)] = 4; /* 先手銀 (1二を守る) */
    s.hand[0][0] = 1; /* 歩 */
    s.turn = 1;
    shogi_move pawn;
    pawn.from = -1;
    pawn.to = ssq(1, 2);
    pawn.piece = 1;
    pawn.promote = 0;
    CHECK(!shogi_is_legal(&s, pawn));
    /* AI は合法手を返す。 */
    shogi_init(&s);
    shogi_move ai = shogi_ai_move(&s, 2);
    CHECK(ai.from >= -1 && shogi_is_legal(&s, ai));
}

static int gpos(int col, int row) { return row * 9 + col; }

static void test_go(void) {
    go_state s;
    go_init(&s);
    CHECK(go_play(&s, gpos(4, 4)) == 0); /* 黒 */
    CHECK(go_play(&s, gpos(4, 4)) == -1);
    /* 白石を囲んで取る。 */
    go_init(&s);
    CHECK(go_play(&s, gpos(0, 1)) == 0); /* 黒 */
    CHECK(go_play(&s, gpos(0, 0)) == 0); /* 白 (隅) */
    CHECK(go_play(&s, gpos(1, 0)) == 1); /* 黒が取る */
    CHECK(s.sq[gpos(0, 0)] == 0);
    CHECK(s.captures[0] == 1);
    /* 自殺手は打てない。 */
    CHECK(go_play(&s, gpos(0, 0)) == -1); /* 白 */
    /* コウ: 取り返しは即座には打てない局面を作る。 */
    go_init(&s);
    /* 黒: (1,0)(0,1)(1,2) 白: (2,0)(3,1)(2,2) 中央 (1,1)白
     * (2,1)空。黒が (2,1) で白 1 子を取り、コウになる。 */
    s.sq[gpos(1, 0)] = 1;
    s.sq[gpos(0, 1)] = 1;
    s.sq[gpos(1, 2)] = 1;
    s.sq[gpos(2, 0)] = -1;
    s.sq[gpos(3, 1)] = -1;
    s.sq[gpos(2, 2)] = -1;
    s.sq[gpos(1, 1)] = -1;
    s.turn = 1;
    CHECK(go_play(&s, gpos(2, 1)) == 1);
    CHECK(s.ko == gpos(1, 1));
    CHECK(go_play(&s, gpos(1, 1)) == -1); /* 白コウ */
    CHECK(go_play(&s, gpos(8, 8)) == 0); /* 白よそへ */
    CHECK(go_play(&s, gpos(8, 7)) == 0); /* 黒応じる */
    CHECK(go_play(&s, gpos(1, 1)) == 1); /* 白取り返し可 */
    /* 終局と地の計算: 空盤両者パスは白のコミ勝ち。 */
    go_init(&s);
    go_pass(&s);
    go_pass(&s);
    CHECK(go_finished(&s));
    CHECK(go_score2(&s) == -13);
    /* 黒が左半分を囲う: 黒石の列 + 地。 */
    go_init(&s);
    for (int r = 0; r < 9; r++) s.sq[gpos(4, r)] = 1;
    for (int r = 0; r < 9; r++) s.sq[gpos(5, r)] = -1;
    /* 黒: 石 9 + 地 36 = 45、白: 石 9 + 地 27 = 36 */
    CHECK(go_score2(&s) == (45 - 36) * 2 - 13);
    /* AI は合法手を返す。 */
    go_init(&s);
    go_play(&s, gpos(4, 4));
    int ai = go_ai_move(&s);
    CHECK(ai >= 0 && go_is_legal(&s, ai));
}

int main(void) {
    test_chess();
    test_shogi();
    test_go();
    printf("test_boardcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
