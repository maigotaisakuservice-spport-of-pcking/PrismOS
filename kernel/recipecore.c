/* PrismOS - recipe manager core (pure logic). */
#include "recipecore.h"

static int gcd_i(int a, int b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a == 0 ? 1 : a;
}

static void copy_clean(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (src == NULL) src = "";
    while (src[i] != '\0' && i + 1 < cap) {
        char c = src[i];
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        dst[i] = c;
        i++;
    }
    dst[i] = '\0';
}

void recipe_init(recipe_list *list) {
    if (list != NULL) list->count = 0;
}

int recipe_add(recipe_list *list, const char *title,
               int servings, const char *steps) {
    if (list == NULL || title == NULL || title[0] == '\0' ||
        servings < 1 || servings > 64 ||
        list->count >= RECIPE_MAX) {
        return -1;
    }
    recipe_entry *e = &list->entries[list->count];
    copy_clean(e->title, sizeof(e->title), title);
    e->servings = servings;
    copy_clean(e->steps, sizeof(e->steps), steps);
    e->ing_count = 0;
    return list->count++;
}

int recipe_add_ing(recipe_list *list, int index,
                   const char *name, int num, int den,
                   const char *unit) {
    if (list == NULL || index < 0 || index >= list->count ||
        name == NULL || name[0] == '\0' || num <= 0 ||
        den <= 0 || num > 100000 || den > 1000) {
        return -1;
    }
    recipe_entry *e = &list->entries[index];
    if (e->ing_count >= RECIPE_ING_MAX) return -1;
    int g = gcd_i(num, den);
    recipe_ing *ing = &e->ings[e->ing_count];
    copy_clean(ing->name, sizeof(ing->name), name);
    ing->num = num / g;
    ing->den = den / g;
    copy_clean(ing->unit, sizeof(ing->unit), unit);
    e->ing_count++;
    return 0;
}

int recipe_remove(recipe_list *list, int index) {
    if (list == NULL || index < 0 || index >= list->count) {
        return -1;
    }
    for (int i = index; i + 1 < list->count; i++) {
        list->entries[i] = list->entries[i + 1];
    }
    list->count--;
    return 0;
}

static char lower_c(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}

