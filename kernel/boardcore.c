/* PrismOS — ボードゲームの純粋ロジック。 */
#include "boardcore.h"

static int iabs(int v) { return v < 0 ? -v : v; }

/* ================= チェス ================= */

void chess_init(chess_state *s) {
    static const signed char back[8] = {4, 2, 3, 5, 6, 3, 2, 4};
    for (int i = 0; i < 64; i++) s->sq[i] = 0;
    for (int f = 0; f < 8; f++) {
        s->sq[f] = back[f];
        s->sq[8 + f] = 1;
        s->sq[48 + f] = -1;
        s->sq[56 + f] = (signed char)-back[f];
    }
    s->turn = 1;
    s->castling = 0xF;
    s->ep = -1;
    s->halfmove = 0;
    s->moves = 0;
}

static int chess_attacked(const chess_state *s, int sq,
                          int by) {
    int f = sq % 8, r = sq / 8;
    /* ポーン */
    int pr = r - by;
    if (pr >= 0 && pr < 8) {
        for (int df = -1; df <= 1; df += 2) {
            int pf = f + df;
            if (pf >= 0 && pf < 8 &&
                s->sq[pr * 8 + pf] == by * 1) {
                return 1;
            }
        }
    }
    static const int kn[8][2] = {
        {1, 2}, {2, 1}, {-1, 2}, {-2, 1},
        {1, -2}, {2, -1}, {-1, -2}, {-2, -1}};
    for (int i = 0; i < 8; i++) {
        int nf = f + kn[i][0], nr = r + kn[i][1];
        if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8 &&
            s->sq[nr * 8 + nf] == by * 2) {
            return 1;
        }
    }
    for (int df = -1; df <= 1; df++) {
        for (int dr = -1; dr <= 1; dr++) {
            if (df == 0 && dr == 0) continue;
            int nf = f + df, nr = r + dr;
            if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8 &&
                s->sq[nr * 8 + nf] == by * 6) {
                return 1;
            }
        }
    }
    static const int dirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
        {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    for (int d = 0; d < 8; d++) {
        int nf = f, nr = r;
        for (;;) {
            nf += dirs[d][0];
            nr += dirs[d][1];
            if (nf < 0 || nf >= 8 || nr < 0 || nr >= 8) break;
            int p = s->sq[nr * 8 + nf];
            if (p == 0) continue;
            if (p * by > 0) {
                int t = iabs(p);
                if (d < 4 && (t == 4 || t == 5)) return 1;
                if (d >= 4 && (t == 3 || t == 5)) return 1;
            }
            break;
        }
    }
    return 0;
}

int chess_in_check(const chess_state *s, int side) {
    for (int i = 0; i < 64; i++) {
        if (s->sq[i] == side * 6) {
            return chess_attacked(s, i, -side);
        }
    }
    return 0;
}

