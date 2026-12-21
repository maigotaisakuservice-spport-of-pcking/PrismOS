/* PrismOS - weather core (pure logic). */
#include "weathercore.h"

static const weather_place PLACES[WEATHER_PLACES] = {
    {"Tokyo", "東京", 356800, 1396900},
    {"Osaka", "大阪", 346900, 1355000},
    {"Sapporo", "札幌", 430600, 1413500},
    {"Fukuoka", "福岡", 335900, 1304000},
    {"London", "ロンドン", 515100, -1300},
    {"New York", "ニューヨーク", 407100, -740100},
};

const weather_place *weather_place_at(int index) {
    if (index < 0 || index >= WEATHER_PLACES) return NULL;
    return &PLACES[index];
}

/* Find "key" at or after pos; return offset just past the
 * following ':' or -1. */
static long find_key(const char *s, size_t len, size_t pos,
                     const char *key) {
    size_t klen = 0;
    while (key[klen] != '\0') klen++;
    for (size_t i = pos; i + klen + 2 <= len; i++) {
        if (s[i] != '"') continue;
        size_t j = 0;
        while (j < klen && s[i + 1 + j] == key[j]) j++;
        if (j != klen || s[i + 1 + klen] != '"') continue;
        size_t p = i + 2 + klen;
        while (p < len && (s[p] == ' ' || s[p] == ':')) {
            if (s[p] == ':') return (long)(p + 1);
            p++;
        }
    }
    return -1;
}

/* Parse a JSON number as x10 (one decimal kept, rounded). */
static int parse_num10(const char *s, size_t len, size_t pos,
                       int *out) {
    while (pos < len && s[pos] == ' ') pos++;
    int sign = 1;
    if (pos < len && s[pos] == '-') {
        sign = -1;
        pos++;
    }
    long whole = 0;
    int digits = 0;
    while (pos < len && s[pos] >= '0' && s[pos] <= '9') {
        whole = whole * 10 + (s[pos] - '0');
        if (whole > 100000) return -1;
        digits++;
        pos++;
    }
    if (digits == 0) return -1;
    int frac10 = 0;
    if (pos < len && s[pos] == '.') {
        pos++;
        int place = 0;
        while (pos < len && s[pos] >= '0' && s[pos] <= '9') {
            if (place == 0) {
                frac10 = s[pos] - '0';
            } else if (place == 1 && s[pos] >= '5') {
                frac10++;
            }
            place++;
            pos++;
        }
    }
    *out = sign * (int)(whole * 10 + frac10);
    return 0;
}

static int field10(const char *s, size_t len, size_t pos,
                   const char *key, int *out) {
    long p = find_key(s, len, pos, key);
    if (p < 0) return -1;
    return parse_num10(s, len, (size_t)p, out);
}

/* Parse up to max numbers from a JSON array after key. */
static int array10(const char *s, size_t len, size_t pos,
                   const char *key, int *out, int max,
                   int scale10) {
    long p = find_key(s, len, pos, key);
    if (p < 0) return 0;
    size_t i = (size_t)p;
    while (i < len && s[i] != '[') i++;
    if (i >= len) return 0;
    i++;
    int n = 0;
    while (i < len && s[i] != ']' && n < max) {
        while (i < len &&
               (s[i] == ' ' || s[i] == ',')) {
            i++;
        }
        if (i >= len || s[i] == ']') break;
        int v;
        if (parse_num10(s, len, i, &v) != 0) break;
        out[n++] = scale10 ? v : v / 10;
        while (i < len && s[i] != ',' && s[i] != ']') i++;
    }
    return n;
}

int weather_parse(const char *json, size_t len,
                  weather_report *out) {
    if (json == NULL || out == NULL) return -1;
    out->valid = 0;
    out->temp10 = 0;
    out->humidity = -1;
    out->wind10 = -1;
    out->code = -1;
    out->days = 0;
    for (int i = 0; i < WEATHER_DAYS; i++) {
        out->day_max10[i] = 0;
        out->day_min10[i] = 0;
        out->day_code[i] = -1;
    }
    long cur = find_key(json, len, 0, "current");
    size_t base = cur < 0 ? 0 : (size_t)cur;
    if (field10(json, len, base, "temperature_2m",
                &out->temp10) != 0) {
        return -1;
    }
    int v;
    if (field10(json, len, base, "relative_humidity_2m",
                &v) == 0) {
        out->humidity = v / 10;
    }
    if (field10(json, len, base, "wind_speed_10m",
                &out->wind10) != 0) {
        out->wind10 = -1;
    }
    if (field10(json, len, base, "weather_code", &v) == 0) {
        out->code = v / 10;
    }
    long daily = find_key(json, len, 0, "daily");
    if (daily >= 0) {
        size_t d = (size_t)daily;
        int nmax = array10(json, len, d,
                           "temperature_2m_max",
                           out->day_max10, WEATHER_DAYS, 1);
        int nmin = array10(json, len, d,
                           "temperature_2m_min",
                           out->day_min10, WEATHER_DAYS, 1);
        int ncode = array10(json, len, d, "weather_code",
                            out->day_code, WEATHER_DAYS, 0);
        out->days = nmax;
        if (nmin < out->days) out->days = nmin;
        if (ncode < out->days) out->days = ncode;
    }
    out->valid = 1;
    return 0;
}

