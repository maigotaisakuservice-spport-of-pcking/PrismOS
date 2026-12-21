/* PrismOS - health log core (pure logic).
 *
 * 110-app program batch 54 (102/110). Daily records of
 * weight, blood pressure, temperature and steps, with
 * averages, latest values and a weight goal. This is a
 * record keeper only: it makes no medical judgement.
 * Values are fixed-point integers (weight x10 kg,
 * temperature x10 degC).
 */
#ifndef PRISM_HEALTHCORE_H
#define PRISM_HEALTHCORE_H

#include <stddef.h>
#include <stdint.h>

#define HEALTH_MAX 128

typedef struct {
    int date;        /* YYYYMMDD */
    int weight10;    /* kg x10, 0 = not recorded */
    int systolic;    /* mmHg, 0 = not recorded */
    int diastolic;   /* mmHg, 0 = not recorded */
    int temp10;      /* degC x10, 0 = not recorded */
    int steps;       /* 0 = not recorded */
} health_entry;

typedef struct {
    health_entry entries[HEALTH_MAX];
    int count;
    int goal_weight10; /* 0 = no goal */
} health_list;

void health_init(health_list *list);
/* Add or replace the entry for a date. */
int health_put(health_list *list, int date, int weight10,
               int systolic, int diastolic, int temp10,
               int steps);
int health_remove(health_list *list, int index);
const health_entry *health_latest(const health_list *list);
/* Averages over recorded (non-zero) values; 0 if none. */
void health_averages(const health_list *list,
                     int *weight10, int *systolic,
                     int *diastolic, int *temp10,
                     int *steps);
/* Latest weight minus goal (x10 kg); 0 if unknown. */
int health_goal_diff(const health_list *list);
int health_serialize(const health_list *list, char *buf,
                     size_t cap);
int health_parse(health_list *list, const char *text,
                 size_t len);

#endif /* PRISM_HEALTHCORE_H */
