/* PrismOS — 重複ファイル検索の純粋ロジック (dupcore.h) */
#include "dupcore.h"

static int name_cmp(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return (uint8_t)a[i] < (uint8_t)b[i] ? -1 : 1;
        }
        i++;
    }
    if (a[i] == b[i]) {
        return 0;
    }
    return a[i] == '\0' ? -1 : 1;
}

static int entry_before(const dupcore_entry *a,
                        const dupcore_entry *b) {
    if (a->size != b->size) {
        return a->size > b->size;
    }
    for (int i = 0; i < 32; i++) {
        if (a->hash[i] != b->hash[i]) {
            return a->hash[i] < b->hash[i];
        }
    }
    return name_cmp(a->name, b->name) < 0;
}

static int same_content(const dupcore_entry *a,
                        const dupcore_entry *b) {
    if (a->size != b->size || a->size == 0) {
        return 0;
    }
    if (!a->has_hash || !b->has_hash) {
        return 0;
    }
    for (int i = 0; i < 32; i++) {
        if (a->hash[i] != b->hash[i]) {
            return 0;
        }
    }
    return 1;
}

int dupcore_group_entries(dupcore_entry *entries, int count,
                          dupcore_group *groups,
                          uint64_t *total_waste) {
    if (total_waste != NULL) {
        *total_waste = 0;
    }
    if (entries == NULL || groups == NULL || count <= 0) {
        return 0;
    }
    if (count > DUPCORE_MAX_ENTRIES) {
        count = DUPCORE_MAX_ENTRIES;
    }
    /* 挿入ソート (最大 192 件)。 */
    for (int i = 1; i < count; i++) {
        dupcore_entry tmp = entries[i];
        int j = i - 1;
        while (j >= 0 && entry_before(&tmp, &entries[j])) {
            entries[j + 1] = entries[j];
            j--;
        }
        entries[j + 1] = tmp;
    }
    int ngroups = 0;
    int i = 0;
    while (i < count) {
        int j = i + 1;
        while (j < count &&
               same_content(&entries[i], &entries[j])) {
            j++;
        }
        if (j - i >= 2 && ngroups < DUPCORE_MAX_GROUPS) {
            dupcore_group *g = &groups[ngroups++];
            g->size = entries[i].size;
            g->count = (uint32_t)(j - i);
            g->first = (uint32_t)i;
            g->waste = entries[i].size *
                       (uint64_t)(j - i - 1);
            if (total_waste != NULL) {
                *total_waste += g->waste;
            }
        }
        i = j;
    }
    return ngroups;
}
