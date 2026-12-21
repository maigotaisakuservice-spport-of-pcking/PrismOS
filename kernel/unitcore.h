/* PrismOS — 単位変換の純粋ロジック
 * (110 本プログラム第 50 弾、85/110)。
 *
 * 値は 100 万倍した整数 (micro) で持ち、換算係数は
 * 有理数 (分子/分母) で正確に表す。温度だけは
 * オフセット付きの一次変換。浮動小数点は使わない。
 * 表示精度は小数第 6 位まで。
 */
#ifndef PRISM_UNITCORE_H
#define PRISM_UNITCORE_H

#include <stddef.h>
#include <stdint.h>

#define UNIT_MICRO 1000000LL

enum {
    UNIT_CAT_LENGTH = 0,
    UNIT_CAT_MASS,
    UNIT_CAT_TEMPERATURE,
    UNIT_CAT_AREA,
    UNIT_CAT_VOLUME,
    UNIT_CAT_SPEED,
    UNIT_CAT_TIME,
    UNIT_CAT_DATA,
    UNIT_CAT_COUNT
};

typedef struct {
    const char *symbol;
    const char *name_en;
    const char *name_ja;
    int64_t num; /* 基準単位への係数 num/den */
    int64_t den;
} unit_def;

int unit_category_count(void);
const char *unit_category_name(int cat, int ja);
int unit_count(int cat);
const unit_def *unit_get(int cat, int idx);

/* value_micro を from 単位から to 単位へ換算する。
 * 成功で 0、範囲外・桁あふれで負。 */
int unit_convert(int cat, int from, int to,
                 int64_t value_micro, int64_t *out_micro);

/* 10 進文字列を micro へ。成功で 0。 */
int unit_parse(const char *s, int64_t *out_micro);

/* micro を文字列化する (小数第 6 位まで、末尾 0 削除)。 */
int unit_format(int64_t micro, char *buf, size_t cap);

#endif /* PRISM_UNITCORE_H */
