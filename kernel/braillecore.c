/* PrismOS — 点字変換の純粋ロジック。
 * 規則と対応範囲は braillecore.h を参照。 */
#include "braillecore.h"

/* 母音 (ア・イ・ウ・エ・オ段) のセル: 1 / 1・2 /
 * 1・4 / 1・2・4 / 2・4 の点。 */
static const uint8_t vowel_mask[5] = {
    0x01, 0x03, 0x09, 0x0B, 0x0A,
};

/* 行: 0=ア 1=カ 2=サ 3=タ 4=ナ 5=ハ 6=マ 7=ラ。
 * 子音の点は カ=6、サ=5・6、タ=3・5、ナ=3、
 * ハ=3・6、マ=3・5・6、ラ=5。 */
#define ROW_COUNT 8
static const uint8_t row_mask[ROW_COUNT] = {
    0x00, 0x20, 0x30, 0x14, 0x04, 0x24, 0x34, 0x10,
};
static const uint32_t row_cp[ROW_COUNT][5] = {
    {0x3042, 0x3044, 0x3046, 0x3048, 0x304A}, /* あいうえお */
    {0x304B, 0x304D, 0x304F, 0x3051, 0x3053}, /* かきくけこ */
    {0x3055, 0x3057, 0x3059, 0x305B, 0x305D}, /* さしすせそ */
    {0x305F, 0x3061, 0x3064, 0x3066, 0x3068}, /* たちつてと */
    {0x306A, 0x306B, 0x306C, 0x306D, 0x306E}, /* なにぬねの */
    {0x306F, 0x3072, 0x3075, 0x3078, 0x307B}, /* はひふへほ */
    {0x307E, 0x307F, 0x3080, 0x3081, 0x3082}, /* まみむめも */
    {0x3089, 0x308A, 0x308B, 0x308C, 0x308D}, /* らりるれろ */
};
/* 濁音のある行 (カ・サ・タ・ハ) の濁音文字。
 * 無い行は 0。 */
static const uint32_t row_daku_cp[ROW_COUNT][5] = {
    {0, 0, 0, 0, 0},
    {0x304C, 0x304E, 0x3050, 0x3052, 0x3054}, /* がぎぐげご */
    {0x3056, 0x3058, 0x305A, 0x305C, 0x305E}, /* ざじずぜぞ */
    {0x3060, 0x3062, 0x3065, 0x3067, 0x3069}, /* だぢづでど */
    {0, 0, 0, 0, 0},
    {0x3070, 0x3073, 0x3076, 0x3079, 0x307C}, /* ばびぶべぼ */
    {0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0},
};
/* 半濁音はハ行のみ。 */
static const uint32_t row_handaku_cp[5] = {
    0x3071, 0x3074, 0x3077, 0x307A, 0x307D, /* ぱぴぷぺぽ */
};

/* 英字 a-z のセル (国際共通)。 */
static const uint8_t letter_mask[26] = {
    0x01, 0x03, 0x09, 0x19, 0x11, 0x0B, 0x1B, 0x13,
    0x0A, 0x1A, 0x05, 0x07, 0x0D, 0x1D, 0x15, 0x0F,
    0x1F, 0x17, 0x0E, 0x1E, 0x25, 0x27, 0x3A, 0x2D,
    0x3D, 0x35,
};
/* 数字 1-9・0 のセルは a-j と同じ。 */
static const uint8_t digit_mask[10] = {
    0x1A, 0x01, 0x03, 0x09, 0x19,
    0x11, 0x0B, 0x1B, 0x13, 0x0A,
}; /* [0]=0、[1]=1 ... [9]=9 */

static int is_digit_cell(uint8_t mask) {
    for (int i = 0; i < 10; i++) {
        if (digit_mask[i] == mask) {
            return 1;
        }
    }
    return 0;
}

static int letter_of_cell(uint8_t mask) {
    for (int i = 0; i < 26; i++) {
        if (letter_mask[i] == mask) {
            return i;
        }
    }
    return -1;
}

static int digit_of_cell(uint8_t mask) {
    for (int i = 0; i < 10; i++) {
        if (digit_mask[i] == mask) {
            return i;
        }
    }
    return -1;
}

/* かな 1 文字の情報。voice: 0=清音 1=濁音 2=半濁音。
 * 見つからなければ 0。 */
