/* PrismOS — トランプアプリ (分離版)
 *
 * デスクトップ内蔵だったトランプ集 (ブラックジャック、
 * ドローポーカー、バカラ、ウォー、ババ抜き、7並べ、
 * 神経衰弱) を、自分のアドレス空間で動くゲストとして
 * 実装し直したもの。レイアウトと操作と対局ログは内蔵版
 * (kernel/desktop.c の draw_cards / cards_handle_key)
 * と同じ。純粋ロジックは kernel/cards.c をそのまま使う
 * (カーネルとホストテストと共有の 1 本)。
 *
 * 内蔵版との差は種の作り方だけ: 内蔵版は tick_counter を
 * 混ぜるが、ゲストには tick が見えないので、イベントを
 * 受けるたびと種を引くたびに進むカウンタで代用する
 * (式の形は同じ)。時刻は GUI_TIME でシェルから取る。
 */
#include "guilib.h"

#include "../kernel/cards.h"
#include "../kernel/cards.c"

#define PCARD_W 46
#define PCARD_H 64

/* ---- 内蔵版の描画ヘルパの読み替え ----
 * サーフェス座標は内容相対なので、text_x()/text_y() は
 * 内蔵版の余白 (8, 8) そのものになる。色はテーマから、
 * rgb() は 0xRRGGBB のまま (詰め替えはシェル側)。 */
#define CELL_H ((int)g_theme.cell_h)
#define rgb(v) ((uint32_t)(v))

static int text_x(void) {
    return 8;
}
static int text_y(void) {
    return 8;
}
static int text_rows(void) {
    int h = (int)g_theme.surf_h;
    if (h < 16) {
        return 0;
    }
    return (h - 16) / CELL_H;
}
static uint32_t col_text(void) {
    return g_theme.text;
}
static uint32_t col_window_bg(void) {
    return g_theme.window_bg;
}
static uint32_t col_accent(void) {
    return g_theme.accent;
}
static uint32_t col_dim(void) {
    return g_theme.dim;
}
static uint32_t col_hover(void) {
    return g_theme.hover;
}
static uint32_t col_title_bg(void) {
    return g_theme.title_bg;
}
static int aa_px_body(void) {
    return (int)g_theme.aa_body_px;
}
static int aa_px_caption(void) {
    return (int)g_theme.aa_body_px * 12 / 16;
}

static void draw_text_small(uint64_t x, uint64_t y, const char *s,
                            uint32_t fg, uint32_t bg) {
    gui_text_small((uint32_t)x, (uint32_t)y, s, fg, (int32_t)bg);
}

static void fb_fill_rect(uint64_t x, uint64_t y, uint64_t w,
                         uint64_t h, uint32_t color) {
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h,
             color);
}

/* ---- 対局ログ (内蔵版はシリアルへ直接出す) ---- */
static void cards_log_result(const char *game, const char *res) {
    char buf[128];
    size_t p = 0;
    const char *pre = "cards: ";
    while (*pre != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *pre++;
    }
    while (*game != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *game++;
    }
    if (p + 1 < sizeof(buf)) {
        buf[p++] = ' ';
    }
    while (*res != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *res++;
    }
    buf[p] = '\0';
    gui_log(buf);
}

/* ---- ブラックジャックの状態 (内蔵版と同じ) ---- */
static int cards_deck[PRISM_DECK_SIZE];
static int cards_pos;
static int cards_player[12];
static int cards_player_n;
static int cards_dealer[12];
static int cards_dealer_n;
static int cards_phase;
static int cards_wins;
static int cards_losses;
static int cards_pushes;

static void cards_format_hand(const int *hand, int n, char *buf,
                              size_t cap) {
    size_t p = 0;
    for (int i = 0; i < n; i++) {
        char card[8];
        int cn = cards_format(hand[i], card, sizeof(card));
        for (int k = 0; k < cn && p + 1 < cap; k++) {
            buf[p++] = card[k];
        }
        if (i + 1 < n && p + 1 < cap) {
            buf[p++] = ' ';
        }
    }
    buf[p] = '\0';
}

/* 種: 内蔵版の式 (時計の秒 + カウンタ + 戦績) を保ち、
 * tick_counter の代わりにゲスト側カウンタを使う。 */
static uint32_t seed_mix;
static uint32_t cards_seed(void) {
    gui_time t;
    gui_now(&t);
    uint32_t seed = (uint32_t)(t.hour * 3600 + t.minute * 60 +
                               t.second + 1);
    seed ^= seed_mix * 2654435761u;
    seed ^= (uint32_t)(cards_wins * 97 + cards_losses * 57 +
                       cards_pushes * 31 + 7);
    seed_mix++;
    return seed != 0 ? seed : 1;
}

static void cards_shuffle_new(void) {
    cards_new_deck(cards_deck);
    cards_shuffle(cards_deck, cards_seed());
    cards_pos = 0;
}

static void cards_decide(void) {
    /* Dealer draws until 17 or more. */
    while (cards_dealer_hits(cards_hand_value(cards_dealer,
                                              cards_dealer_n)) &&
           cards_dealer_n < 12 && cards_pos < PRISM_DECK_SIZE) {
        cards_dealer[cards_dealer_n++] = cards_deck[cards_pos++];
    }
    int pv = cards_hand_value(cards_player, cards_player_n);
    int dv = cards_hand_value(cards_dealer, cards_dealer_n);
    if (dv > 21) {
        cards_wins++;
    } else if (pv > dv) {
        cards_wins++;
    } else if (pv < dv) {
        cards_losses++;
    } else {
        cards_pushes++;
    }
    cards_phase = 2;
}

static void cards_new_game(void) {
    /* Shuffle with a seed from the clock and the event
     * counter: different every game, but only game
     * randomness. */
    uint32_t seed = cards_seed();
    cards_new_deck(cards_deck);
    cards_shuffle(cards_deck, seed);
    cards_pos = 0;
    cards_player_n = 0;
    cards_dealer_n = 0;
    cards_player[cards_player_n++] = cards_deck[cards_pos++];
    cards_dealer[cards_dealer_n++] = cards_deck[cards_pos++];
    cards_player[cards_player_n++] = cards_deck[cards_pos++];
    cards_dealer[cards_dealer_n++] = cards_deck[cards_pos++];
    cards_phase = 1;
    if (cards_is_blackjack(cards_player, cards_player_n) ||
        cards_is_blackjack(cards_dealer, cards_dealer_n)) {
        /* A blackjack on the deal ends the game at once. */
        if (cards_is_blackjack(cards_player, cards_player_n) &&
            cards_is_blackjack(cards_dealer, cards_dealer_n)) {
            cards_pushes++;
        } else if (cards_is_blackjack(cards_player,
                                      cards_player_n)) {
            cards_wins++;
        } else {
            cards_losses++;
        }
        cards_phase = 2;
    }
}

/* ---- C9: トランプの図形部品 ----
 * スートは 9x9 の画素マップ、カードは白地に
 * ランク+スートを描く。裏向きはアクセント色の背面。 */
static const char *const SUIT_MAP[4][9] = {
    { /* spade */
     "...###...", "..#####..", ".#######.", "#########",
     "#########", "..#####..", "...###...", "..#####..",
     ".#######."},
    { /* heart */
     ".##...##.", "####.####", "#########", "#########",
     ".#######.", "..#####..", "...###...", "....#....",
     "........."},
    { /* diamond */
     "....#....", "...###...", "..#####..", ".#######.",
     "#########", ".#######.", "..#####..", "...###...",
     "....#...."},
    { /* club */
     "...###...", "..#####..", "...###...", ".#######.",
     "#########", ".#######.", "...###...", "..#####..",
     ".#######."},
};

static void draw_suit(uint64_t x, uint64_t y, int suit,
                      uint32_t color, int scale) {
    if (suit < 0 || suit > 3) {
        return;
    }
    for (int r = 0; r < 9; r++) {
        for (int c = 0; c < 9; c++) {
            if (SUIT_MAP[suit][r][c] == '#') {
                fb_fill_rect(x + (uint64_t)(c * scale),
                             y + (uint64_t)(r * scale),
                             (uint64_t)scale, (uint64_t)scale,
                             color);
            }
        }
    }
}

static uint32_t suit_color(int suit) {
    return suit == 1 || suit == 2 ? rgb(0xD43A2F)
                                  : rgb(0x202226);
}

static const char *rank_label(int rank) {
    switch (rank) {
        case 1: return "A";
        case 11: return "J";
        case 12: return "Q";
        case 13: return "K";
        case 10: return "10";
        case 9: return "9";
        case 8: return "8";
        case 7: return "7";
        case 6: return "6";
        case 5: return "5";
        case 4: return "4";
        case 3: return "3";
        default: return "2";
    }
}

