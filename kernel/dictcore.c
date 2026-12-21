/* PrismOS — 辞書の純粋ロジック実装。
 * 単語データは自前で用意した基本語彙 (306 語)。 */
#include "dictcore.h"

static const struct { const char *en; const char *ja; }
    DICT[] = {
    {"apple", "りんご"}, {"banana", "バナナ"}, {"cat", "ねこ"},
    {"dog", "いぬ"}, {"bird", "とり"}, {"fish", "さかな"},
    {"horse", "うま"}, {"cow", "うし"}, {"pig", "ぶた"},
    {"sheep", "ひつじ"}, {"rabbit", "うさぎ"}, {"mouse", "ねずみ"},
    {"bear", "くま"}, {"lion", "ライオン"}, {"tiger", "とら"},
    {"elephant", "ぞう"}, {"monkey", "さる"}, {"snake", "へび"},
    {"frog", "かえる"}, {"butterfly", "ちょう"}, {"bee", "はち"},
    {"ant", "あり"}, {"spider", "くも"}, {"tree", "き"},
    {"flower", "はな"}, {"grass", "くさ"}, {"leaf", "はっぱ"},
    {"forest", "もり"}, {"mountain", "やま"}, {"river", "かわ"},
    {"sea", "うみ"}, {"lake", "みずうみ"}, {"island", "しま"},
    {"sky", "そら"}, {"cloud", "くも"}, {"rain", "あめ"},
    {"snow", "ゆき"}, {"wind", "かぜ"}, {"sun", "たいよう"},
    {"moon", "つき"}, {"star", "ほし"}, {"earth", "ちきゅう"},
    {"fire", "ひ"}, {"water", "みず"}, {"ice", "こおり"},
    {"stone", "いし"}, {"sand", "すな"}, {"house", "いえ"},
    {"room", "へや"}, {"door", "とびら"}, {"window", "まど"},
    {"table", "つくえ"}, {"chair", "いす"}, {"bed", "ベッド"},
    {"key", "かぎ"}, {"book", "ほん"}, {"pen", "ペン"},
    {"paper", "かみ"}, {"bag", "かばん"}, {"box", "はこ"},
    {"car", "くるま"}, {"bus", "バス"}, {"train", "でんしゃ"},
    {"bicycle", "じてんしゃ"}, {"ship", "ふね"}, {"airplane", "ひこうき"},
    {"road", "みち"}, {"bridge", "はし"}, {"town", "まち"},
    {"city", "とし"}, {"village", "むら"}, {"school", "がっこう"},
    {"hospital", "びょういん"}, {"station", "えき"}, {"shop", "みせ"},
    {"park", "こうえん"}, {"garden", "にわ"}, {"kitchen", "だいどころ"},
    {"bath", "ふろ"}, {"clock", "とけい"}, {"phone", "でんわ"},
    {"computer", "コンピューター"}, {"camera", "カメラ"}, {"music", "おんがく"},
    {"song", "うた"}, {"movie", "えいが"}, {"picture", "え"},
    {"letter", "てがみ"}, {"word", "ことば"}, {"name", "なまえ"},
    {"friend", "ともだち"}, {"family", "かぞく"}, {"father", "ちち"},
    {"mother", "はは"}, {"brother", "きょうだい"}, {"sister", "しまい"},
    {"child", "こども"}, {"man", "おとこ"}, {"woman", "おんな"},
    {"teacher", "せんせい"}, {"student", "せいと"}, {"doctor", "いしゃ"},
    {"farmer", "のうか"}, {"cook", "りょうりにん"}, {"driver", "うんてんしゅ"},
    {"morning", "あさ"}, {"night", "よる"}, {"today", "きょう"},
    {"tomorrow", "あした"}, {"yesterday", "きのう"}, {"week", "しゅう"},
    {"month", "つき"}, {"year", "とし"}, {"time", "じかん"},
    {"day", "ひ"}, {"hour", "じ"}, {"minute", "ふん"},
    {"spring", "はる"}, {"summer", "なつ"}, {"autumn", "あき"},
    {"winter", "ふゆ"}, {"food", "たべもの"}, {"bread", "パン"},
    {"rice", "こめ"}, {"egg", "たまご"}, {"milk", "ぎゅうにゅう"},
    {"tea", "おちゃ"}, {"coffee", "コーヒー"}, {"sugar", "さとう"},
    {"salt", "しお"}, {"meat", "にく"}, {"vegetable", "やさい"},
    {"fruit", "くだもの"}, {"cake", "ケーキ"}, {"soup", "スープ"},
    {"breakfast", "あさごはん"}, {"lunch", "ひるごはん"}, {"dinner", "ゆうごはん"},
    {"hand", "て"}, {"foot", "あし"}, {"head", "あたま"},
    {"eye", "め"}, {"ear", "みみ"}, {"nose", "はな"},
    {"mouth", "くち"}, {"hair", "かみ"}, {"heart", "こころ"},
    {"body", "からだ"}, {"face", "かお"}, {"finger", "ゆび"},
    {"arm", "うで"}, {"leg", "あし"}, {"back", "せなか"},
    {"red", "あか"}, {"blue", "あお"}, {"green", "みどり"},
    {"yellow", "きいろ"}, {"black", "くろ"}, {"white", "しろ"},
    {"brown", "ちゃいろ"}, {"pink", "ピンク"}, {"orange", "オレンジ"},
    {"purple", "むらさき"}, {"big", "おおきい"}, {"small", "ちいさい"},
    {"long", "ながい"}, {"short", "みじかい"}, {"new", "あたらしい"},
    {"old", "ふるい"}, {"good", "よい"}, {"bad", "わるい"},
    {"hot", "あつい"}, {"cold", "さむい"}, {"warm", "あたたかい"},
    {"cool", "すずしい"}, {"fast", "はやい"}, {"slow", "おそい"},
    {"high", "たかい"}, {"low", "ひくい"}, {"happy", "うれしい"},
    {"sad", "かなしい"}, {"strong", "つよい"}, {"weak", "よわい"},
    {"bright", "あかるい"}, {"dark", "くらい"}, {"easy", "かんたん"},
    {"difficult", "むずかしい"}, {"busy", "いそがしい"}, {"quiet", "しずか"},
    {"beautiful", "うつくしい"}, {"delicious", "おいしい"}, {"go", "いく"},
    {"come", "くる"}, {"see", "みる"}, {"hear", "きく"},
    {"speak", "はなす"}, {"read", "よむ"}, {"write", "かく"},
    {"eat", "たべる"}, {"drink", "のむ"}, {"sleep", "ねる"},
    {"wake", "おきる"}, {"walk", "あるく"}, {"run", "はしる"},
    {"swim", "およぐ"}, {"fly", "とぶ"}, {"sing", "うたう"},
    {"dance", "おどる"}, {"play", "あそぶ"}, {"work", "はたらく"},
    {"study", "べんきょうする"}, {"teach", "おしえる"}, {"learn", "まなぶ"},
    {"buy", "かう"}, {"sell", "うる"}, {"make", "つくる"},
    {"open", "あける"}, {"close", "しめる"}, {"start", "はじめる"},
    {"stop", "とまる"}, {"help", "たすける"}, {"love", "あいする"},
    {"like", "すき"}, {"want", "ほしい"}, {"know", "しる"},
    {"think", "かんがえる"}, {"live", "すむ"}, {"die", "しぬ"},
    {"born", "うまれる"}, {"meet", "あう"}, {"wait", "まつ"},
    {"find", "みつける"}, {"lose", "なくす"}, {"give", "あげる"},
    {"take", "とる"}, {"send", "おくる"}, {"receive", "うける"},
    {"ask", "きく"}, {"answer", "こたえる"}, {"call", "よぶ"},
    {"show", "みせる"}, {"use", "つかう"}, {"try", "ためす"},
    {"keep", "たもつ"}, {"let", "させる"}, {"begin", "はじまる"},
    {"seem", "みえる"}, {"talk", "はなす"}, {"turn", "まわる"},
    {"move", "うごく"}, {"believe", "しんじる"}, {"hold", "もつ"},
    {"bring", "もってくる"}, {"happen", "おこる"}, {"provide", "あたえる"},
    {"sit", "すわる"}, {"stand", "たつ"}, {"pay", "はらう"},
    {"include", "ふくむ"}, {"continue", "つづける"}, {"set", "おく"},
    {"change", "かえる"}, {"lead", "みちびく"}, {"understand", "わかる"},
    {"watch", "みまもる"}, {"follow", "したがう"}, {"create", "つくりだす"},
    {"allow", "ゆるす"}, {"add", "くわえる"}, {"spend", "つかう"},
    {"grow", "そだつ"}, {"win", "かつ"}, {"offer", "ていきょうする"},
    {"remember", "おぼえる"}, {"consider", "かんがえる"}, {"appear", "あらわれる"},
    {"serve", "つとめる"}, {"build", "たてる"}, {"stay", "とどまる"},
    {"fall", "おちる"}, {"cut", "きる"}, {"reach", "つく"},
    {"kill", "ころす"}, {"remain", "のこる"}, {"suggest", "ていあんする"},
    {"raise", "あげる"}, {"pass", "とおる"}, {"require", "もとめる"},
    {"report", "ほうこくする"}, {"decide", "きめる"}, {"pull", "ひく"},
    {"return", "かえる"}, {"explain", "せつめいする"}, {"hope", "のぞむ"},
    {"develop", "はってんさせる"}, {"carry", "はこぶ"}, {"break", "こわす"},
    {"agree", "さんせいする"}, {"support", "ささえる"}, {"hit", "うつ"},
    {"produce", "せいさんする"}, {"base", "もとづく"}, {"cover", "おおう"},
    {"catch", "つかまえる"}, {"draw", "えがく"}, {"choose", "えらぶ"},
};

