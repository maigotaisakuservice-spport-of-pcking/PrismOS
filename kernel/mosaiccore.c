/* PrismOS — モザイク/ぼかしの純粋ロジック
 * (110 本プログラム第 48 弾)。 */
#include "mosaiccore.h"

static void mosaic_norm_rect(int w, int h, int *x0, int *y0, int *x1,
                      int *y1) {
    if (*x0 > *x1) {
        int t = *x0;
        *x0 = *x1;
        *x1 = t;
    }
    if (*y0 > *y1) {
        int t = *y0;
        *y0 = *y1;
        *y1 = t;
    }
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 >= w) *x1 = w - 1;
    if (*y1 >= h) *y1 = h - 1;
}

int mosaic_apply(uint8_t *rgb, int w, int h, int x0, int y0,
                 int x1, int y1, int block) {
    if (rgb == NULL || w <= 0 || h <= 0 || block < 2) {
        return 0;
    }
    mosaic_norm_rect(w, h, &x0, &y0, &x1, &y1);
    if (x0 > x1 || y0 > y1) {
        return 0;
    }
    int changed = 0;
    for (int by = y0; by <= y1; by += block) {
        for (int bx = x0; bx <= x1; bx += block) {
            int ex = bx + block - 1;
            int ey = by + block - 1;
            if (ex > x1) ex = x1;
            if (ey > y1) ey = y1;
            uint32_t sum[3] = {0, 0, 0};
            int n = 0;
            for (int y = by; y <= ey; y++) {
                for (int x = bx; x <= ex; x++) {
                    const uint8_t *p =
                        rgb + ((size_t)y * (size_t)w +
                               (size_t)x) * 3u;
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    n++;
                }
            }
            uint8_t avg[3];
            for (int c = 0; c < 3; c++) {
                avg[c] = (uint8_t)((sum[c] + (uint32_t)n / 2u) /
                                   (uint32_t)n);
            }
            for (int y = by; y <= ey; y++) {
                for (int x = bx; x <= ex; x++) {
                    uint8_t *p = rgb + ((size_t)y * (size_t)w +
                                        (size_t)x) * 3u;
                    if (p[0] != avg[0] || p[1] != avg[1] ||
                        p[2] != avg[2]) {
                        changed++;
                    }
                    p[0] = avg[0];
                    p[1] = avg[1];
                    p[2] = avg[2];
                }
            }
        }
    }
    return changed;
}

int blur_apply(uint8_t *rgb, int w, int h, int x0, int y0,
               int x1, int y1, int radius, uint8_t *scratch) {
    if (rgb == NULL || scratch == NULL || w <= 0 || h <= 0 ||
        radius < 1) {
        return 0;
    }
    mosaic_norm_rect(w, h, &x0, &y0, &x1, &y1);
    if (x0 > x1 || y0 > y1) {
        return 0;
    }
    size_t total = (size_t)w * (size_t)h * 3u;
    for (size_t i = 0; i < total; i++) {
        scratch[i] = rgb[i];
    }
    int changed = 0;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            uint32_t sum[3] = {0, 0, 0};
            int n = 0;
            int sy0 = y - radius < y0 ? y0 : y - radius;
            int sy1 = y + radius > y1 ? y1 : y + radius;
            int sx0 = x - radius < x0 ? x0 : x - radius;
            int sx1 = x + radius > x1 ? x1 : x + radius;
            for (int sy = sy0; sy <= sy1; sy++) {
                for (int sx = sx0; sx <= sx1; sx++) {
                    const uint8_t *p =
                        scratch + ((size_t)sy * (size_t)w +
                                   (size_t)sx) * 3u;
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    n++;
                }
            }
            uint8_t *p = rgb + ((size_t)y * (size_t)w +
                                (size_t)x) * 3u;
            int diff = 0;
            for (int c = 0; c < 3; c++) {
                uint8_t v = (uint8_t)((sum[c] +
                                       (uint32_t)n / 2u) /
                                      (uint32_t)n);
                if (p[c] != v) {
                    diff = 1;
                }
                p[c] = v;
            }
            changed += diff;
        }
    }
    return changed;
}

int mosaic_outside_changed(const uint8_t *rgb,
                           const uint8_t *orig, int w, int h,
                           int x0, int y0, int x1, int y1) {
    if (rgb == NULL || orig == NULL || w <= 0 || h <= 0) {
        return 0;
    }
    mosaic_norm_rect(w, h, &x0, &y0, &x1, &y1);
    int changed = 0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            if (x >= x0 && x <= x1 && y >= y0 && y <= y1) {
                continue;
            }
            const uint8_t *p = rgb + ((size_t)y * (size_t)w +
                                      (size_t)x) * 3u;
            const uint8_t *q = orig + ((size_t)y * (size_t)w +
                                       (size_t)x) * 3u;
            if (p[0] != q[0] || p[1] != q[1] || p[2] != q[2]) {
                changed++;
            }
        }
    }
    return changed;
}