static void draw_playing_card(uint64_t x, uint64_t y, int card,
                              int face_up) {
    if (!face_up) {
        fb_fill_rect(x, y, PCARD_W, PCARD_H, col_accent());
        fb_fill_rect(x + 4, y + 4, PCARD_W - 8, PCARD_H - 8,
                     col_window_bg());
        fb_fill_rect(x + 8, y + 8, PCARD_W - 16, PCARD_H - 16,
                     col_accent());
        return;
    }
    fb_fill_rect(x, y, PCARD_W, PCARD_H, rgb(0xFFFFFF));
    fb_fill_rect(x, y, PCARD_W, 1, rgb(0x8A94A6));
    fb_fill_rect(x, y + PCARD_H - 1, PCARD_W, 1, rgb(0x8A94A6));
    fb_fill_rect(x, y, 1, PCARD_H, rgb(0x8A94A6));
    fb_fill_rect(x + PCARD_W - 1, y, 1, PCARD_H, rgb(0x8A94A6));
    if (card == 52) { /* ジョーカー */
        /* 本文サイズでは幅 46px に収まらないため (C3)、
         * キャプションサイズで中央に描く。 */
        int cpx = aa_px_caption();
        uint64_t jw = gui_text_aa_w("JOKER", (uint32_t)cpx);
        gui_text_aa((uint32_t)(x + (PCARD_W - jw) / 2),
                    (uint32_t)(y + 6), "JOKER", rgb(0x8E4EC6),
                    (int32_t)rgb(0xFFFFFF), (uint32_t)cpx);
        draw_suit(x + 14, y + 30, 2, rgb(0xF5C518), 2);
        return;
    }
    int suit = cards_suit(card);
    int rank = cards_rank(card);
    uint32_t sc = suit_color(suit);
    draw_text_small(x + 4, y + 2, rank_label(rank), sc,
                    rgb(0xFFFFFF));
    draw_suit(x + 5, y + 23, suit, sc, 1);
    draw_suit(x + 14, y + 34, suit, sc, 2);
}

/* 小さいカード (7並べの盤面用)。 */
static void draw_mini_card(uint64_t x, uint64_t y, int card) {
    fb_fill_rect(x, y, 30, 40, rgb(0xFFFFFF));
    fb_fill_rect(x, y, 30, 1, rgb(0x8A94A6));
    fb_fill_rect(x, y + 39, 30, 1, rgb(0x8A94A6));
    fb_fill_rect(x, y, 1, 40, rgb(0x8A94A6));
    fb_fill_rect(x + 29, y, 1, 40, rgb(0x8A94A6));
    int suit = cards_suit(card);
    draw_text_small(x + 3, y + 2, rank_label(cards_rank(card)),
                    suit_color(suit), rgb(0xFFFFFF));
    draw_suit(x + 10, y + 24, suit, suit_color(suit), 1);
}

/* 横一列にカードを描く。hidden は裏向きにする番号
 * (-1 = なし)。step はカード間隔。 */
static void draw_card_row(uint64_t x, uint64_t y, const int *hand,
                          int n, int hidden, int step) {
    for (int i = 0; i < n; i++) {
        draw_playing_card(x + (uint64_t)(i * step), y, hand[i],
                          i != hidden);
    }
}

/* メニューのタイル矩形 (描画とクリックで共有, C9)。 */
static int cards_tile_x(int g) {
    return (int)text_x() + ((g - 1) % 4) * 200;
}
static int cards_tile_y(int g) {
    return (int)text_y() + (int)CELL_H + 10 +
           ((g - 1) / 4) * 118;
}

static void draw_blackjack(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_window_bg();
    uint32_t acc = col_accent();
    uint64_t x0 = text_x();
    uint64_t y0 = text_y();
    draw_text_small(x0, y0, L("Cards - Blackjack", "カード - ブラックジャック"), acc, bg);
    char line[96];
    if (cards_phase == 0) {
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H),
                        L("Press n for a new game.", "nで新しいゲーム"), fg, bg);
        draw_text_small(x0, y0 + (uint64_t)(3 * CELL_H),
                        L("Get closer to 21 than the dealer, without going over.",
                          "21を超えずに、ディーラーより21に近づけた方が勝ちです"),
                        col_dim(), bg);
    } else {
        /* Dealer: hide the first card while the player plays. */
        size_t p = 0;
        const char *pre = L("Dealer: ", "ディーラー: ");
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        if (cards_phase == 1) {
            const char *hid = "?? ";
            while (*hid != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *hid++;
            }
            char rest[64];
            cards_format_hand(cards_dealer + 1, cards_dealer_n - 1, rest,
                              sizeof(rest));
            for (int i = 0; rest[i] != '\0' && p + 1 < sizeof(line); i++) {
                line[p++] = rest[i];
            }
        } else {
            char all[64];
            cards_format_hand(cards_dealer, cards_dealer_n, all,
                              sizeof(all));
            for (int i = 0; all[i] != '\0' && p + 1 < sizeof(line); i++) {
                line[p++] = all[i];
            }
            const char *mid = "  (";
            while (*mid != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *mid++;
            }
            int dv = cards_hand_value(cards_dealer, cards_dealer_n);
            if (dv >= 10) {
                line[p++] = (char)('0' + (dv / 10));
            }
            line[p++] = (char)('0' + (dv % 10));
            line[p++] = ')';
        }
        line[p] = '\0';
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H), line, fg, bg);
        /* Player. */
        p = 0;
        const char *pp = L("You:    ", "あなた:   ");
        while (*pp != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pp++;
        }
        char hand[64];
        cards_format_hand(cards_player, cards_player_n, hand,
                          sizeof(hand));
        for (int i = 0; hand[i] != '\0' && p + 1 < sizeof(line); i++) {
            line[p++] = hand[i];
        }
        const char *mid2 = "  (";
        while (*mid2 != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *mid2++;
        }
        int pv = cards_hand_value(cards_player, cards_player_n);
        if (pv >= 10) {
            line[p++] = (char)('0' + (pv / 10));
        }
        line[p++] = (char)('0' + (pv % 10));
        line[p++] = ')';
        line[p] = '\0';
        draw_text_small(x0, y0 + (uint64_t)(3 * CELL_H), line, fg, bg);
        if (cards_phase == 2) {
            const char *result;
            int pv2 = cards_hand_value(cards_player, cards_player_n);
            int dv2 = cards_hand_value(cards_dealer, cards_dealer_n);
            if (pv2 > 21) {
                result = L("Bust! Dealer wins.", "バスト! ディーラーの勝ち");
            } else if (cards_is_blackjack(cards_player,
                                          cards_player_n) &&
                       !cards_is_blackjack(cards_dealer,
                                           cards_dealer_n)) {
                result = L("Blackjack! You win!", "ブラックジャック! あなたの勝ち!");
            } else if (dv2 > 21) {
                result = L("Dealer busts! You win!", "ディーラーがバスト! あなたの勝ち!");
            } else if (pv2 > dv2) {
                result = L("You win!", "あなたの勝ち!");
            } else if (pv2 < dv2) {
                result = L("Dealer wins.", "ディーラーの勝ち");
            } else {
                result = L("Push (draw).", "プッシュ (引き分け)");
            }
            draw_text_small(x0, y0 + (uint64_t)(5 * CELL_H), result, acc,
                            bg);
        }
    }
    size_t p = 0;
    const char *score = L("Wins: ", "勝ち: ");
    while (*score != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *score++;
    }
    char num[12];
    int ni = 0;
    int v = cards_wins;
    if (v == 0) {
        num[ni++] = '0';
    } else {
        char rev[12];
        int ri = 0;
        while (v > 0 && ri < 11) {
            rev[ri++] = (char)('0' + (v % 10));
            v /= 10;
        }
        while (ri > 0) {
            num[ni++] = rev[--ri];
        }
    }
    num[ni] = '\0';
    for (int i = 0; num[i] != '\0' && p + 1 < sizeof(line); i++) {
        line[p++] = num[i];
    }
    const char *mid3 = L("  Losses: ", "  負け: ");
    while (*mid3 != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *mid3++;
    }
    ni = 0;
    v = cards_losses;
    if (v == 0) {
        num[ni++] = '0';
    } else {
        char rev[12];
        int ri = 0;
        while (v > 0 && ri < 11) {
            rev[ri++] = (char)('0' + (v % 10));
            v /= 10;
        }
        while (ri > 0) {
            num[ni++] = rev[--ri];
        }
    }
    num[ni] = '\0';
    for (int i = 0; num[i] != '\0' && p + 1 < sizeof(line); i++) {
        line[p++] = num[i];
    }
    const char *mid4 = L("  Pushes: ", "  引き分け: ");
    while (*mid4 != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *mid4++;
    }
    ni = 0;
    v = cards_pushes;
    if (v == 0) {
        num[ni++] = '0';
    } else {
        char rev[12];
        int ri = 0;
        while (v > 0 && ri < 11) {
            rev[ri++] = (char)('0' + (v % 10));
            v /= 10;
        }
        while (ri > 0) {
            num[ni++] = rev[--ri];
        }
    }
    num[ni] = '\0';
    for (int i = 0; num[i] != '\0' && p + 1 < sizeof(line); i++) {
        line[p++] = num[i];
    }
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(7 * CELL_H), line, fg, bg);
    /* 図形のカード (C9): ディーラーは行9、あなたは
     * その下。対局中はディーラーの 1 枚目を伏せる。 */
    if (cards_phase >= 1) {
        draw_card_row(x0, y0 + (uint64_t)(9 * CELL_H),
                      cards_dealer, cards_dealer_n,
                      cards_phase == 1 ? 0 : -1, 52);
        draw_card_row(x0, y0 + (uint64_t)(9 * CELL_H) + 76,
                      cards_player, cards_player_n, -1, 52);
    }
    draw_text_small(x0, y0 + (uint64_t)((text_rows() - 1) * CELL_H),
                    L("n = new game, h = hit, s = stand, Esc = game menu", "n = 新規、h = ヒット、s = スタンド、Esc = ゲームメニュー"),
                    col_dim(), bg);
}

