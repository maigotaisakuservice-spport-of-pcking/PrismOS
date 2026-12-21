/* PrismOS — 読書管理の純粋ロジック (実装) */
#include "bookcore.h"

static void copy_clean(char *dst, size_t cap, const char *src) {
    size_t p = 0;
    if (src == NULL) src = "";
    while (src[p] != '\0' && p + 1 < cap) {
        char c = src[p];
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        dst[p] = c;
        p++;
    }
    dst[p] = '\0';
}

void book_init(book_list *list) {
    list->count = 0;
}

int book_add(book_list *list, const char *title,
             const char *author, int pages) {
    if (list->count >= BOOK_MAX || title == NULL ||
        title[0] == '\0') {
        return -1;
    }
    book_entry *b = &list->books[list->count];
    copy_clean(b->title, sizeof(b->title), title);
    copy_clean(b->author, sizeof(b->author), author);
    b->memo[0] = '\0';
    b->pages = pages < 0 ? 0 : pages;
    b->read = 0;
    b->rating = 0;
    return list->count++;
}

int book_remove(book_list *list, int index) {
    if (index < 0 || index >= list->count) return -1;
    for (int i = index; i + 1 < list->count; i++) {
        list->books[i] = list->books[i + 1];
    }
    list->count--;
    return 0;
}

void book_set_read(book_list *list, int index, int read) {
    if (index < 0 || index >= list->count) return;
    book_entry *b = &list->books[index];
    if (read < 0) read = 0;
    if (b->pages > 0 && read > b->pages) read = b->pages;
    b->read = read;
}

void book_set_rating(book_list *list, int index, int rating) {
    if (index < 0 || index >= list->count) return;
    if (rating < 0) rating = 0;
    if (rating > 5) rating = 5;
    list->books[index].rating = rating;
}

int book_progress_permille(const book_entry *b) {
    if (b->pages <= 0) return 0;
    int read = b->read;
    if (read > b->pages) read = b->pages;
    if (read < 0) read = 0;
    return read * 1000 / b->pages;
}

