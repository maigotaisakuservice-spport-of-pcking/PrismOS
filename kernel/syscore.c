#include "syscore.h"
static size_t put(char *d, size_t cap, size_t p, const char *s) {
    while (*s && p + 1 < cap) d[p++] = *s++;
    if (cap) d[p] = '\0';
    return p;
}
static size_t putu(char *d, size_t cap, size_t p, uint64_t v) {
    char rev[24]; int n = 0;
    if (!v) return put(d, cap, p, "0");
    while (v && n < 24) { rev[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) { char t[2] = {rev[--n], 0}; p = put(d, cap, p, t); }
    return p;
}
size_t sys_fmt_bytes(char *dst, size_t cap, uint64_t bytes) {
    static const char *const u[5] = {"B","KB","MB","GB","TB"};
    uint64_t unit = 1; int i = 0;
    while (i < 4 && bytes >= unit * 1024u) { unit *= 1024u; i++; }
    size_t p = 0;
    if (i == 0) { p = putu(dst, cap, p, bytes); }
    else {
        uint64_t t = bytes * 10u / unit;
        p = putu(dst, cap, p, t / 10);
        p = put(dst, cap, p, ".");
        p = putu(dst, cap, p, t % 10);
    }
    p = put(dst, cap, p, " ");
    return put(dst, cap, p, u[i]);
}
size_t sys_fmt_uptime(char *dst, size_t cap, uint64_t sec) {
    size_t p = putu(dst, cap, 0, sec / 86400u);
    p = put(dst, cap, p, "d ");
    uint64_t h = (sec / 3600u) % 24u, m = (sec / 60u) % 60u, s = sec % 60u;
    uint64_t v[3] = {h, m, s};
    for (int i = 0; i < 3; i++) {
        if (v[i] < 10) p = put(dst, cap, p, "0");
        p = putu(dst, cap, p, v[i]);
        if (i < 2) p = put(dst, cap, p, ":");
    }
    return p;
}