/* ---- Cards: game selection + the other games ----
 * cards_game: 0 = menu, 1 = blackjack (above), 2 = draw
 * poker, 3 = baccarat, 4 = war, 5 = old maid, 6 = sevens,
 * 7 = memory. Every game plays by its real rules against
 * a CPU opponent; results are logged as "cards: <game> ..."
 * lines (through the guest log, so they carry the shell's
 * app prefix). */
static int cards_game;
static const char *const CARDS_GAME_NAMES[8] = {
    "", "Blackjack", "Draw Poker", "Baccarat", "War",
    "Old Maid", "Sevens", "Memory"
};

/* ゲーム選択メニューの表示名 (言語切替つき)。上の表は
 * ログ用に英語のまま。 */
static const char *cards_game_label(int g) {
    switch (g) {
        case 1:
            return L("Blackjack", "ブラックジャック");
        case 2:
            return L("Draw Poker", "ドローポーカー");
        case 3:
            return L("Baccarat", "バカラ");
        case 4:
            return L("War", "ウォー");
        case 5:
            return L("Old Maid", "ババ抜き");
        case 6:
            return L("Sevens", "7並べ");
        case 7:
            return L("Memory", "神経衰弱");
        default:
            return "";
    }
}

/* ----- draw poker ----- */
static int pk_player[5];
static int pk_cpu[5];
static int pk_mark[5];
static int pk_phase; /* 0 = choose discards, 1 = result */
static int pk_result; /* 1 win, -1 lose, 0 draw */

static void pk_new_game(void) {
    cards_shuffle_new();
    for (int i = 0; i < 5; i++) {
        pk_player[i] = cards_deck[cards_pos++];
        pk_cpu[i] = cards_deck[cards_pos++];
        pk_mark[i] = 0;
    }
    pk_phase = 0;
    cards_log_result("poker", "new game");
}

static void pk_draw_cards(void) {
    for (int i = 0; i < 5; i++) {
        if (pk_mark[i]) {
            pk_player[i] = cards_deck[cards_pos++];
        }
    }
    int disc[5];
    poker_cpu_discards(pk_cpu, disc);
    for (int i = 0; i < 5; i++) {
        if (disc[i]) {
            pk_cpu[i] = cards_deck[cards_pos++];
        }
    }
    int ps = poker_eval(pk_player);
    int cs = poker_eval(pk_cpu);
    pk_result = ps > cs ? 1 : (ps < cs ? -1 : 0);
    pk_phase = 1;
    /* 内蔵版は複数回のシリアル出力で組み立てる行。ゲストは
     * 1 行に組んでから出す (中身は同じ)。 */
    char buf[128];
    size_t p = 0;
    const char *pre = "cards: poker you=";
    while (*pre != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *pre++;
    }
    const char *yc = poker_category(ps);
    while (*yc != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *yc++;
    }
    const char *mid = " cpu=";
    while (*mid != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *mid++;
    }
    const char *cc = poker_category(cs);
    while (*cc != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *cc++;
    }
    const char *tail = pk_result > 0   ? ": win"
                       : pk_result < 0 ? ": lose"
                                       : ": draw";
    while (*tail != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *tail++;
    }
    buf[p] = '\0';
    gui_log(buf);
}

static void draw_poker(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_window_bg();
    uint32_t acc = col_accent();
    uint64_t x0 = text_x();
    uint64_t y0 = text_y();
    draw_text_small(x0, y0, L("Cards - Draw Poker", "カード - ドローポーカー"), acc, bg);
    char line[96];
    char hand[64];
    size_t p = 0;
    const char *pre = L("CPU: ", "CPU: ");
    while (*pre != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *pre++;
    }
    if (pk_phase == 0) {
        const char *hid = "?? ?? ?? ?? ??";
        while (*hid != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *hid++;
        }
    } else {
        cards_format_hand(pk_cpu, 5, hand, sizeof(hand));
        for (int i = 0; hand[i] != '\0' && p + 1 < sizeof(line); i++) {
            line[p++] = hand[i];
        }
        const char *mid = "  (";
        while (*mid != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *mid++;
        }
        const char *cat = poker_category(poker_eval(pk_cpu));
        while (*cat != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *cat++;
        }
        line[p++] = ')';
    }
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H), line, fg, bg);
    p = 0;
    const char *pp = L("You: ", "あなた: ");
    while (*pp != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *pp++;
    }
    cards_format_hand(pk_player, 5, hand, sizeof(hand));
    for (int i = 0; hand[i] != '\0' && p + 1 < sizeof(line); i++) {
        line[p++] = hand[i];
    }
    if (pk_phase == 1) {
        const char *mid = "  (";
        while (*mid != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *mid++;
        }
        const char *cat = poker_category(poker_eval(pk_player));
        while (*cat != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *cat++;
        }
        line[p++] = ')';
    }
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(3 * CELL_H), line, fg, bg);
    if (pk_phase == 0) {
        /* discard marks under the player's cards */
        char marks[64];
        size_t q = 0;
        const char *mp = "     ";
        while (*mp != '\0' && q + 1 < sizeof(marks)) {
            marks[q++] = *mp++;
        }
        for (int i = 0; i < 5; i++) {
            marks[q++] = pk_mark[i] ? 'X' : (char)('1' + i);
            marks[q++] = ' ';
            marks[q++] = ' ';
            if (cards_rank(pk_player[i]) == 10) {
                marks[q++] = ' ';
            }
        }
        marks[q] = '\0';
        draw_text_small(x0, y0 + (uint64_t)(4 * CELL_H), marks, acc,
                        bg);
        draw_text_small(x0, y0 + (uint64_t)(6 * CELL_H),
                        L("1-5 = mark discards, d = draw, n = new game", "1-5 = 捨て札を選ぶ、d = 引く、n = 新規"),
                        col_dim(), bg);
    } else {
        draw_text_small(x0, y0 + (uint64_t)(5 * CELL_H),
                        pk_result > 0   ? L("You win!", "あなたの勝ち!")
                        : pk_result < 0 ? L("CPU wins.", "CPUの勝ち")
                                        : L("Draw.", "引き分け"),
                        acc, bg);
        draw_text_small(x0, y0 + (uint64_t)(6 * CELL_H),
                        L("n = new game", "n = 新規ゲーム"), col_dim(), bg);
    }
    /* 図形のカード (C9)。CPU は対局中伏せ、あなたの
     * 捨て札マークは枠で示す。 */
    draw_card_row(x0, y0 + (uint64_t)(8 * CELL_H), pk_cpu, 5,
                  -1, 52);
    if (pk_phase == 0) {
        for (int i = 0; i < 5; i++) {
            draw_playing_card(x0 + (uint64_t)(i * 52),
                              y0 + (uint64_t)(8 * CELL_H),
                              pk_cpu[i], 0);
        }
    }
    draw_card_row(x0, y0 + (uint64_t)(8 * CELL_H) + 76,
                  pk_player, 5, -1, 52);
    if (pk_phase == 0) {
        for (int i = 0; i < 5; i++) {
            if (pk_mark[i]) {
                uint64_t mx = x0 + (uint64_t)(i * 52);
                uint64_t my = y0 + (uint64_t)(8 * CELL_H) + 76;
                fb_fill_rect(mx - 2, my - 2, PCARD_W + 4, 2, acc);
                fb_fill_rect(mx - 2, my + PCARD_H, PCARD_W + 4,
                             2, acc);
            }
        }
    }
}

