/* PrismOS — 音声文字起こしの純粋ロジック */
#include "transcore.h"

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (cap == 0) return;
    while (src != NULL && src[i] != '\0' && i + 1 < cap) {
        char c = src[i];
        dst[i] = (c == '\t' || c == '\n') ? ' ' : c;
        i++;
    }
    dst[i] = '\0';
}

void trans_init(trans_list *list) { list->count = 0; }

int trans_add(trans_list *list, int start_ms,
              const char *text) {
    if (list->count >= TRANS_MAX || text == NULL ||
        text[0] == '\0') {
        return -1;
    }
    if (start_ms < 0) start_ms = 0;
    int pos = list->count;
    while (pos > 0 &&
           list->items[pos - 1].start_ms > start_ms) {
        list->items[pos] = list->items[pos - 1];
        pos--;
    }
    list->items[pos].start_ms = start_ms;
    copy_str(list->items[pos].text, TRANS_TEXT_MAX, text);
    list->count++;
    return pos;
}

int trans_remove(trans_list *list, int index) {
    if (index < 0 || index >= list->count) return -1;
    for (int i = index; i + 1 < list->count; i++) {
        list->items[i] = list->items[i + 1];
    }
    list->count--;
    return 0;
}

static int append_str(char *buf, size_t cap, int pos,
                      const char *s) {
    while (*s != '\0' && pos + 1 < (int)cap) {
        buf[pos++] = *s++;
    }
    return pos;
}

static int append_num(char *buf, size_t cap, int pos, int v) {
    char tmp[12];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n > 0 && pos + 1 < (int)cap) {
        buf[pos++] = tmp[--n];
    }
    return pos;
}

int trans_serialize(const trans_list *list, char *buf,
                    size_t cap) {
    if (cap == 0) return 0;
    int pos = 0;
    for (int i = 0; i < list->count; i++) {
        pos = append_num(buf, cap, pos,
                         list->items[i].start_ms);
        pos = append_str(buf, cap, pos, "\t");
        pos = append_str(buf, cap, pos, list->items[i].text);
        pos = append_str(buf, cap, pos, "\n");
    }
    buf[pos] = '\0';
    return pos;
}

int trans_parse(trans_list *list, const char *buf,
                size_t len) {
    trans_init(list);
    size_t i = 0;
    while (i < len) {
        int ms = 0;
        int digits = 0;
        while (i < len && buf[i] >= '0' && buf[i] <= '9') {
            ms = ms * 10 + (buf[i] - '0');
            i++;
            digits++;
        }
        if (digits == 0 || i >= len || buf[i] != '\t') {
            while (i < len && buf[i] != '\n') i++;
            if (i < len) i++;
            continue;
        }
        i++;
        char text[TRANS_TEXT_MAX];
        size_t n = 0;
        while (i < len && buf[i] != '\n') {
            if (n + 1 < sizeof(text)) text[n++] = buf[i];
            i++;
        }
        if (i < len) i++;
        text[n] = '\0';
        if (n > 0) trans_add(list, ms, text);
    }
    return list->count;
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int trans_wav_info(const uint8_t *data, size_t len,
                   size_t *data_off, size_t *data_len,
                   int *sample_rate) {
    if (len < 44 || data[0] != 'R' || data[1] != 'I' ||
        data[2] != 'F' || data[3] != 'F') {
        return -1;
    }
    *sample_rate = 8000;
    size_t pos = 12;
    while (pos + 8 <= len) {
        uint32_t size = rd32(data + pos + 4);
        if (data[pos] == 'f' && data[pos + 1] == 'm' &&
            size >= 16 && pos + 8 + 16 <= len) {
            *sample_rate = (int)rd32(data + pos + 12);
        } else if (data[pos] == 'd' && data[pos + 1] == 'a') {
            *data_off = pos + 8;
            size_t avail = len - *data_off;
            *data_len = size < avail ? size : avail;
            return 0;
        }
        pos += 8 + size + (size & 1u);
    }
    return -1;
}

int trans_peaks(const uint8_t *samples, size_t len,
                int *out, int bins) {
    if (bins <= 0 || len == 0) return 0;
    for (int b = 0; b < bins; b++) {
        size_t start = len * (size_t)b / (size_t)bins;
        size_t end = len * (size_t)(b + 1) / (size_t)bins;
        if (end <= start) end = start + 1;
        if (end > len) end = len;
        int peak = 0;
        for (size_t i = start; i < end; i++) {
            int v = (int)samples[i] - 128;
            if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
        out[b] = peak > 127 ? 127 : peak;
    }
    return bins;
}