#define DICT_N ((int)(sizeof(DICT) / sizeof(DICT[0])))

int dict_count(void) { return DICT_N; }
const char *dict_en(int i) {
    return i >= 0 && i < DICT_N ? DICT[i].en : NULL;
}
const char *dict_ja(int i) {
    return i >= 0 && i < DICT_N ? DICT[i].ja : NULL;
}

static int lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}
/* hay の中に needle があるか。戻り値 2=前方一致
 * 1=部分一致 0=なし。fold が真なら英字の大小無視。 */
static int match_kind(const char *hay, const char *needle,
                      int fold) {
    if (needle[0] == '\0') {
        return 2;
    }
    for (int start = 0; hay[start] != '\0'; start++) {
        int i = 0;
        while (needle[i] != '\0' && hay[start + i] != '\0') {
            int a = (unsigned char)hay[start + i];
            int b = (unsigned char)needle[i];
            if (fold) {
                a = lower(a);
                b = lower(b);
            }
            if (a != b) {
                break;
            }
            i++;
        }
        if (needle[i] == '\0') {
            return start == 0 ? 2 : 1;
        }
    }
    return 0;
}

int dict_search(const char *query, int mode, int *out,
                int cap) {
    int total = 0;
    int written = 0;
    for (int pass = 2; pass >= 1; pass--) {
        for (int i = 0; i < DICT_N; i++) {
            int k = 0;
            if (mode != DICT_SEARCH_JA) {
                int e = match_kind(DICT[i].en, query, 1);
                if (e > k) k = e;
            }
            if (mode != DICT_SEARCH_EN) {
                int j = match_kind(DICT[i].ja, query, 0);
                if (j > k) k = j;
            }
            if (k == pass) {
                if (written < cap) {
                    out[written++] = i;
                }
                total++;
            }
        }
    }
    return total;
}

