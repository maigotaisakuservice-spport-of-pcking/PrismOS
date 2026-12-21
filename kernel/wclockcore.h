/* PrismOS - world clock core (pure logic).
 *
 * 110-app program batch 55 (106/110). City catalogue with
 * standard UTC offsets and daylight-saving rules (US, EU,
 * AU and NZ rules, transition instants approximated in
 * UTC as documented in the source), civil date/time
 * conversion from epoch seconds, all integer arithmetic.
 */
#ifndef PRISM_WCLOCKCORE_H
#define PRISM_WCLOCKCORE_H

#include <stddef.h>
#include <stdint.h>

#define WCLOCK_CITIES 15
#define WCLOCK_MAX 12

enum {
    WCLOCK_DST_NONE = 0,
    WCLOCK_DST_US = 1,
    WCLOCK_DST_EU = 2,
    WCLOCK_DST_AU = 3,
    WCLOCK_DST_NZ = 4
};

typedef struct {
    const char *name_en;
    const char *name_ja;
    int std_offset_min; /* standard offset from UTC */
    int dst_rule;       /* WCLOCK_DST_* */
} wclock_city;

typedef struct {
    int year, month, day;
    int hour, minute, second;
    int offset_min; /* offset actually applied */
    int dst;        /* 1 when daylight saving applies */
} wclock_time;

const wclock_city *wclock_city_at(int index);
int wclock_city_index(const char *name_en);
/* Offset (minutes) for a city at an epoch second. */
int wclock_offset_at(const wclock_city *city, int64_t epoch,
                     int *dst_out);
/* Local civil time for a city at an epoch second. */
void wclock_local(const wclock_city *city, int64_t epoch,
                  wclock_time *out);
/* Civil date/time for epoch + offset minutes. */
void wclock_civil(int64_t epoch, int offset_min,
                  wclock_time *out);

#endif