static int lower_of(int c) {
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static int contains_ci(const char *hay, const char *needle) {
    if (needle[0] == '\0') return 1;
    for (int i = 0; hay[i] != '\0'; i++) {
        int j = 0;
        while (needle[j] != '\0' && hay[i + j] != '\0' &&
               lower_of((uint8_t)hay[i + j]) ==
                   lower_of((uint8_t)needle[j])) {
            j++;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

int book_search(const book_list *list, const char *query,
                int *out, int out_cap) {
    int n = 0;
    for (int i = 0; i < list->count; i++) {
        if (contains_ci(list->books[i].title, query) ||
            contains_ci(list->books[i].author, query)) {
            if (n < out_cap) out[n] = i;
            n++;
        }
    }
    return n;
}

static int str_cmp(const char *a, const char *b) {
    int i = 0;
    while (a[i] != '\0' && a[i] == b[i]) i++;
    return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
}

void book_sort(book_list *list, int mode) {
    for (int i = 1; i < list->count; i++) {
        book_entry tmp = list->books[i];
        int j = i - 1;
        while (j >= 0) {
            int before;
            if (mode == 1) {
                before = list->books[j].rating < tmp.rating;
            } else if (mode == 2) {
                before = book_progress_permille(&list->books[j]) <
                         book_progress_permille(&tmp);
            } else {
                before = str_cmp(list->books[j].title, tmp.title) > 0;
            }
            if (!before) break;
            list->books[j + 1] = list->books[j];
            j--;
        }
        list->books[j + 1] = tmp;
    }
}

static int append_str(char *buf, size_t cap, int p, const char *s) {
    while (*s != '\0' && p + 1 < (int)cap) {
        buf[p++] = *s++;
    }
    return p;
}

static int append_int(char *buf, size_t cap, int p, int v) {
    char tmp[12];
    int t = 0;
    if (v < 0) {
        if (p + 1 < (int)cap) buf[p++] = '-';
        v = -v;
    }
    if (v == 0) tmp[t++] = '0';
    while (v > 0) {
        tmp[t++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (t > 0 && p + 1 < (int)cap) buf[p++] = tmp[--t];
    return p;
}

int book_serialize(const book_list *list, char *buf, size_t cap) {
    int p = 0;
    for (int i = 0; i < list->count; i++) {
        const book_entry *b = &list->books[i];
        p = append_str(buf, cap, p, b->title);
        p = append_str(buf, cap, p, "\t");
        p = append_str(buf, cap, p, b->author);
        p = append_str(buf, cap, p, "\t");
        p = append_int(buf, cap, p, b->pages);
        p = append_str(buf, cap, p, "\t");
        p = append_int(buf, cap, p, b->read);
        p = append_str(buf, cap, p, "\t");
        p = append_int(buf, cap, p, b->rating);
        p = append_str(buf, cap, p, "\t");
        p = append_str(buf, cap, p, b->memo);
        p = append_str(buf, cap, p, "\n");
    }
    if (p < (int)cap) buf[p] = '\0';
    return p;
}

static int parse_int_field(const char *p, const char *end) {
    int sign = 1;
    if (p < end && *p == '-') {
        sign = -1;
        p++;
    }
    int v = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        p++;
    }
    return sign * v;
}

int book_parse(book_list *list, const char *buf, size_t len) {
    book_init(list);
    size_t pos = 0;
    while (pos < len && list->count < BOOK_MAX) {
        size_t e = pos;
        while (e < len && buf[e] != '\n') e++;
        if (e > pos) {
            /* 6 フィールドに分ける。 */
            const char *fields[6];
            int flens[6];
            int nf = 0;
            size_t start = pos;
            for (size_t i = pos; i <= e && nf < 6; i++) {
                if (i == e || buf[i] == '\t') {
                    fields[nf] = buf + start;
                    flens[nf] = (int)(i - start);
                    nf++;
                    start = i + 1;
                }
            }
            if (nf >= 1 && flens[0] > 0) {
                book_entry *b = &list->books[list->count];
                char tmp[BOOK_TITLE_MAX];
                int n = flens[0] < BOOK_TITLE_MAX - 1
                            ? flens[0]
                            : BOOK_TITLE_MAX - 1;
                for (int i = 0; i < n; i++) tmp[i] = fields[0][i];
                tmp[n] = '\0';
                copy_clean(b->title, sizeof(b->title), tmp);
                b->author[0] = '\0';
                b->memo[0] = '\0';
                b->pages = b->read = b->rating = 0;
                if (nf >= 2) {
                    char atmp[BOOK_AUTHOR_MAX];
                    int an = flens[1] < BOOK_AUTHOR_MAX - 1
                                 ? flens[1]
                                 : BOOK_AUTHOR_MAX - 1;
                    for (int i = 0; i < an; i++) atmp[i] = fields[1][i];
                    atmp[an] = '\0';
                    copy_clean(b->author, sizeof(b->author), atmp);
                }
                if (nf >= 3) {
                    b->pages = parse_int_field(
                        fields[2], fields[2] + flens[2]);
                }
                if (nf >= 4) {
                    b->read = parse_int_field(
                        fields[3], fields[3] + flens[3]);
                }
                if (nf >= 5) {
                    b->rating = parse_int_field(
                        fields[4], fields[4] + flens[4]);
                }
                if (nf >= 6) {
                    char mtmp[BOOK_MEMO_MAX];
                    int mn = flens[5] < BOOK_MEMO_MAX - 1
                                 ? flens[5]
                                 : BOOK_MEMO_MAX - 1;
                    for (int i = 0; i < mn; i++) mtmp[i] = fields[5][i];
                    mtmp[mn] = '\0';
                    copy_clean(b->memo, sizeof(b->memo), mtmp);
                }
                if (b->pages < 0) b->pages = 0;
                book_set_read(list, list->count, b->read);
                book_set_rating(list, list->count, b->rating);
                list->count++;
            }
        }
        pos = e + 1;
    }
    return list->count;
}
