#include "clipcore.h"
int clip_expired(uint32_t epoch, uint32_t now,
                 uint32_t expire_min, int pinned) {
    if (pinned || expire_min == 0 || epoch == 0) return 0;
    return now >= epoch + expire_min * 60u;
}
uint32_t clip_trim_count(uint32_t count, uint32_t max) {
    return count > max ? count - max : 0;
}
uint32_t clip_next_max(uint32_t max) {
    return max < 10 ? 10 : max < 20 ? 20 : max < 32 ? 32 : 5;
}
uint32_t clip_next_expire(uint32_t e) {
    return e == 0 ? 10 : e < 60 ? 60 : 0;
}
