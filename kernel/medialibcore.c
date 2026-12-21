/* メディア分類と名前検索。 */
#include "medialibcore.h"

static int ext_eq(const char *name, const char *ext) {
    size_t n = 0, e = 0;
    while (name[n]) n++;
    while (ext[e]) e++;
    if (n < e) return 0;
    for (size_t i = 0; i < e; i++) {
        char a = name[n - e + i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (a != ext[i]) return 0;
    }
    return 1;
}

int media_classify(const char *name) {
    if (ext_eq(name, ".bmp") || ext_eq(name, ".png") ||
        ext_eq(name, ".ppm")) {
        return MEDIA_IMAGE;
    }
    if (ext_eq(name, ".wav") || ext_eq(name, ".mp3")) {
        return MEDIA_AUDIO;
    }
    if (ext_eq(name, ".pv1")) return MEDIA_VIDEO;
    return MEDIA_NONE;
}

static char lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

int media_name_matches(const char *name, const char *query) {
    if (!query[0]) return 1;
    for (size_t i = 0; name[i]; i++) {
        size_t j = 0;
        while (query[j] && name[i + j] &&
               lower(name[i + j]) == lower(query[j])) {
            j++;
        }
        if (!query[j]) return 1;
    }
    return 0;
}
