#include "fontcore.h"
int font_classify(uint32_t cp) {
    if (cp >= 0x20 && cp <= 0x7E) return 0;
    if ((cp >= 0x3040 && cp <= 0x30FF) ||
        (cp >= 0xFF66 && cp <= 0xFF9D)) return 1;
    if (cp >= 0x4E00 && cp <= 0x9FFF) return 2;
    return 3;
}
uint32_t font_coverage_permille(uint32_t have, uint32_t total) {
    if (total == 0) return 0;
    if (have > total) have = total;
    return (uint32_t)(((uint64_t)have * 1000u) / total);
}
uint32_t font_next_px(uint32_t px, int dir) {
    static const uint32_t sizes[6] = {12, 16, 20, 24, 32, 48};
    int i = 0;
    while (i < 5 && sizes[i] < px) i++;
    if (dir > 0 && i < 5) i++;
    if (dir < 0 && i > 0) i--;
    return sizes[i];
}
