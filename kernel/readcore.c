/* PrismOS — スクリーンリーダーの純粋ロジック */
#include "readcore.h"

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (cap == 0) return;
    while (src != NULL && src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void read_init(read_state *st) {
    st->count = 0;
    st->focus = -1;
    st->rate = 5;
    st->auto_advance = 0;
}

int read_add(read_state *st, const char *name,
             const char *kind) {
    if (st->count >= READ_MAX || name == NULL ||
        name[0] == '\0') {
        return -1;
    }
    int i = st->count++;
    copy_str(st->items[i].name, READ_NAME_MAX, name);
    copy_str(st->items[i].kind, READ_KIND_MAX,
             kind != NULL ? kind : "");
    if (st->focus < 0) st->focus = 0;
    return i;
}

int read_move(read_state *st, int delta) {
    if (st->count == 0) {
        st->focus = -1;
        return -1;
    }
    int f = st->focus < 0 ? 0 : st->focus + delta;
    f %= st->count;
    if (f < 0) f += st->count;
    st->focus = f;
    return f;
}

int read_set_rate(read_state *st, int rate) {
    if (rate < 1) rate = 1;
    if (rate > 10) rate = 10;
    st->rate = rate;
    return rate;
}

int read_auto_interval(const read_state *st) {
    return 32 - st->rate * 3; /* 速度1=29, 10=2 ティック */
}

static int append_str(char *buf, size_t cap, int pos,
                      const char *s) {
    while (*s != '\0' && pos + 1 < (int)cap) {
        buf[pos++] = *s++;
    }
    return pos;
}

static int append_num(char *buf, size_t cap, int pos, int v) {
    char tmp[12];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n > 0 && pos + 1 < (int)cap) {
        buf[pos++] = tmp[--n];
    }
    return pos;
}

int read_announce(const read_state *st, char *buf,
                  size_t cap) {
    if (cap == 0) return 0;
    buf[0] = '\0';
    if (st->focus < 0 || st->focus >= st->count) {
        int pos = append_str(buf, cap, 0, "(no element)");
        buf[pos] = '\0';
        return pos;
    }
    const read_element *e = &st->items[st->focus];
    int pos = append_str(buf, cap, 0, e->name);
    if (e->kind[0] != '\0') {
        pos = append_str(buf, cap, pos, " (");
        pos = append_str(buf, cap, pos, e->kind);
        pos = append_str(buf, cap, pos, ")");
    }
    pos = append_str(buf, cap, pos, " ");
    pos = append_num(buf, cap, pos, st->focus + 1);
    pos = append_str(buf, cap, pos, "/");
    pos = append_num(buf, cap, pos, st->count);
    buf[pos] = '\0';
    return pos;
}
