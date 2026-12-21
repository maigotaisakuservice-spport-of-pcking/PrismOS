/* PrismOS — 抽選/ルーレットの純粋ロジック。 */
#include "roulettecore.h"

static int name_len(const char *s) {
    int n = 0;
    while (s[n] != '\0') n++;
    return n;
}

void roulette_init(roulette_state *r, uint32_t seed) {
    r->count = 0;
    r->history_count = 0;
    r->draws = 0;
    r->rng = seed != 0 ? seed : 0x9E3779B9u;
    for (int i = 0; i < ROULETTE_MAX; i++) {
        r->names[i][0] = '\0';
    }
}

int roulette_add(roulette_state *r, const char *name) {
    if (name == NULL || name[0] == '\0') return -1;
    if (r->count >= ROULETTE_MAX) return -1;
    int n = name_len(name);
    if (n >= ROULETTE_NAME) n = ROULETTE_NAME - 1;
    /* 改行とタブは保存形式を壊すので空白へ。 */
    for (int i = 0; i < n; i++) {
        char c = name[i];
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        r->names[r->count][i] = c;
    }
    r->names[r->count][n] = '\0';
    return r->count++;
}

int roulette_remove(roulette_state *r, int index) {
    if (index < 0 || index >= r->count) return -1;
    for (int i = index; i + 1 < r->count; i++) {
        for (int k = 0; k < ROULETTE_NAME; k++) {
            r->names[i][k] = r->names[i + 1][k];
        }
    }
    r->count--;
    /* 履歴の番号を詰め直す。消えた候補は履歴から除く。 */
    int w = 0;
    for (int i = 0; i < r->history_count; i++) {
        int h = r->history[i];
        if (h == index) continue;
        r->history[w++] = h > index ? h - 1 : h;
    }
    r->history_count = w;
    return 0;
}

uint32_t roulette_next(roulette_state *r) {
    uint32_t x = r->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    r->rng = x;
    return x;
}

int roulette_below(roulette_state *r, int n) {
    if (n <= 1) return 0;
    /* 2^32 を n で割った余りの分だけ棄却し、偏りを消す。 */
    uint32_t limit = (uint32_t)(0u - (uint32_t)n) %
                     (uint32_t)n;
    /* limit = 2^32 mod n。limit 未満を棄却する。 */
    uint32_t v;
    do {
        v = roulette_next(r);
    } while (v < limit);
    return (int)(v % (uint32_t)n);
}

int roulette_draw(roulette_state *r) {
    if (r->count <= 0) return -1;
    int pick = roulette_below(r, r->count);
    int keep = r->history_count < ROULETTE_HISTORY
                   ? r->history_count
                   : ROULETTE_HISTORY - 1;
    for (int i = keep; i > 0; i--) {
        r->history[i] = r->history[i - 1];
    }
    r->history[0] = pick;
    r->history_count = keep + 1;
    r->draws++;
    return pick;
}

static int put_str(char *buf, size_t cap, int pos,
                   const char *s) {
    while (*s != '\0') {
        if (pos + 1 < (int)cap) buf[pos] = *s;
        pos++;
        s++;
    }
    return pos;
}
static int put_num(char *buf, size_t cap, int pos, int v) {
    char tmp[16];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n > 0) {
        if (pos + 1 < (int)cap) buf[pos] = tmp[--n];
        else n--;
        pos++;
    }
    return pos;
}

int roulette_serialize(const roulette_state *r, char *buf,
                       size_t cap) {
    int pos = 0;
    pos = put_str(buf, cap, pos, "draws ");
    pos = put_num(buf, cap, pos, r->draws);
    pos = put_str(buf, cap, pos, "\n");
    for (int i = 0; i < r->count; i++) {
        pos = put_str(buf, cap, pos, "name ");
        pos = put_str(buf, cap, pos, r->names[i]);
        pos = put_str(buf, cap, pos, "\n");
    }
    for (int i = 0; i < r->history_count; i++) {
        pos = put_str(buf, cap, pos, "hist ");
        pos = put_num(buf, cap, pos, r->history[i]);
        pos = put_str(buf, cap, pos, "\n");
    }
    if (cap > 0) {
        buf[pos < (int)cap ? pos : (int)cap - 1] = '\0';
    }
    return pos;
}

static int starts(const char *buf, size_t len, size_t pos,
                  const char *word) {
    size_t i = 0;
    while (word[i] != '\0') {
        if (pos + i >= len || buf[pos + i] != word[i]) {
            return 0;
        }
        i++;
    }
    return 1;
}

int roulette_parse(roulette_state *r, const char *buf,
                   size_t len) {
    uint32_t seed = r->rng;
    roulette_init(r, seed);
    size_t pos = 0;
    int ok = 0;
    while (pos < len) {
        size_t end = pos;
        while (end < len && buf[end] != '\n') end++;
        if (starts(buf, len, pos, "draws ")) {
            int v = 0;
            size_t i = pos + 6;
            int any = 0;
            while (i < end && buf[i] >= '0' && buf[i] <= '9') {
                v = v * 10 + (buf[i] - '0');
                i++;
                any = 1;
            }
            if (any) {
                r->draws = v;
                ok = 1;
            }
        } else if (starts(buf, len, pos, "name ")) {
            char name[ROULETTE_NAME];
            size_t m = end - (pos + 5);
            if (m >= sizeof(name)) m = sizeof(name) - 1;
            for (size_t i = 0; i < m; i++) {
                name[i] = buf[pos + 5 + i];
            }
            name[m] = '\0';
            if (roulette_add(r, name) >= 0) ok = 1;
        } else if (starts(buf, len, pos, "hist ")) {
            int v = 0;
            size_t i = pos + 5;
            int any = 0;
            while (i < end && buf[i] >= '0' && buf[i] <= '9') {
                v = v * 10 + (buf[i] - '0');
                i++;
                any = 1;
            }
            if (any && r->history_count < ROULETTE_HISTORY) {
                r->history[r->history_count++] = v;
            }
        }
        pos = end + 1;
    }
    /* 範囲外の履歴を落とす。 */
    int w = 0;
    for (int i = 0; i < r->history_count; i++) {
        if (r->history[i] >= 0 && r->history[i] < r->count) {
            r->history[w++] = r->history[i];
        }
    }
    r->history_count = w;
    return ok ? 0 : -1;
}
