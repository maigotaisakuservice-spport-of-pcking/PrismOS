/* PrismOS — ポインター支援の純粋ロジック (97/110) */
#include "ptrassistcore.h"

int ptr_settings_valid(int speed, int accel, int dwell_ms,
                       int cursor_size) {
    if (speed < PTR_SPEED_MIN || speed > PTR_SPEED_MAX) {
        return 0;
    }
    if (accel != 0 && accel != 1) {
        return 0;
    }
    if (dwell_ms != 0 &&
        (dwell_ms < PTR_DWELL_MIN_MS ||
         dwell_ms > PTR_DWELL_MAX_MS)) {
        return 0;
    }
    if (cursor_size < PTR_CURSOR_MIN ||
        cursor_size > PTR_CURSOR_MAX) {
        return 0;
    }
    return 1;
}

int ptr_clamp_speed(int speed) {
    if (speed < PTR_SPEED_MIN) {
        return PTR_SPEED_MIN;
    }
    if (speed > PTR_SPEED_MAX) {
        return PTR_SPEED_MAX;
    }
    return speed;
}

int ptr_clamp_dwell(int dwell_ms) {
    if (dwell_ms <= 0) {
        return 0;
    }
    if (dwell_ms < PTR_DWELL_MIN_MS) {
        return PTR_DWELL_MIN_MS;
    }
    if (dwell_ms > PTR_DWELL_MAX_MS) {
        return PTR_DWELL_MAX_MS;
    }
    return dwell_ms;
}

int ptr_clamp_cursor(int cursor_size) {
    if (cursor_size < PTR_CURSOR_MIN) {
        return PTR_CURSOR_MIN;
    }
    if (cursor_size > PTR_CURSOR_MAX) {
        return PTR_CURSOR_MAX;
    }
    return cursor_size;
}

int ptr_accel_factor_pct(int magnitude) {
    if (magnitude <= 3) {
        return 100;
    }
    /* 大きさ 4 で 106%、10 で 142%、20 で 202%、
     * 28 以上は 250% で頭打ち。 */
    int f = 100 + (magnitude - 3) * 6;
    if (f > 250) {
        f = 250;
    }
    return f;
}

static int iabs(int v) {
    return v < 0 ? -v : v;
}

void ptr_accel_apply(int dx, int dy, int enabled,
                     int *out_dx, int *out_dy) {
    int ox = dx;
    int oy = dy;
    if (enabled) {
        int ax = iabs(dx);
        int ay = iabs(dy);
        int mag = (ax > ay ? ax : ay) +
                  (ax < ay ? ax : ay) / 2;
        int f = ptr_accel_factor_pct(mag);
        if (f != 100) {
            ox = dx * f / 100;
            oy = dy * f / 100;
        }
    }
    if (out_dx != NULL) {
        *out_dx = ox;
    }
    if (out_dy != NULL) {
        *out_dy = oy;
    }
}

void ptr_dwell_reset(ptr_dwell_state *st) {
    if (st == NULL) {
        return;
    }
    st->anchor_x = 0;
    st->anchor_y = 0;
    st->since_ms = 0;
    st->fired = 0;
    st->fire_x = 0;
    st->fire_y = 0;
    st->have_anchor = 0;
}

static int dist2_over(int x0, int y0, int x1, int y1,
                      int radius) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    return dx * dx + dy * dy > radius * radius;
}