struct kana_info {
    int row;
    int vowel; /* 0..4 */
    int voice;
};

static int kana_lookup(uint32_t cp, struct kana_info *info) {
    for (int r = 0; r < ROW_COUNT; r++) {
        for (int v = 0; v < 5; v++) {
            if (row_cp[r][v] == cp) {
                info->row = r;
                info->vowel = v;
                info->voice = 0;
                return 1;
            }
            if (row_daku_cp[r][v] == cp && cp != 0) {
                info->row = r;
                info->vowel = v;
                info->voice = 1;
                return 1;
            }
        }
    }
    for (int v = 0; v < 5; v++) {
        if (row_handaku_cp[v] == cp) {
            info->row = 5;
            info->vowel = v;
            info->voice = 2;
            return 1;
        }
    }
    return 0;
}

static uint8_t kana_cell(int row, int vowel) {
    return (uint8_t)(row_mask[row] | vowel_mask[vowel]);
}

/* セルから清音かなを引く。無ければ 0。 */
static int kana_of_cell(uint8_t mask, int *row, int *vowel) {
    for (int r = 0; r < ROW_COUNT; r++) {
        for (int v = 0; v < 5; v++) {
            if (kana_cell(r, v) == mask) {
                *row = r;
                *vowel = v;
                return 1;
            }
        }
    }
    return 0;
}

/* UTF-8 を 1 文字読む。読んだバイト数を返し、
 * 不正なら 1 を返して cp に 0xFFFD を入れる。 */
static int utf8_decode(const char *s, uint32_t *cp) {
    const unsigned char *p = (const unsigned char *)s;
    if (p[0] < 0x80) {
        *cp = p[0];
        return 1;
    }
    if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(p[0] & 0x1F) << 6) |
              (uint32_t)(p[1] & 0x3F);
        return 2;
    }
    if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
        (p[2] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(p[0] & 0x0F) << 12) |
              ((uint32_t)(p[1] & 0x3F) << 6) |
              (uint32_t)(p[2] & 0x3F);
        return 3;
    }
    if ((p[0] & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 &&
        (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(p[0] & 0x07) << 18) |
              ((uint32_t)(p[1] & 0x3F) << 12) |
              ((uint32_t)(p[2] & 0x3F) << 6) |
              (uint32_t)(p[3] & 0x3F);
        return 4;
    }
    *cp = 0xFFFD;
    return 1;
}

/* cp を UTF-8 で書く。バイト数を返す (最大 4)。 */
static int utf8_encode(uint32_t cp, char *out) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* 入力文字の正規化: カタカナ→ひらがな、全角
 * ASCII→ASCII、全角空白→空白。 */
static uint32_t normalize_cp(uint32_t cp) {
    if (cp >= 0x30A1 && cp <= 0x30F6) {
        return cp - 0x60; /* ァ..ヶ → ぁ..ゖ */
    }
    if (cp >= 0xFF01 && cp <= 0xFF5E) {
        return cp - 0xFEE0;
    }
    if (cp == 0x3000) {
        return ' ';
    }
    return cp;
}

static int is_space_cp(uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' ||
           cp == '\r';
}

/* 小さい ゃゅょぇ の母音番号 (拗音用)。違えば -1。 */
static int small_yoon_vowel(uint32_t cp) {
    if (cp == 0x3083) return 0; /* ゃ */
    if (cp == 0x3085) return 2; /* ゅ */
    if (cp == 0x3047) return 3; /* ぇ */
    if (cp == 0x3087) return 4; /* ょ */
    return -1;
}

struct emitter {
    uint8_t *cells;
    int cap;
    int count;
    int overflow;
};

static void emit(struct emitter *e, uint8_t mask) {
    if (e->count >= e->cap) {
        e->overflow = 1;
        return;
    }
    e->cells[e->count++] = mask;
}

/* 記号のセル。対応外なら -1。ascii_punct が 1 の
 * ものは英字列の中でも英字列を継続する。 */
