/* PrismOS — ファイル完全消去の純粋ロジック (shredcore.h) */
#include "shredcore.h"

void shredcore_fill(uint8_t *buf, size_t len, int pass) {
    if (buf == NULL) {
        return;
    }
    if (pass <= 0) {
        for (size_t i = 0; i < len; i++) {
            buf[i] = 0;
        }
        return;
    }
    if (pass == 1) {
        for (size_t i = 0; i < len; i++) {
            buf[i] = 0xFF;
        }
        return;
    }
    if (pass == 2) {
        for (size_t i = 0; i < len; i++) {
            buf[i] = (i & 1) ? 0x55 : 0xAA;
        }
        return;
    }
    uint32_t x = 0x9E3779B9u ^ ((uint32_t)pass * 0x85EBCA6Bu);
    if (x == 0) {
        x = 0x12345678u;
    }
    for (size_t i = 0; i < len; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        buf[i] = (uint8_t)(x >> 24);
    }
}

uint64_t shredcore_overwrite_len(uint64_t size) {
    if (size == 0) {
        return 0;
    }
    if (size <= 16384u) {
        return 16384u;
    }
    return ((size + 511u) / 512u) * 512u;
}
