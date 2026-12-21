#include "schedcore.h"
uint32_t sched_next_run(uint32_t kind, uint32_t hour,
                        uint32_t minute, uint32_t interval_min,
                        uint32_t now, uint32_t last) {
    if (kind == SCHED_KIND_INTERVAL) {
        if (interval_min == 0 || interval_min > 10080u) return 0;
        uint32_t base = last ? last : now;
        uint32_t next = base + interval_min * 60u;
        while (next <= now) next += interval_min * 60u;
        return next;
    }
    if (kind != SCHED_KIND_DAILY || hour > 23 || minute > 59)
        return 0;
    uint32_t day = now - (now % 86400u);
    uint32_t next = day + hour * 3600u + minute * 60u;
    if (next <= now) next += 86400u;
    return next;
}
int sched_due(uint32_t next, uint32_t now) {
    return next != 0 && now >= next;
}