/* ----- baccarat ----- */
static int bc_player[3];
static int bc_banker[3];
static int bc_pn, bc_bn;
static int bc_phase; /* 0 idle, 1 done */
static int bc_result; /* 1 player, -1 banker, 0 tie */

static void bc_new_game(void) {
    cards_shuffle_new();
    bc_pn = 0;
    bc_bn = 0;
    bc_player[bc_pn++] = cards_deck[cards_pos++];
    bc_banker[bc_bn++] = cards_deck[cards_pos++];
    bc_player[bc_pn++] = cards_deck[cards_pos++];
    bc_banker[bc_bn++] = cards_deck[cards_pos++];
    int pv = baccarat_value(bc_player, bc_pn);
    int bv = baccarat_value(bc_banker, bc_bn);
    bc_result = 0;
    if (pv < 8 && bv < 8) {
        int p3 = -1;
        if (baccarat_player_draws(pv)) {
            bc_player[bc_pn] = cards_deck[cards_pos++];
            p3 = baccarat_card_value(bc_player[bc_pn]);
            bc_pn++;
            pv = baccarat_value(bc_player, bc_pn);
        }
        if (baccarat_banker_draws(bv, p3)) {
            bc_banker[bc_bn++] = cards_deck[cards_pos++];
            bv = baccarat_value(bc_banker, bc_bn);
        }
    }
    bc_result = pv > bv ? 1 : (pv < bv ? -1 : 0);
    bc_phase = 1;
    cards_log_result("baccarat",
                     bc_result > 0   ? "player wins"
                     : bc_result < 0 ? "banker wins"
                                     : "tie");
}

static void draw_baccarat(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_window_bg();
    uint32_t acc = col_accent();
    uint64_t x0 = text_x();
    uint64_t y0 = text_y();
    draw_text_small(x0, y0, L("Cards - Baccarat", "カード - バカラ"), acc, bg);
    if (bc_phase == 0) {
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H),
                        L("Press n to deal.", "nで配る"), fg, bg);
        return;
    }
    char line[96];
    char hand[64];
    size_t p = 0;
    const char *pre = L("Banker: ", "バンカー: ");
    while (*pre != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *pre++;
    }
    cards_format_hand(bc_banker, bc_bn, hand, sizeof(hand));
    for (int i = 0; hand[i] != '\0' && p + 1 < sizeof(line); i++) {
        line[p++] = hand[i];
    }
    const char *mid = "  (";
    while (*mid != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *mid++;
    }
    line[p++] = (char)('0' + baccarat_value(bc_banker, bc_bn));
    line[p++] = ')';
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H), line, fg, bg);
    p = 0;
    const char *pp = L("Player: ", "プレイヤー: ");
    while (*pp != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *pp++;
    }
    cards_format_hand(bc_player, bc_pn, hand, sizeof(hand));
    for (int i = 0; hand[i] != '\0' && p + 1 < sizeof(line); i++) {
        line[p++] = hand[i];
    }
    const char *mid2 = "  (";
    while (*mid2 != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *mid2++;
    }
    line[p++] = (char)('0' + baccarat_value(bc_player, bc_pn));
    line[p++] = ')';
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(3 * CELL_H), line, fg, bg);
    draw_text_small(x0, y0 + (uint64_t)(5 * CELL_H),
                    bc_result > 0   ? L("Player wins!", "プレイヤーの勝ち!")
                    : bc_result < 0 ? L("Banker wins.", "バンカーの勝ち")
                                    : L("Tie.", "タイ (引き分け)"),
                    acc, bg);
    draw_text_small(x0, y0 + (uint64_t)(6 * CELL_H), L("n = deal again", "n = もう一度配る"),
                    col_dim(), bg);
    /* 図形のカード (C9)。 */
    draw_card_row(x0, y0 + (uint64_t)(8 * CELL_H), bc_banker,
                  bc_bn, -1, 52);
    draw_card_row(x0, y0 + (uint64_t)(8 * CELL_H) + 76, bc_player,
                  bc_pn, -1, 52);
}

/* ----- war ----- */
static int war_p[52];
static int war_c[52];
static int war_pn, war_cn;
static int war_last_p, war_last_c; /* last battle cards, -1 none */
static int war_phase; /* 0 idle, 1 playing, 2 over */
static int war_battles;

static int war_take(int *hand, int *n) {
    int c = hand[0];
    for (int i = 1; i < *n; i++) {
        hand[i - 1] = hand[i];
    }
    (*n)--;
    return c;
}

static void war_give(int *hand, int *n, int c) {
    hand[(*n)++] = c;
}

static void war_new_game(void) {
    cards_shuffle_new();
    war_pn = 0;
    war_cn = 0;
    for (int i = 0; i < 52; i++) {
        if (i % 2 == 0) {
            war_p[war_pn++] = cards_deck[i];
        } else {
            war_c[war_cn++] = cards_deck[i];
        }
    }
    war_last_p = -1;
    war_last_c = -1;
    war_battles = 0;
    war_phase = 1;
    cards_log_result("war", "new game");
}

static int war_rank_high(int card) {
    int r = cards_rank(card);
    return r == 1 ? 14 : r;
}

static void war_battle(void) {
    if (war_phase != 1 || war_pn == 0 || war_cn == 0) {
        return;
    }
    /* The pot accumulates through wars. */
    int pot[52];
    int potn = 0;
    int p = war_take(war_p, &war_pn);
    int c = war_take(war_c, &war_cn);
    pot[potn++] = p;
    pot[potn++] = c;
    war_last_p = p;
    war_last_c = c;
    for (;;) {
        int pr = war_rank_high(p);
        int cr = war_rank_high(c);
        if (pr != cr) {
            int *win_hand = pr > cr ? war_p : war_c;
            int *win_n = pr > cr ? &war_pn : &war_cn;
            for (int i = 0; i < potn; i++) {
                war_give(win_hand, win_n, pot[i]);
            }
            break;
        }
        /* war: three face-down each, then flip again */
        if (war_pn < 2 || war_cn < 2) {
            /* cannot fight a war: the side with cards
             * left takes the pot */
            int *win_hand = war_pn > war_cn ? war_p : war_c;
            int *win_n = war_pn > war_cn ? &war_pn : &war_cn;
            for (int i = 0; i < potn; i++) {
                war_give(win_hand, win_n, pot[i]);
            }
            break;
        }
        for (int i = 0; i < 3 && war_pn > 1; i++) {
            pot[potn++] = war_take(war_p, &war_pn);
        }
        for (int i = 0; i < 3 && war_cn > 1; i++) {
            pot[potn++] = war_take(war_c, &war_cn);
        }
        p = war_take(war_p, &war_pn);
        c = war_take(war_c, &war_cn);
        pot[potn++] = p;
        pot[potn++] = c;
        war_last_p = p;
        war_last_c = c;
    }
    war_battles++;
    if (war_pn == 0 || war_cn == 0 || war_battles >= 300) {
        war_phase = 2;
        cards_log_result("war", war_pn > war_cn   ? "you win"
                                : war_pn < war_cn ? "cpu wins"
                                                  : "draw");
    }
}