static int word_copy(char *dst, const char *src, size_t len) {
    if (len == 0 || len >= DICT_WORD_MAX) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        dst[i] = src[i];
    }
    dst[len] = '\0';
    return 1;
}

int dict_user_parse(const char *text, size_t len,
                    char (*fav)[DICT_WORD_MAX], int fav_cap,
                    int *fav_n, char (*hist)[DICT_WORD_MAX],
                    int hist_cap, int *hist_n) {
    *fav_n = 0;
    *hist_n = 0;
    int read_lines = 0;
    size_t p = 0;
    while (p < len) {
        size_t start = p;
        while (p < len && text[p] != '\n') {
            p++;
        }
        size_t llen = p - start;
        if (p < len) {
            p++;
        }
        if (llen < 3 || text[start + 1] != ' ') {
            continue;
        }
        if (text[start] == 'F' && *fav_n < fav_cap) {
            if (word_copy(fav[*fav_n], text + start + 2,
                          llen - 2)) {
                (*fav_n)++;
                read_lines++;
            }
        } else if (text[start] == 'H' && *hist_n < hist_cap) {
            if (word_copy(hist[*hist_n], text + start + 2,
                          llen - 2)) {
                (*hist_n)++;
                read_lines++;
            }
        }
    }
    return read_lines;
}

static int put_s(char *buf, size_t cap, size_t *pos,
                 const char *s) {
    while (*s != '\0') {
        if (*pos + 1 >= cap) {
            return -1;
        }
        buf[(*pos)++] = *s++;
    }
    return 0;
}

int dict_user_write(const char (*fav)[DICT_WORD_MAX], int fav_n,
                    const char (*hist)[DICT_WORD_MAX],
                    int hist_n, char *buf, size_t cap) {
    size_t pos = 0;
    for (int i = 0; i < fav_n; i++) {
        if (put_s(buf, cap, &pos, "F ") != 0 ||
            put_s(buf, cap, &pos, fav[i]) != 0 ||
            put_s(buf, cap, &pos, "\n") != 0) {
            return -1;
        }
    }
    for (int i = 0; i < hist_n; i++) {
        if (put_s(buf, cap, &pos, "H ") != 0 ||
            put_s(buf, cap, &pos, hist[i]) != 0 ||
            put_s(buf, cap, &pos, "\n") != 0) {
            return -1;
        }
    }
    if (pos >= cap) {
        return -1;
    }
    buf[pos] = '\0';
    return (int)pos;
}

