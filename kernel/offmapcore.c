/* PrismOS - offline map core (pure logic). */
#include "offmapcore.h"

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (src == NULL) src = "";
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void add_place(offmap_data *d, const char *name,
                      const char *ja, int lat100, int lon100) {
    if (d->place_count >= OFFMAP_PLACES_MAX) return;
    offmap_place *p = &d->places[d->place_count++];
    copy_str(p->name, sizeof(p->name), name);
    copy_str(p->name_ja, sizeof(p->name_ja), ja);
    p->lat100 = lat100;
    p->lon100 = lon100;
}

static void add_line(offmap_data *d, const int *latlon,
                     int points, int closed) {
    if (d->line_count >= OFFMAP_LINES_MAX) return;
    offmap_line *l = &d->lines[d->line_count++];
    l->count = 0;
    l->closed = closed;
    for (int i = 0; i < points && i < OFFMAP_POINTS_MAX; i++) {
        l->lat100[l->count] = latlon[i * 2];
        l->lon100[l->count] = latlon[i * 2 + 1];
        l->count++;
    }
}

void offmap_bundled(offmap_data *data) {
    if (data == NULL) return;
    data->place_count = 0;
    data->line_count = 0;
    data->bundled = 1;
    add_place(data, "Sapporo", "札幌", 4306, 14135);
    add_place(data, "Sendai", "仙台", 3827, 14087);
    add_place(data, "Tokyo", "東京", 3568, 13969);
    add_place(data, "Nagoya", "名古屋", 3518, 13691);
    add_place(data, "Kyoto", "京都", 3501, 13577);
    add_place(data, "Osaka", "大阪", 3469, 13550);
    add_place(data, "Hiroshima", "広島", 3439, 13246);
    add_place(data, "Fukuoka", "福岡", 3359, 13040);
    add_place(data, "Kagoshima", "鹿児島", 3159, 13056);
    add_place(data, "Naha", "那覇", 2621, 12768);
    /* Simplified island outlines (approximate lat/lon x100,
     * own drawing; not survey data). */
    static const int hokkaido[] = {
        4540, 14200, 4500, 14440, 4400, 14580, 4310, 14440,
        4240, 14370, 4230, 14260, 4250, 14140, 4310, 14040,
        4360, 14080, 4420, 14190};
    add_line(data, hokkaido, 10, 1);
    static const int honshu[] = {
        4120, 14140, 4050, 14190, 3930, 14195, 3830, 14150,
        3720, 14100, 3600, 14090, 3500, 14040, 3450, 13900,
        3460, 13740, 3450, 13600, 3410, 13520, 3420, 13420,
        3440, 13300, 3400, 13170, 3390, 13090, 3430, 13100,
        3450, 13220, 3470, 13360, 3510, 13480, 3550, 13580,
        3540, 13660, 3580, 13760, 3660, 13890, 3740, 13910,
        3850, 13980, 3970, 13990, 4050, 14040, 4120, 14040};
    add_line(data, honshu, 27, 1);
    static const int shikoku[] = {
        3420, 13460, 3410, 13410, 3400, 13350, 3380, 13290,
        3340, 13270, 3330, 13360, 3340, 13430, 3370, 13470};
    add_line(data, shikoku, 8, 1);
    static const int kyushu[] = {
        3390, 13090, 3370, 13040, 3340, 13020, 3300, 12980,
        3250, 13010, 3200, 13010, 3120, 13060, 3100, 13110,
        3220, 13170, 3290, 13190, 3350, 13170, 3370, 13120};
    add_line(data, kyushu, 12, 1);
    static const int okinawa[] = {
        2690, 12830, 2650, 12800, 2610, 12770, 2620, 12765,
        2660, 12790, 2690, 12825};
    add_line(data, okinawa, 6, 1);
}

static int parse_int_field(const char *s, size_t len) {
    size_t i = 0;
    int sign = 1;
    if (i < len && s[i] == '-') {
        sign = -1;
        i++;
    }
    int v = 0, digits = 0;
    for (; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
        v = v * 10 + (s[i] - '0');
        digits++;
    }
    return digits == 0 ? 0 : sign * v;
}

