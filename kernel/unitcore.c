/* PrismOS — 単位変換の純粋ロジック (85/110)。
 * 整数演算のみ。浮動小数点は使わない。 */
#include "unitcore.h"

static const unit_def LENGTH_UNITS[] = {
    {"mm", "millimeter", "ミリメートル", 1, 1000},
    {"cm", "centimeter", "センチメートル", 1, 100},
    {"m", "meter", "メートル", 1, 1},
    {"km", "kilometer", "キロメートル", 1000, 1},
    {"in", "inch", "インチ", 254, 10000},
    {"ft", "foot", "フィート", 3048, 10000},
    {"yd", "yard", "ヤード", 9144, 10000},
    {"mi", "mile", "マイル", 1609344, 1000},
};
static const unit_def MASS_UNITS[] = {
    {"mg", "milligram", "ミリグラム", 1, 1000},
    {"g", "gram", "グラム", 1, 1},
    {"kg", "kilogram", "キログラム", 1000, 1},
    {"t", "tonne", "トン", 1000000, 1},
    {"oz", "ounce", "オンス", 28349523125LL, 1000000000LL},
    {"lb", "pound", "ポンド", 45359237, 100000},
};
static const unit_def TEMP_UNITS[] = {
    {"C", "celsius", "摂氏", 1, 1},
    {"F", "fahrenheit", "華氏", 1, 1},
    {"K", "kelvin", "ケルビン", 1, 1},
};
static const unit_def AREA_UNITS[] = {
    {"cm2", "square centimeter", "平方センチメートル",
     1, 10000},
    {"m2", "square meter", "平方メートル", 1, 1},
    {"ha", "hectare", "ヘクタール", 10000, 1},
    {"km2", "square kilometer", "平方キロメートル",
     1000000, 1},
    {"acre", "acre", "エーカー", 40468564224LL, 10000000},
    {"tsubo", "tsubo", "坪", 400, 121},
};
static const unit_def VOLUME_UNITS[] = {
    {"mL", "milliliter", "ミリリットル", 1, 1000},
    {"L", "liter", "リットル", 1, 1},
    {"m3", "cubic meter", "立方メートル", 1000, 1},
    {"gal", "gallon (US)", "ガロン (米国)",
     3785411784LL, 1000000000LL},
    {"cup", "cup (JP 200mL)", "カップ (200mL)", 1, 5},
};
static const unit_def SPEED_UNITS[] = {
    {"m/s", "meter per second", "メートル毎秒", 1, 1},
    {"km/h", "kilometer per hour", "キロメートル毎時",
     5, 18},
    {"mph", "mile per hour", "マイル毎時", 44704, 100000},
    {"kn", "knot", "ノット", 463, 900},
};
static const unit_def TIME_UNITS[] = {
    {"ms", "millisecond", "ミリ秒", 1, 1000},
    {"s", "second", "秒", 1, 1},
    {"min", "minute", "分", 60, 1},
    {"h", "hour", "時間", 3600, 1},
    {"day", "day", "日", 86400, 1},
    {"week", "week", "週", 604800, 1},
};
static const unit_def DATA_UNITS[] = {
    {"B", "byte", "バイト", 1, 1},
    {"KB", "kilobyte", "キロバイト", 1000, 1},
    {"MB", "megabyte", "メガバイト", 1000000, 1},
    {"GB", "gigabyte", "ギガバイト", 1000000000LL, 1},
    {"TB", "terabyte", "テラバイト", 1000000000000LL, 1},
    {"KiB", "kibibyte", "キビバイト", 1024, 1},
    {"MiB", "mebibyte", "メビバイト", 1048576, 1},
    {"GiB", "gibibyte", "ギビバイト", 1073741824LL, 1},
};

typedef struct {
    const char *en;
    const char *ja;
    const unit_def *units;
    int count;
} category_def;

#define CAT(en, ja, arr) \
    {en, ja, arr, (int)(sizeof(arr) / sizeof(arr[0]))}
