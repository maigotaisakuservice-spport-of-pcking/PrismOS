/* PrismOS — カラーピッカーの純粋ロジック実装。 */
#include "pickcore.h"

void pick_rgb_to_hsv(uint32_t rgb, int *h, int *s, int *v) {
    int r = (int)((rgb >> 16) & 0xFF);
    int g = (int)((rgb >> 8) & 0xFF);
    int b = (int)(rgb & 0xFF);
    int mx = r;
    if (g > mx) mx = g;
    if (b > mx) mx = b;
    int mn = r;
    if (g < mn) mn = g;
    if (b < mn) mn = b;
    int d = mx - mn;
    *v = mx;
    *s = mx == 0 ? 0 : d * 255 / mx;
    if (d == 0) {
        *h = 0;
        return;
    }
    int hh;
    if (mx == r) {
        hh = 60 * (g - b) / d;
        if (hh < 0) hh += 360;
    } else if (mx == g) {
        hh = 120 + 60 * (b - r) / d;
    } else {
        hh = 240 + 60 * (r - g) / d;
    }
    if (hh < 0) hh += 360;
    if (hh >= 360) hh -= 360;
    *h = hh;
}

void pick_format_hex(uint32_t rgb, char out[8]) {
    static const char HEX[] = "0123456789ABCDEF";
    out[0] = '#';
    for (int i = 0; i < 6; i++) {
        out[1 + i] = HEX[(rgb >> (20 - 4 * i)) & 0xF];
    }
    out[7] = '\0';
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int pick_parse_hex(const char *s, uint32_t *out) {
    if (s == NULL) {
        return 0;
    }
    if (*s == '#') {
        s++;
    }
    uint32_t v = 0;
    for (int i = 0; i < 6; i++) {
        int d = hex_digit(s[i]);
        if (d < 0) {
            return 0;
        }
        v = (v << 4) | (uint32_t)d;
    }
    if (s[6] != '\0') {
        return 0;
    }
    *out = v;
    return 1;
}

int pick_hist_push(uint32_t *hist, int count, uint32_t rgb) {
    int at = -1;
    for (int i = 0; i < count; i++) {
        if (hist[i] == rgb) {
            at = i;
            break;
        }
    }
    int top = at >= 0 ? at
                       : (count < PICK_HIST_MAX ? count
                                                : PICK_HIST_MAX - 1);
    for (int i = top; i > 0; i--) {
        hist[i] = hist[i - 1];
    }
    hist[0] = rgb;
    if (at >= 0) {
        return count;
    }
    return count < PICK_HIST_MAX ? count + 1 : PICK_HIST_MAX;
}
