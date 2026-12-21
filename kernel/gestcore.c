/* PrismOS - mouse gesture core (pure logic). */
#include "gestcore.h"

static int gest_is_dir(char c) {
    return c == 'U' || c == 'D' || c == 'L' || c == 'R';
}

static int gest_streq(const char *a, const char *b) {
    int i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static void gest_copy(char *dst, const char *src) {
    int i = 0;
    while (src[i] != '\0' && i < GEST_PATTERN_MAX) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void gest_track_init(gest_track *t) {
    if (t == NULL) {
        return;
    }
    t->active = 0;
    t->anchor_x = 0;
    t->anchor_y = 0;
    t->pattern[0] = '\0';
    t->len = 0;
}

void gest_track_begin(gest_track *t, int x, int y) {
    if (t == NULL) {
        return;
    }
    t->active = 1;
    t->anchor_x = x;
    t->anchor_y = y;
    t->pattern[0] = '\0';
    t->len = 0;
}

int gest_track_move(gest_track *t, int x, int y) {
    if (t == NULL || !t->active) {
        return 0;
    }
    int dx = x - t->anchor_x;
    int dy = y - t->anchor_y;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    if (adx < GEST_SEGMENT_PX && ady < GEST_SEGMENT_PX) {
        return 0;
    }
    char dir;
    if (adx >= ady) {
        dir = dx > 0 ? 'R' : 'L';
    } else {
        dir = dy > 0 ? 'D' : 'U';
    }
    t->anchor_x = x;
    t->anchor_y = y;
    if (t->len > 0 && t->pattern[t->len - 1] == dir) {
        return 0; /* same direction continues */
    }
    if (t->len >= GEST_PATTERN_MAX) {
        return 0;
    }
    t->pattern[t->len++] = dir;
    t->pattern[t->len] = '\0';
    return 1;
}

int gest_track_end(gest_track *t) {
    if (t == NULL) {
        return 0;
    }
    t->active = 0;
    return t->len;
}

int gest_pattern_valid(const char *pattern) {
    if (pattern == NULL || pattern[0] == '\0') {
        return 0;
    }
    int i = 0;
    while (pattern[i] != '\0') {
        if (!gest_is_dir(pattern[i]) ||
            i >= GEST_PATTERN_MAX) {
            return 0;
        }
        if (i > 0 && pattern[i] == pattern[i - 1]) {
            return 0;
        }
        i++;
    }
    return 1;
}

void gest_defaults(gest_table *table) {
    if (table == NULL) {
        return;
    }
    table->count = 0;
    gest_set(table, "U", GEST_ACT_LAUNCHER);
    gest_set(table, "D", GEST_ACT_TERMINAL);
    gest_set(table, "L", GEST_ACT_FILES);
    gest_set(table, "R", GEST_ACT_BROWSER);
    gest_set(table, "UD", GEST_ACT_SETTINGS);
}

int gest_set(gest_table *table, const char *pattern,
             int action) {
    if (table == NULL || !gest_pattern_valid(pattern) ||
        action < 0 || action > GEST_ACT_MAX) {
        return -1;
    }
    for (int i = 0; i < table->count; i++) {
        if (gest_streq(table->binds[i].pattern, pattern)) {
            if (action == GEST_ACT_NONE) {
                for (int j = i; j + 1 < table->count; j++) {
                    table->binds[j] = table->binds[j + 1];
                }
                table->count--;
            } else {
                table->binds[i].action = action;
            }
            return 0;
        }
    }
    if (action == GEST_ACT_NONE) {
        return 0;
    }
    if (table->count >= GEST_BIND_MAX) {
        return -1;
    }
    gest_copy(table->binds[table->count].pattern, pattern);
    table->binds[table->count].action = action;
    table->count++;
    return 0;
}

int gest_lookup(const gest_table *table,
                const char *pattern) {
    if (table == NULL || pattern == NULL) {
        return GEST_ACT_NONE;
    }
    for (int i = 0; i < table->count; i++) {
        if (gest_streq(table->binds[i].pattern, pattern)) {
            return table->binds[i].action;
        }
    }
    return GEST_ACT_NONE;
}

int gest_parse(const char *text, gest_table *table) {
    if (text == NULL || table == NULL) {
        return -1;
    }
    table->count = 0;
    const char *p = text;
    if (*p == '\0') {
        return 0;
    }
    for (;;) {
        char pattern[GEST_PATTERN_MAX + 1];
        int n = 0;
        while (gest_is_dir(*p)) {
            if (n >= GEST_PATTERN_MAX) {
                return -1;
            }
            pattern[n++] = *p++;
        }
        pattern[n] = '\0';
        if (*p != '=' || !gest_pattern_valid(pattern)) {
            return -1;
        }
        p++;
        if (*p < '1' || *p > '9') {
            return -1;
        }
        int action = *p++ - '0';
        if (action > GEST_ACT_MAX ||
            gest_set(table, pattern, action) != 0) {
            return -1;
        }
        if (*p == '\0') {
            return table->count;
        }
        if (*p != ',') {
            return -1;
        }
        p++;
        if (*p == '\0') {
            return -1;
        }
    }
}

int gest_serialize(const gest_table *table, char *buf,
                   size_t cap) {
    if (table == NULL || buf == NULL || cap == 0) {
        return -1;
    }
    size_t pos = 0;
    for (int i = 0; i < table->count; i++) {
        const char *pat = table->binds[i].pattern;
        if (i > 0) {
            if (pos + 1 < cap) buf[pos] = ',';
            pos++;
        }
        for (int j = 0; pat[j] != '\0'; j++) {
            if (pos + 1 < cap) buf[pos] = pat[j];
            pos++;
        }
        if (pos + 1 < cap) buf[pos] = '=';
        pos++;
        if (pos + 1 < cap) {
            buf[pos] = (char)('0' + table->binds[i].action);
        }
        pos++;
    }
    size_t end = pos < cap - 1 ? pos : cap - 1;
    buf[end] = '\0';
    return (int)end;
}