static const category_def CATEGORIES[UNIT_CAT_COUNT] = {
    CAT("Length", "長さ", LENGTH_UNITS),
    CAT("Mass", "重さ", MASS_UNITS),
    CAT("Temperature", "温度", TEMP_UNITS),
    CAT("Area", "面積", AREA_UNITS),
    CAT("Volume", "体積", VOLUME_UNITS),
    CAT("Speed", "速度", SPEED_UNITS),
    CAT("Time", "時間", TIME_UNITS),
    CAT("Data", "データ量", DATA_UNITS),
};

int unit_category_count(void) {
    return UNIT_CAT_COUNT;
}
const char *unit_category_name(int cat, int ja) {
    if (cat < 0 || cat >= UNIT_CAT_COUNT) return "";
    return ja ? CATEGORIES[cat].ja : CATEGORIES[cat].en;
}
int unit_count(int cat) {
    if (cat < 0 || cat >= UNIT_CAT_COUNT) return 0;
    return CATEGORIES[cat].count;
}
const unit_def *unit_get(int cat, int idx) {
    if (cat < 0 || cat >= UNIT_CAT_COUNT || idx < 0 ||
        idx >= CATEGORIES[cat].count) {
        return NULL;
    }
    return &CATEGORIES[cat].units[idx];
}

/* ---- 128 ビット補助 (符号なし) ---- */
typedef struct {
    uint64_t hi;
    uint64_t lo;
} u128;

static u128 mul_u64(uint64_t a, uint64_t b) {
    uint64_t a0 = a & 0xFFFFFFFFu, a1 = a >> 32;
    uint64_t b0 = b & 0xFFFFFFFFu, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1;
    uint64_t p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = p01 + (p00 >> 32);
    uint64_t carry = mid < p01 ? (1ULL << 32) : 0;
    mid += p10;
    if (mid < p10) {
        carry += (1ULL << 32);
    }
    u128 r;
    r.lo = (mid << 32) | (p00 & 0xFFFFFFFFu);
    r.hi = p11 + (mid >> 32) + carry;
    return r;
}

/* (a * b) / c を四捨五入で。桁あふれで -1。 */
static int mul_div_round(uint64_t a, uint64_t b, uint64_t c,
                         uint64_t *out) {
    if (c == 0) return -1;
    u128 p = mul_u64(a, b);
    uint64_t add = c / 2;
    p.lo += add;
    if (p.lo < add) {
        p.hi++;
    }
    u128 rem = {0, 0};
    u128 quo = {0, 0};
    for (int i = 127; i >= 0; i--) {
        rem.hi = (rem.hi << 1) | (rem.lo >> 63);
        rem.lo = (rem.lo << 1) |
                 (i >= 64 ? (p.hi >> (i - 64)) & 1u
                          : (p.lo >> i) & 1u);
        if (rem.hi > 0 || rem.lo >= c) {
            uint64_t before = rem.lo;
            rem.lo -= c;
            if (rem.lo > before) {
                rem.hi--;
            }
            if (i >= 64) {
                quo.hi |= 1ULL << (i - 64);
            } else {
                quo.lo |= 1ULL << i;
            }
        }
    }
    if (quo.hi != 0 || quo.lo > 9000000000000000000ULL) {
        return -1;
    }
    *out = quo.lo;
    return 0;
}

static int convert_temp(int from, int to, int64_t v,
                        int64_t *out) {
    int64_t c;
    if (from == 0) {
        c = v;
    } else if (from == 1) {
        int64_t d = v - 32 * UNIT_MICRO;
        int neg = d < 0;
        uint64_t r;
        if (mul_div_round(neg ? (uint64_t)-d : (uint64_t)d,
                          5, 9, &r) != 0) {
            return -1;
        }
        c = neg ? -(int64_t)r : (int64_t)r;
    } else {
        c = v - 273150000LL;
    }
    if (to == 0) {
        *out = c;
    } else if (to == 1) {
        int neg = c < 0;
        uint64_t r;
        if (mul_div_round(neg ? (uint64_t)-c : (uint64_t)c,
                          9, 5, &r) != 0) {
            return -1;
        }
        *out = (neg ? -(int64_t)r : (int64_t)r) +
               32 * UNIT_MICRO;
    } else {
        *out = c + 273150000LL;
    }
    return 0;
}

