/* PrismOS — スタートアップ設定の純粋ロジック
 * (startcore.h 参照)。浮動小数点は使わない。 */
#include "startcore.h"

static size_t sc_len(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int sc_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

int startcore_key_ok(const char *key) {
    if (key == NULL || key[0] == '\0') {
        return 0;
    }
    size_t n = sc_len(key);
    if (n >= STARTCORE_KEY_CAP) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = key[i];
        if (!((c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' ||
              c == '-')) {
            return 0;
        }
    }
    return 1;
}

int startcore_find(const startcore_state *state,
                   const char *key) {
    if (state == NULL || key == NULL) {
        return -1;
    }
    for (int i = 0; i < state->count; i++) {
        if (sc_eq(state->entries[i].key, key)) {
            return i;
        }
    }
    return -1;
}

int startcore_enabled(const startcore_state *state,
                      const char *key) {
    int i = startcore_find(state, key);
    return i >= 0 && state->entries[i].enabled;
}

int startcore_set(startcore_state *state, const char *key,
                  int enabled) {
    if (state == NULL || !startcore_key_ok(key)) {
        return -1;
    }
    int i = startcore_find(state, key);
    if (i >= 0) {
        state->entries[i].enabled = enabled ? 1 : 0;
        return 0;
    }
    if (state->count >= STARTCORE_MAX) {
        return -1;
    }
    startcore_entry *e = &state->entries[state->count++];
    size_t n = sc_len(key);
    for (size_t k = 0; k < n; k++) {
        e->key[k] = key[k];
    }
    e->key[n] = '\0';
    e->enabled = enabled ? 1 : 0;
    return 0;
}

int startcore_enabled_count(const startcore_state *state) {
    int n = 0;
    if (state == NULL) {
        return 0;
    }
    for (int i = 0; i < state->count; i++) {
        if (state->entries[i].enabled) {
            n++;
        }
    }
    return n;
}

void startcore_parse(const char *text, size_t len,
                     startcore_state *state) {
    if (state == NULL) {
        return;
    }
    state->count = 0;
    state->corrupt = 0;
    state->overflow = 0;
    if (text == NULL) {
        return;
    }
    size_t off = 0;
    while (off < len) {
        size_t eol = off;
        while (eol < len && text[eol] != '\n') {
            eol++;
        }
        size_t a = off;
        size_t b = eol;
        while (a < b && (text[a] == ' ' || text[a] == '\t' ||
                         text[a] == '\r')) {
            a++;
        }
        while (b > a && (text[b - 1] == ' ' ||
                         text[b - 1] == '\t' ||
                         text[b - 1] == '\r')) {
            b--;
        }
        off = eol + 1;
        if (a == b) {
            continue; /* 空行 */
        }
        int enabled = 1;
        if (text[a] == '#') {
            enabled = 0;
            a++;
            while (a < b && (text[a] == ' ' ||
                             text[a] == '\t')) {
                a++;
            }
        }
        size_t n = b - a;
        if (n == 0 || n >= STARTCORE_KEY_CAP) {
            state->corrupt++;
            continue;
        }
        char key[STARTCORE_KEY_CAP];
        for (size_t i = 0; i < n; i++) {
            key[i] = text[a + i];
        }
        key[n] = '\0';
        if (!startcore_key_ok(key)) {
            state->corrupt++;
            continue;
        }
        if (startcore_find(state, key) >= 0) {
            state->corrupt++; /* 重複は最初の行を正とする */
            continue;
        }
        if (startcore_set(state, key, enabled) != 0) {
            state->overflow++;
        }
    }
}

size_t startcore_serialize(const startcore_state *state,
                           char *buf, size_t cap) {
    size_t p = 0;
    if (state == NULL) {
        if (buf != NULL && cap > 0) {
            buf[0] = '\0';
        }
        return 0;
    }
    for (int i = 0; i < state->count; i++) {
        const char *key = state->entries[i].key;
        size_t n = sc_len(key);
        size_t need = n + (state->entries[i].enabled ? 1 : 2);
        if (buf != NULL && p + need < cap) {
            if (!state->entries[i].enabled) {
                buf[p] = '#';
            }
            size_t at = p + (state->entries[i].enabled ? 0 : 1);
            for (size_t k = 0; k < n; k++) {
                buf[at + k] = key[k];
            }
            buf[p + need - 1] = '\n';
        }
        p += need;
    }
    if (buf != NULL && cap > 0) {
        buf[p < cap ? p : cap - 1] = '\0';
    }
    return p;
}