static void draw_war(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_window_bg();
    uint32_t acc = col_accent();
    uint64_t x0 = text_x();
    uint64_t y0 = text_y();
    draw_text_small(x0, y0, L("Cards - War", "カード - ウォー"), acc, bg);
    if (war_phase == 0) {
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H),
                        L("Press n for a new game.", "nで新しいゲーム"), fg, bg);
        return;
    }
    char line[96];
    size_t p = 0;
    const char *pre = L("CPU cards: ", "CPUのカード: ");
    while (*pre != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *pre++;
    }
    {
        char num[8];
        int ni = 0;
        int v = war_cn;
        char rev[8];
        int ri = 0;
        if (v == 0) {
            num[ni++] = '0';
        }
        while (v > 0) {
            rev[ri++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (ri > 0) {
            num[ni++] = rev[--ri];
        }
        num[ni] = '\0';
        for (int i = 0; num[i] != '\0' && p + 1 < sizeof(line); i++) {
            line[p++] = num[i];
        }
    }
    if (war_last_c >= 0) {
        char card[4];
        cards_format(war_last_c, card, sizeof(card));
        const char *mid = L("   last: ", "   直前: ");
        while (*mid != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *mid++;
        }
        for (int i = 0; card[i] != '\0' && p + 1 < sizeof(line); i++) {
            line[p++] = card[i];
        }
    }
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H), line, fg, bg);
    p = 0;
    const char *pp = L("You cards: ", "あなたのカード: ");
    while (*pp != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *pp++;
    }
    {
        char num[8];
        int ni = 0;
        int v = war_pn;
        char rev[8];
        int ri = 0;
        if (v == 0) {
            num[ni++] = '0';
        }
        while (v > 0) {
            rev[ri++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (ri > 0) {
            num[ni++] = rev[--ri];
        }
        num[ni] = '\0';
        for (int i = 0; num[i] != '\0' && p + 1 < sizeof(line); i++) {
            line[p++] = num[i];
        }
    }
    if (war_last_p >= 0) {
        char card[4];
        cards_format(war_last_p, card, sizeof(card));
        const char *mid = L("   last: ", "   直前: ");
        while (*mid != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *mid++;
        }
        for (int i = 0; card[i] != '\0' && p + 1 < sizeof(line); i++) {
            line[p++] = card[i];
        }
    }
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(3 * CELL_H), line, fg, bg);
    if (war_phase == 2) {
        draw_text_small(x0, y0 + (uint64_t)(5 * CELL_H),
                        war_pn > war_cn   ? L("You win the war!", "戦争に勝利!")
                        : war_pn < war_cn ? L("CPU wins the war.", "CPUが戦争に勝利")
                                          : L("A draw.", "引き分け"),
                        acc, bg);
    }
    draw_text_small(x0, y0 + (uint64_t)(6 * CELL_H),
                    L("f = flip a battle, n = new game", "f = 対戦、n = 新規ゲーム"), col_dim(), bg);
    /* 直前の対戦カードを大きく描く (C9)。 */
    if (war_last_c >= 0 && war_last_p >= 0) {
        draw_text_small(x0, y0 + (uint64_t)(8 * CELL_H),
                        L("CPU", "CPU"), col_dim(), bg);
        draw_playing_card(x0, y0 + (uint64_t)(9 * CELL_H),
                          war_last_c, 1);
        draw_text_small(x0 + 70, y0 + (uint64_t)(10 * CELL_H),
                        "VS", acc, bg);
        draw_playing_card(x0 + 110, y0 + (uint64_t)(9 * CELL_H),
                          war_last_p, 1);
        draw_text_small(x0 + 110, y0 + (uint64_t)(8 * CELL_H),
                        L("You", "あなた"), col_dim(), bg);
    }
}

/* ----- old maid ----- */
static int om_p[53];
static int om_c[53];
static int om_pn, om_cn;
static int om_phase; /* 0 idle, 1 your turn, 2 over */
static int om_result; /* 1 you win (cpu left with joker) */
static int om_sel; /* index into cpu hand to draw from */

static void om_new_game(void) {
    int deck[53];
    for (int i = 0; i < 52; i++) {
        deck[i] = i;
    }
    deck[52] = 52; /* joker */
    /* shuffle 53 with the game rng (xorshift in cards.c
     * works on 52; do a Fisher-Yates here with the seed) */
    uint32_t s = cards_seed();
    for (int i = 52; i > 0; i--) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        int j = (int)(s % (uint32_t)(i + 1));
        int t = deck[i];
        deck[i] = deck[j];
        deck[j] = t;
    }
    om_pn = 0;
    om_cn = 0;
    for (int i = 0; i < 53; i++) {
        if (i % 2 == 0) {
            om_p[om_pn++] = deck[i];
        } else {
            om_c[om_cn++] = deck[i];
        }
    }
    om_pn = oldmaid_discard_pairs(om_p, om_pn);
    om_cn = oldmaid_discard_pairs(om_c, om_cn);
    om_sel = 0;
    om_phase = 1;
    cards_log_result("oldmaid", "new game");
}

static void om_check_end(void) {
    if (om_pn == 0 || om_cn == 0) {
        om_phase = 2;
        /* Whoever still holds cards holds the joker:
         * empty hand = safe. If you are empty you win
         * unless the cpu is also empty (impossible). */
        om_result = om_pn == 0 ? 1 : 0;
        cards_log_result("oldmaid",
                         om_result ? "you win" : "cpu wins");
    }
}

static void om_cpu_draw(void) {
    if (om_phase != 1 || om_pn == 0) {
        return;
    }
    uint32_t s = cards_seed();
    int idx = (int)(s % (uint32_t)om_pn);
    int card = om_p[idx];
    for (int i = idx + 1; i < om_pn; i++) {
        om_p[i - 1] = om_p[i];
    }
    om_pn--;
    om_c[om_cn++] = card;
    om_cn = oldmaid_discard_pairs(om_c, om_cn);
    om_pn = oldmaid_discard_pairs(om_p, om_pn);
    if (om_sel >= om_cn) {
        om_sel = 0;
    }
    om_check_end();
}

static void om_player_draw(void) {
    if (om_phase != 1 || om_cn == 0) {
        return;
    }
    if (om_sel >= om_cn) {
        om_sel = 0;
    }
    int card = om_c[om_sel];
    for (int i = om_sel + 1; i < om_cn; i++) {
        om_c[i - 1] = om_c[i];
    }
    om_cn--;
    om_p[om_pn++] = card;
    om_pn = oldmaid_discard_pairs(om_p, om_pn);
    om_check_end();
    if (om_phase == 1) {
        om_cpu_draw();
    }
}

static void draw_oldmaid(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_window_bg();
    uint32_t acc = col_accent();
    uint64_t x0 = text_x();
    uint64_t y0 = text_y();
    draw_text_small(x0, y0, L("Cards - Old Maid", "カード - ババ抜き"), acc, bg);
    if (om_phase == 0) {
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H),
                        L("Press n for a new game.", "nで新しいゲーム"), fg, bg);
        return;
    }
    char line[128];
    size_t p = 0;
    const char *pre = L("CPU: ", "CPU: ");
    while (*pre != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *pre++;
    }
    for (int i = 0; i < om_cn && p + 2 < sizeof(line); i++) {
        line[p++] = i == om_sel ? '[' : ' ';
        line[p++] = '?';
        line[p++] = i == om_sel ? ']' : ' ';
    }
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H), line, fg, bg);
    p = 0;
    const char *pp = L("You: ", "あなた: ");
    while (*pp != '\0' && p + 1 < sizeof(line)) {
        line[p++] = *pp++;
    }
    char hand[96];
    cards_format_hand(om_p, om_pn, hand, sizeof(hand));
    for (int i = 0; hand[i] != '\0' && p + 1 < sizeof(line); i++) {
        line[p++] = hand[i];
    }
    /* the joker shows as JOKER in cards_format? it does
     * not know 52; mark it here */
    line[p] = '\0';
    draw_text_small(x0, y0 + (uint64_t)(3 * CELL_H), line, fg, bg);
    if (om_phase == 2) {
        draw_text_small(x0, y0 + (uint64_t)(5 * CELL_H),
                        om_result ? L("CPU is left with the joker. You win!", "CPUにジョーカーが残りました。あなたの勝ち!")
                                  : L("You are left with the joker. CPU wins.", "あなたにジョーカーが残りました。CPUの勝ち"),
                        acc, bg);
    } else {
        draw_text_small(x0, y0 + (uint64_t)(5 * CELL_H),
                        L("Left/Right = choose a CPU card, d = draw it", "左右 = CPUのカードを選ぶ、d = 引く"),
                        col_dim(), bg);
    }
    draw_text_small(x0, y0 + (uint64_t)(6 * CELL_H), L("n = new game", "n = 新規ゲーム"),
                    col_dim(), bg);
    /* 図形のカード (C9): CPU は裏向きの列 (選択枠つき)、
     * あなたは表向きの列。枚数が多いときは重ねる。 */
    {
        int step = om_cn > 12 ? 26 : 52;
        for (int i = 0; i < om_cn; i++) {
            uint64_t cx = x0 + (uint64_t)(i * step);
            uint64_t cy = y0 + (uint64_t)(8 * CELL_H);
            draw_playing_card(cx, cy, 0, 0);
            if (i == om_sel && om_phase == 1) {
                fb_fill_rect(cx - 2, cy - 2, PCARD_W + 4, 2,
                             acc);
                fb_fill_rect(cx - 2, cy + PCARD_H, PCARD_W + 4,
                             2, acc);
            }
        }
        int pstep = om_pn > 12 ? 26 : 52;
        draw_card_row(x0, y0 + (uint64_t)(8 * CELL_H) + 76, om_p,
                      om_pn, -1, pstep);
    }
}

