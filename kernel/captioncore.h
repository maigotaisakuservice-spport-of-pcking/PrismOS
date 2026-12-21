/* PrismOS - caption (SRT) core (pure logic).
 *
 * 110-app program batch 54 (99/110). Timed caption cues
 * with SRT parse/serialize. There is no speech
 * recognition: captions are typed by hand and shown in
 * sync with a playback clock.
 */
#ifndef PRISM_CAPTIONCORE_H
#define PRISM_CAPTIONCORE_H

#include <stddef.h>
#include <stdint.h>

#define CAPTION_MAX 64
#define CAPTION_TEXT_MAX 96

typedef struct {
    int start_ms;
    int end_ms;
    char text[CAPTION_TEXT_MAX];
} caption_cue;

typedef struct {
    caption_cue cues[CAPTION_MAX];
    int count;
} caption_list;

void caption_init(caption_list *list);
/* Insert sorted by start. Returns index or -1.
 * end_ms <= start_ms becomes start_ms + 2000. */
int caption_add(caption_list *list, int start_ms,
                int end_ms, const char *text);
int caption_remove(caption_list *list, int index);
/* Cue shown at ms (start <= ms < end), or -1. */
int caption_at(const caption_list *list, int ms);
/* First cue starting after ms, or -1. */
int caption_next(const caption_list *list, int ms);
/* Shift every cue by delta_ms (clamped at 0). */
void caption_shift(caption_list *list, int delta_ms);
/* "HH:MM:SS,mmm" (also '.' separator) to ms, or -1. */
int caption_parse_time(const char *s);
/* Write "HH:MM:SS,mmm" into buf (>= 13 bytes). */
void caption_format_time(int ms, char *buf);
/* Parse SRT text. Returns cues read, or -1 on NULL.
 * Malformed blocks are skipped. */
int caption_parse_srt(caption_list *list, const char *text,
                      size_t len);
/* Serialize as SRT. Returns bytes written (no NUL
 * counted; buf is NUL-terminated when cap > 0). */
int caption_serialize_srt(const caption_list *list,
                          char *buf, size_t cap);

#endif /* PRISM_CAPTIONCORE_H */
