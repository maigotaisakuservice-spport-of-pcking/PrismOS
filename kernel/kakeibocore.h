/* PrismOS - household ledger core (pure logic).
 *
 * 110-app program batch 54 (101/110). Income/expense
 * entries in whole yen, monthly totals, per-category
 * totals, memo search, TSV storage and CSV export.
 */
#ifndef PRISM_KAKEIBOCORE_H
#define PRISM_KAKEIBOCORE_H

#include <stddef.h>
#include <stdint.h>

#define KAKEIBO_MAX 128
#define KAKEIBO_MEMO_MAX 48
#define KAKEIBO_CATS 10
#define KAKEIBO_EXPENSE 0
#define KAKEIBO_INCOME 1

typedef struct {
    int date; /* YYYYMMDD */
    int kind; /* KAKEIBO_EXPENSE / KAKEIBO_INCOME */
    int category;
    int amount; /* yen, positive */
    char memo[KAKEIBO_MEMO_MAX];
} kakeibo_entry;

typedef struct {
    kakeibo_entry entries[KAKEIBO_MAX];
    int count;
} kakeibo_list;

extern const char *const KAKEIBO_CAT_EN[KAKEIBO_CATS];
extern const char *const KAKEIBO_CAT_JA[KAKEIBO_CATS];

void kakeibo_init(kakeibo_list *list);
/* Returns index or -1. Entries stay sorted by date. */
int kakeibo_add(kakeibo_list *list, int date, int kind,
                int category, int amount,
                const char *memo);
int kakeibo_remove(kakeibo_list *list, int index);
/* Totals for one month (yyyymm). Any out may be NULL. */
void kakeibo_month(const kakeibo_list *list, int yyyymm,
                   int *income, int *expense,
                   int *balance);
int kakeibo_category_month(const kakeibo_list *list,
                           int yyyymm, int category,
                           int kind);
/* Case-insensitive memo/category search. */
int kakeibo_search(const kakeibo_list *list,
                   const char *query, int *out, int cap);
int kakeibo_serialize(const kakeibo_list *list, char *buf,
                      size_t cap);
int kakeibo_parse(kakeibo_list *list, const char *text,
                  size_t len);
/* CSV with header date,kind,category,amount,memo. */
int kakeibo_csv(const kakeibo_list *list, char *buf,
                size_t cap);

#endif /* PRISM_KAKEIBOCORE_H */
