/* podcastcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "podcastcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static const char *FEED =
    "<?xml version=\"1.0\"?><rss><channel>"
    "<title>Prism Cast</title>"
    "<item><title>Ep &amp; One</title>"
    "<enclosure url=\"http://10.0.2.2:18090/ep1.wav\" "
    "type=\"audio/wav\"/></item>"
    "<item><title><![CDATA[Second]]></title>"
    "<enclosure url='http://x/ep2.mp3' "
    "type='audio/mpeg'/></item>"
    "<item><title>No enclosure</title></item>"
    "</channel></rss>";

int main(void) {
    char title[96];
    pod_episode eps[POD_MAX_EPISODES];
    int n = pod_parse_feed(FEED, strlen(FEED), title,
                           sizeof(title), eps, POD_MAX_EPISODES);
    check(n == 2, "two episodes");
    check(strcmp(title, "Prism Cast") == 0, "feed title");
    check(strcmp(eps[0].title, "Ep & One") == 0, "entity title");
    check(strcmp(eps[0].url,
                 "http://10.0.2.2:18090/ep1.wav") == 0,
          "enclosure url");
    check(strcmp(eps[1].title, "Second") == 0, "cdata title");
    check(pod_url_playable(eps[0].url), "wav playable");
    check(!pod_url_playable(eps[1].url), "mp3 not playable");
    check(pod_url_playable("http://x/a.WAV?dl=1"),
          "wav with query");
    check(pod_parse_feed("", 0, title, sizeof(title), eps,
                         POD_MAX_EPISODES) == 0,
          "empty feed");
    check(pod_parse_feed("<item><enclosure url=\"u.wav\"",
                         30, title, sizeof(title), eps,
                         POD_MAX_EPISODES) == 1,
          "truncated item handled");
    printf("test_podcastcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
