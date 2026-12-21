/* PrismOS - world clock core (pure logic).
 *
 * Daylight-saving transition instants are approximated in
 * UTC: US second Sunday of March 07:00 to first Sunday of
 * November 06:00; EU last Sunday of March 01:00 to last
 * Sunday of October 01:00; AU first Sunday of October
 * 16:00 (previous UTC day) to first Sunday of April
 * 16:00; NZ last Sunday of September 14:00 to first
 * Sunday of April 14:00. The guest UI states this scope.
 */
#include "wclockcore.h"

static const wclock_city CITIES[WCLOCK_CITIES] = {
    {"Tokyo", "東京", 540, WCLOCK_DST_NONE},
    {"Seoul", "ソウル", 540, WCLOCK_DST_NONE},
    {"Beijing", "北京", 480, WCLOCK_DST_NONE},
    {"Bangkok", "バンコク", 420, WCLOCK_DST_NONE},
    {"Delhi", "デリー", 330, WCLOCK_DST_NONE},
    {"Dubai", "ドバイ", 240, WCLOCK_DST_NONE},
    {"Moscow", "モスクワ", 180, WCLOCK_DST_NONE},
    {"Berlin", "ベルリン", 60, WCLOCK_DST_EU},
    {"London", "ロンドン", 0, WCLOCK_DST_EU},
    {"New York", "ニューヨーク", -300, WCLOCK_DST_US},
    {"Chicago", "シカゴ", -360, WCLOCK_DST_US},
    {"Denver", "デンバー", -420, WCLOCK_DST_US},
    {"Los Angeles", "ロサンゼルス", -480, WCLOCK_DST_US},
    {"Sydney", "シドニー", 600, WCLOCK_DST_AU},
    {"Auckland", "オークランド", 720, WCLOCK_DST_NZ},
};

const wclock_city *wclock_city_at(int index) {
    if (index < 0 || index >= WCLOCK_CITIES) return NULL;
    return &CITIES[index];
}

int wclock_city_index(const char *name_en) {
    if (name_en == NULL) return -1;
    for (int i = 0; i < WCLOCK_CITIES; i++) {
        const char *a = CITIES[i].name_en;
        const char *b = name_en;
        int same = 1;
        while (*a != '\0' && *b != '\0') {
            if (*a != *b) same = 0;
            a++;
            b++;
        }
        if (same && *a == '\0' && *b == '\0') return i;
    }
    return -1;
}

/* Days since 1970-01-01 for a civil date. */
static int64_t days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int mp = (m + 9) % 12;
    int doy = (153 * mp + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int *y, int *m,
                            int *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = (int)(z - era * 146097);
    int yoe = (doe - doe / 1460 + doe / 36524 -
               doe / 146096) / 365;
    int yy = yoe + (int)era * 400;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = yy + (*m <= 2);
}

/* Weekday of a day count: 0=Sunday. 1970-01-01 was Thu. */
static int weekday_of(int64_t days) {
    int w = (int)((days + 4) % 7);
    return w < 0 ? w + 7 : w;
}

/* Day-of-month of the n-th Sunday (n=1..4), or last (n=5). */
static int sunday_of_month(int y, int m, int n) {
    if (n == 5) {
        int nm = m == 12 ? 1 : m + 1;
        int ny = m == 12 ? y + 1 : y;
        int64_t last = days_from_civil(ny, nm, 1) - 1;
        int ly, lm, ld;
        civil_from_days(last, &ly, &lm, &ld);
        return ld - weekday_of(last);
    }
    int64_t first = days_from_civil(y, m, 1);
    int first_sunday = 1 + (7 - weekday_of(first)) % 7;
    return first_sunday + (n - 1) * 7;
}

static int64_t transition_epoch(int y, int m, int n_sunday,
                                int hour_utc) {
    int d = sunday_of_month(y, m, n_sunday);
    return days_from_civil(y, m, d) * 86400 +
           (int64_t)hour_utc * 3600;
}

static int dst_active(int rule, int64_t epoch) {
    int y, m, d;
    civil_from_days(epoch / 86400, &y, &m, &d);
    switch (rule) {
    case WCLOCK_DST_US:
        return epoch >= transition_epoch(y, 3, 2, 7) &&
               epoch < transition_epoch(y, 11, 1, 6);
    case WCLOCK_DST_EU:
        return epoch >= transition_epoch(y, 3, 5, 1) &&
               epoch < transition_epoch(y, 10, 5, 1);
    case WCLOCK_DST_AU:
        /* Southern hemisphere: Oct to Apr. */
        return epoch >= transition_epoch(y, 10, 1, 16) ||
               epoch < transition_epoch(y, 4, 1, 16);
    case WCLOCK_DST_NZ:
        return epoch >= transition_epoch(y, 9, 5, 14) ||
               epoch < transition_epoch(y, 4, 1, 14);
    default:
        return 0;
    }
}

int wclock_offset_at(const wclock_city *city, int64_t epoch,
                     int *dst_out) {
    if (city == NULL) return 0;
    int dst = dst_active(city->dst_rule, epoch);
    if (dst_out != NULL) *dst_out = dst;
    return city->std_offset_min + (dst ? 60 : 0);
}

void wclock_civil(int64_t epoch, int offset_min,
                  wclock_time *out) {
    if (out == NULL) return;
    int64_t local = epoch + (int64_t)offset_min * 60;
    int64_t days = local / 86400;
    int64_t secs = local % 86400;
    if (secs < 0) {
        secs += 86400;
        days--;
    }
    civil_from_days(days, &out->year, &out->month, &out->day);
    out->hour = (int)(secs / 3600);
    out->minute = (int)((secs % 3600) / 60);
    out->second = (int)(secs % 60);
    out->offset_min = offset_min;
    out->dst = 0;
}

void wclock_local(const wclock_city *city, int64_t epoch,
                  wclock_time *out) {
    if (city == NULL || out == NULL) return;
    int dst = 0;
    int offset = wclock_offset_at(city, epoch, &dst);
    wclock_civil(epoch, offset, out);
    out->dst = dst;
}
