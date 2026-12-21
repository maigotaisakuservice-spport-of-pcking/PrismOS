/* PrismOS — ディスク使用量ロジックのホストテスト。 */
#include <stdio.h>
#include <string.h>

#include "diskcore.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

int main(void) {
    check(diskcore_classify("app-x.elf", 0) ==
              DISKCORE_CAT_APPS,
          "elf is apps");
    check(diskcore_classify("photo.PNG", 0) ==
              DISKCORE_CAT_IMAGES,
          "uppercase image");
    check(diskcore_classify("song.mp3", 0) ==
              DISKCORE_CAT_AUDIO,
          "audio");
    check(diskcore_classify("clip.mp4", 0) ==
              DISKCORE_CAT_VIDEO,
          "video");
    check(diskcore_classify("notes.txt", 0) ==
              DISKCORE_CAT_DOCS,
          "docs");
    check(diskcore_classify("backup.zip", 0) ==
              DISKCORE_CAT_ARCHIVES,
          "archives");
    check(diskcore_classify("remote.conf", 0) ==
              DISKCORE_CAT_DATA,
          "data");
    check(diskcore_classify("settings.txt", 1) ==
              DISKCORE_CAT_PROTECTED,
          "protected wins over extension");
    check(diskcore_classify("noext", 0) ==
              DISKCORE_CAT_OTHER,
          "no extension");
    check(diskcore_classify(".hidden", 0) ==
              DISKCORE_CAT_OTHER,
          "dotfile");
    check(diskcore_classify(NULL, 0) ==
              DISKCORE_CAT_OTHER,
          "null name");

    diskcore_state st;
    diskcore_init(&st);
    diskcore_add(&st, "small.txt", 100, DISKCORE_CAT_DOCS,
                 0, 1);
    diskcore_add(&st, "big.elf", 5000, DISKCORE_CAT_APPS,
                 1, 1);
    diskcore_add(&st, "mid.png", 1000, DISKCORE_CAT_IMAGES,
                 0, 1);
    diskcore_add(&st, "secret", 99999,
                 DISKCORE_CAT_PROTECTED, 0, 0);
    check(st.total_count == 4, "total count");
    check(st.total_bytes == 106099, "total bytes");
    check(st.builtin_count == 1 &&
              st.builtin_bytes == 5000,
          "builtin totals");
    check(st.user_count == 3 && st.user_bytes == 101099,
          "user totals");
    check(st.cat_bytes[DISKCORE_CAT_PROTECTED] == 99999,
          "protected in category total");
    check(st.largest_count == 3,
          "protected name withheld from largest");
    check(strcmp(st.largest[0].name, "big.elf") == 0,
          "largest first");
    check(strcmp(st.largest[1].name, "mid.png") == 0,
          "largest second");
    check(strcmp(st.largest[2].name, "small.txt") == 0,
          "largest third");

    diskcore_init(&st);
    for (int i = 0; i < DISKCORE_LARGEST + 3; i++) {
        char name[16];
        snprintf(name, sizeof(name), "f%d.txt", i);
        diskcore_add(&st, name, (uint64_t)(i + 1),
                     DISKCORE_CAT_DOCS, 0, 1);
    }
    check(st.largest_count == DISKCORE_LARGEST,
          "largest capped");
    check(st.largest[0].size ==
              (uint64_t)(DISKCORE_LARGEST + 3),
          "largest keeps biggest");
    check(st.largest[DISKCORE_LARGEST - 1].size == 4,
          "smallest kept is fourth");

    check(diskcore_permille(0, 100) == 0, "permille zero");
    check(diskcore_permille(50, 100) == 500,
          "permille half");
    check(diskcore_permille(100, 100) == 1000,
          "permille full");
    check(diskcore_permille(5, 0) == 0, "permille no total");

    printf("test_diskcore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