static int symbol_cell(uint32_t cp, int *ascii_punct,
                       int *space_after) {
    *ascii_punct = 0;
    *space_after = 0;
    switch (cp) {
    case 0x3001: /* 、 */
        *space_after = 1;
        return 0x30;
    case 0x3002: /* 。 */
        *space_after = 1;
        return 0x32;
    case 0x30FB: /* ・ */
        *space_after = 1;
        return 0x10;
    case 0x30FC: /* ー */
        return 0x12;
    case ',':
        *ascii_punct = 1;
        return 0x30;
    case '.':
        *ascii_punct = 1;
        return 0x32;
    case '?':
        *ascii_punct = 1;
        return 0x22;
    case '!':
        *ascii_punct = 1;
        return 0x16;
    case ';':
        *ascii_punct = 1;
        return 0x06;
    case '\'':
        *ascii_punct = 1;
        return 0x04;
    case '-':
        *ascii_punct = 1;
        return 0x24;
    default:
        return -1;
    }
}

/* その文字が最初に出すセル (数符の継続判定用)。
 * 分からなければ -1。 */
static int first_cell_of(uint32_t cp) {
    struct kana_info info;
    if (kana_lookup(cp, &info)) {
        if (info.voice == 1) return BRAILLE_CELL_DAKUTEN;
        if (info.voice == 2) return BRAILLE_CELL_HANDAKUTEN;
        return kana_cell(info.row, info.vowel);
    }
    int ap, sa;
    int sym = symbol_cell(cp, &ap, &sa);
    if (sym >= 0) {
        return sym;
    }
    if (cp == 0x3063) return 0x02; /* っ */
    if (cp == 0x3093) return 0x34; /* ん */
    if (cp == 0x308F || cp == 0x308E) return 0x04; /* わゎ */
    if (cp == 0x3092) return 0x14; /* を */
    if (cp == 0x3084 || cp == 0x3083) return 0x0C; /* やゃ */
    if (cp == 0x3086 || cp == 0x3085) return 0x2C; /* ゆゅ */
    if (cp == 0x3088 || cp == 0x3087) return 0x1C; /* よょ */
    return -1;
}