static int chess_pseudo(const chess_state *s, chess_move *out,
                        int max) {
    int n = 0;
    int side = s->turn;
    for (int from = 0; from < 64; from++) {
        int p = s->sq[from];
        if (p * side <= 0) continue;
        int t = iabs(p);
        int f = from % 8, r = from / 8;
        if (t == 1) {
            int dir = side;
            int start_rank = side > 0 ? 1 : 6;
            int promo_rank = side > 0 ? 7 : 0;
            int one = from + dir * 8;
            if (one >= 0 && one < 64 && s->sq[one] == 0) {
                if (one / 8 == promo_rank) {
                    for (int pr = 5; pr >= 2; pr--) {
                        if (n < max) {
                            out[n].from = from;
                            out[n].to = one;
                            out[n].promo = pr;
                            n++;
                        }
                    }
                } else if (n < max) {
                    out[n].from = from;
                    out[n].to = one;
                    out[n].promo = 0;
                    n++;
                }
                int two = from + dir * 16;
                if (r == start_rank && s->sq[two] == 0 &&
                    n < max) {
                    out[n].from = from;
                    out[n].to = two;
                    out[n].promo = 0;
                    n++;
                }
            }
            for (int df = -1; df <= 1; df += 2) {
                int nf = f + df;
                int nr = r + dir;
                if (nf < 0 || nf >= 8 || nr < 0 || nr >= 8) {
                    continue;
                }
                int to = nr * 8 + nf;
                if (s->sq[to] * side < 0 || to == s->ep) {
                    if (nr == promo_rank) {
                        for (int pr = 5; pr >= 2; pr--) {
                            if (n < max) {
                                out[n].from = from;
                                out[n].to = to;
                                out[n].promo = pr;
                                n++;
                            }
                        }
                    } else if (n < max) {
                        out[n].from = from;
                        out[n].to = to;
                        out[n].promo = 0;
                        n++;
                    }
                }
            }
            continue;
        }
        static const int kn[8][2] = {
            {1, 2}, {2, 1}, {-1, 2}, {-2, 1},
            {1, -2}, {2, -1}, {-1, -2}, {-2, -1}};
        static const int dirs[8][2] = {
            {1, 0}, {-1, 0}, {0, 1}, {0, -1},
            {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
        if (t == 2 || t == 6) {
            const int (*mv)[2] = t == 2 ? kn : dirs;
            for (int i = 0; i < 8; i++) {
                int nf = f + mv[i][0], nr = r + mv[i][1];
                if (nf < 0 || nf >= 8 || nr < 0 || nr >= 8) {
                    continue;
                }
                int to = nr * 8 + nf;
                if (s->sq[to] * side > 0) continue;
                if (n < max) {
                    out[n].from = from;
                    out[n].to = to;
                    out[n].promo = 0;
                    n++;
                }
            }
            if (t == 6) {
                /* キャスリング */
                int home = side > 0 ? 4 : 60;
                int bits = side > 0 ? 0 : 2;
                if (from == home &&
                    !chess_attacked(s, home, -side)) {
                    if ((s->castling & (1 << bits)) &&
                        s->sq[home + 1] == 0 &&
                        s->sq[home + 2] == 0 &&
                        s->sq[home + 3] == side * 4 &&
                        !chess_attacked(s, home + 1, -side) &&
                        !chess_attacked(s, home + 2, -side) &&
                        n < max) {
                        out[n].from = from;
                        out[n].to = home + 2;
                        out[n].promo = 0;
                        n++;
                    }
                    if ((s->castling & (2 << bits)) &&
                        s->sq[home - 1] == 0 &&
                        s->sq[home - 2] == 0 &&
                        s->sq[home - 3] == 0 &&
                        s->sq[home - 4] == side * 4 &&
                        !chess_attacked(s, home - 1, -side) &&
                        !chess_attacked(s, home - 2, -side) &&
                        n < max) {
                        out[n].from = from;
                        out[n].to = home - 2;
                        out[n].promo = 0;
                        n++;
                    }
                }
            }
            continue;
        }
        int d0 = t == 3 ? 4 : 0;
        int d1 = t == 4 ? 4 : 8;
        for (int d = d0; d < d1; d++) {
            int nf = f, nr = r;
            for (;;) {
                nf += dirs[d][0];
                nr += dirs[d][1];
                if (nf < 0 || nf >= 8 || nr < 0 || nr >= 8) {
                    break;
                }
                int to = nr * 8 + nf;
                if (s->sq[to] * side > 0) break;
                if (n < max) {
                    out[n].from = from;
                    out[n].to = to;
                    out[n].promo = 0;
                    n++;
                }
                if (s->sq[to] != 0) break;
            }
        }
    }
    return n;
}

void chess_apply(chess_state *s, chess_move m) {
    int p = s->sq[m.from];
    int side = p > 0 ? 1 : -1;
    int captured = s->sq[m.to];
    /* アンパッサン */
    if (iabs(p) == 1 && m.to == s->ep && captured == 0 &&
        (m.from % 8) != (m.to % 8)) {
        s->sq[m.to - side * 8] = 0;
        captured = -side;
    }
    s->sq[m.to] = (signed char)(m.promo != 0
                                    ? side * m.promo
                                    : p);
    s->sq[m.from] = 0;
    /* キャスリングのルーク移動 */
    if (iabs(p) == 6 && iabs(m.to - m.from) == 2) {
        if (m.to > m.from) {
            s->sq[m.from + 1] = s->sq[m.from + 3];
            s->sq[m.from + 3] = 0;
        } else {
            s->sq[m.from - 1] = s->sq[m.from - 4];
            s->sq[m.from - 4] = 0;
        }
    }
    if (iabs(p) == 6) {
        s->castling &= side > 0 ? ~0x3 : ~0xC;
    }
    if (m.from == 7 || m.to == 7) s->castling &= ~0x1;
    if (m.from == 0 || m.to == 0) s->castling &= ~0x2;
    if (m.from == 63 || m.to == 63) s->castling &= ~0x4;
    if (m.from == 56 || m.to == 56) s->castling &= ~0x8;
    s->ep = -1;
    if (iabs(p) == 1 && iabs(m.to - m.from) == 16) {
        s->ep = (m.from + m.to) / 2;
    }
    s->halfmove = (iabs(p) == 1 || captured != 0)
                      ? 0
                      : s->halfmove + 1;
    s->turn = -s->turn;
    s->moves++;
}

int chess_legal_moves(const chess_state *s, chess_move *out,
                      int max) {
    chess_move pseudo[256];
    int pn = chess_pseudo(s, pseudo, 256);
    int n = 0;
    for (int i = 0; i < pn; i++) {
        chess_state copy = *s;
        chess_apply(&copy, pseudo[i]);
        if (!chess_in_check(&copy, s->turn) && n < max) {
            out[n++] = pseudo[i];
        }
    }
    return n;
}

int chess_is_legal(const chess_state *s, chess_move m) {
    chess_move moves[256];
    int n = chess_legal_moves(s, moves, 256);
    for (int i = 0; i < n; i++) {
        if (moves[i].from == m.from && moves[i].to == m.to &&
            moves[i].promo == m.promo) {
            return 1;
        }
    }
    return 0;
}

int chess_result(const chess_state *s) {
    chess_move moves[256];
    int n = chess_legal_moves(s, moves, 256);
    if (n == 0) {
        if (chess_in_check(s, s->turn)) {
            return s->turn > 0 ? -1 : 1;
        }
        return 2; /* ステイルメイト */
    }
    if (s->halfmove >= 100) return 2; /* 50 手ルール */
    return 0;
}

static int chess_eval(const chess_state *s) {
    static const int val[7] = {0, 100, 320, 330, 500, 900, 0};
    int score = 0;
    for (int i = 0; i < 64; i++) {
        int p = s->sq[i];
        if (p == 0) continue;
        int t = iabs(p);
        int f = i % 8, r = i / 8;
        int center = 0;
        if (f >= 2 && f <= 5 && r >= 2 && r <= 5) center = 10;
        if (t == 1) {
            center += (p > 0 ? r : 7 - r) * 4;
        }
        score += (p > 0 ? 1 : -1) * (val[t] + center);
    }
    return s->turn > 0 ? score : -score;
}

static int chess_search(chess_state *s, int depth, int alpha,
                        int beta) {
    chess_move moves[256];
    int n = chess_legal_moves(s, moves, 256);
    if (n == 0) {
        if (chess_in_check(s, s->turn)) {
            return -100000 - depth;
        }
        return 0;
    }
    if (depth == 0) return chess_eval(s);
    int best = -2000000;
    for (int i = 0; i < n; i++) {
        chess_state copy = *s;
        chess_apply(&copy, moves[i]);
        int v = -chess_search(&copy, depth - 1, -beta, -alpha);
        if (v > best) best = v;
        if (best > alpha) alpha = best;
        if (alpha >= beta) break;
    }
    return best;
}

chess_move chess_ai_move(const chess_state *s, int depth) {
    chess_move moves[256];
    chess_move best_move;
    best_move.from = -1;
    best_move.to = -1;
    best_move.promo = 0;
    int n = chess_legal_moves(s, moves, 256);
    int best = -2000000;
    for (int i = 0; i < n; i++) {
        chess_state copy = *s;
        chess_apply(&copy, moves[i]);
        int v = -chess_search(&copy, depth - 1, -2000000,
                              2000000);
        if (v > best) {
            best = v;
            best_move = moves[i];
        }
    }
    return best_move;
}

/* ================= 将棋 ================= */
/* 盤 index = rank*9 + col。col 0 = 9 筋、col 8 = 1 筋。
 * rank 0 = 一段目 (後手側)。先手は rank が減る向き。 */

void shogi_init(shogi_state *s) {
    for (int i = 0; i < 81; i++) s->sq[i] = 0;
    static const signed char back[9] = {2, 3, 4, 5, 8, 5, 4, 3, 2};
    for (int c = 0; c < 9; c++) {
        s->sq[c] = (signed char)-back[c];
        s->sq[72 + c] = back[c];
        s->sq[18 + c] = -1;
        s->sq[54 + c] = 1;
    }
    s->sq[10] = -7; /* 8b 飛 (後手) col1 */
    s->sq[16] = -6; /* 2b 角 col7 */
    s->sq[64] = 6;  /* 8h 角 col1 */
    s->sq[70] = 7;  /* 2h 飛 col7 */
    for (int i = 0; i < SHOGI_HAND; i++) {
        s->hand[0][i] = 0;
        s->hand[1][i] = 0;
    }
    s->turn = 1;
    s->moves = 0;
}

/* 駒の動き: 方向 (dc, dr) は先手視点。dr -1 が前。 */
typedef struct {
    int dc, dr, slide;
} shogi_dir;

static int shogi_dirs(int piece, shogi_dir *out) {
    /* piece は成り含む絶対値。戻り値は方向数。 */
    static const shogi_dir gold[] = {
        {0, -1, 0}, {-1, -1, 0}, {1, -1, 0},
        {-1, 0, 0}, {1, 0, 0},   {0, 1, 0}};
    int n = 0;
    switch (piece) {
    case 1: /* 歩 */
        out[n++] = (shogi_dir){0, -1, 0};
        break;
    case 2: /* 香 */
        out[n++] = (shogi_dir){0, -1, 1};
        break;
    case 3: /* 桂 */
        out[n++] = (shogi_dir){-1, -2, 0};
        out[n++] = (shogi_dir){1, -2, 0};
        break;
    case 4: /* 銀 */
        out[n++] = (shogi_dir){0, -1, 0};
        out[n++] = (shogi_dir){-1, -1, 0};
        out[n++] = (shogi_dir){1, -1, 0};
        out[n++] = (shogi_dir){-1, 1, 0};
        out[n++] = (shogi_dir){1, 1, 0};
        break;
    case 5: /* 金 */
    case 9: case 10: case 11: case 12: /* と・成香・成桂・成銀 */
        for (int i = 0; i < 6; i++) out[n++] = gold[i];
        break;
    case 6: /* 角 */
        out[n++] = (shogi_dir){-1, -1, 1};
        out[n++] = (shogi_dir){1, -1, 1};
        out[n++] = (shogi_dir){-1, 1, 1};
        out[n++] = (shogi_dir){1, 1, 1};
        break;
    case 7: /* 飛 */
        out[n++] = (shogi_dir){0, -1, 1};
        out[n++] = (shogi_dir){0, 1, 1};
        out[n++] = (shogi_dir){-1, 0, 1};
        out[n++] = (shogi_dir){1, 0, 1};
        break;
    case 8: /* 王 */
        for (int dc = -1; dc <= 1; dc++) {
            for (int dr = -1; dr <= 1; dr++) {
                if (dc == 0 && dr == 0) continue;
                out[n++] = (shogi_dir){dc, dr, 0};
            }
        }
        break;
    case 14: /* 馬: 角 + 縦横 1 */
        out[n++] = (shogi_dir){-1, -1, 1};
        out[n++] = (shogi_dir){1, -1, 1};
        out[n++] = (shogi_dir){-1, 1, 1};
        out[n++] = (shogi_dir){1, 1, 1};
        out[n++] = (shogi_dir){0, -1, 0};
        out[n++] = (shogi_dir){0, 1, 0};
        out[n++] = (shogi_dir){-1, 0, 0};
        out[n++] = (shogi_dir){1, 0, 0};
        break;
    case 15: /* 龍: 飛 + 斜め 1 */
        out[n++] = (shogi_dir){0, -1, 1};
        out[n++] = (shogi_dir){0, 1, 1};
        out[n++] = (shogi_dir){-1, 0, 1};
        out[n++] = (shogi_dir){1, 0, 1};
        out[n++] = (shogi_dir){-1, -1, 0};
        out[n++] = (shogi_dir){1, -1, 0};
        out[n++] = (shogi_dir){-1, 1, 0};
        out[n++] = (shogi_dir){1, 1, 0};
        break;
    default:
        break;
    }
    return n;
}

static int shogi_attacked(const shogi_state *s, int sq, int by) {
    int tc = sq % 9, tr = sq / 9;
    for (int from = 0; from < 81; from++) {
        int p = s->sq[from];
        if (p * by <= 0) continue;
        shogi_dir dirs[16];
        int dn = shogi_dirs(iabs(p), dirs);
        int fc = from % 9, fr = from / 9;
        for (int d = 0; d < dn; d++) {
            int dc = dirs[d].dc;
            int dr = by > 0 ? dirs[d].dr : -dirs[d].dr;
            int c = fc, r = fr;
            for (;;) {
                c += dc;
                r += dr;
                if (c < 0 || c >= 9 || r < 0 || r >= 9) break;
                if (c == tc && r == tr) return 1;
                if (s->sq[r * 9 + c] != 0) break;
                if (!dirs[d].slide) break;
            }
        }
    }
    return 0;
}

int shogi_in_check(const shogi_state *s, int side) {
    for (int i = 0; i < 81; i++) {
        if (s->sq[i] == side * 8) {
            return shogi_attacked(s, i, -side);
        }
    }
    return 0;
}

static int shogi_can_promote(int piece) {
    return piece == 1 || piece == 2 || piece == 3 ||
           piece == 4 || piece == 6 || piece == 7;
}
static int shogi_must_promote(int piece, int to_rank,
                              int side) {
    int last = side > 0 ? 0 : 8;
    int second = side > 0 ? 1 : 7;
    if ((piece == 1 || piece == 2) && to_rank == last) {
        return 1;
    }
    if (piece == 3 && (to_rank == last || to_rank == second)) {
        return 1;
    }
    return 0;
}
static int shogi_in_zone(int rank, int side) {
    return side > 0 ? rank <= 2 : rank >= 6;
}

static int shogi_pseudo(const shogi_state *s, shogi_move *out,
                        int max) {
    int n = 0;
    int side = s->turn;
    for (int from = 0; from < 81; from++) {
        int p = s->sq[from];
        if (p * side <= 0) continue;
        int piece = iabs(p);
        shogi_dir dirs[16];
        int dn = shogi_dirs(piece, dirs);
        int fc = from % 9, fr = from / 9;
        for (int d = 0; d < dn; d++) {
            int dc = dirs[d].dc;
            int dr = side > 0 ? dirs[d].dr : -dirs[d].dr;
            int c = fc, r = fr;
            for (;;) {
                c += dc;
                r += dr;
                if (c < 0 || c >= 9 || r < 0 || r >= 9) break;
                int to = r * 9 + c;
                if (s->sq[to] * side > 0) break;
                int can_p = shogi_can_promote(piece) &&
                            (shogi_in_zone(fr, side) ||
                             shogi_in_zone(r, side));
                int must_p = shogi_must_promote(piece, r, side);
                if (can_p && n < max) {
                    out[n].from = from;
                    out[n].to = to;
                    out[n].piece = piece;
                    out[n].promote = 1;
                    n++;
                }
                if (!must_p && n < max) {
                    out[n].from = from;
                    out[n].to = to;
                    out[n].piece = piece;
                    out[n].promote = 0;
                    n++;
                }
                if (s->sq[to] != 0) break;
                if (!dirs[d].slide) break;
            }
        }
    }
    /* 打ち */
    int hi = side > 0 ? 0 : 1;
    for (int piece = 1; piece <= SHOGI_HAND; piece++) {
        if (s->hand[hi][piece - 1] <= 0) continue;
        for (int to = 0; to < 81; to++) {
            if (s->sq[to] != 0) continue;
            int r = to / 9, c = to % 9;
            if (shogi_must_promote(piece, r, side)) continue;
            if (piece == 1) {
                /* 二歩 */
                int nifu = 0;
                for (int rr = 0; rr < 9; rr++) {
                    if (s->sq[rr * 9 + c] == side * 1) {
                        nifu = 1;
                    }
                }
                if (nifu) continue;
            }
            if (n < max) {
                out[n].from = -1;
                out[n].to = to;
                out[n].piece = piece;
                out[n].promote = 0;
                n++;
            }
        }
    }
    return n;
}

void shogi_apply(shogi_state *s, shogi_move m) {
    int side = s->turn;
    int hi = side > 0 ? 0 : 1;
    if (m.from < 0) {
        s->hand[hi][m.piece - 1]--;
        s->sq[m.to] = (signed char)(side * m.piece);
    } else {
        int captured = s->sq[m.to];
        if (captured != 0) {
            int cp = iabs(captured);
            if (cp > 8) cp -= 8;
            if (cp >= 1 && cp <= SHOGI_HAND) {
                s->hand[hi][cp - 1]++;
            }
        }
        int piece = m.piece + (m.promote ? 8 : 0);
        s->sq[m.to] = (signed char)(side * piece);
        s->sq[m.from] = 0;
    }
    s->turn = -s->turn;
    s->moves++;
}

int shogi_legal_moves(const shogi_state *s, shogi_move *out,
                      int max) {
    shogi_move pseudo[384];
    int pn = shogi_pseudo(s, pseudo, 384);
    int n = 0;
    for (int i = 0; i < pn; i++) {
        shogi_state copy = *s;
        shogi_apply(&copy, pseudo[i]);
        if (shogi_in_check(&copy, s->turn)) continue;
        /* 打ち歩詰め: 歩を打って詰みになる手は反則。 */
        if (pseudo[i].from < 0 && pseudo[i].piece == 1 &&
            shogi_in_check(&copy, copy.turn)) {
            shogi_move reply[384];
            /* 相手の合法手 (打ち歩詰め再帰は避けるため
             * 王手回避のみ確認) */
            int rn = shogi_pseudo(&copy, reply, 384);
            int has = 0;
            for (int k = 0; k < rn; k++) {
                shogi_state c2 = copy;
                shogi_apply(&c2, reply[k]);
                if (!shogi_in_check(&c2, copy.turn)) {
                    has = 1;
                    break;
                }
            }
            if (!has) continue;
        }
        if (n < max) out[n++] = pseudo[i];
    }
    return n;
}

int shogi_is_legal(const shogi_state *s, shogi_move m) {
    shogi_move moves[384];
    int n = shogi_legal_moves(s, moves, 384);
    for (int i = 0; i < n; i++) {
        if (moves[i].from == m.from && moves[i].to == m.to &&
            moves[i].piece == m.piece &&
            moves[i].promote == m.promote) {
            return 1;
        }
    }
    return 0;
}

int shogi_result(const shogi_state *s) {
    shogi_move moves[384];
    int n = shogi_legal_moves(s, moves, 384);
    if (n == 0) {
        return s->turn > 0 ? -1 : 1;
    }
    return 0;
}

static int shogi_eval(const shogi_state *s) {
    static const int val[16] = {
        0, 100, 300, 300, 450, 550, 900, 1000, 0,
        550, 550, 550, 550, 0, 1100, 1200};
    int score = 0;
    for (int i = 0; i < 81; i++) {
        int p = s->sq[i];
        if (p == 0) continue;
        score += (p > 0 ? 1 : -1) * val[iabs(p)];
    }
    for (int k = 0; k < SHOGI_HAND; k++) {
        score += s->hand[0][k] * val[k + 1] * 11 / 10;
        score -= s->hand[1][k] * val[k + 1] * 11 / 10;
    }
    return s->turn > 0 ? score : -score;
}

static int shogi_search(shogi_state *s, int depth, int alpha,
                        int beta) {
    shogi_move moves[384];
    int n = shogi_legal_moves(s, moves, 384);
    if (n == 0) return -100000 - depth;
    if (depth == 0) return shogi_eval(s);
    int best = -2000000;
    for (int i = 0; i < n; i++) {
        shogi_state copy = *s;
        shogi_apply(&copy, moves[i]);
        int v = -shogi_search(&copy, depth - 1, -beta, -alpha);
        if (v > best) best = v;
        if (best > alpha) alpha = best;
        if (alpha >= beta) break;
    }
    return best;
}

shogi_move shogi_ai_move(const shogi_state *s, int depth) {
    shogi_move moves[384];
    shogi_move best_move;
    best_move.from = -2;
    best_move.to = -1;
    best_move.piece = 0;
    best_move.promote = 0;
    int n = shogi_legal_moves(s, moves, 384);
    int best = -2000000;
    for (int i = 0; i < n; i++) {
        shogi_state copy = *s;
        shogi_apply(&copy, moves[i]);
        int v = -shogi_search(&copy, depth - 1, -2000000,
                              2000000);
        if (v > best) {
            best = v;
            best_move = moves[i];
        }
    }
    return best_move;
}

/* ================= 囲碁 (9 路) ================= */

void go_init(go_state *s) {
    for (int i = 0; i < GO_SIZE * GO_SIZE; i++) s->sq[i] = 0;
    s->turn = 1;
    s->ko = -1;
    s->captures[0] = 0;
    s->captures[1] = 0;
    s->passes = 0;
    s->moves = 0;
}

/* 連の石数と呼吸点。visited は呼び出し側で用意。 */
static int go_group(const go_state *s, int pos, int *stones,
                    int *liberties) {
    int color = s->sq[pos];
    int stack[GO_SIZE * GO_SIZE];
    int seen[GO_SIZE * GO_SIZE];
    for (int i = 0; i < GO_SIZE * GO_SIZE; i++) seen[i] = 0;
    int sp = 0, count = 0, libs = 0;
    stack[sp++] = pos;
    seen[pos] = 1;
    static const int dirs[4][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    while (sp > 0) {
        int cur = stack[--sp];
        stones[count++] = cur;
        int c = cur % GO_SIZE, r = cur / GO_SIZE;
        for (int d = 0; d < 4; d++) {
            int nc = c + dirs[d][0], nr = r + dirs[d][1];
            if (nc < 0 || nc >= GO_SIZE || nr < 0 ||
                nr >= GO_SIZE) {
                continue;
            }
            int np = nr * GO_SIZE + nc;
            if (s->sq[np] == 0) {
                if (!seen[np]) {
                    seen[np] = 1;
                    libs++;
                }
            } else if (s->sq[np] == color && !seen[np]) {
                seen[np] = 1;
                stack[sp++] = np;
            }
        }
    }
    *liberties = libs;
    return count;
}

int go_play(go_state *s, int pos) {
    if (pos < 0 || pos >= GO_SIZE * GO_SIZE) return -1;
    if (s->sq[pos] != 0) return -1;
    if (pos == s->ko) return -1;
    int side = s->turn;
    go_state copy = *s;
    copy.sq[pos] = (signed char)side;
    static const int dirs[4][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int c = pos % GO_SIZE, r = pos / GO_SIZE;
    int captured = 0;
    int captured_pos = -1;
    for (int d = 0; d < 4; d++) {
        int nc = c + dirs[d][0], nr = r + dirs[d][1];
        if (nc < 0 || nc >= GO_SIZE || nr < 0 ||
            nr >= GO_SIZE) {
            continue;
        }
        int np = nr * GO_SIZE + nc;
        if (copy.sq[np] != -side) continue;
        int stones[GO_SIZE * GO_SIZE];
        int libs = 0;
        int count = go_group(&copy, np, stones, &libs);
        if (libs == 0) {
            for (int i = 0; i < count; i++) {
                copy.sq[stones[i]] = 0;
                captured_pos = stones[i];
            }
            captured += count;
        }
    }
    /* 自殺手は禁止 (取れる場合は除く)。 */
    int stones[GO_SIZE * GO_SIZE];
    int libs = 0;
    int own = go_group(&copy, pos, stones, &libs);
    if (libs == 0) return -1;
    copy.ko = (captured == 1 && own == 1 && libs == 1)
                  ? captured_pos
                  : -1;
    copy.captures[side > 0 ? 0 : 1] += captured;
    copy.passes = 0;
    copy.turn = -side;
    copy.moves++;
    *s = copy;
    return captured;
}

void go_pass(go_state *s) {
    s->passes++;
    s->ko = -1;
    s->turn = -s->turn;
    s->moves++;
}

int go_is_legal(const go_state *s, int pos) {
    go_state copy = *s;
    return go_play(&copy, pos) >= 0;
}

int go_finished(const go_state *s) { return s->passes >= 2; }

int go_score2(const go_state *s) {
    /* 中国式: 石 + 地。コミ 6.5 を白へ。 */
    int black = 0, white = 0;
    int seen[GO_SIZE * GO_SIZE];
    for (int i = 0; i < GO_SIZE * GO_SIZE; i++) {
        seen[i] = 0;
        if (s->sq[i] > 0) black++;
        if (s->sq[i] < 0) white++;
    }
    static const int dirs[4][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int i = 0; i < GO_SIZE * GO_SIZE; i++) {
        if (s->sq[i] != 0 || seen[i]) continue;
        /* 空点の領域と接する色を調べる。 */
        int stack[GO_SIZE * GO_SIZE];
        int sp = 0, count = 0;
        int touch_black = 0, touch_white = 0;
        stack[sp++] = i;
        seen[i] = 1;
        while (sp > 0) {
            int cur = stack[--sp];
            count++;
            int c = cur % GO_SIZE, r = cur / GO_SIZE;
            for (int d = 0; d < 4; d++) {
                int nc = c + dirs[d][0], nr = r + dirs[d][1];
                if (nc < 0 || nc >= GO_SIZE || nr < 0 ||
                    nr >= GO_SIZE) {
                    continue;
                }
                int np = nr * GO_SIZE + nc;
                if (s->sq[np] > 0) touch_black = 1;
                else if (s->sq[np] < 0) touch_white = 1;
                else if (!seen[np]) {
                    seen[np] = 1;
                    stack[sp++] = np;
                }
            }
        }
        if (touch_black && !touch_white) black += count;
        if (touch_white && !touch_black) white += count;
    }
    return (black - white) * 2 - 13;
}

static int go_eval_move(const go_state *s, int pos) {
    go_state copy = *s;
    int captured = go_play(&copy, pos);
    if (captured < 0) return -1000000;
    int score = captured * 100;
    /* 打った連の呼吸点と、相手の連をアタリにする価値。 */
    int stones[GO_SIZE * GO_SIZE];
    int libs = 0;
    go_group(&copy, pos, stones, &libs);
    score += libs * 4;
    if (libs == 1) score -= 60; /* 自分がアタリ */
    static const int dirs[4][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int c = pos % GO_SIZE, r = pos / GO_SIZE;
    int seen[GO_SIZE * GO_SIZE];
    for (int i = 0; i < GO_SIZE * GO_SIZE; i++) seen[i] = 0;
    for (int d = 0; d < 4; d++) {
        int nc = c + dirs[d][0], nr = r + dirs[d][1];
        if (nc < 0 || nc >= GO_SIZE || nr < 0 ||
            nr >= GO_SIZE) {
            continue;
        }
        int np = nr * GO_SIZE + nc;
        if (copy.sq[np] != -s->turn || seen[np]) continue;
        int elibs = 0;
        int ecount = go_group(&copy, np, stones, &elibs);
        for (int i = 0; i < ecount; i++) seen[stones[i]] = 1;
        if (elibs == 1) score += 40 + ecount * 20;
        score += (4 - elibs) * 2;
    }
    /* 中央寄りを少し好む。辺の自滅的な詰めを避ける。 */
    int dc = c - GO_SIZE / 2;
    int dr = r - GO_SIZE / 2;
    score += 12 - (iabs(dc) + iabs(dr)) * 2;
    /* 自分の地の中へ打つ手は避ける。 */
    int surrounded = 1;
    for (int d = 0; d < 4; d++) {
        int nc = c + dirs[d][0], nr = r + dirs[d][1];
        if (nc < 0 || nc >= GO_SIZE || nr < 0 ||
            nr >= GO_SIZE) {
            continue;
        }
        if (s->sq[nr * GO_SIZE + nc] != s->turn) {
            surrounded = 0;
        }
    }
    if (surrounded) score -= 80;
    return score;
}

int go_ai_move(const go_state *s) {
    int best = -1000000;
    int best_pos = -1;
    for (int pos = 0; pos < GO_SIZE * GO_SIZE; pos++) {
        if (s->sq[pos] != 0) continue;
        int v = go_eval_move(s, pos);
        if (v > best) {
            best = v;
            best_pos = pos;
        }
    }
    /* 良い手が無ければパス。 */
    if (best_pos < 0 || best < -20) return -1;
    return best_pos;
}