int offmap_parse(offmap_data *data, const char *buf,
                 size_t len) {
    if (data == NULL || buf == NULL) return -1;
    data->place_count = 0;
    data->line_count = 0;
    data->bundled = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t end = pos;
        while (end < len && buf[end] != '\n') end++;
        if (end - pos >= 2 && buf[pos] == 'P' &&
            buf[pos + 1] == '\t') {
            /* P name lat100 lon100 */
            const char *f[4];
            size_t fl[4];
            int nf = 0;
            size_t start = pos;
            for (size_t i = pos; i <= end && nf < 4; i++) {
                if (i == end || buf[i] == '\t') {
                    f[nf] = buf + start;
                    fl[nf] = i - start;
                    nf++;
                    start = i + 1;
                }
            }
            if (nf == 4 && fl[1] > 0) {
                char name[32];
                size_t m = fl[1] < sizeof(name) - 1
                               ? fl[1] : sizeof(name) - 1;
                for (size_t i = 0; i < m; i++) name[i] = f[1][i];
                name[m] = '\0';
                add_place(data, name, name,
                          parse_int_field(f[2], fl[2]),
                          parse_int_field(f[3], fl[3]));
            }
        } else if (end - pos >= 2 && buf[pos] == 'L' &&
                   buf[pos + 1] == '\t' &&
                   data->line_count < OFFMAP_LINES_MAX) {
            offmap_line *l = &data->lines[data->line_count];
            l->count = 0;
            l->closed = 1;
            size_t i = pos + 2;
            while (i < end && l->count < OFFMAP_POINTS_MAX) {
                size_t j = i;
                while (j < end && buf[j] != ',') j++;
                if (j >= end) break;
                int lat = parse_int_field(buf + i, j - i);
                size_t k = j + 1;
                while (k < end && buf[k] != ';') k++;
                int lon = parse_int_field(buf + j + 1,
                                          k - j - 1);
                l->lat100[l->count] = lat;
                l->lon100[l->count] = lon;
                l->count++;
                i = k + 1;
            }
            if (l->count >= 2) data->line_count++;
        }
        pos = end + 1;
    }
    return data->place_count > 0 ? data->place_count : -1;
}

static char lower_c(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}

static int contains_ci(const char *hay, const char *needle) {
    if (needle[0] == '\0') return 1;
    for (size_t i = 0; hay[i] != '\0'; i++) {
        size_t j = 0;
        while (needle[j] != '\0' && hay[i + j] != '\0' &&
               lower_c(hay[i + j]) == lower_c(needle[j])) {
            j++;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

int offmap_search(const offmap_data *data, const char *query,
                  int *out, int out_max) {
    if (data == NULL || query == NULL) return 0;
    int n = 0;
    for (int i = 0; i < data->place_count; i++) {
        if (contains_ci(data->places[i].name, query)) {
            if (out != NULL && n < out_max) out[n] = i;
            n++;
        }
    }
    return n;
}

/* cos(latitude) x1000 for 0..90 degrees in 5-degree steps. */
static int cos1000(int lat100) {
    static const int table[19] = {
        1000, 996, 985, 966, 940, 906, 866, 819, 766, 707,
        643, 574, 500, 423, 342, 259, 174, 87, 0};
    int deg = lat100 < 0 ? -lat100 : lat100;
    deg /= 100;
    if (deg > 90) deg = 90;
    int idx = deg / 5;
    int rem = deg % 5;
    int a = table[idx];
    int b = idx < 18 ? table[idx + 1] : 0;
    return a + (b - a) * rem / 5;
}

void offmap_project(int lat100, int lon100,
                    int center_lat100, int center_lon100,
                    int scale, int w, int h, int *x, int *y) {
    /* scale: pixels per degree x100. dlat100 is degrees
     * x100, so pixels = dlat100 * scale / 10000. */
    int dlat = lat100 - center_lat100;
    int dlon = lon100 - center_lon100;
    int px = (int)((long)dlon * scale * cos1000(center_lat100)
                   / 10000000L);
    int py = (int)((long)dlat * scale / 10000L);
    *x = w / 2 + px;
    *y = h / 2 - py;
}
