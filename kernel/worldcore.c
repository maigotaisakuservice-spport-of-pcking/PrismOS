/* PrismOS — 世界地図の純粋ロジック (実装) */
#include "worldcore.h"

static const world_country COUNTRIES[WORLD_COUNTRY_COUNT] = {
    {"Japan", "日本", "Tokyo", "東京", 357, 1397},
    {"China", "中国", "Beijing", "北京", 399, 1164},
    {"South Korea", "韓国", "Seoul", "ソウル", 375, 1270},
    {"India", "インド", "New Delhi", "ニューデリー", 286, 772},
    {"Thailand", "タイ", "Bangkok", "バンコク", 137, 1005},
    {"Vietnam", "ベトナム", "Hanoi", "ハノイ", 210, 1059},
    {"Indonesia", "インドネシア", "Jakarta", "ジャカルタ", -62, 1068},
    {"Philippines", "フィリピン", "Manila", "マニラ", 146, 1210},
    {"Malaysia", "マレーシア", "Kuala Lumpur", "クアラルンプール", 31, 1017},
    {"Singapore", "シンガポール", "Singapore", "シンガポール", 13, 1038},
    {"Myanmar", "ミャンマー", "Naypyidaw", "ネピドー", 197, 961},
    {"Bangladesh", "バングラデシュ", "Dhaka", "ダッカ", 238, 904},
    {"Pakistan", "パキスタン", "Islamabad", "イスラマバード", 337, 731},
    {"Nepal", "ネパール", "Kathmandu", "カトマンズ", 277, 853},
    {"Mongolia", "モンゴル", "Ulaanbaatar", "ウランバートル", 479, 1069},
    {"Russia", "ロシア", "Moscow", "モスクワ", 557, 376},
    {"Turkey", "トルコ", "Ankara", "アンカラ", 399, 328},
    {"Iran", "イラン", "Tehran", "テヘラン", 356, 514},
    {"Iraq", "イラク", "Baghdad", "バグダッド", 333, 444},
    {"Saudi Arabia", "サウジアラビア", "Riyadh", "リヤド", 246, 467},
    {"Israel", "イスラエル", "Jerusalem", "エルサレム", 317, 352},
    {"Egypt", "エジプト", "Cairo", "カイロ", 300, 312},
    {"Nigeria", "ナイジェリア", "Abuja", "アブジャ", 90, 74},
    {"Kenya", "ケニア", "Nairobi", "ナイロビ", -13, 368},
    {"Ethiopia", "エチオピア", "Addis Ababa", "アディスアベバ", 90, 387},
    {"South Africa", "南アフリカ", "Pretoria", "プレトリア", -257, 281},
    {"Morocco", "モロッコ", "Rabat", "ラバト", 340, -68},
    {"Algeria", "アルジェリア", "Algiers", "アルジェ", 367, 30},
    {"United Kingdom", "イギリス", "London", "ロンドン", 515, -1},
    {"France", "フランス", "Paris", "パリ", 488, 23},
    {"Germany", "ドイツ", "Berlin", "ベルリン", 525, 134},
    {"Italy", "イタリア", "Rome", "ローマ", 419, 125},
    {"Spain", "スペイン", "Madrid", "マドリード", 404, -37},
    {"Portugal", "ポルトガル", "Lisbon", "リスボン", 387, -91},
    {"Netherlands", "オランダ", "Amsterdam", "アムステルダム", 523, 49},
    {"Sweden", "スウェーデン", "Stockholm", "ストックホルム", 593, 181},
    {"Norway", "ノルウェー", "Oslo", "オスロ", 599, 107},
    {"Finland", "フィンランド", "Helsinki", "ヘルシンキ", 601, 249},
    {"Poland", "ポーランド", "Warsaw", "ワルシャワ", 522, 210},
    {"Ukraine", "ウクライナ", "Kyiv", "キーウ", 504, 305},
    {"Greece", "ギリシャ", "Athens", "アテネ", 379, 237},
    {"Canada", "カナダ", "Ottawa", "オタワ", 454, -756},
    {"United States", "アメリカ", "Washington", "ワシントン", 389, -770},
    {"Mexico", "メキシコ", "Mexico City", "メキシコシティ", 194, -991},
    {"Brazil", "ブラジル", "Brasilia", "ブラジリア", -157, -479},
    {"Argentina", "アルゼンチン", "Buenos Aires", "ブエノスアイレス", -346, -584},
    {"Chile", "チリ", "Santiago", "サンティアゴ", -334, -706},
    {"Peru", "ペルー", "Lima", "リマ", -120, -770},
    {"Colombia", "コロンビア", "Bogota", "ボゴタ", 47, -740},
    {"Australia", "オーストラリア", "Canberra", "キャンベラ", -352, 1491},
    {"New Zealand", "ニュージーランド", "Wellington", "ウェリントン", -412, 1747},
};

