/* PrismOS — ボードゲーム (将棋・囲碁・チェス) の
 * 純粋ロジック。合法手判定、勝敗判定、簡易 AI
 * (チェス/将棋は深さ制限つき探索、囲碁は 1 手読みの
 * 捕獲・呼吸点評価)。整数演算のみ。 */
#ifndef PRISM_BOARDCORE_H
#define PRISM_BOARDCORE_H

#include <stddef.h>

/* ---- チェス ---- */
/* 駒: 1 ポーン 2 ナイト 3 ビショップ 4 ルーク
 * 5 クイーン 6 キング。正=白、負=黒。盤は a1=0..h8=63。 */
typedef struct {
    signed char sq[64];
    int turn; /* 1 白, -1 黒 */
    int castling; /* bit0 白K bit1 白Q bit2 黒K bit3 黒Q */
    int ep;       /* アンパッサン対象マス、無ければ -1 */
    int halfmove;
    int moves;
} chess_state;

typedef struct {
    signed char from, to;
    signed char promo; /* 昇格先の駒 (0 なし) */
    signed char pad;
} chess_move;

void chess_init(chess_state *s);
/* 合法手を out へ。戻り値は手数。 */
int chess_legal_moves(const chess_state *s, chess_move *out,
                      int max);
int chess_is_legal(const chess_state *s, chess_move m);
void chess_apply(chess_state *s, chess_move m);
/* 0 継続, 1 白勝ち, -1 黒勝ち, 2 引き分け */
int chess_result(const chess_state *s);
int chess_in_check(const chess_state *s, int side);
/* AI の手。合法手が無ければ from=-1。 */
chess_move chess_ai_move(const chess_state *s, int depth);

/* ---- 将棋 ---- */
/* 駒: 1 歩 2 香 3 桂 4 銀 5 金 6 角 7 飛 8 王。
 * 成りは +8 (と・成香・成桂・成銀・馬・龍)。
 * 正=先手、負=後手。盤は 9a=0..1i=80
 * (index = rank*9 + (9-file))。持ち駒は歩..飛の 7 種。 */
#define SHOGI_HAND 7
typedef struct {
    signed char sq[81];
    int hand[2][SHOGI_HAND]; /* [0]=先手 [1]=後手 */
    int turn;                /* 1 先手, -1 後手 */
    int moves;
} shogi_state;

typedef struct {
    signed char from;    /* -1 は打ち */
    signed char to;
    signed char piece;   /* 駒の種類 (成り含む絶対値) */
    signed char promote; /* 成るなら 1 */
} shogi_move;

void shogi_init(shogi_state *s);
int shogi_legal_moves(const shogi_state *s, shogi_move *out,
                      int max);
int shogi_is_legal(const shogi_state *s, shogi_move m);
void shogi_apply(shogi_state *s, shogi_move m);
/* 0 継続, 1 先手勝ち, -1 後手勝ち */
int shogi_result(const shogi_state *s);
int shogi_in_check(const shogi_state *s, int side);
shogi_move shogi_ai_move(const shogi_state *s, int depth);

/* ---- 囲碁 (9 路盤) ---- */
#define GO_SIZE 9
typedef struct {
    signed char sq[GO_SIZE * GO_SIZE]; /* 1 黒, -1 白 */
    int turn;
    int ko; /* コウで打てない点、無ければ -1 */
    int captures[2]; /* [0]=黒が取った数 [1]=白が取った数 */
    int passes;
    int moves;
} go_state;

void go_init(go_state *s);
/* pos に打つ。成功したら取った石数、違法なら -1。 */
int go_play(go_state *s, int pos);
void go_pass(go_state *s);
int go_is_legal(const go_state *s, int pos);
/* 終局 (両者パス) なら 1。 */
int go_finished(const go_state *s);
/* 黒地-白地 (コミ 6.5 込み) の 2 倍。正なら黒勝ち。 */
int go_score2(const go_state *s);
/* AI の手。パスなら -1。 */
int go_ai_move(const go_state *s);

#endif
