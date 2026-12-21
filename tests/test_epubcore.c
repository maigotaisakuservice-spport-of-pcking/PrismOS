/* EPUB 解析の単体テスト。 */
#include <stdio.h>
#include <string.h>
#include "epubcore.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void) {
    const char *container =
        "<?xml version=\"1.0\"?><container><rootfiles>"
        "<rootfile full-path=\"OEBPS/content.opf\" "
        "media-type=\"application/oebps-package+xml\"/>"
        "</rootfiles></container>";
    char opf[96];
    int rc = epub_find_opf(container, strlen(container), opf,
                           sizeof(opf));
    CHECK(rc == 0 && strcmp(opf, "OEBPS/content.opf") == 0);
    CHECK(epub_find_opf("<x/>", 4, opf, sizeof(opf)) == -1);
    const char *opf_xml =
        "<package><metadata>"
        "<dc:title>Sample &amp; Book</dc:title></metadata>"
        "<manifest>"
        "<item id=\"c1\" href=\"chap1.xhtml\"/>"
        "<item id=\"c2\" href=\"text/chap2.xhtml\"/>"
        "<item id=\"css\" href=\"style.css\"/>"
        "</manifest><spine>"
        "<itemref idref=\"c2\"/><itemref idref=\"c1\"/>"
        "</spine></package>";
    epub_book b;
    rc = epub_parse_opf(opf_xml, strlen(opf_xml), opf, &b);
    CHECK(rc == 0);
    CHECK(strcmp(b.title, "Sample & Book") == 0);
    CHECK(b.chapter_count == 2);
    CHECK(strcmp(b.chapters[0], "OEBPS/text/chap2.xhtml") == 0);
    CHECK(strcmp(b.chapters[1], "OEBPS/chap1.xhtml") == 0);
    /* ../ と %XX の解決。 */
    const char *opf2 =
        "<package><manifest>"
        "<item id=\"a\" href=\"../shared/ch%201.xhtml\"/>"
        "</manifest><spine><itemref idref=\"a\"/></spine>"
        "</package>";
    rc = epub_parse_opf(opf2, strlen(opf2), "OEBPS/sub/book.opf",
                        &b);
    CHECK(rc == 0 && b.chapter_count == 1);
    CHECK(strcmp(b.chapters[0], "OEBPS/shared/ch 1.xhtml") == 0);
    CHECK(epub_parse_opf("<package/>", 10, "x.opf", &b) == -1);
    /* XHTML -> テキスト。 */
    const char *x =
        "<html><head><title>T</title>"
        "<style>p { color: red; }</style></head><body>"
        "<h1>Head</h1>"
        "<p>Hello &amp; &#x3053;&#12435; world.</p>"
        "<p>Second&nbsp;para &lt;tag&gt;</p>"
        "<script>var x = 1;</script>"
        "</body></html>";
    char out[512];
    int n = epub_xhtml_text(x, strlen(x), out, sizeof(out));
    CHECK(n > 0);
    CHECK(strstr(out, "Head\n") != NULL);
    CHECK(strstr(out, "Hello & ") != NULL);
    CHECK(strstr(out, "world.") != NULL);
    CHECK(strstr(out, "Second para <tag>") != NULL);
    CHECK(strstr(out, "color") == NULL);
    CHECK(strstr(out, "var x") == NULL);
    printf("test_epubcore: %d checks, %d failures\n", checks,
           failures);
    return failures != 0;
}