const world_country *world_get(int index) {
    if (index < 0 || index >= WORLD_COUNTRY_COUNT) {
        return &COUNTRIES[0];
    }
    return &COUNTRIES[index];
}

int world_count(void) {
    return WORLD_COUNTRY_COUNT;
}

static int lower_of(int c) {
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

int world_find(const char *query) {
    if (query == NULL || query[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < WORLD_COUNTRY_COUNT; i++) {
        const char *name = COUNTRIES[i].name_en;
        int j = 0;
        while (query[j] != '\0' && name[j] != '\0' &&
               lower_of((uint8_t)query[j]) ==
                   lower_of((uint8_t)name[j])) {
            j++;
        }
        if (query[j] == '\0') {
            return i;
        }
    }
    return -1;
}

int world_lon_wrap(int dlon10) {
    while (dlon10 > 1800) {
        dlon10 -= 3600;
    }
    while (dlon10 < -1800) {
        dlon10 += 3600;
    }
    return dlon10;
}

void world_project(int lon10, int lat10, int clon10, int clat10,
                   int scale, int *x, int *y) {
    int dlon = world_lon_wrap(lon10 - clon10);
    *x = dlon * scale / 100;
    *y = -(lat10 - clat10) * scale / 100;
}

/* 大陸の簡略輪郭 (経度,緯度 x10)。学習用の概形。 */
typedef struct {
    const int (*pts)[2];
    int n;
} world_poly;

static const int POLY_NAMERICA[][2] = {
    {-1680, 660}, {-1400, 700}, {-1250, 710}, {-1100, 680},
    {-950, 690}, {-850, 660}, {-800, 620}, {-650, 600},
    {-550, 520}, {-650, 450}, {-700, 420}, {-740, 400},
    {-760, 350}, {-810, 260}, {-840, 200}, {-870, 160},
    {-920, 150}, {-970, 160}, {-1050, 200}, {-1100, 240},
    {-1170, 330}, {-1240, 400}, {-1240, 480}, {-1320, 560},
    {-1500, 600}, {-1620, 580},
};
static const int POLY_SAMERICA[][2] = {
    {-780, 90}, {-720, 110}, {-620, 100}, {-520, 50},
    {-450, -20}, {-350, -80}, {-400, -150}, {-480, -260},
    {-520, -340}, {-580, -390}, {-650, -410}, {-680, -500},
    {-700, -540}, {-740, -500}, {-730, -370}, {-700, -200},
    {-750, -150}, {-800, -50},
};
static const int POLY_AFRICA[][2] = {
    {-170, 150}, {-100, 310}, {100, 370}, {300, 310},
    {350, 240}, {430, 120}, {510, 110}, {480, 0},
    {400, -100}, {360, -200}, {320, -290}, {200, -350},
    {170, -320}, {120, -180}, {90, -40}, {60, 40},
    {-80, 40}, {-170, 120},
};
static const int POLY_EUROPE[][2] = {
    {-90, 370}, {-20, 440}, {-50, 480}, {0, 500},
    {50, 580}, {100, 570}, {180, 560}, {210, 600},
    {250, 660}, {300, 700}, {400, 680}, {450, 600},
    {400, 520}, {300, 460}, {280, 410}, {230, 400},
    {190, 420}, {140, 440}, {100, 440}, {30, 430},
    {-20, 370},
};
static const int POLY_ASIA[][2] = {
    {300, 700}, {600, 690}, {900, 750}, {1200, 730},
    {1500, 700}, {1780, 660}, {1620, 600}, {1420, 500},
    {1300, 420}, {1220, 380}, {1200, 300}, {1080, 200},
    {1050, 90}, {1000, 60}, {980, 160}, {920, 220},
    {880, 220}, {800, 130}, {720, 200}, {660, 250},
    {570, 270}, {520, 290}, {480, 300}, {440, 290},
    {420, 380}, {360, 420}, {300, 460}, {400, 520},
    {450, 600},
};
static const int POLY_OCEANIA[][2] = {
    {1130, -220}, {1220, -170}, {1320, -110}, {1360, -120},
    {1420, -110}, {1460, -190}, {1500, -220}, {1530, -270},
    {1500, -370}, {1450, -380}, {1400, -380}, {1350, -350},
    {1290, -320}, {1180, -350}, {1150, -340},
};
static const int POLY_JAPAN[][2] = {
    {1300, 310}, {1330, 340}, {1370, 350}, {1400, 360},
    {1410, 400}, {1420, 430}, {1400, 440}, {1390, 380},
    {1350, 340}, {1310, 330},
};
static const int POLY_UK[][2] = {
    {-50, 500}, {-30, 530}, {-20, 580}, {-50, 580},
    {-80, 550}, {-50, 510},
};
static const int POLY_NZ[][2] = {
    {1670, -460}, {1720, -410}, {1780, -370}, {1760, -400},
    {1740, -410}, {1690, -460},
};

static const world_poly POLYS[] = {
    {POLY_NAMERICA, (int)(sizeof(POLY_NAMERICA) / sizeof(POLY_NAMERICA[0]))},
    {POLY_SAMERICA, (int)(sizeof(POLY_SAMERICA) / sizeof(POLY_SAMERICA[0]))},
    {POLY_AFRICA, (int)(sizeof(POLY_AFRICA) / sizeof(POLY_AFRICA[0]))},
    {POLY_EUROPE, (int)(sizeof(POLY_EUROPE) / sizeof(POLY_EUROPE[0]))},
    {POLY_ASIA, (int)(sizeof(POLY_ASIA) / sizeof(POLY_ASIA[0]))},
    {POLY_OCEANIA, (int)(sizeof(POLY_OCEANIA) / sizeof(POLY_OCEANIA[0]))},
    {POLY_JAPAN, (int)(sizeof(POLY_JAPAN) / sizeof(POLY_JAPAN[0]))},
    {POLY_UK, (int)(sizeof(POLY_UK) / sizeof(POLY_UK[0]))},
    {POLY_NZ, (int)(sizeof(POLY_NZ) / sizeof(POLY_NZ[0]))},
};

static int point_in_poly(const world_poly *p, int lon10, int lat10) {
    int inside = 0;
    for (int i = 0, j = p->n - 1; i < p->n; j = i++) {
        int xi = p->pts[i][0], yi = p->pts[i][1];
        int xj = p->pts[j][0], yj = p->pts[j][1];
        if ((yi > lat10) != (yj > lat10)) {
            /* 交点の経度を整数で比べる (分母の符号に注意)。 */
            int64_t num = (int64_t)(xj - xi) * (lat10 - yi);
            int den = yj - yi;
            int64_t lhs = (int64_t)(lon10 - xi) * den;
            if ((den > 0 && lhs < num) || (den < 0 && lhs > num)) {
                inside = !inside;
            }
        }
    }
    return inside;
}

int world_is_land(int lon10, int lat10) {
    for (size_t i = 0; i < sizeof(POLYS) / sizeof(POLYS[0]); i++) {
        if (point_in_poly(&POLYS[i], lon10, lat10)) {
            return 1;
        }
    }
    return 0;
}

int world_format_deg(int deg10, char *buf, size_t cap) {
    if (cap < 8) {
        return 0;
    }
    int p = 0;
    int v = deg10;
    if (v < 0) {
        buf[p++] = '-';
        v = -v;
    }
    int whole = v / 10;
    int frac = v % 10;
    char tmp[8];
    int t = 0;
    if (whole == 0) {
        tmp[t++] = '0';
    }
    while (whole > 0) {
        tmp[t++] = (char)('0' + whole % 10);
        whole /= 10;
    }
    while (t > 0) {
        buf[p++] = tmp[--t];
    }
    buf[p++] = '.';
    buf[p++] = (char)('0' + frac);
    buf[p] = '\0';
    return p;
}