int unit_convert(int cat, int from, int to,
                 int64_t value_micro, int64_t *out_micro) {
    const unit_def *f = unit_get(cat, from);
    const unit_def *t = unit_get(cat, to);
    if (f == NULL || t == NULL || out_micro == NULL) {
        return -1;
    }
    if (cat == UNIT_CAT_TEMPERATURE) {
        return convert_temp(from, to, value_micro, out_micro);
    }
    /* 基準単位を経由する 2 段階換算 (中間も micro で
     * 四捨五入)。係数自体は有理数で正確。 */
    int neg = value_micro < 0;
    uint64_t v = neg ? (uint64_t)-value_micro
                     : (uint64_t)value_micro;
    uint64_t base;
    if (mul_div_round(v, (uint64_t)f->num,
                      (uint64_t)f->den, &base) != 0) {
        return -1;
    }
    uint64_t r;
    if (mul_div_round(base, (uint64_t)t->den,
                      (uint64_t)t->num, &r) != 0) {
        return -1;
    }
    *out_micro = neg ? -(int64_t)r : (int64_t)r;
    return 0;
}

int unit_parse(const char *s, int64_t *out_micro) {
    if (s == NULL || out_micro == NULL) return -1;
    while (*s == ' ' || *s == '\t') s++;
    int neg = 0;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    int64_t ip = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9') {
        if (ip > 900000000LL) return -1;
        ip = ip * 10 + (*s - '0');
        s++;
        digits++;
    }
    int64_t frac = 0;
    int64_t scale = 1;
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            if (scale <= 100000) {
                frac = frac * 10 + (*s - '0');
                scale *= 10;
            }
            s++;
            digits++;
        }
    }
    while (*s == ' ' || *s == '\t') s++;
    if (digits == 0 || *s != '\0') return -1;
    int64_t v = ip * UNIT_MICRO + frac * (UNIT_MICRO / scale);
    *out_micro = neg ? -v : v;
    return 0;
}

int unit_format(int64_t micro, char *buf, size_t cap) {
    char tmp[40];
    int i = 0;
    uint64_t u;
    if (micro < 0) {
        tmp[i++] = '-';
        u = (uint64_t)(-(micro + 1)) + 1u;
    } else {
        u = (uint64_t)micro;
    }
    uint64_t ip = u / (uint64_t)UNIT_MICRO;
    uint64_t frac = u % (uint64_t)UNIT_MICRO;
    char rev[24];
    int r = 0;
    if (ip == 0) {
        rev[r++] = '0';
    }
    while (ip > 0) {
        rev[r++] = (char)('0' + (int)(ip % 10u));
        ip /= 10u;
    }
    while (r > 0) {
        tmp[i++] = rev[--r];
    }
    if (frac > 0) {
        char fd[7];
        uint64_t f = frac;
        for (int k = 5; k >= 0; k--) {
            fd[k] = (char)('0' + (int)(f % 10u));
            f /= 10u;
        }
        fd[6] = '\0';
        int last = 5;
        while (last > 0 && fd[last] == '0') {
            fd[last--] = '\0';
        }
        tmp[i++] = '.';
        for (int k = 0; fd[k] != '\0'; k++) {
            tmp[i++] = fd[k];
        }
    }
    tmp[i] = '\0';
    size_t n = 0;
    while (tmp[n] != '\0' && n + 1 < cap) {
        buf[n] = tmp[n];
        n++;
    }
    if (cap > 0) {
        buf[n] = '\0';
    }
    return (int)n;
}