static int contains_ci(const char *hay, const char *needle) {
    if (needle[0] == '\0') return 1;
    for (size_t i = 0; hay[i] != '\0'; i++) {
        size_t j = 0;
        while (needle[j] != '\0' && hay[i + j] != '\0' &&
               lower_c(hay[i + j]) == lower_c(needle[j])) {
            j++;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

int recipe_search(const recipe_list *list, const char *query,
                  int *out, int out_max) {
    if (list == NULL || query == NULL) return 0;
    int n = 0;
    for (int i = 0; i < list->count; i++) {
        const recipe_entry *e = &list->entries[i];
        int hit = contains_ci(e->title, query);
        for (int k = 0; !hit && k < e->ing_count; k++) {
            hit = contains_ci(e->ings[k].name, query);
        }
        if (hit) {
            if (out != NULL && n < out_max) out[n] = i;
            n++;
        }
    }
    return n;
}

int recipe_scale(const recipe_ing *ing, int base, int target,
                 int *num, int *den) {
    if (ing == NULL || base < 1 || target < 1 ||
        num == NULL || den == NULL) {
        return -1;
    }
    long n = (long)ing->num * target;
    long d = (long)ing->den * base;
    long a = n, b = d;
    while (b != 0) {
        long t = a % b;
        a = b;
        b = t;
    }
    long g = a == 0 ? 1 : a;
    *num = (int)(n / g);
    *den = (int)(d / g);
    return 0;
}

int recipe_scale_x100(const recipe_ing *ing, int base,
                      int target) {
    int num, den;
    if (recipe_scale(ing, base, target, &num, &den) != 0) {
        return 0;
    }
    return (int)(((long)num * 100 + den / 2) / den);
}

int recipe_parse_qty(const char *s, int *num, int *den) {
    if (s == NULL || num == NULL || den == NULL) return -1;
    long whole = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9') {
        whole = whole * 10 + (*s - '0');
        if (whole > 100000) return -1;
        digits++;
        s++;
    }
    if (digits == 0) return -1;
    long n = whole, d = 1;
    if (*s == '/') {
        s++;
        long dd = 0;
        int dd_digits = 0;
        while (*s >= '0' && *s <= '9') {
            dd = dd * 10 + (*s - '0');
            dd_digits++;
            s++;
        }
        if (dd_digits == 0 || dd <= 0 || dd > 1000) return -1;
        d = dd;
    } else if (*s == '.') {
        s++;
        long frac = 0, scale = 1;
        int f_digits = 0;
        while (*s >= '0' && *s <= '9' && f_digits < 3) {
            frac = frac * 10 + (*s - '0');
            scale *= 10;
            f_digits++;
            s++;
        }
        if (f_digits == 0) return -1;
        n = whole * scale + frac;
        d = scale;
    }
    if (*s != '\0' || n <= 0) return -1;
    long a = n, b = d;
    while (b != 0) {
        long t = a % b;
        a = b;
        b = t;
    }
    long g = a == 0 ? 1 : a;
    *num = (int)(n / g);
    *den = (int)(d / g);
    return 0;
}

static int put_str(char *buf, size_t cap, size_t *pos,
                   const char *s) {
    while (*s != '\0') {
        if (*pos + 1 >= cap) return -1;
        buf[(*pos)++] = *s++;
    }
    return 0;
}

static int put_num(char *buf, size_t cap, size_t *pos, int v) {
    char tmp[16];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    char rev[16];
    int r = 0;
    while (v > 0) {
        rev[r++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (r > 0) tmp[n++] = rev[--r];
    tmp[n] = '\0';
    return put_str(buf, cap, pos, tmp);
}

int recipe_serialize(const recipe_list *list, char *buf,
                     size_t cap) {
    if (list == NULL || buf == NULL || cap < 2) return -1;
    size_t pos = 0;
    for (int i = 0; i < list->count; i++) {
        const recipe_entry *e = &list->entries[i];
        if (put_str(buf, cap, &pos, "R\t") != 0 ||
            put_str(buf, cap, &pos, e->title) != 0 ||
            put_str(buf, cap, &pos, "\t") != 0 ||
            put_num(buf, cap, &pos, e->servings) != 0 ||
            put_str(buf, cap, &pos, "\t") != 0 ||
            put_str(buf, cap, &pos, e->steps) != 0 ||
            put_str(buf, cap, &pos, "\n") != 0) {
            return -1;
        }
        for (int k = 0; k < e->ing_count; k++) {
            const recipe_ing *g = &e->ings[k];
            if (put_str(buf, cap, &pos, "I\t") != 0 ||
                put_str(buf, cap, &pos, g->name) != 0 ||
                put_str(buf, cap, &pos, "\t") != 0 ||
                put_num(buf, cap, &pos, g->num) != 0 ||
                put_str(buf, cap, &pos, "\t") != 0 ||
                put_num(buf, cap, &pos, g->den) != 0 ||
                put_str(buf, cap, &pos, "\t") != 0 ||
                put_str(buf, cap, &pos, g->unit) != 0 ||
                put_str(buf, cap, &pos, "\n") != 0) {
                return -1;
            }
        }
    }
    buf[pos] = '\0';
    return (int)pos;
}

static int parse_int_field(const char *s, size_t len) {
    int v = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (s[i] - '0');
    }
    return len == 0 ? -1 : v;
}

int recipe_parse(recipe_list *list, const char *buf,
                 size_t len) {
    if (list == NULL || buf == NULL) return -1;
    recipe_init(list);
    size_t pos = 0;
    int cur = -1;
    while (pos < len) {
        size_t line_end = pos;
        while (line_end < len && buf[line_end] != '\n') {
            line_end++;
        }
        /* Split the line into up to 5 tab fields. */
        const char *f[5];
        size_t fl[5];
        int nf = 0;
        size_t start = pos;
        for (size_t i = pos; i <= line_end && nf < 5; i++) {
            if (i == line_end || buf[i] == '\t') {
                f[nf] = buf + start;
                fl[nf] = i - start;
                nf++;
                start = i + 1;
            }
        }
        if (nf >= 1 && fl[0] == 1 && f[0][0] == 'R' &&
            nf >= 4) {
            char title[48], steps[256];
            size_t tn = fl[1] < sizeof(title) - 1
                            ? fl[1] : sizeof(title) - 1;
            for (size_t i = 0; i < tn; i++) title[i] = f[1][i];
            title[tn] = '\0';
            size_t sn = fl[3] < sizeof(steps) - 1
                            ? fl[3] : sizeof(steps) - 1;
            for (size_t i = 0; i < sn; i++) steps[i] = f[3][i];
            steps[sn] = '\0';
            int servings = parse_int_field(f[2], fl[2]);
            cur = recipe_add(list, title, servings, steps);
        } else if (nf >= 1 && fl[0] == 1 && f[0][0] == 'I' &&
                   nf >= 5 && cur >= 0) {
            char name[32], unit[16];
            size_t nn = fl[1] < sizeof(name) - 1
                            ? fl[1] : sizeof(name) - 1;
            for (size_t i = 0; i < nn; i++) name[i] = f[1][i];
            name[nn] = '\0';
            size_t un = fl[4] < sizeof(unit) - 1
                            ? fl[4] : sizeof(unit) - 1;
            for (size_t i = 0; i < un; i++) unit[i] = f[4][i];
            unit[un] = '\0';
            (void)recipe_add_ing(
                list, cur, name, parse_int_field(f[2], fl[2]),
                parse_int_field(f[3], fl[3]), unit);
        }
        pos = line_end + 1;
    }
    return list->count;
}