/* ----- sevens ----- */
static int sv_hand[4][13];
static int sv_n[4];
static int sv_lo[4];
static int sv_hi[4];
static int sv_pass[4];
static int sv_out[4];
static int sv_turn; /* 0 = you, 1-3 = cpu */
static int sv_phase; /* 0 idle, 1 playing, 2 over */
static int sv_sel;
static int sv_winner; /* player index, -1 none yet */

static void sv_new_game(void) {
    cards_shuffle_new();
    for (int pl = 0; pl < 4; pl++) {
        sv_n[pl] = 0;
        sv_pass[pl] = 0;
        sv_out[pl] = 0;
    }
    for (int i = 0; i < 52; i++) {
        int pl = i % 4;
        sv_hand[pl][sv_n[pl]++] = cards_deck[i];
    }
    for (int s = 0; s < 4; s++) {
        sv_lo[s] = 0;
        sv_hi[s] = 0;
    }
    /* The holder of the 7 of diamonds (suit 2, rank 7:
     * card 2*13+6 = 32) opens with it. */
    int starter = 0;
    for (int pl = 0; pl < 4; pl++) {
        for (int i = 0; i < sv_n[pl]; i++) {
            if (sv_hand[pl][i] == 32) {
                starter = pl;
                /* remove and place it */
                for (int k = i + 1; k < sv_n[pl]; k++) {
                    sv_hand[pl][k - 1] = sv_hand[pl][k];
                }
                sv_n[pl]--;
                sevens_place(sv_lo, sv_hi, 32);
            }
        }
    }
    sv_turn = (starter + 1) % 4;
    sv_sel = 0;
    sv_winner = -1;
    sv_phase = 1;
    cards_log_result("sevens", "new game");
}

static void sv_remove(int pl, int idx) {
    for (int k = idx + 1; k < sv_n[pl]; k++) {
        sv_hand[pl][k - 1] = sv_hand[pl][k];
    }
    sv_n[pl]--;
}

static void sv_finish_check(void) {
    for (int pl = 0; pl < 4; pl++) {
        if (sv_n[pl] == 0 && !sv_out[pl]) {
            sv_winner = pl;
            sv_phase = 2;
            cards_log_result("sevens",
                             pl == 0 ? "you win" : "cpu wins");
            return;
        }
    }
    /* everyone else out: the last one holding cards
     * loses, the first finisher already handled above */
    int active = 0;
    int last = -1;
    for (int pl = 0; pl < 4; pl++) {
        if (!sv_out[pl] && sv_n[pl] > 0) {
            active++;
            last = pl;
        }
    }
    if (active <= 1 && last >= 0) {
        sv_phase = 2;
        sv_winner = -2; /* `last` lost */
        cards_log_result("sevens",
                         last == 0 ? "cpu wins" : "you win");
    }
}

static void sv_cpu_turn(int pl) {
    /* play the first playable card; else pass (3 passes
     * = out, remaining cards are laid on the table) */
    for (int i = 0; i < sv_n[pl]; i++) {
        if (sevens_playable(sv_lo, sv_hi, sv_hand[pl][i])) {
            sevens_place(sv_lo, sv_hi, sv_hand[pl][i]);
            sv_remove(pl, i);
            return;
        }
    }
    sv_pass[pl]++;
    if (sv_pass[pl] >= 3) {
        sv_out[pl] = 1;
        for (int i = 0; i < sv_n[pl]; i++) {
            sevens_place(sv_lo, sv_hi, sv_hand[pl][i]);
        }
        sv_n[pl] = 0;
    }
}

static void sv_advance(void) {
    /* run cpu turns until it is the player's turn or
     * the game ends */
    int guard = 0;
    while (sv_phase == 1 && guard++ < 64) {
        sv_finish_check();
        if (sv_phase != 1) {
            return;
        }
        if (sv_turn == 0 && !sv_out[0]) {
            return;
        }
        int pl = sv_turn;
        sv_turn = (sv_turn + 1) % 4;
        if (sv_out[pl] || sv_n[pl] == 0) {
            continue;
        }
        if (pl != 0) {
            sv_cpu_turn(pl);
        }
    }
}

static void draw_sevens(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_window_bg();
    uint32_t acc = col_accent();
    uint64_t x0 = text_x();
    uint64_t y0 = text_y();
    draw_text_small(x0, y0, L("Cards - Sevens", "カード - 7並べ"), acc, bg);
    if (sv_phase == 0) {
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H),
                        L("Press n for a new game.", "nで新しいゲーム"), fg, bg);
        return;
    }
    /* table state: four suit rows */
    static const char suit_ch[4] = { 'S', 'H', 'D', 'C' };
    for (int s = 0; s < 4; s++) {
        char line[64];
        size_t p = 0;
        line[p++] = suit_ch[s];
        line[p++] = ':';
        line[p++] = ' ';
        if (sv_lo[s] == 0) {
            const char *none = "(none)";
            while (*none != '\0' && p + 1 < sizeof(line)) {
                line[p++] = *none++;
            }
        } else {
            for (int r = sv_lo[s]; r <= sv_hi[s]; r++) {
                if (r >= 10) {
                    line[p++] = '1';
                    line[p++] = (char)('0' + r % 10);
                } else if (r == 1) {
                    line[p++] = 'A';
                } else if (r == 11) {
                    line[p++] = 'J';
                } else if (r == 12) {
                    line[p++] = 'Q';
                } else if (r == 13) {
                    line[p++] = 'K';
                } else {
                    line[p++] = (char)('0' + r);
                }
                line[p++] = ' ';
            }
        }
        line[p] = '\0';
        draw_text_small(x0, y0 + (uint64_t)((2 + s) * CELL_H), line, fg, bg);
    }
    /* cpu counts */
    {
        char line[96];
        size_t p = 0;
        const char *pre = L("CPU cards: ", "CPUのカード: ");
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        for (int pl = 1; pl < 4; pl++) {
            int v = sv_n[pl];
            if (v >= 10) {
                line[p++] = (char)('0' + v / 10);
            }
            line[p++] = (char)('0' + v % 10);
            line[p++] = ' ';
        }
        const char *mid = L(" passes(you): ", " パス(あなた): ");
        while (*mid != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *mid++;
        }
        line[p++] = (char)('0' + sv_pass[0]);
        line[p] = '\0';
        draw_text_small(x0, y0 + (uint64_t)(6 * CELL_H), line, fg, bg);
    }
    /* your hand with selection */
    {
        char line[128];
        size_t p = 0;
        const char *pre = L("You: ", "あなた: ");
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        for (int i = 0; i < sv_n[0]; i++) {
            char card[4];
            cards_format(sv_hand[0][i], card, sizeof(card));
            if (i == sv_sel) {
                line[p++] = '[';
            }
            for (int k = 0; card[k] != '\0' && p + 1 < sizeof(line);
                 k++) {
                line[p++] = card[k];
            }
            if (i == sv_sel) {
                line[p++] = ']';
            }
            line[p++] = ' ';
        }
        line[p] = '\0';
        draw_text_small(x0, y0 + (uint64_t)(7 * CELL_H), line, acc, bg);
    }
    if (sv_phase == 2) {
        const char *res = sv_winner == 0    ? L("You finished first. You win!", "最初に上がり! あなたの勝ち!")
                          : sv_winner == -2 ? (sv_out[0] || sv_n[0] > 0 ? L("Game over.", "ゲームオーバー") : L("You win!", "あなたの勝ち!"))
                                            : L("A CPU finished first.", "CPUが最初に上がりました");
        draw_text_small(x0, y0 + (uint64_t)(9 * CELL_H), res, acc,
                        bg);
    } else {
        draw_text_small(x0, y0 + (uint64_t)(9 * CELL_H),
                        L("Left/Right = select, Enter = play, p = pass (3 passes = out)", "左右 = 選択、Enter = 出す、p = パス (3回で失格)"),
                        col_dim(), bg);
    }
    draw_text_small(x0, y0 + (uint64_t)(10 * CELL_H), L("n = new game", "n = 新規ゲーム"),
                    col_dim(), bg);
    /* 盤面と手札を図形のカードで描く (C9)。 */
    if (sv_phase >= 1) {
        for (int s = 0; s < 4; s++) {
            uint64_t by = y0 + (uint64_t)(12 * CELL_H) +
                          (uint64_t)(s * 44);
            draw_suit(x0, by + 8, s, suit_color(s), 2);
            if (sv_lo[s] != 0) {
                for (int r = sv_lo[s]; r <= sv_hi[s]; r++) {
                    draw_mini_card(
                        x0 + 26 + (uint64_t)((r - 1) * 34), by,
                        s * 13 + (r - 1));
                }
            }
        }
        uint64_t hy = y0 + (uint64_t)(12 * CELL_H) + 4 * 44 + 8;
        int hstep = sv_n[0] > 12 ? 26 : 52;
        draw_card_row(x0, hy, sv_hand[0], sv_n[0], -1, hstep);
        if (sv_sel >= 0 && sv_sel < sv_n[0]) {
            uint64_t sx = x0 + (uint64_t)(sv_sel * hstep);
            fb_fill_rect(sx - 2, hy - 2, PCARD_W + 4, 2, acc);
            fb_fill_rect(sx - 2, hy + PCARD_H, PCARD_W + 4, 2,
                         acc);
        }
    }
}

