/* PrismOS — カラーパレットの純粋ロジック (73/110)。 */
#include "palcore.h"

static int imax3(int a, int b, int c) {
    int m = a > b ? a : b;
    return m > c ? m : c;
}
static int imin3(int a, int b, int c) {
    int m = a < b ? a : b;
    return m < c ? m : c;
}

/* 四捨五入の整数除算 (分母は正)。切り捨てだと色相が
 * 最大 1 度ずれ、往復誤差が許容を超える色がある。 */
static int div_round(int num, int den) {
    if (num >= 0) {
        return (num + den / 2) / den;
    }
    return -((-num + den / 2) / den);
}

void pal_rgb_to_hsv(uint32_t rgb, int *h, int *s, int *v) {
    int r = (int)(rgb >> 16) & 0xFF;
    int g = (int)(rgb >> 8) & 0xFF;
    int b = (int)rgb & 0xFF;
    int mx = imax3(r, g, b);
    int mn = imin3(r, g, b);
    int d = mx - mn;
    *v = mx;
    *s = mx == 0 ? 0 : div_round(d * 255, mx);
    if (d == 0) {
        *h = 0;
        return;
    }
    int hue;
    if (mx == r) {
        hue = div_round(60 * (g - b), d);
        if (hue < 0) {
            hue += 360;
        }
    } else if (mx == g) {
        hue = 120 + div_round(60 * (b - r), d);
    } else {
        hue = 240 + div_round(60 * (r - g), d);
    }
    if (hue < 0) {
        hue += 360;
    }
    if (hue >= 360) {
        hue -= 360;
    }
    *h = hue;
}

uint32_t pal_hsv_to_rgb(int h, int s, int v) {
    h %= 360;
    if (h < 0) {
        h += 360;
    }
    if (s < 0) s = 0;
    if (s > 255) s = 255;
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    int c = div_round(v * s, 255);
    int f = h % 60;
    int x = (h / 60) % 2 == 0 ? div_round(c * f, 60)
                              : div_round(c * (60 - f), 60);
    int m = v - c;
    int r, g, b;
    switch (h / 60) {
    case 0: r = c; g = x; b = 0; break;
    case 1: r = x; g = c; b = 0; break;
    case 2: r = 0; g = c; b = x; break;
    case 3: r = 0; g = x; b = c; break;
    case 4: r = x; g = 0; b = c; break;
    default: r = c; g = 0; b = x; break;
    }
    return ((uint32_t)(r + m) << 16) |
           ((uint32_t)(g + m) << 8) | (uint32_t)(b + m);
}

uint32_t pal_rotate_hue(uint32_t rgb, int degrees) {
    int h, s, v;
    pal_rgb_to_hsv(rgb, &h, &s, &v);
    return pal_hsv_to_rgb(h + degrees, s, v);
}

uint32_t pal_shade(uint32_t rgb, int pct) {
    int h, s, v;
    pal_rgb_to_hsv(rgb, &h, &s, &v);
    return pal_hsv_to_rgb(h, s, v * pct / 100);
}

static int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

int pal_parse_hex(const char *s, uint32_t *rgb_out) {
    if (s[0] == '#') {
        s++;
    }
    uint32_t c = 0;
    for (int i = 0; i < 6; i++) {
        int d = hex_digit(s[i]);
        if (d < 0) {
            return -1;
        }
        c = (c << 4) | (uint32_t)d;
    }
    if (s[6] != '\0' && s[6] != '\n' && s[6] != '\r' &&
        s[6] != ' ' && s[6] != '\t') {
        return -1;
    }
    *rgb_out = c;
    return 0;
}

void pal_format_hex(uint32_t rgb, char *out) {
    static const char hexd[] = "0123456789ABCDEF";
    out[0] = '#';
    for (int i = 0; i < 6; i++) {
        out[1 + i] = hexd[(rgb >> (20 - 4 * i)) & 0xF];
    }
    out[7] = '\0';
}

int pal_serialize(const uint32_t *colors, int count,
                  char *out, size_t cap) {
    size_t pos = 0;
    for (int i = 0; i < count; i++) {
        if (pos + 9 > cap) {
            return -1;
        }
        pal_format_hex(colors[i], out + pos);
        pos += 7;
        out[pos++] = '\n';
    }
    if (pos + 1 > cap) {
        return -1;
    }
    out[pos] = '\0';
    return (int)pos;
}

int pal_parse(const char *text, size_t len, uint32_t *colors,
              int max_colors, int *bad_out) {
    int count = 0;
    int bad = 0;
    size_t i = 0;
    while (i < len) {
        /* 1 行を取り出す。 */
        size_t e = i;
        while (e < len && text[e] != '\n') {
            e++;
        }
        size_t a = i;
        while (a < e && (text[a] == ' ' || text[a] == '\t' ||
                         text[a] == '\r')) {
            a++;
        }
        if (a < e) {
            char line[16];
            size_t n = e - a;
            if (n >= sizeof(line)) {
                bad++;
            } else {
                for (size_t k = 0; k < n; k++) {
                    line[k] = text[a + k];
                }
                line[n] = '\0';
                uint32_t c;
                if (pal_parse_hex(line, &c) == 0) {
                    if (count < max_colors) {
                        colors[count++] = c;
                    }
                } else {
                    bad++;
                }
            }
        }
        i = e + 1;
    }
    if (bad_out != NULL) {
        *bad_out = bad;
    }
    return count;
}
