/* PrismOS - mouse gesture core (pure logic).
 *
 * 110-app program batch 54 (100/110). A gesture is a
 * sequence of direction segments (U/D/L/R) traced while
 * the right mouse button is held. Bindings map a
 * pattern to an action id; the shell executes it.
 */
#ifndef PRISM_GESTCORE_H
#define PRISM_GESTCORE_H

#include <stddef.h>
#include <stdint.h>

#define GEST_PATTERN_MAX 8
#define GEST_BIND_MAX 16
#define GEST_TEXT_CAP 160
/* Segment length in pixels before a direction counts. */
#define GEST_SEGMENT_PX 24

/* Action ids executed by the shell. */
#define GEST_ACT_NONE 0
#define GEST_ACT_LAUNCHER 1
#define GEST_ACT_TERMINAL 2
#define GEST_ACT_FILES 3
#define GEST_ACT_SETTINGS 4
#define GEST_ACT_BROWSER 5
#define GEST_ACT_NOTES 6
#define GEST_ACT_MAX 6

typedef struct {
    char pattern[GEST_PATTERN_MAX + 1];
    int action;
} gest_binding;

typedef struct {
    gest_binding binds[GEST_BIND_MAX];
    int count;
} gest_table;

typedef struct {
    int active;
    int anchor_x;
    int anchor_y;
    char pattern[GEST_PATTERN_MAX + 1];
    int len;
} gest_track;

void gest_track_init(gest_track *t);
void gest_track_begin(gest_track *t, int x, int y);
/* Feed a pointer position. Returns 1 when a new
 * direction segment was appended. */
int gest_track_move(gest_track *t, int x, int y);
/* Finish; pattern stays in t->pattern. Returns length. */
int gest_track_end(gest_track *t);

void gest_defaults(gest_table *table);
int gest_pattern_valid(const char *pattern);
/* Set/replace a binding. action 0 removes it. */
int gest_set(gest_table *table, const char *pattern,
             int action);
int gest_lookup(const gest_table *table,
                const char *pattern);
/* "L=1,R=5,UD=2" form. Parse returns count or -1. */
int gest_parse(const char *text, gest_table *table);
int gest_serialize(const gest_table *table, char *buf,
                   size_t cap);

#endif /* PRISM_GESTCORE_H */
