/* PrismOS — 透かし入れの純粋ロジック (74/110)。 */
#include "wmcore.h"

void wm_position(int img_w, int img_h, int mark_w, int mark_h,
                 int pos, int *x_out, int *y_out) {
    int margin = 6;
    int x = margin;
    int y = margin;
    switch (pos) {
    case WM_POS_BOTTOM_RIGHT:
        x = img_w - mark_w - margin;
        y = img_h - mark_h - margin;
        break;
    case WM_POS_BOTTOM_LEFT:
        x = margin;
        y = img_h - mark_h - margin;
        break;
    case WM_POS_TOP_RIGHT:
        x = img_w - mark_w - margin;
        y = margin;
        break;
    case WM_POS_CENTER:
        x = (img_w - mark_w) / 2;
        y = (img_h - mark_h) / 2;
        break;
    default: /* top-left */
        x = margin;
        y = margin;
        break;
    }
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    *x_out = x;
    *y_out = y;
}

static int blend_channel(int dst, int src, int alpha) {
    /* alpha は 0..255。 */
    return (src * alpha + dst * (255 - alpha)) / 255;
}

int wm_apply_mask(uint8_t *rgb, int w, int h,
                  const uint8_t *mask, int mark_w, int mark_h,
                  int x, int y, uint32_t color, int opacity) {
    if (opacity < 0) opacity = 0;
    if (opacity > 100) opacity = 100;
    int changed = 0;
    int cr = (int)(color >> 16) & 0xFF;
    int cg = (int)(color >> 8) & 0xFF;
    int cb = (int)color & 0xFF;
    for (int my = 0; my < mark_h; my++) {
        int dy = y + my;
        if (dy < 0 || dy >= h) {
            continue;
        }
        for (int mx = 0; mx < mark_w; mx++) {
            int dx = x + mx;
            if (dx < 0 || dx >= w) {
                continue;
            }
            int m = mask[my * mark_w + mx];
            if (m == 0) {
                continue;
            }
            int alpha = m * opacity / 100;
            if (alpha == 0) {
                continue;
            }
            uint8_t *p =
                rgb + ((size_t)dy * (size_t)w + dx) * 3u;
            int nr = blend_channel(p[0], cr, alpha);
            int ng = blend_channel(p[1], cg, alpha);
            int nb = blend_channel(p[2], cb, alpha);
            if (nr != p[0] || ng != p[1] || nb != p[2]) {
                changed++;
            }
            p[0] = (uint8_t)nr;
            p[1] = (uint8_t)ng;
            p[2] = (uint8_t)nb;
        }
    }
    return changed;
}

int wm_apply_image(uint8_t *rgb, int w, int h,
                   const uint8_t *stamp, int stamp_w,
                   int stamp_h, int x, int y, int opacity) {
    if (opacity < 0) opacity = 0;
    if (opacity > 100) opacity = 100;
    int alpha = opacity * 255 / 100;
    int changed = 0;
    for (int sy = 0; sy < stamp_h; sy++) {
        int dy = y + sy;
        if (dy < 0 || dy >= h) {
            continue;
        }
        for (int sx = 0; sx < stamp_w; sx++) {
            int dx = x + sx;
            if (dx < 0 || dx >= w) {
                continue;
            }
            const uint8_t *s =
                stamp + ((size_t)sy * (size_t)stamp_w + sx) *
                            3u;
            uint8_t *p =
                rgb + ((size_t)dy * (size_t)w + dx) * 3u;
            int nr = blend_channel(p[0], s[0], alpha);
            int ng = blend_channel(p[1], s[1], alpha);
            int nb = blend_channel(p[2], s[2], alpha);
            if (nr != p[0] || ng != p[1] || nb != p[2]) {
                changed++;
            }
            p[0] = (uint8_t)nr;
            p[1] = (uint8_t)ng;
            p[2] = (uint8_t)nb;
        }
    }
    return changed;
}
