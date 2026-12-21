/* PrismOS - caption (SRT) core (pure logic). */
#include "captioncore.h"

static int cap_is_digit(char c) {
    return c >= '0' && c <= '9';
}

static void cap_copy(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void caption_init(caption_list *list) {
    if (list != NULL) {
        list->count = 0;
    }
}

int caption_add(caption_list *list, int start_ms,
                int end_ms, const char *text) {
    if (list == NULL || text == NULL || text[0] == '\0' ||
        list->count >= CAPTION_MAX) {
        return -1;
    }
    if (start_ms < 0) {
        start_ms = 0;
    }
    if (end_ms <= start_ms) {
        end_ms = start_ms + 2000;
    }
    int pos = list->count;
    while (pos > 0 &&
           list->cues[pos - 1].start_ms > start_ms) {
        list->cues[pos] = list->cues[pos - 1];
        pos--;
    }
    list->cues[pos].start_ms = start_ms;
    list->cues[pos].end_ms = end_ms;
    cap_copy(list->cues[pos].text,
             sizeof(list->cues[pos].text), text);
    list->count++;
    return pos;
}

int caption_remove(caption_list *list, int index) {
    if (list == NULL || index < 0 || index >= list->count) {
        return -1;
    }
    for (int i = index; i + 1 < list->count; i++) {
        list->cues[i] = list->cues[i + 1];
    }
    list->count--;
    return 0;
}

int caption_at(const caption_list *list, int ms) {
    if (list == NULL) {
        return -1;
    }
    for (int i = 0; i < list->count; i++) {
        if (ms >= list->cues[i].start_ms &&
            ms < list->cues[i].end_ms) {
            return i;
        }
    }
    return -1;
}

int caption_next(const caption_list *list, int ms) {
    if (list == NULL) {
        return -1;
    }
    for (int i = 0; i < list->count; i++) {
        if (list->cues[i].start_ms > ms) {
            return i;
        }
    }
    return -1;
}

void caption_shift(caption_list *list, int delta_ms) {
    if (list == NULL) {
        return;
    }
    for (int i = 0; i < list->count; i++) {
        int s = list->cues[i].start_ms + delta_ms;
        int e = list->cues[i].end_ms + delta_ms;
        if (s < 0) {
            e -= s;
            s = 0;
        }
        if (e <= s) {
            e = s + 1;
        }
        list->cues[i].start_ms = s;
        list->cues[i].end_ms = e;
    }
}

static int cap_num(const char **p, int digits) {
    int v = 0;
    for (int i = 0; i < digits; i++) {
        if (!cap_is_digit((*p)[i])) {
            return -1;
        }
        v = v * 10 + ((*p)[i] - '0');
    }
    *p += digits;
    return v;
}

int caption_parse_time(const char *s) {
    if (s == NULL) {
        return -1;
    }
    const char *p = s;
    int h = cap_num(&p, 2);
    if (h < 0 || *p != ':') {
        return -1;
    }
    p++;
    int m = cap_num(&p, 2);
    if (m < 0 || m > 59 || *p != ':') {
        return -1;
    }
    p++;
    int sec = cap_num(&p, 2);
    if (sec < 0 || sec > 59 || (*p != ',' && *p != '.')) {
        return -1;
    }
    p++;
    int ms = cap_num(&p, 3);
    if (ms < 0) {
        return -1;
    }
    return ((h * 60 + m) * 60 + sec) * 1000 + ms;
}

void caption_format_time(int ms, char *buf) {
    if (buf == NULL) {
        return;
    }
    if (ms < 0) {
        ms = 0;
    }
    int h = ms / 3600000;
    int m = (ms / 60000) % 60;
    int sec = (ms / 1000) % 60;
    int milli = ms % 1000;
    buf[0] = (char)('0' + (h / 10) % 10);
    buf[1] = (char)('0' + h % 10);
    buf[2] = ':';
    buf[3] = (char)('0' + m / 10);
    buf[4] = (char)('0' + m % 10);
    buf[5] = ':';
    buf[6] = (char)('0' + sec / 10);
    buf[7] = (char)('0' + sec % 10);
    buf[8] = ',';
    buf[9] = (char)('0' + milli / 100);
    buf[10] = (char)('0' + (milli / 10) % 10);
    buf[11] = (char)('0' + milli % 10);
    buf[12] = '\0';
}

/* Read one line (without newline) into buf. Advances
 * *pos past the newline. Returns length or -1 at end. */
static int cap_line(const char *text, size_t len,
                    size_t *pos, char *buf, size_t cap) {
    if (*pos >= len) {
        return -1;
    }
    size_t n = 0;
    while (*pos < len && text[*pos] != '\n') {
        char ch = text[*pos];
        (*pos)++;
        if (ch == '\r') {
            continue;
        }
        if (n + 1 < cap) {
            buf[n++] = ch;
        }
    }
    if (*pos < len) {
        (*pos)++;
    }
    buf[n] = '\0';
    return (int)n;
}

int caption_parse_srt(caption_list *list, const char *text,
                      size_t len) {
    if (list == NULL || text == NULL) {
        return -1;
    }
    caption_init(list);
    size_t pos = 0;
    char line[256];
    int start = -1;
    int end = -1;
    char cue_text[CAPTION_TEXT_MAX];
    cue_text[0] = '\0';
    for (;;) {
        int n = cap_line(text, len, &pos, line, sizeof(line));
        int blank = n <= 0;
        if (blank || n < 0) {
            if (start >= 0 && cue_text[0] != '\0') {
                caption_add(list, start, end, cue_text);
            }
            start = -1;
            end = -1;
            cue_text[0] = '\0';
            if (n < 0) {
                break;
            }
            continue;
        }
        /* Timestamp line: "HH:MM:SS,mmm --> HH:MM:SS,mmm" */
        int s = caption_parse_time(line);
        if (s >= 0 && line[12] == ' ' && line[13] == '-' &&
            line[14] == '-' && line[15] == '>' &&
            line[16] == ' ') {
            int e = caption_parse_time(line + 17);
            if (e >= 0) {
                if (start >= 0 && cue_text[0] != '\0') {
                    caption_add(list, start, end, cue_text);
                }
                start = s;
                end = e;
                cue_text[0] = '\0';
                continue;
            }
        }
        if (start < 0) {
            continue; /* block number or junk */
        }
        /* Caption text line: join with a space. */
        size_t used = 0;
        while (cue_text[used] != '\0') {
            used++;
        }
        if (used > 0 && used + 1 < sizeof(cue_text)) {
            cue_text[used++] = ' ';
            cue_text[used] = '\0';
        }
        size_t i = 0;
        while (line[i] != '\0' &&
               used + 1 < sizeof(cue_text)) {
            cue_text[used++] = line[i++];
        }
        cue_text[used] = '\0';
    }
    return list->count;
}

static int cap_append(char *buf, size_t cap, int pos,
                      const char *s) {
    while (*s != '\0') {
        if (pos + 1 < (int)cap) {
            buf[pos] = *s;
        }
        pos++;
        s++;
    }
    return pos;
}

static int cap_append_num(char *buf, size_t cap, int pos,
                          int v) {
    char tmp[16];
    int n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    }
    char rev[16];
    int r = 0;
    while (v > 0) {
        rev[r++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (r > 0) {
        tmp[n++] = rev[--r];
    }
    tmp[n] = '\0';
    return cap_append(buf, cap, pos, tmp);
}

int caption_serialize_srt(const caption_list *list,
                          char *buf, size_t cap) {
    if (list == NULL || buf == NULL || cap == 0) {
        return -1;
    }
    int pos = 0;
    for (int i = 0; i < list->count; i++) {
        char t1[16];
        char t2[16];
        caption_format_time(list->cues[i].start_ms, t1);
        caption_format_time(list->cues[i].end_ms, t2);
        pos = cap_append_num(buf, cap, pos, i + 1);
        pos = cap_append(buf, cap, pos, "\n");
        pos = cap_append(buf, cap, pos, t1);
        pos = cap_append(buf, cap, pos, " --> ");
        pos = cap_append(buf, cap, pos, t2);
        pos = cap_append(buf, cap, pos, "\n");
        pos = cap_append(buf, cap, pos, list->cues[i].text);
        pos = cap_append(buf, cap, pos, "\n\n");
    }
    int end = pos < (int)cap - 1 ? pos : (int)cap - 1;
    buf[end] = '\0';
    return end;
}