/* ----- memory ----- */
#define MM_N 20
static int mm_card[MM_N];    /* rank 1-10, twice */
static int mm_state[MM_N];   /* 0 down, 1 up, 2 taken */
static int mm_score[2];
static int mm_turn;          /* 0 you, 1 cpu */
static int mm_first;         /* first flipped index or -1 */
static int mm_cursor;
static int mm_phase;         /* 0 idle, 1 playing, 2 over */
static int mm_known[MM_N];   /* cpu memory: rank or 0 */

static void mm_new_game(void) {
    int vals[MM_N];
    for (int i = 0; i < 10; i++) {
        vals[i * 2] = i + 1;
        vals[i * 2 + 1] = i + 1;
    }
    uint32_t s = cards_seed();
    for (int i = MM_N - 1; i > 0; i--) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        int j = (int)(s % (uint32_t)(i + 1));
        int t = vals[i];
        vals[i] = vals[j];
        vals[j] = t;
    }
    for (int i = 0; i < MM_N; i++) {
        mm_card[i] = vals[i];
        mm_state[i] = 0;
        mm_known[i] = 0;
    }
    mm_score[0] = 0;
    mm_score[1] = 0;
    mm_turn = 0;
    mm_first = -1;
    mm_cursor = 0;
    mm_phase = 1;
    cards_log_result("memory", "new game");
}

static void mm_reveal(int idx) {
    mm_state[idx] = 1;
    mm_known[idx] = mm_card[idx];
}

static int mm_over_check(void) {
    int taken = 0;
    for (int i = 0; i < MM_N; i++) {
        if (mm_state[i] == 2) {
            taken++;
        }
    }
    if (taken == MM_N) {
        mm_phase = 2;
        cards_log_result("memory",
                         mm_score[0] > mm_score[1]   ? "you win"
                         : mm_score[0] < mm_score[1] ? "cpu wins"
                                                     : "draw");
        return 1;
    }
    return 0;
}

static void mm_cpu_turn(void) {
    /* The CPU remembers every card it has seen (its own
     * flips and yours). It takes a known pair when it
     * has one; otherwise it flips an unknown card, then
     * its known mate or another unknown. A match keeps
     * the turn. */
    while (mm_phase == 1) {
        int a = -1, b = -1;
        for (int i = 0; i < MM_N && a < 0; i++) {
            if (mm_state[i] != 0 || mm_known[i] == 0) {
                continue;
            }
            for (int j = i + 1; j < MM_N; j++) {
                if (mm_state[j] == 0 &&
                    mm_known[j] == mm_known[i]) {
                    a = i;
                    b = j;
                    break;
                }
            }
        }
        if (a < 0) {
            /* flip an unknown card */
            for (int i = 0; i < MM_N; i++) {
                if (mm_state[i] == 0 && mm_known[i] == 0) {
                    a = i;
                    break;
                }
            }
            if (a < 0) {
                return;
            }
            mm_reveal(a);
            for (int j = 0; j < MM_N; j++) {
                if (j != a && mm_state[j] == 0 &&
                    mm_known[j] == mm_card[a]) {
                    b = j;
                    break;
                }
            }
            if (b < 0) {
                for (int j = 0; j < MM_N; j++) {
                    if (j != a && mm_state[j] == 0 &&
                        mm_known[j] == 0) {
                        b = j;
                        break;
                    }
                }
                if (b < 0) {
                    mm_state[a] = 0;
                    return;
                }
                mm_reveal(b);
            }
        }
        if (mm_card[a] == mm_card[b]) {
            mm_state[a] = 2;
            mm_state[b] = 2;
            mm_known[a] = 0;
            mm_known[b] = 0;
            mm_score[1]++;
            if (mm_over_check()) {
                return;
            }
            /* match: cpu goes again */
        } else {
            mm_state[a] = 0;
            mm_state[b] = 0;
            return;
        }
    }
}

static void mm_player_flip(void) {
    int idx = mm_cursor;
    if (mm_state[idx] != 0) {
        return;
    }
    mm_reveal(idx);
    if (mm_first < 0) {
        mm_first = idx;
        return;
    }
    int a = mm_first;
    mm_first = -1;
    if (mm_card[a] == mm_card[idx]) {
        mm_state[a] = 2;
        mm_state[idx] = 2;
        mm_known[a] = 0;
        mm_known[idx] = 0;
        mm_score[0]++;
        mm_over_check();
        /* match: you go again */
    } else {
        mm_state[a] = 0;
        mm_state[idx] = 0;
        mm_turn = 1;
        mm_cpu_turn();
        mm_turn = 0;
        mm_over_check();
    }
}

static void draw_memory(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_window_bg();
    uint32_t acc = col_accent();
    uint64_t x0 = text_x();
    uint64_t y0 = text_y();
    draw_text_small(x0, y0, L("Cards - Memory", "カード - 神経衰弱"), acc, bg);
    if (mm_phase == 0) {
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H),
                        L("Press n for a new game.", "nで新しいゲーム"), fg, bg);
        return;
    }
    /* 図形のカードのグリッド (C9)。数字カードは
     * ランクから作る (同じ数字は同じスートで対に見える)。 */
    for (int r = 0; r < 4; r++) {
        for (int cix = 0; cix < 5; cix++) {
            int i = r * 5 + cix;
            uint64_t cx = x0 + (uint64_t)(cix * 56);
            uint64_t cy = y0 + (uint64_t)(2 * CELL_H) +
                          (uint64_t)(r * 72);
            int cur = i == mm_cursor && mm_phase == 1;
            if (mm_state[i] == 2) {
                /* 取られた場所は薄い枠だけ残す。 */
                fb_fill_rect(cx, cy, PCARD_W, 1, col_dim());
                fb_fill_rect(cx, cy + PCARD_H - 1, PCARD_W, 1,
                             col_dim());
                fb_fill_rect(cx, cy, 1, PCARD_H, col_dim());
                fb_fill_rect(cx + PCARD_W - 1, cy, 1, PCARD_H,
                             col_dim());
            } else if (mm_state[i] == 1) {
                int v = mm_card[i];
                draw_playing_card(cx, cy,
                                  (v % 4) * 13 + (v - 1), 1);
            } else {
                draw_playing_card(cx, cy, 0, 0);
            }
            if (cur) {
                fb_fill_rect(cx - 3, cy - 3, PCARD_W + 6, 3,
                             acc);
                fb_fill_rect(cx - 3, cy + PCARD_H, PCARD_W + 6,
                             3, acc);
                fb_fill_rect(cx - 3, cy - 3, 3, PCARD_H + 6,
                             acc);
                fb_fill_rect(cx + PCARD_W, cy - 3, 3,
                             PCARD_H + 6, acc);
            }
        }
    }
    {
        char line[64];
        size_t p = 0;
        const char *pre = L("Pairs - you: ", "ペア - あなた: ");
        while (*pre != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *pre++;
        }
        line[p++] = (char)('0' + mm_score[0]);
        const char *mid = L("  cpu: ", "  CPU: ");
        while (*mid != '\0' && p + 1 < sizeof(line)) {
            line[p++] = *mid++;
        }
        line[p++] = (char)('0' + mm_score[1]);
        line[p] = '\0';
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H) + 4 * 72 + 10, line, fg, bg);
    }
    if (mm_phase == 2) {
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H) + 4 * 72 + 10 + CELL_H,
                        mm_score[0] > mm_score[1]   ? L("You win!", "あなたの勝ち!")
                        : mm_score[0] < mm_score[1] ? L("CPU wins.", "CPUの勝ち")
                                                    : L("Draw.", "引き分け"),
                        acc, bg);
    } else {
        draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H) + 4 * 72 + 10 + CELL_H,
                        L("Arrows = move, Enter = flip", "矢印 = 移動、Enter = めくる"), col_dim(),
                        bg);
    }
    draw_text_small(x0, y0 + (uint64_t)(2 * CELL_H) + 4 * 72 + 10 + 2 * CELL_H, L("n = new game", "n = 新規ゲーム"),
                    col_dim(), bg);
}

