/* PrismOS — 色覚シミュレーションの純粋ロジック。
 * 近似変換行列 (1000 倍固定小数点)。行列は
 * Vienot/Brettel 系の簡略近似として一般に使われる
 * 値で、正確な見え方の再現ではない。 */
#include "cvdcore.h"

/* [type][出力成分][入力成分]、係数は 1000 倍。 */
static const int16_t cvd_matrix[CVD_TYPE_COUNT][3][3] = {
    /* 1 型 protanopia */
    {{567, 433, 0}, {558, 442, 0}, {0, 242, 758}},
    /* 1 型弱 protanomaly */
    {{817, 183, 0}, {333, 667, 0}, {0, 125, 875}},
    /* 2 型 deuteranopia */
    {{625, 375, 0}, {700, 300, 0}, {0, 300, 700}},
    /* 2 型弱 deuteranomaly */
    {{800, 200, 0}, {258, 742, 0}, {0, 142, 858}},
    /* 3 型 tritanopia */
    {{950, 50, 0}, {0, 433, 567}, {0, 475, 525}},
    /* 3 型弱 tritanomaly */
    {{967, 33, 0}, {0, 733, 267}, {0, 183, 817}},
    /* 1 色覚 achromatopsia: 輝度のみ */
    {{299, 587, 114}, {299, 587, 114}, {299, 587, 114}},
};

static const char *const cvd_names[CVD_TYPE_COUNT] = {
    "protanopia",   "protanomaly",  "deuteranopia",
    "deuteranomaly", "tritanopia",  "tritanomaly",
    "achromatopsia",
};

const char *cvd_type_name(int type) {
    if (type < 0 || type >= CVD_TYPE_COUNT) {
        return "";
    }
    return cvd_names[type];
}

void cvd_convert_pixel(int type, uint8_t r, uint8_t g,
                       uint8_t b, uint8_t *out_r,
                       uint8_t *out_g, uint8_t *out_b) {
    if (type < 0 || type >= CVD_TYPE_COUNT) {
        *out_r = r;
        *out_g = g;
        *out_b = b;
        return;
    }
    const int in[3] = {r, g, b};
    uint8_t *out[3] = {out_r, out_g, out_b};
    for (int i = 0; i < 3; i++) {
        int v = cvd_matrix[type][i][0] * in[0] +
                cvd_matrix[type][i][1] * in[1] +
                cvd_matrix[type][i][2] * in[2];
        v = (v + 500) / 1000; /* 四捨五入 */
        if (v < 0) {
            v = 0;
        }
        if (v > 255) {
            v = 255;
        }
        *out[i] = (uint8_t)v;
    }
}

int cvd_convert_image(int type, uint8_t *dst,
                      const uint8_t *src, size_t pixels) {
    if (type < 0 || type >= CVD_TYPE_COUNT || dst == NULL ||
        src == NULL) {
        return -1;
    }
    int changed = 0;
    for (size_t i = 0; i < pixels; i++) {
        uint8_t r = src[i * 3];
        uint8_t g = src[i * 3 + 1];
        uint8_t b = src[i * 3 + 2];
        uint8_t orr, og, ob;
        cvd_convert_pixel(type, r, g, b, &orr, &og, &ob);
        dst[i * 3] = orr;
        dst[i * 3 + 1] = og;
        dst[i * 3 + 2] = ob;
        if (orr != r || og != g || ob != b) {
            changed++;
        }
    }
    return changed;
}