const char *weather_code_text(int code, int ja) {
    switch (code) {
    case 0: return ja ? "快晴" : "Clear sky";
    case 1: return ja ? "おおむね晴れ" : "Mainly clear";
    case 2: return ja ? "部分的に曇り" : "Partly cloudy";
    case 3: return ja ? "曇り" : "Overcast";
    case 45: case 48: return ja ? "霧" : "Fog";
    case 51: case 53: case 55:
        return ja ? "霧雨" : "Drizzle";
    case 56: case 57:
        return ja ? "着氷性の霧雨" : "Freezing drizzle";
    case 61: case 63: case 65:
        return ja ? "雨" : "Rain";
    case 66: case 67:
        return ja ? "着氷性の雨" : "Freezing rain";
    case 71: case 73: case 75: case 77:
        return ja ? "雪" : "Snow";
    case 80: case 81: case 82:
        return ja ? "にわか雨" : "Rain showers";
    case 85: case 86:
        return ja ? "にわか雪" : "Snow showers";
    case 95: return ja ? "雷雨" : "Thunderstorm";
    case 96: case 99:
        return ja ? "雹を伴う雷雨" : "Thunderstorm with hail";
    default: return ja ? "不明" : "Unknown";
    }
}

static int put_str(char *buf, size_t cap, size_t *pos,
                   const char *s) {
    while (*s != '\0') {
        if (*pos + 1 >= cap) return -1;
        buf[(*pos)++] = *s++;
    }
    return 0;
}

/* x10000 coordinate as "35.6800" / "-0.1300". */
static int put_coord(char *buf, size_t cap, size_t *pos,
                     int v10000) {
    int v = v10000;
    if (v < 0) {
        if (put_str(buf, cap, pos, "-") != 0) return -1;
        v = -v;
    }
    char tmp[24];
    int n = 0;
    int whole = v / 10000;
    int frac = v % 10000;
    char rev[12];
    int r = 0;
    if (whole == 0) rev[r++] = '0';
    while (whole > 0) {
        rev[r++] = (char)('0' + whole % 10);
        whole /= 10;
    }
    while (r > 0) tmp[n++] = rev[--r];
    tmp[n++] = '.';
    tmp[n++] = (char)('0' + frac / 1000);
    tmp[n++] = (char)('0' + (frac / 100) % 10);
    tmp[n++] = (char)('0' + (frac / 10) % 10);
    tmp[n++] = (char)('0' + frac % 10);
    tmp[n] = '\0';
    return put_str(buf, cap, pos, tmp);
}

int weather_build_url(int lat10000, int lon10000,
                      char *buf, size_t cap) {
    if (buf == NULL || cap < 2 || lat10000 < -900000 ||
        lat10000 > 900000 || lon10000 < -1800000 ||
        lon10000 > 1800000) {
        return -1;
    }
    size_t pos = 0;
    if (put_str(buf, cap, &pos,
                "https://api.open-meteo.com/v1/forecast"
                "?latitude=") != 0 ||
        put_coord(buf, cap, &pos, lat10000) != 0 ||
        put_str(buf, cap, &pos, "&longitude=") != 0 ||
        put_coord(buf, cap, &pos, lon10000) != 0 ||
        put_str(buf, cap, &pos,
                "&current=temperature_2m,"
                "relative_humidity_2m,weather_code,"
                "wind_speed_10m"
                "&daily=weather_code,temperature_2m_max,"
                "temperature_2m_min"
                "&forecast_days=3&timezone=auto") != 0) {
        return -1;
    }
    buf[pos] = '\0';
    return (int)pos;
}

int weather_parse_coord(const char *s, int *out10000) {
    if (s == NULL || out10000 == NULL) return -1;
    int sign = 1;
    if (*s == '-') {
        sign = -1;
        s++;
    }
    long whole = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9') {
        whole = whole * 10 + (*s - '0');
        if (whole > 180) return -1;
        digits++;
        s++;
    }
    if (digits == 0) return -1;
    long frac = 0;
    int scale = 1000;
    if (*s == '.') {
        s++;
        int fd = 0;
        while (*s >= '0' && *s <= '9' && fd < 4) {
            frac += (*s - '0') * scale;
            scale /= 10;
            fd++;
            s++;
        }
        if (fd == 0) return -1;
        while (*s >= '0' && *s <= '9') s++; /* extra digits */
    }
    if (*s != '\0') return -1;
    *out10000 = sign * (int)(whole * 10000 + frac);
    return 0;
}
