/* PrismOS - recipe manager core (pure logic).
 *
 * 110-app program batch 55 (103/110). Recipes with
 * ingredients as exact fractions, serving scaling by
 * fraction arithmetic (no floating point), substring
 * search over titles and ingredient names, TSV storage.
 */
#ifndef PRISM_RECIPECORE_H
#define PRISM_RECIPECORE_H

#include <stddef.h>
#include <stdint.h>

#define RECIPE_MAX 32
#define RECIPE_ING_MAX 12

typedef struct {
    char name[32];
    int num; /* quantity numerator, > 0 */
    int den; /* quantity denominator, > 0 */
    char unit[16];
} recipe_ing;

typedef struct {
    char title[48];
    int servings; /* base servings, 1..64 */
    char steps[256]; /* steps separated by ';' */
    recipe_ing ings[RECIPE_ING_MAX];
    int ing_count;
} recipe_entry;

typedef struct {
    recipe_entry entries[RECIPE_MAX];
    int count;
} recipe_list;

void recipe_init(recipe_list *list);
/* Add a recipe; returns index or -1. */
int recipe_add(recipe_list *list, const char *title,
               int servings, const char *steps);
int recipe_add_ing(recipe_list *list, int index,
                   const char *name, int num, int den,
                   const char *unit);
int recipe_remove(recipe_list *list, int index);
/* Substring search (ASCII case-insensitive) over title
 * and ingredient names. Empty query matches all.
 * Returns match count, fills out[] with indexes. */
int recipe_search(const recipe_list *list, const char *query,
                  int *out, int out_max);
/* Scale one ingredient from base to target servings as a
 * reduced fraction. Returns 0 on success. */
int recipe_scale(const recipe_ing *ing, int base, int target,
                 int *num, int *den);
/* Scaled quantity x100, rounded to nearest. */
int recipe_scale_x100(const recipe_ing *ing, int base,
                      int target);
/* Parse "2", "1.5" or "3/2" into a reduced fraction. */
int recipe_parse_qty(const char *s, int *num, int *den);
/* TSV serialize/parse. Serialize returns length or -1. */
int recipe_serialize(const recipe_list *list, char *buf,
                     size_t cap);
int recipe_parse(recipe_list *list, const char *buf,
                 size_t len);

#endif
