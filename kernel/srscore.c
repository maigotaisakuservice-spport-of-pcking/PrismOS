/* PrismOS — 間隔反復学習の純粋ロジック (83/110)。
 * 整数演算のみ。浮動小数点は使わない。 */
#include "srscore.h"

int srs_days_from_ymd(int year, int month, int day) {
    /* 暦日 -> 日数 (Howard Hinnant の算法の整数版)。 */
    int y = year - (month <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;                    /* 0..399 */
    int mp = (month + 9) % 12;                  /* 3月=0 */
    int doy = (153 * mp + 2) / 5 + day - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void srs_card_init(srs_card *c, int today) {
    c->reps = 0;
    c->lapses = 0;
    c->ease = SRS_EASE_INIT;
    c->interval = 0;
    c->due = today;
}

static int clamp_ease(int e) {
    if (e < SRS_EASE_MIN) return SRS_EASE_MIN;
    if (e > SRS_EASE_MAX) return SRS_EASE_MAX;
    return e;
}

int srs_grade(srs_card *c, int grade, int today) {
    int interval;
    if (grade == SRS_AGAIN) {
        c->lapses++;
        c->reps = 0;
        c->ease = clamp_ease(c->ease - 20);
        interval = 0; /* 今日もう一度 */
    } else if (grade == SRS_HARD) {
        c->ease = clamp_ease(c->ease - 15);
        if (c->reps == 0) {
            interval = 1;
        } else {
            interval = c->interval * 120 / 100;
            if (interval <= c->interval) {
                interval = c->interval + 1;
            }
        }
        c->reps++;
    } else if (grade == SRS_GOOD) {
        if (c->reps == 0) {
            interval = 1;
        } else if (c->reps == 1) {
            interval = 6;
        } else {
            interval = c->interval * c->ease / 100;
            if (interval <= c->interval) {
                interval = c->interval + 1;
            }
        }
        c->reps++;
    } else { /* SRS_EASY */
        c->ease = clamp_ease(c->ease + 15);
        if (c->reps == 0) {
            interval = 4;
        } else if (c->reps == 1) {
            interval = 6 * 130 / 100; /* 7 */
        } else {
            interval = c->interval * c->ease / 100 * 130 / 100;
            if (interval <= c->interval) {
                interval = c->interval + 1;
            }
        }
        c->reps++;
    }
    if (interval > SRS_INTERVAL_MAX) {
        interval = SRS_INTERVAL_MAX;
    }
    c->interval = interval;
    c->due = today + interval;
    return interval;
}

int srs_due_count(const srs_card *cards, int n, int today) {
    int cnt = 0;
    for (int i = 0; i < n; i++) {
        if (cards[i].due <= today) {
            cnt++;
        }
    }
    return cnt;
}

int srs_next_due(const srs_card *cards, int n, int today) {
    int best = -1;
    for (int i = 0; i < n; i++) {
        if (cards[i].due <= today &&
            (best < 0 || cards[i].due < cards[best].due)) {
            best = i;
        }
    }
    return best;
}

int srs_earliest_due(const srs_card *cards, int n) {
    int best = -1;
    for (int i = 0; i < n; i++) {
        if (best < 0 || cards[i].due < best) {
            best = cards[i].due;
        }
    }
    return best;
}

/* ---- 保存形式の解析・書き出し ---- */

static int parse_int(const char **pp, const char *end,
                     int *out) {
    const char *p = *pp;
    int neg = 0;
    long v = 0;
    int digits = 0;
    if (p < end && *p == '-') {
        neg = 1;
        p++;
    }
    while (p < end && *p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        if (v > 100000000L) {
            return 0;
        }
        p++;
        digits++;
    }
    if (digits == 0) {
        return 0;
    }
    *out = neg ? -(int)v : (int)v;
    *pp = p;
    return 1;
}

static int parse_field(const char **pp, const char *end,
                       char *dst, int cap) {
    const char *p = *pp;
    int i = 0;
    while (p < end && *p != '\t' && *p != '\n' && *p != '\r') {
        if (i + 1 < cap) {
            dst[i++] = *p;
        }
        p++;
    }
    dst[i] = '\0';
    *pp = p;
    return i > 0;
}

int srs_parse(const char *text, size_t len, srs_card *cards,
              int cap) {
    const char *p = text;
    const char *end = text + len;
    int n = 0;
    while (p < end && n < cap) {
        /* 空行を飛ばす。 */
        while (p < end && (*p == '\n' || *p == '\r')) {
            p++;
        }
        if (p >= end) {
            break;
        }
        const char *line = p;
        while (p < end && *p != '\n') {
            p++;
        }
        const char *lend = p;
        if (p < end) {
            p++;
        }
        srs_card c;
        const char *q = line;
        int ok = parse_field(&q, lend, c.front, SRS_TEXT_MAX);
        ok = ok && q < lend && *q == '\t';
        if (ok) q++;
        ok = ok && parse_field(&q, lend, c.back, SRS_TEXT_MAX);
        int vals[5];
        for (int i = 0; ok && i < 5; i++) {
            ok = q < lend && *q == '\t';
            if (ok) q++;
            ok = ok && parse_int(&q, lend, &vals[i]);
        }
        if (!ok) {
            continue;
        }
        c.reps = vals[0] < 0 ? 0 : vals[0];
        c.lapses = vals[1] < 0 ? 0 : vals[1];
        c.ease = clamp_ease(vals[2]);
        c.interval = vals[3] < 0 ? 0 : vals[3];
        if (c.interval > SRS_INTERVAL_MAX) {
            c.interval = SRS_INTERVAL_MAX;
        }
        c.due = vals[4];
        cards[n++] = c;
    }
    return n;
}

static int put_str(char *buf, size_t cap, int pos,
                   const char *s) {
    while (*s != '\0') {
        if (pos + 1 >= (int)cap) {
            return -1;
        }
        buf[pos++] = *s++;
    }
    return pos;
}

static int put_int(char *buf, size_t cap, int pos, int v) {
    char tmp[16];
    int i = 0;
    unsigned int u;
    if (v < 0) {
        pos = put_str(buf, cap, pos, "-");
        if (pos < 0) return -1;
        u = (unsigned int)(-(v + 1)) + 1u;
    } else {
        u = (unsigned int)v;
    }
    if (u == 0) {
        tmp[i++] = '0';
    }
    char rev[16];
    int r = 0;
    while (u > 0) {
        rev[r++] = (char)('0' + (int)(u % 10u));
        u /= 10u;
    }
    while (r > 0) {
        tmp[i++] = rev[--r];
    }
    tmp[i] = '\0';
    return put_str(buf, cap, pos, tmp);
}

int srs_write(const srs_card *cards, int n, char *buf,
              size_t cap) {
    int pos = 0;
    for (int i = 0; i < n; i++) {
        const srs_card *c = &cards[i];
        pos = put_str(buf, cap, pos, c->front);
        if (pos < 0) return -1;
        pos = put_str(buf, cap, pos, "\t");
        if (pos < 0) return -1;
        pos = put_str(buf, cap, pos, c->back);
        if (pos < 0) return -1;
        const int vals[5] = {c->reps, c->lapses, c->ease,
                             c->interval, c->due};
        for (int k = 0; k < 5; k++) {
            pos = put_str(buf, cap, pos, "\t");
            if (pos < 0) return -1;
            pos = put_int(buf, cap, pos, vals[k]);
            if (pos < 0) return -1;
        }
        pos = put_str(buf, cap, pos, "\n");
        if (pos < 0) return -1;
    }
    if (pos < (int)cap) {
        buf[pos] = '\0';
    }
    return pos;
}
