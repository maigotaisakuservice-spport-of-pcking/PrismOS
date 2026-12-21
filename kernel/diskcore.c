/* PrismOS — ディスク使用量アナライザーの純粋ロジック
 * (diskcore.h 参照)。浮動小数点は使わない。 */
#include "diskcore.h"

static int ext_eq(const char *ext, const char *want) {
    size_t i = 0;
    while (ext[i] != '\0' && want[i] != '\0') {
        char c = ext[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != want[i]) {
            return 0;
        }
        i++;
    }
    return ext[i] == '\0' && want[i] == '\0';
}

static int ext_in(const char *ext, const char *const *list,
                  size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (ext_eq(ext, list[i])) {
            return 1;
        }
    }
    return 0;
}

uint32_t diskcore_classify(const char *name,
                           int is_protected) {
    static const char *const apps[] = {"elf", "pkg"};
    static const char *const images[] = {
        "png", "jpg", "jpeg", "bmp", "gif",
        "ppm", "pgm", "svg", "ico"};
    static const char *const audio[] = {"wav", "mp3", "ogg",
                                        "flac", "mid",
                                        "midi"};
    static const char *const video[] = {"mp4", "webm",
                                        "mov", "avi",
                                        "mkv"};
    static const char *const docs[] = {
        "txt", "md",  "pdf",  "doc",  "docx", "xls",
        "xlsx", "ppt", "pptx", "csv",  "json", "xml",
        "html", "htm", "rtf",  "odt",  "ods",  "odp"};
    static const char *const archives[] = {
        "zip", "tar", "gz", "bz2", "xz", "7z", "rar"};
    static const char *const data[] = {
        "conf", "cfg", "ini", "db", "sqlite", "log",
        "dat",  "bin", "baseline", "pub"};
    if (is_protected) {
        return DISKCORE_CAT_PROTECTED;
    }
    if (name == NULL) {
        return DISKCORE_CAT_OTHER;
    }
    const char *dot = NULL;
    for (size_t i = 0; name[i] != '\0'; i++) {
        if (name[i] == '.') {
            dot = name + i;
        }
    }
    if (dot == NULL || dot == name || dot[1] == '\0') {
        return DISKCORE_CAT_OTHER;
    }
    const char *ext = dot + 1;
#define N(a) (sizeof(a) / sizeof((a)[0]))
    if (ext_in(ext, apps, N(apps))) {
        return DISKCORE_CAT_APPS;
    }
    if (ext_in(ext, images, N(images))) {
        return DISKCORE_CAT_IMAGES;
    }
    if (ext_in(ext, audio, N(audio))) {
        return DISKCORE_CAT_AUDIO;
    }
    if (ext_in(ext, video, N(video))) {
        return DISKCORE_CAT_VIDEO;
    }
    if (ext_in(ext, docs, N(docs))) {
        return DISKCORE_CAT_DOCS;
    }
    if (ext_in(ext, archives, N(archives))) {
        return DISKCORE_CAT_ARCHIVES;
    }
    if (ext_in(ext, data, N(data))) {
        return DISKCORE_CAT_DATA;
    }
#undef N
    return DISKCORE_CAT_OTHER;
}

void diskcore_init(diskcore_state *state) {
    if (state == NULL) {
        return;
    }
    for (int i = 0; i < DISKCORE_CATS; i++) {
        state->cat_bytes[i] = 0;
        state->cat_count[i] = 0;
    }
    state->total_bytes = 0;
    state->total_count = 0;
    state->builtin_bytes = 0;
    state->builtin_count = 0;
    state->user_bytes = 0;
    state->user_count = 0;
    state->largest_count = 0;
    for (int i = 0; i < DISKCORE_LARGEST; i++) {
        state->largest[i].name[0] = '\0';
        state->largest[i].size = 0;
        state->largest[i].cat = DISKCORE_CAT_OTHER;
    }
}

void diskcore_add(diskcore_state *state, const char *name,
                  uint64_t size, uint32_t cat, int is_builtin,
                  int show_name) {
    if (state == NULL || cat >= DISKCORE_CATS) {
        return;
    }
    state->cat_bytes[cat] += size;
    state->cat_count[cat]++;
    state->total_bytes += size;
    state->total_count++;
    if (is_builtin) {
        state->builtin_bytes += size;
        state->builtin_count++;
    } else {
        state->user_bytes += size;
        state->user_count++;
    }
    if (!show_name || name == NULL) {
        return;
    }
    /* 大きい順に挿入 (同サイズは後ろ)。 */
    int pos = state->largest_count;
    while (pos > 0 && state->largest[pos - 1].size < size) {
        pos--;
    }
    if (pos >= DISKCORE_LARGEST) {
        return;
    }
    int last = state->largest_count;
    if (last >= DISKCORE_LARGEST) {
        last = DISKCORE_LARGEST - 1;
    }
    for (int i = last; i > pos; i--) {
        state->largest[i] = state->largest[i - 1];
    }
    size_t p = 0;
    while (name[p] != '\0' && p + 1 < DISKCORE_NAME_CAP) {
        state->largest[pos].name[p] = name[p];
        p++;
    }
    state->largest[pos].name[p] = '\0';
    state->largest[pos].size = size;
    state->largest[pos].cat = cat;
    if (state->largest_count < DISKCORE_LARGEST) {
        state->largest_count++;
    }
}

uint32_t diskcore_permille(uint64_t part, uint64_t total) {
    if (total == 0) {
        return 0;
    }
    if (part >= total) {
        return 1000;
    }
    return (uint32_t)((part * 1000u) / total);
}