/* ----- menu + dispatch ----- */

static void draw_cards_menu(void) {
    uint32_t fg = col_text();
    uint32_t bg = col_window_bg();
    uint32_t acc = col_accent();
    uint64_t x0 = text_x();
    uint64_t y0 = text_y();
    draw_text_small(x0, y0, L("Cards - choose a game", "カード - ゲームを選んでください"), acc, bg);
    /* カード型タイル (C9): 各ゲームに代表カードを描く。 */
    static const int rep[8] = {0, 12, 0, 25, 9, 52, 6, 1};
    for (int g = 1; g <= 7; g++) {
        uint64_t tx = (uint64_t)cards_tile_x(g);
        uint64_t ty = (uint64_t)cards_tile_y(g);
        uint32_t face =
            gui_hover((int)tx, (int)ty, 190, 108) ? col_hover()
                                                  : col_title_bg();
        fb_fill_rect(tx, ty, 190, 108, face);
        fb_fill_rect(tx, ty, 190, 2, acc);
        draw_playing_card(tx + 36, ty + 10, rep[g], 1);
        draw_playing_card(tx + 98, ty + 10, (rep[g] + 7) % 52,
                          1);
        const char *nm = cards_game_label(g);
        uint64_t nw = gui_text_aa_w(nm, (uint32_t)aa_px_body());
        draw_text_small(tx + (190 - nw) / 2, ty + 82, nm, fg, face);
        char num[3];
        num[0] = (char)('0' + g);
        num[1] = '\0';
        draw_text_small(tx + 6, ty + 4, num, acc, face);
    }
    draw_text_small(x0, y0 + (uint64_t)(13 * CELL_H),
                    L("Press 1-7 or click a tile. Esc in a game returns here.", "1-7かタイルのクリックで開始。ゲーム中のEscでここへ戻ります"),
                    col_dim(), bg);
}

static void cards_select_game(int g) {
    cards_game = g;
    char buf[64];
    size_t p = 0;
    const char *pre = "cards: game ";
    while (*pre != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *pre++;
    }
    const char *nm = CARDS_GAME_NAMES[g];
    while (*nm != '\0' && p + 1 < sizeof(buf)) {
        buf[p++] = *nm++;
    }
    buf[p] = '\0';
    gui_log(buf);
    switch (g) {
    case 1:
        cards_phase = 0;
        break;
    case 2:
        pk_phase = 0;
        pk_new_game();
        break;
    case 3:
        bc_phase = 0;
        break;
    case 4:
        war_phase = 0;
        break;
    case 5:
        om_phase = 0;
        break;
    case 6:
        sv_phase = 0;
        break;
    case 7:
        mm_phase = 0;
        break;
    }
}

/* 内蔵版 cards_handle_key の移植 (再描画はループ側)。
 * Esc は内蔵版と同じくここでは扱わない (呼び出し側)。 */
static void cards_handle_key(int c) {
    if (cards_game == 0) {
        if (c >= '1' && c <= '7') {
            cards_select_game(c - '0');
        }
        return;
    }
    switch (cards_game) {
    case 1: /* blackjack */
        if (c == 'n' || c == 'N') {
            cards_new_game();
        } else if (c == 'h' || c == 'H') {
            if (cards_phase == 1 && cards_player_n < 12 &&
                cards_pos < PRISM_DECK_SIZE) {
                cards_player[cards_player_n++] =
                    cards_deck[cards_pos++];
                if (cards_hand_value(cards_player,
                                     cards_player_n) > 21) {
                    cards_losses++;
                    cards_phase = 2;
                }
            }
        } else if (c == 's' || c == 'S') {
            if (cards_phase == 1) {
                cards_decide();
            }
        }
        break;
    case 2: /* poker */
        if (c == 'n' || c == 'N') {
            pk_new_game();
        } else if (pk_phase == 0 && c >= '1' && c <= '5') {
            pk_mark[c - '1'] = !pk_mark[c - '1'];
        } else if (pk_phase == 0 && (c == 'd' || c == 'D')) {
            pk_draw_cards();
        }
        break;
    case 3: /* baccarat */
        if (c == 'n' || c == 'N') {
            bc_new_game();
        }
        break;
    case 4: /* war */
        if (c == 'n' || c == 'N') {
            war_new_game();
        } else if (c == 'f' || c == 'F' || c == ' ') {
            war_battle();
        }
        break;
    case 5: /* old maid */
        if (c == 'n' || c == 'N') {
            om_new_game();
        } else if (c == KEY_LEFT) {
            if (om_sel > 0) {
                om_sel--;
            }
        } else if (c == KEY_RIGHT) {
            if (om_sel + 1 < om_cn) {
                om_sel++;
            }
        } else if (c == 'd' || c == 'D' || c == '\n' || c == '\r') {
            om_player_draw();
        }
        break;
    case 6: /* sevens */
        if (c == 'n' || c == 'N') {
            sv_new_game();
            sv_advance();
        } else if (sv_phase == 1 && sv_turn == 0) {
            if (c == KEY_LEFT) {
                if (sv_sel > 0) {
                    sv_sel--;
                }
            } else if (c == KEY_RIGHT) {
                if (sv_sel + 1 < sv_n[0]) {
                    sv_sel++;
                }
            } else if (c == '\n' || c == '\r') {
                if (sv_sel < sv_n[0] &&
                    sevens_playable(sv_lo, sv_hi,
                                    sv_hand[0][sv_sel])) {
                    sevens_place(sv_lo, sv_hi, sv_hand[0][sv_sel]);
                    sv_remove(0, sv_sel);
                    if (sv_sel >= sv_n[0] && sv_sel > 0) {
                        sv_sel--;
                    }
                    sv_turn = 1;
                    sv_advance();
                }
            } else if (c == 'p' || c == 'P') {
                sv_pass[0]++;
                if (sv_pass[0] >= 3) {
                    sv_out[0] = 1;
                    for (int i = 0; i < sv_n[0]; i++) {
                        sevens_place(sv_lo, sv_hi, sv_hand[0][i]);
                    }
                    sv_n[0] = 0;
                }
                sv_turn = 1;
                sv_advance();
            }
        }
        break;
    case 7: /* memory */
        if (c == 'n' || c == 'N') {
            mm_new_game();
        } else if (mm_phase == 1) {
            if (c == KEY_LEFT) {
                if (mm_cursor > 0) {
                    mm_cursor--;
                }
            } else if (c == KEY_RIGHT) {
                if (mm_cursor + 1 < MM_N) {
                    mm_cursor++;
                }
            } else if (c == KEY_UP) {
                if (mm_cursor >= 5) {
                    mm_cursor -= 5;
                }
            } else if (c == KEY_DOWN) {
                if (mm_cursor + 5 < MM_N) {
                    mm_cursor += 5;
                }
            } else if (c == '\n' || c == '\r') {
                mm_player_flip();
            }
        }
        break;
    }
}

static void on_key(int c) {
    if (c == 0x1B) {
        /* Esc: ゲーム中ならメニューへ、メニューなら
         * 終了する (内蔵版の Esc の動きと同じ)。 */
        if (cards_game != 0) {
            cards_game = 0;
        } else {
            gui_exit(0);
        }
        return;
    }
    cards_handle_key(c);
}

static void on_click(int x, int y) {
    /* 内蔵版でクリックできるのはメニューのタイルだけ。 */
    if (cards_game != 0) {
        return;
    }
    for (int g = 1; g <= 7; g++) {
        if (x >= cards_tile_x(g) && x < cards_tile_x(g) + 190 &&
            y >= cards_tile_y(g) &&
            y < cards_tile_y(g) + 108) {
            cards_select_game(g);
            return;
        }
    }
}

static void draw(void) {
    gui_theme_refresh();
    gui_clear(g_theme.window_bg);
    switch (cards_game) {
    case 1:
        draw_blackjack();
        break;
    case 2:
        draw_poker();
        break;
    case 3:
        draw_baccarat();
        break;
    case 4:
        draw_war();
        break;
    case 5:
        draw_oldmaid();
        break;
    case 6:
        draw_sevens();
        break;
    case 7:
        draw_memory();
        break;
    default:
        draw_cards_menu();
        break;
    }
}

void app_main(void) {
    gui_log("cards: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        seed_mix++; /* 入力のタイミングも種に混ぜる */
        gui_theme_refresh();
        switch (ev.type) {
        case GUI_EV_KEY:
            on_key((int)ev.code);
            break;
        case GUI_EV_CLICK:
            on_click(ev.x, ev.y);
            break;
        default:
            break;
        }
        draw();
    }
}