int ptr_dwell_update(ptr_dwell_state *st, int x, int y,
                     uint64_t now_ms, int dwell_ms,
                     int blocked) {
    if (st == NULL) {
        return 0;
    }
    if (dwell_ms <= 0) {
        ptr_dwell_reset(st);
        return 0;
    }
    if (blocked) {
        /* ボタン押下・ドラッグ中は発火せず、終わった
         * 後は改めて静止時間を数え直す。 */
        st->anchor_x = x;
        st->anchor_y = y;
        st->since_ms = now_ms;
        st->fired = 0;
        st->have_anchor = 1;
        return 0;
    }
    if (st->fired) {
        if (!dist2_over(st->fire_x, st->fire_y, x, y,
                        PTR_DWELL_REARM_PX)) {
            return 0;
        }
        /* 大きく離れたので再武装し、ここから数え直す。 */
        st->anchor_x = x;
        st->anchor_y = y;
        st->since_ms = now_ms;
        st->fired = 0;
        st->have_anchor = 1;
        return 0;
    }
    if (!st->have_anchor ||
        dist2_over(st->anchor_x, st->anchor_y, x, y,
                   PTR_DWELL_RADIUS_PX)) {
        st->anchor_x = x;
        st->anchor_y = y;
        st->since_ms = now_ms;
        st->have_anchor = 1;
        return 0;
    }
    if (now_ms < st->since_ms) {
        /* 時計が巻き戻ったら数え直す。 */
        st->since_ms = now_ms;
        return 0;
    }
    if (now_ms - st->since_ms >= (uint64_t)dwell_ms) {
        st->fired = 1;
        st->fire_x = x;
        st->fire_y = y;
        return 1;
    }
    return 0;
}

void ptr_dwell_mark_fired(ptr_dwell_state *st, int x, int y,
                          uint64_t now_ms) {
    if (st == NULL) {
        return;
    }
    st->anchor_x = x;
    st->anchor_y = y;
    st->since_ms = now_ms;
    st->fired = 1;
    st->fire_x = x;
    st->fire_y = y;
    st->have_anchor = 1;
}

/* 符号なし整数を書く。書けたバイト数、容量不足は -1。 */
static int put_uint(char *buf, size_t cap, size_t pos,
                    int v) {
    char rev[12];
    int r = 0;
    if (v == 0) {
        rev[r++] = '0';
    }
    while (v > 0) {
        rev[r++] = (char)('0' + v % 10);
        v /= 10;
    }
    if (pos + (size_t)r + 1 > cap) {
        return -1;
    }
    while (r > 0) {
        buf[pos++] = rev[--r];
    }
    buf[pos] = '\0';
    return (int)pos;
}

int ptr_serialize(int speed, int accel, int dwell_ms,
                  int cursor_size, char *buf, size_t cap) {
    if (buf == NULL || cap == 0 ||
        !ptr_settings_valid(speed, accel, dwell_ms,
                            cursor_size)) {
        return -1;
    }
    const int vals[4] = {speed, accel, dwell_ms,
                         cursor_size};
    size_t pos = 0;
    buf[0] = '\0';
    for (int i = 0; i < 4; i++) {
        if (i > 0) {
            if (pos + 2 > cap) {
                return -1;
            }
            buf[pos++] = ',';
            buf[pos] = '\0';
        }
        int n = put_uint(buf, cap, pos, vals[i]);
        if (n < 0) {
            return -1;
        }
        pos = (size_t)n;
    }
    return (int)pos;
}

/* 10 進整数を 1 個読む。成功したら次の位置、失敗は
 * NULL。符号・空白は許さない。 */
static const char *read_uint(const char *p, int *out) {
    if (*p < '0' || *p > '9') {
        return NULL;
    }
    int v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        if (v > 100000) {
            return NULL;
        }
        p++;
    }
    *out = v;
    return p;
}

int ptr_parse(const char *text, int *speed, int *accel,
              int *dwell_ms, int *cursor_size) {
    if (text == NULL) {
        return -1;
    }
    int vals[4];
    const char *p = text;
    for (int i = 0; i < 4; i++) {
        p = read_uint(p, &vals[i]);
        if (p == NULL) {
            return -1;
        }
        if (i < 3) {
            if (*p != ',') {
                return -1;
            }
            p++;
        }
    }
    if (*p != '\0' ||
        !ptr_settings_valid(vals[0], vals[1], vals[2],
                            vals[3])) {
        return -1;
    }
    if (speed != NULL) {
        *speed = vals[0];
    }
    if (accel != NULL) {
        *accel = vals[1];
    }
    if (dwell_ms != NULL) {
        *dwell_ms = vals[2];
    }
    if (cursor_size != NULL) {
        *cursor_size = vals[3];
    }
    return 0;
}