int braille_from_text(const char *utf8, uint8_t *cells,
                      int cap, int *unsupported) {
    if (unsupported != NULL) {
        *unsupported = 0;
    }
    if (utf8 == NULL || cells == NULL || cap < 0) {
        return -1;
    }
    /* 先にコードポイント列へ展開する (拗音と
     * マスあけの先読みのため)。 */
    static uint32_t cps[1024];
    int n = 0;
    const char *p = utf8;
    while (*p != '\0') {
        if (n >= 1024) {
            return -1;
        }
        uint32_t cp;
        int step = utf8_decode(p, &cp);
        cps[n++] = normalize_cp(cp);
        p += step;
    }
    struct emitter e;
    e.cells = cells;
    e.cap = cap;
    e.count = 0;
    e.overflow = 0;
    int foreign = 0; /* 英字列の中 */
    int number = 0;  /* 数符が有効 */
    for (int i = 0; i < n; i++) {
        uint32_t cp = cps[i];
        if (is_space_cp(cp)) {
            emit(&e, BRAILLE_CELL_BLANK);
            foreign = 0;
            number = 0;
            continue;
        }
        if (cp >= '0' && cp <= '9') {
            if (!number) {
                emit(&e, BRAILLE_CELL_NUMBER);
            }
            emit(&e, digit_mask[cp - '0']);
            number = 1;
            foreign = 0;
            continue;
        }
        if ((cp >= 'a' && cp <= 'z') ||
            (cp >= 'A' && cp <= 'Z')) {
            if (!foreign) {
                emit(&e, BRAILLE_CELL_FOREIGN);
            }
            foreign = 1;
            number = 0;
            if (cp >= 'A' && cp <= 'Z') {
                emit(&e, BRAILLE_CELL_CAPITAL);
                cp = cp - 'A' + 'a';
            }
            emit(&e, letter_mask[cp - 'a']);
            continue;
        }
        /* 数字間の小数点・位取りカンマは数符を続ける。 */
        if (number && (cp == '.' || cp == ',') &&
            i + 1 < n && cps[i + 1] >= '0' &&
            cps[i + 1] <= '9') {
            emit(&e, cp == '.' ? 0x32 : 0x02);
            continue;
        }
        int ascii_punct, space_after;
        int sym = symbol_cell(cp, &ascii_punct,
                              &space_after);
        if (sym >= 0 && ascii_punct && foreign) {
            emit(&e, (uint8_t)sym);
            number = 0;
            continue;
        }
        /* ここからかな・和文記号・未対応文字。
         * 数符の直後に数字セルと重なるかな (ア行・
         * ラ行) が来たら第一つなぎ符を挟む。 */
        if (number) {
            int first = first_cell_of(cp);
            if (first >= 0 && is_digit_cell((uint8_t)first)) {
                emit(&e, BRAILLE_CELL_TSUNAGI);
            }
            number = 0;
        }
        foreign = 0;
        struct kana_info info;
        if (kana_lookup(cp, &info)) {
            /* 拗音: イ段の子音かな + 小さい ゃゅょぇ。 */
            if (info.vowel == 1 && info.row != 0 &&
                i + 1 < n &&
                small_yoon_vowel(cps[i + 1]) >= 0) {
                int v = small_yoon_vowel(cps[i + 1]);
                if (info.voice == 1) {
                    emit(&e, BRAILLE_CELL_YOON_DAKU);
                } else if (info.voice == 2) {
                    emit(&e, BRAILLE_CELL_YOON_HANDAKU);
                } else {
                    emit(&e, BRAILLE_CELL_YOON);
                }
                emit(&e, kana_cell(info.row, v));
                i++;
                continue;
            }
            if (info.voice == 1) {
                emit(&e, BRAILLE_CELL_DAKUTEN);
            } else if (info.voice == 2) {
                emit(&e, BRAILLE_CELL_HANDAKUTEN);
            }
            emit(&e, kana_cell(info.row, info.vowel));
            continue;
        }
        if (sym >= 0) {
            emit(&e, (uint8_t)sym);
            if (space_after && i + 1 < n &&
                !is_space_cp(cps[i + 1])) {
                emit(&e, BRAILLE_CELL_BLANK);
            }
            continue;
        }
        switch (cp) {
        case 0x3063: /* っ */
            emit(&e, 0x02);
            break;
        case 0x3093: /* ん */
            emit(&e, 0x34);
            break;
        case 0x308F: /* わ */
        case 0x308E: /* ゎ */
            emit(&e, 0x04);
            break;
        case 0x3092: /* を */
            emit(&e, 0x14);
            break;
        case 0x3084: /* や */
        case 0x3083: /* ゃ (単独) */
            emit(&e, 0x0C);
            break;
        case 0x3086: /* ゆ */
        case 0x3085: /* ゅ (単独) */
            emit(&e, 0x2C);
            break;
        case 0x3088: /* よ */
        case 0x3087: /* ょ (単独) */
            emit(&e, 0x1C);
            break;
        case 0x3041: /* ぁ */
            emit(&e, vowel_mask[0]);
            break;
        case 0x3043: /* ぃ */
            emit(&e, vowel_mask[1]);
            break;
        case 0x3045: /* ぅ */
            emit(&e, vowel_mask[2]);
            break;
        case 0x3047: /* ぇ */
            emit(&e, vowel_mask[3]);
            break;
        case 0x3049: /* ぉ */
            emit(&e, vowel_mask[4]);
            break;
        case 0x3094: /* ゔ */
            emit(&e, BRAILLE_CELL_DAKUTEN);
            emit(&e, kana_cell(0, 2));
            break;
        case 0x3095: /* ゕ */
            emit(&e, kana_cell(1, 0));
            break;
        case 0x3096: /* ゖ */
            emit(&e, kana_cell(1, 3));
            break;
        case 0x3090: /* ゐ */
            emit(&e, vowel_mask[1]);
            break;
        case 0x3091: /* ゑ */
            emit(&e, vowel_mask[3]);
            break;
        default:
            /* 漢字など: 読みが分からないので変換不可。 */
            if (unsupported != NULL) {
                (*unsupported)++;
            }
            emit(&e, BRAILLE_CELL_UNKNOWN);
            break;
        }
    }
    if (e.overflow) {
        return -1;
    }
    return e.count;
}

struct writer {
    char *out;
    int cap;
    int len;
    int overflow;
};

static void write_cp(struct writer *w, uint32_t cp) {
    char buf[4];
    int step = utf8_encode(cp, buf);
    if (w->len + step >= w->cap) {
        w->overflow = 1;
        return;
    }
    for (int i = 0; i < step; i++) {
        w->out[w->len++] = buf[i];
    }
    w->out[w->len] = '\0';
}

