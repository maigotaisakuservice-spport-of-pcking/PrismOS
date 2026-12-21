/* PrismOS — 拡大鏡の純粋ロジック */
#include "magcore.h"

int mag_clamp_zoom(int zoom) {
    if (zoom < MAG_MIN_ZOOM) return MAG_MIN_ZOOM;
    if (zoom > MAG_MAX_ZOOM) return MAG_MAX_ZOOM;
    return zoom;
}

void mag_source_origin(int img_w, int img_h, int cx, int cy,
                       int zoom, int dst_w, int dst_h,
                       int *ox, int *oy) {
    zoom = mag_clamp_zoom(zoom);
    int vw = dst_w / zoom;
    int vh = dst_h / zoom;
    int x = cx - vw / 2;
    int y = cy - vh / 2;
    if (x > img_w - vw) x = img_w - vw;
    if (y > img_h - vh) y = img_h - vh;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    *ox = x;
    *oy = y;
}

void mag_map(int ox, int oy, int zoom, int dx, int dy,
             int *sx, int *sy) {
    zoom = mag_clamp_zoom(zoom);
    *sx = ox + dx / zoom;
    *sy = oy + dy / zoom;
}

uint32_t mag_invert(uint32_t rgb) {
    return (~rgb) & 0xFFFFFFu;
}
