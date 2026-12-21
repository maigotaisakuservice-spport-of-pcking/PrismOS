/* PrismOS — 高速ファイル検索の純粋ロジック (searchcore.h) */
#include "searchcore.h"

static int lower_of(int c) {
    if (c >= 'A' && c <= 'Z') {
        return c + ('a' - 'A');
    }
    return c;
}

static size_t slen(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

/* 部分一致の開始位置。無ければ -1。 */
static int find_at(const char *name, const char *query) {
    size_t nl = slen(name);
    size_t ql = slen(query);
    if (ql == 0) {
        return 0;
    }
    if (ql > nl) {
        return -1;
    }
    for (size_t i = 0; i + ql <= nl; i++) {
        size_t j = 0;
        while (j < ql &&
               lower_of((uint8_t)name[i + j]) ==
                   lower_of((uint8_t)query[j])) {
            j++;
        }
        if (j == ql) {
            return (int)i;
        }
    }
    return -1;
}

int searchcore_match(const char *name, const char *query) {
    if (name == NULL || query == NULL) {
        return 0;
    }
    return find_at(name, query) >= 0;
}

int searchcore_ext_ok(const char *name, const char *ext) {
    if (name == NULL || ext == NULL) {
        return 0;
    }
    if (ext[0] == '.') {
        ext++;
    }
    if (ext[0] == '\0') {
        return 1;
    }
    size_t nl = slen(name);
    size_t el = slen(ext);
    /* 拡張子は最後のドットの後ろ全体と比べる。 */
    size_t dot = nl;
    for (size_t i = 0; i < nl; i++) {
        if (name[i] == '.') {
            dot = i;
        }
    }
    if (dot == nl || dot + 1 >= nl) {
        return 0;
    }
    if (nl - dot - 1 != el) {
        return 0;
    }
    for (size_t i = 0; i < el; i++) {
        if (lower_of((uint8_t)name[dot + 1 + i]) !=
            lower_of((uint8_t)ext[i])) {
            return 0;
        }
    }
    return 1;
}

int searchcore_size_ok(uint64_t size, uint32_t filter) {
    switch (filter) {
    case SEARCH_SIZE_ANY:
        return 1;
    case SEARCH_SIZE_SMALL:
        return size <= 16384u;
    case SEARCH_SIZE_MEDIUM:
        return size > 16384u && size <= 262144u;
    case SEARCH_SIZE_LARGE:
        return size > 262144u;
    case SEARCH_SIZE_EMPTY:
        return size == 0;
    default:
        return 0;
    }
}

int searchcore_score(const char *name, const char *query) {
    if (name == NULL || query == NULL) {
        return 1000000;
    }
    int at = find_at(name, query);
    if (at < 0) {
        return 1000000;
    }
    return at * 256 + (int)slen(name);
}