int braille_to_text(const uint8_t *cells, int count,
                    char *out, int cap, int *unknown) {
    if (unknown != NULL) {
        *unknown = 0;
    }
    if (cells == NULL || out == NULL || cap <= 0 ||
        count < 0) {
        return -1;
    }
    struct writer w;
    w.out = out;
    w.cap = cap;
    w.len = 0;
    w.overflow = 0;
    out[0] = '\0';
    int foreign = 0;
    int number = 0;
    for (int i = 0; i < count; i++) {
        uint8_t mask = (uint8_t)(cells[i] & 0x3F);
        if (mask == BRAILLE_CELL_BLANK) {
            write_cp(&w, ' ');
            foreign = 0;
            number = 0;
            continue;
        }
        if (number) {
            int d = digit_of_cell(mask);
            if (d >= 0) {
                write_cp(&w, (uint32_t)('0' + d));
                continue;
            }
            if ((mask == 0x32 || mask == 0x02) &&
                i + 1 < count &&
                digit_of_cell((uint8_t)(cells[i + 1] &
                                        0x3F)) >= 0) {
                write_cp(&w, mask == 0x32 ? '.' : ',');
                continue;
            }
            if (mask == BRAILLE_CELL_TSUNAGI) {
                number = 0;
                continue; /* つなぎ符は文字にならない */
            }
            number = 0;
            /* そのまま通常解釈へ落ちる。 */
        }
        if (foreign) {
            if (mask == BRAILLE_CELL_CAPITAL &&
                i + 1 < count &&
                letter_of_cell((uint8_t)(cells[i + 1] &
                                         0x3F)) >= 0) {
                int li = letter_of_cell(
                    (uint8_t)(cells[i + 1] & 0x3F));
                write_cp(&w, (uint32_t)('A' + li));
                i++;
                continue;
            }
            int li = letter_of_cell(mask);
            if (li >= 0) {
                write_cp(&w, (uint32_t)('a' + li));
                continue;
            }
            if (mask == BRAILLE_CELL_NUMBER) {
                foreign = 0;
                number = 1;
                continue;
            }
            if (mask == 0x30) { write_cp(&w, ','); continue; }
            if (mask == 0x32) { write_cp(&w, '.'); continue; }
            if (mask == 0x22) { write_cp(&w, '?'); continue; }
            if (mask == 0x16) { write_cp(&w, '!'); continue; }
            if (mask == 0x06) { write_cp(&w, ';'); continue; }
            if (mask == 0x04) { write_cp(&w, '\''); continue; }
            if (mask == 0x24) { write_cp(&w, '-'); continue; }
            foreign = 0;
            /* そのまま通常解釈へ落ちる。 */
        }
        if (mask == BRAILLE_CELL_NUMBER) {
            number = 1;
            continue;
        }
        if (mask == BRAILLE_CELL_FOREIGN) {
            /* 次が英字セル (または大字符+英字) なら
             * 外字符、そうでなければ読点。 */
            uint8_t next = i + 1 < count
                               ? (uint8_t)(cells[i + 1] &
                                           0x3F)
                               : 0;
            uint8_t next2 = i + 2 < count
                                ? (uint8_t)(cells[i + 2] &
                                            0x3F)
                                : 0;
            if (letter_of_cell(next) >= 0 ||
                (next == BRAILLE_CELL_CAPITAL &&
                 letter_of_cell(next2) >= 0)) {
                foreign = 1;
                continue;
            }
            write_cp(&w, 0x3001); /* 、 */
            continue;
        }
        if (mask == BRAILLE_CELL_DAKUTEN) {
            int row, vowel;
            uint8_t next = i + 1 < count
                               ? (uint8_t)(cells[i + 1] &
                                           0x3F)
                               : 0;
            if (next == kana_cell(0, 2)) {
                write_cp(&w, 0x3094); /* ゔ */
                i++;
                continue;
            }
            if (kana_of_cell(next, &row, &vowel) &&
                row_daku_cp[row][vowel] != 0) {
                write_cp(&w, row_daku_cp[row][vowel]);
                i++;
                continue;
            }
            write_cp(&w, 0x30FB); /* ・ */
            continue;
        }
        if (mask == BRAILLE_CELL_HANDAKUTEN) {
            int row, vowel;
            uint8_t next = i + 1 < count
                               ? (uint8_t)(cells[i + 1] &
                                           0x3F)
                               : 0;
            if (kana_of_cell(next, &row, &vowel) &&
                row == 5) {
                write_cp(&w, row_handaku_cp[vowel]);
                i++;
                continue;
            }
            int li = letter_of_cell(next);
            if (li >= 0) {
                /* 外字符なしの大字符+英字も読む。 */
                write_cp(&w, (uint32_t)('A' + li));
                foreign = 1;
                i++;
                continue;
            }
            if (unknown != NULL) {
                (*unknown)++;
            }
            write_cp(&w, '?');
            continue;
        }
        if (mask == BRAILLE_CELL_YOON ||
            mask == BRAILLE_CELL_YOON_DAKU ||
            mask == BRAILLE_CELL_YOON_HANDAKU) {
            int row, vowel;
            uint8_t next = i + 1 < count
                               ? (uint8_t)(cells[i + 1] &
                                           0x3F)
                               : 0;
            int ok = kana_of_cell(next, &row, &vowel) &&
                     row != 0 && vowel != 1;
            uint32_t base = 0;
            if (ok && mask == BRAILLE_CELL_YOON) {
                base = row_cp[row][1];
            } else if (ok &&
                       mask == BRAILLE_CELL_YOON_DAKU &&
                       row_daku_cp[row][1] != 0) {
                base = row_daku_cp[row][1];
            } else if (ok &&
                       mask == BRAILLE_CELL_YOON_HANDAKU &&
                       row == 5) {
                base = row_handaku_cp[1];
            }
            if (base != 0) {
                static const uint32_t small_cp[5] = {
                    0x3083, 0, 0x3085, 0x3047, 0x3087,
                }; /* ゃ・ゅ・ぇ・ょ */
                write_cp(&w, base);
                write_cp(&w, small_cp[vowel]);
                i++;
                continue;
            }
            if (unknown != NULL) {
                (*unknown)++;
            }
            write_cp(&w, '?');
            continue;
        }
        int row, vowel;
        if (kana_of_cell(mask, &row, &vowel)) {
            write_cp(&w, row_cp[row][vowel]);
            continue;
        }
        switch (mask) {
        case 0x02: write_cp(&w, 0x3063); break; /* っ */
        case 0x34: write_cp(&w, 0x3093); break; /* ん */
        case 0x04: write_cp(&w, 0x308F); break; /* わ */
        case 0x14: write_cp(&w, 0x3092); break; /* を */
        case 0x0C: write_cp(&w, 0x3084); break; /* や */
        case 0x2C: write_cp(&w, 0x3086); break; /* ゆ */
        case 0x1C: write_cp(&w, 0x3088); break; /* よ */
        case 0x12: write_cp(&w, 0x30FC); break; /* ー */
        case 0x32: write_cp(&w, 0x3002); break; /* 。 */
        case 0x22: write_cp(&w, 0xFF1F); break; /* ？ */
        case 0x16: write_cp(&w, 0xFF01); break; /* ！ */
        case 0x06: write_cp(&w, ';'); break;
        case 0x24: write_cp(&w, '-'); break;
        default:
            if (unknown != NULL) {
                (*unknown)++;
            }
            write_cp(&w, '?');
            break;
        }
    }
    if (w.overflow) {
        return -1;
    }
    return w.len;
}

int braille_cell_dots(uint8_t mask, char *out, int cap) {
    if (out == NULL || cap <= 0) {
        return -1;
    }
    mask = (uint8_t)(mask & 0x3F);
    if (mask == 0) {
        const char *s = "blank";
        int len = 5;
        if (len >= cap) {
            return -1;
        }
        for (int i = 0; i < len; i++) {
            out[i] = s[i];
        }
        out[len] = '\0';
        return len;
    }
    int len = 0;
    for (int dot = 1; dot <= 6; dot++) {
        if ((mask & (1 << (dot - 1))) == 0) {
            continue;
        }
        int need = len == 0 ? 1 : 2;
        if (len + need >= cap) {
            return -1;
        }
        if (len > 0) {
            out[len++] = '-';
        }
        out[len++] = (char)('0' + dot);
    }
    out[len] = '\0';
    return len;
}

void braille_cell_unicode(uint8_t mask, char out[4]) {
    uint32_t cp = 0x2800u + (uint32_t)(mask & 0x3F);
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    out[3] = '\0';
}
