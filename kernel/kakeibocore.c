/* PrismOS - household ledger core (pure logic). */
#include "kakeibocore.h"

const char *const KAKEIBO_CAT_EN[KAKEIBO_CATS] = {
    "Food", "Housing", "Transport", "Utilities",
    "Medical", "Education", "Leisure", "Salary",
    "Bonus", "Other"};
const char *const KAKEIBO_CAT_JA[KAKEIBO_CATS] = {
    "食費", "住居", "交通", "光熱費", "医療",
    "教育", "娯楽", "給与", "賞与", "その他"};

static void kb_copy(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void kakeibo_init(kakeibo_list *list) {
    if (list != NULL) {
        list->count = 0;
    }
}

static int kb_date_valid(int date) {
    int y = date / 10000;
    int m = (date / 100) % 100;
    int d = date % 100;
    return y >= 1900 && y <= 2200 && m >= 1 && m <= 12 &&
           d >= 1 && d <= 31;
}

int kakeibo_add(kakeibo_list *list, int date, int kind,
                int category, int amount,
                const char *memo) {
    if (list == NULL || memo == NULL ||
        list->count >= KAKEIBO_MAX ||
        !kb_date_valid(date) ||
        (kind != KAKEIBO_EXPENSE && kind != KAKEIBO_INCOME) ||
        category < 0 || category >= KAKEIBO_CATS ||
        amount <= 0) {
        return -1;
    }
    int pos = list->count;
    while (pos > 0 && list->entries[pos - 1].date > date) {
        list->entries[pos] = list->entries[pos - 1];
        pos--;
    }
    list->entries[pos].date = date;
    list->entries[pos].kind = kind;
    list->entries[pos].category = category;
    list->entries[pos].amount = amount;
    kb_copy(list->entries[pos].memo,
            sizeof(list->entries[pos].memo), memo);
    list->count++;
    return pos;
}

int kakeibo_remove(kakeibo_list *list, int index) {
    if (list == NULL || index < 0 || index >= list->count) {
        return -1;
    }
    for (int i = index; i + 1 < list->count; i++) {
        list->entries[i] = list->entries[i + 1];
    }
    list->count--;
    return 0;
}

void kakeibo_month(const kakeibo_list *list, int yyyymm,
                   int *income, int *expense,
                   int *balance) {
    int inc = 0;
    int exp = 0;
    if (list != NULL) {
        for (int i = 0; i < list->count; i++) {
            const kakeibo_entry *e = &list->entries[i];
            if (e->date / 100 != yyyymm) {
                continue;
            }
            if (e->kind == KAKEIBO_INCOME) {
                inc += e->amount;
            } else {
                exp += e->amount;
            }
        }
    }
    if (income != NULL) *income = inc;
    if (expense != NULL) *expense = exp;
    if (balance != NULL) *balance = inc - exp;
}

int kakeibo_category_month(const kakeibo_list *list,
                           int yyyymm, int category,
                           int kind) {
    int total = 0;
    if (list == NULL) {
        return 0;
    }
    for (int i = 0; i < list->count; i++) {
        const kakeibo_entry *e = &list->entries[i];
        if (e->date / 100 == yyyymm &&
            e->category == category && e->kind == kind) {
            total += e->amount;
        }
    }
    return total;
}

static int kb_contains_ci(const char *hay, const char *needle) {
    if (needle[0] == '\0') {
        return 1;
    }
    for (int i = 0; hay[i] != '\0'; i++) {
        int j = 0;
        while (needle[j] != '\0' && hay[i + j] != '\0') {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) {
                break;
            }
            j++;
        }
        if (needle[j] == '\0') {
            return 1;
        }
    }
    return 0;
}

int kakeibo_search(const kakeibo_list *list,
                   const char *query, int *out, int cap) {
    if (list == NULL || query == NULL || out == NULL) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < list->count && n < cap; i++) {
        const kakeibo_entry *e = &list->entries[i];
        if (kb_contains_ci(e->memo, query) ||
            kb_contains_ci(KAKEIBO_CAT_EN[e->category],
                           query) ||
            kb_contains_ci(KAKEIBO_CAT_JA[e->category],
                           query)) {
            out[n++] = i;
        }
    }
    return n;
}

static int kb_append(char *buf, size_t cap, int pos,
                     const char *s) {
    while (*s != '\0') {
        if (pos + 1 < (int)cap) {
            buf[pos] = *s;
        }
        pos++;
        s++;
    }
    return pos;
}

