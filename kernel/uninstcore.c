/* PrismOS — アンインストーラーの純粋ロジック
 * (uninstcore.h 参照)。浮動小数点は使わない。 */
#include "uninstcore.h"

static size_t uc_len(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int uc_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static int name_char_ok(char c, int allow_dot) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '-') {
        return 1;
    }
    return allow_dot && c == '.';
}

static int word_ok(const char *s, size_t n, size_t cap,
                   int allow_dot) {
    if (n == 0 || n >= cap) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (!name_char_ok(s[i], allow_dot)) {
            return 0;
        }
    }
    return 1;
}

int uninstcore_file_safe(const char *file) {
    static const char *const protected_names[] = {
        ".account", "settings.txt", "allowlist.txt",
        "audit.log", "remote.conf", "remote.lock",
        "mail.conf", "bio.db", "pqkem.key", "pqsign.key",
        "security.baseline", "fw.txt", "startup.txt",
        "store-installed.txt", "store.pub", "store.conf",
    };
    if (file == NULL || file[0] == '\0' || file[0] == '.') {
        return 0;
    }
    if (!word_ok(file, uc_len(file), UNINSTCORE_FILE_CAP,
                 1)) {
        return 0;
    }
    for (size_t i = 0;
         i < sizeof(protected_names) /
                 sizeof(protected_names[0]);
         i++) {
        if (uc_eq(file, protected_names[i])) {
            return 0;
        }
    }
    size_t n = uc_len(file);
    if (n >= 4 && uc_eq(file + n - 4, ".key")) {
        return 0;
    }
    /* 親参照や区切りを含む名前は word_ok で既に
     * 弾かれている ('/' は許可文字でない)。 */
    if (uc_eq(file, "..")) {
        return 0;
    }
    return 1;
}

int uninstcore_find(const uninstcore_state *state,
                    const char *name) {
    if (state == NULL || name == NULL) {
        return -1;
    }
    for (int i = 0; i < state->count; i++) {
        if (uc_eq(state->entries[i].name, name)) {
            return i;
        }
    }
    return -1;
}

void uninstcore_parse(const char *text, size_t len,
                      uninstcore_state *state) {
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
        off = eol + 1;
        while (a < b && (text[a] == ' ' || text[a] == '\t' ||
                         text[a] == '\r')) {
            a++;
        }
        while (b > a && (text[b - 1] == ' ' ||
                         text[b - 1] == '\t' ||
                         text[b - 1] == '\r')) {
            b--;
        }
        if (a == b) {
            continue;
        }
        /* 単語を 3 つに割る。4 つ以上は壊れた行。 */
        const char *words[3];
        size_t wlens[3];
        int nw = 0;
        size_t p = a;
        int bad = 0;
        while (p < b) {
            while (p < b && (text[p] == ' ' ||
                             text[p] == '\t')) {
                p++;
            }
            if (p >= b) {
                break;
            }
            size_t start = p;
            while (p < b && text[p] != ' ' &&
                   text[p] != '\t') {
                p++;
            }
            if (nw >= 3) {
                bad = 1;
                break;
            }
            words[nw] = text + start;
            wlens[nw] = p - start;
            nw++;
        }
        if (bad || nw != 3 ||
            !word_ok(words[0], wlens[0],
                     UNINSTCORE_NAME_CAP, 0) ||
            !word_ok(words[1], wlens[1],
                     UNINSTCORE_VERSION_CAP, 1) ||
            !word_ok(words[2], wlens[2],
                     UNINSTCORE_FILE_CAP, 1) ||
            words[2][0] == '.') {
            state->corrupt++;
            continue;
        }
        char name[UNINSTCORE_NAME_CAP];
        for (size_t i = 0; i < wlens[0]; i++) {
            name[i] = words[0][i];
        }
        name[wlens[0]] = '\0';
        if (uninstcore_find(state, name) >= 0) {
            state->corrupt++;
            continue;
        }
        if (state->count >= UNINSTCORE_MAX) {
            state->overflow++;
            continue;
        }
        uninstcore_entry *e =
            &state->entries[state->count++];
        for (size_t i = 0; i < wlens[0]; i++) {
            e->name[i] = words[0][i];
        }
        e->name[wlens[0]] = '\0';
        for (size_t i = 0; i < wlens[1]; i++) {
            e->version[i] = words[1][i];
        }
        e->version[wlens[1]] = '\0';
        for (size_t i = 0; i < wlens[2]; i++) {
            e->file[i] = words[2][i];
        }
        e->file[wlens[2]] = '\0';
    }
}
