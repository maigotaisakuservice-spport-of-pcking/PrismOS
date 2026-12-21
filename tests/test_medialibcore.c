/* medialibcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "medialibcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

int main(void) {
    check(media_classify("a.bmp") == MEDIA_IMAGE, "bmp image");
    check(media_classify("a.PNG") == MEDIA_IMAGE, "png image");
    check(media_classify("a.ppm") == MEDIA_IMAGE, "ppm image");
    check(media_classify("a.wav") == MEDIA_AUDIO, "wav audio");
    check(media_classify("a.mp3") == MEDIA_AUDIO, "mp3 audio");
    check(media_classify("vid-01.pv1") == MEDIA_VIDEO,
          "pv1 video");
    check(media_classify("a.txt") == MEDIA_NONE, "txt none");
    check(media_classify("noext") == MEDIA_NONE, "noext none");
    check(media_name_matches("Melody.wav", "mel"), "match ci");
    check(media_name_matches("Melody.wav", ""), "match empty");
    check(!media_name_matches("Melody.wav", "xyz"),
          "no match");
    printf("test_medialibcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