static int kb_append_num(char *buf, size_t cap, int pos,
                         int v) {
    char tmp[16];
    int n = 0;
    if (v < 0) {
        tmp[n++] = '-';
        v = -v;
    }
    char rev[16];
    int r = 0;
    if (v == 0) {
        rev[r++] = '0';
    }
    while (v > 0) {
        rev[r++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (r > 0) {
        tmp[n++] = rev[--r];
    }
    tmp[n] = '\0';
    return kb_append(buf, cap, pos, tmp);
}

static int kb_finish(char *buf, size_t cap, int pos) {
    int end = pos < (int)cap - 1 ? pos : (int)cap - 1;
    buf[end] = '\0';
    return end;
}

int kakeibo_serialize(const kakeibo_list *list, char *buf,
                      size_t cap) {
    if (list == NULL || buf == NULL || cap == 0) {
        return -1;
    }
    int pos = 0;
    for (int i = 0; i < list->count; i++) {
        const kakeibo_entry *e = &list->entries[i];
        pos = kb_append_num(buf, cap, pos, e->date);
        pos = kb_append(buf, cap, pos, "\t");
        pos = kb_append_num(buf, cap, pos, e->kind);
        pos = kb_append(buf, cap, pos, "\t");
        pos = kb_append_num(buf, cap, pos, e->category);
        pos = kb_append(buf, cap, pos, "\t");
        pos = kb_append_num(buf, cap, pos, e->amount);
        pos = kb_append(buf, cap, pos, "\t");
        pos = kb_append(buf, cap, pos, e->memo);
        pos = kb_append(buf, cap, pos, "\n");
    }
    return kb_finish(buf, cap, pos);
}

static int kb_parse_int(const char **p) {
    int v = 0;
    int any = 0;
    while (**p >= '0' && **p <= '9') {
        v = v * 10 + (**p - '0');
        (*p)++;
        any = 1;
    }
    return any ? v : -1;
}

int kakeibo_parse(kakeibo_list *list, const char *text,
                  size_t len) {
    if (list == NULL || text == NULL) {
        return -1;
    }
    kakeibo_init(list);
    size_t pos = 0;
    while (pos < len) {
        char line[192];
        size_t n = 0;
        while (pos < len && text[pos] != '\n') {
            if (text[pos] != '\r' && n + 1 < sizeof(line)) {
                line[n++] = text[pos];
            }
            pos++;
        }
        if (pos < len) {
            pos++;
        }
        line[n] = '\0';
        if (n == 0) {
            continue;
        }
        const char *p = line;
        int date = kb_parse_int(&p);
        if (date < 0 || *p != '\t') continue;
        p++;
        int kind = kb_parse_int(&p);
        if (kind < 0 || *p != '\t') continue;
        p++;
        int cat = kb_parse_int(&p);
        if (cat < 0 || *p != '\t') continue;
        p++;
        int amount = kb_parse_int(&p);
        if (amount < 0 || *p != '\t') continue;
        p++;
        kakeibo_add(list, date, kind, cat, amount, p);
    }
    return list->count;
}

int kakeibo_csv(const kakeibo_list *list, char *buf,
                size_t cap) {
    if (list == NULL || buf == NULL || cap == 0) {
        return -1;
    }
    int pos = kb_append(buf, cap, 0,
                        "date,kind,category,amount,memo\n");
    for (int i = 0; i < list->count; i++) {
        const kakeibo_entry *e = &list->entries[i];
        pos = kb_append_num(buf, cap, pos, e->date / 10000);
        pos = kb_append(buf, cap, pos, "-");
        int m = (e->date / 100) % 100;
        if (m < 10) pos = kb_append(buf, cap, pos, "0");
        pos = kb_append_num(buf, cap, pos, m);
        pos = kb_append(buf, cap, pos, "-");
        int d = e->date % 100;
        if (d < 10) pos = kb_append(buf, cap, pos, "0");
        pos = kb_append_num(buf, cap, pos, d);
        pos = kb_append(buf, cap, pos, ",");
        pos = kb_append(buf, cap, pos,
                        e->kind == KAKEIBO_INCOME
                            ? "income"
                            : "expense");
        pos = kb_append(buf, cap, pos, ",");
        pos = kb_append(buf, cap, pos,
                        KAKEIBO_CAT_EN[e->category]);
        pos = kb_append(buf, cap, pos, ",");
        pos = kb_append_num(buf, cap, pos, e->amount);
        pos = kb_append(buf, cap, pos, ",");
        /* Memo without commas/newlines (kept simple). */
        for (int j = 0; e->memo[j] != '\0'; j++) {
            char tmp[2] = {e->memo[j], '\0'};
            if (tmp[0] == ',' || tmp[0] == '\n') {
                tmp[0] = ' ';
            }
            pos = kb_append(buf, cap, pos, tmp);
        }
        pos = kb_append(buf, cap, pos, "\n");
    }
    return kb_finish(buf, cap, pos);
}
