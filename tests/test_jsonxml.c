/* PrismOS — JSON / XML パーサ (kernel/jsonxml.c) の
 * ホストテスト。ゲストと同じソースを、整形・圧縮の
 * 期待値との完全一致と、エラー位置・理由で確かめる。
 * 深いネストと巨大入力で固まらないことも含む。 */
#include <stdio.h>
#include <string.h>

#include "jsonxml.h"

static int checks = 0;
static int failures = 0;
static jx_doc doc;
static char out[16384];

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

/* 解析して整形結果が want と一致するか。 */
static void pretty_is(const char *input, const char *want,
                      const char *name) {
    int rc = jx_parse(&doc, input, strlen(input),
                      JX_FMT_AUTO);
    int n = rc == JX_OK
                ? jx_format_pretty(&doc, out, sizeof(out))
                : -99;
    checks++;
    if (rc != JX_OK || n < 0 || strcmp(out, want) != 0) {
        failures++;
        printf("FAIL: %s rc=%d detail=%d pos=%d out=[%s] "
               "want=[%s]\n",
               name, rc, doc.err_detail, doc.err_pos,
               rc == JX_OK ? out : "-", want);
    }
}

static void minified_is(const char *input, const char *want,
                        const char *name) {
    int rc = jx_parse(&doc, input, strlen(input),
                      JX_FMT_AUTO);
    int n = rc == JX_OK
                ? jx_format_minified(&doc, out, sizeof(out))
                : -99;
    checks++;
    if (rc != JX_OK || n < 0 || strcmp(out, want) != 0) {
        failures++;
        printf("FAIL: %s rc=%d detail=%d pos=%d out=[%s] "
               "want=[%s]\n",
               name, rc, doc.err_detail, doc.err_pos,
               rc == JX_OK ? out : "-", want);
    }
}

/* 解析が失敗し、理由と行・列が合うか (line/col が
 * 0 のときは位置を見ない)。 */
static void error_is(const char *input, int detail, int line,
                     int col, const char *name) {
    int rc = jx_parse(&doc, input, strlen(input),
                      JX_FMT_AUTO);
    checks++;
    int ok = rc != JX_OK && doc.err_detail == detail &&
             (line == 0 || doc.err_line == line) &&
             (col == 0 || doc.err_col == col);
    if (!ok) {
        failures++;
        printf("FAIL: %s rc=%d detail=%d (want %d) "
               "line=%d col=%d (want %d:%d)\n",
               name, rc, doc.err_detail, detail,
               doc.err_line, doc.err_col, line, col);
    }
}

int main(void) {
    /* ---- JSON: 基本と整形 ---- */
    pretty_is("{\"a\":1,\"b\":[true,false,null],\"c\":{}}",
              "{\n"
              "  \"a\": 1,\n"
              "  \"b\": [\n"
              "    true,\n"
              "    false,\n"
              "    null\n"
              "  ],\n"
              "  \"c\": {}\n"
              "}",
              "json pretty object");
    minified_is("{ \"a\" : [ 1 , 2 ] , \"b\" : \"x\" }",
                "{\"a\":[1,2],\"b\":\"x\"}", "json minify");
    pretty_is("[]", "[]", "json empty array");
    pretty_is("  \"hello\"  ", "\"hello\"",
              "json top-level string");
    pretty_is("-0.5e+10", "-0.5e+10",
              "json number lexeme kept");
    pretty_is("123456789012345678901234567890",
              "123456789012345678901234567890",
              "json big integer lexeme kept");
    pretty_is("{\"a\":1,\"a\":2}",
              "{\n  \"a\": 1,\n  \"a\": 2\n}",
              "json duplicate keys kept");
    /* エスケープと \u、サロゲートペア (U+1F600)。 */
    pretty_is("\"a\\nb\\u3042\\ud83d\\ude00\\\"\\\\\"",
              "\"a\\nb\xe3\x81\x82\xf0\x9f\x98\x80\\\"\\\\\"",
              "json escapes and surrogate pair");
    pretty_is("\"\\u0001\\u001f\"", "\"\\u0001\\u001f\"",
              "json control re-escaped");
    /* 日本語キーのまま。 */
    pretty_is("{\"\xe5\x90\x8d\xe5\x89\x8d\":\"x\"}",
              "{\n  \"\xe5\x90\x8d\xe5\x89\x8d\": \"x\"\n}",
              "json japanese key");
    /* 入れ子の整形。 */
    pretty_is("[[1,[2]],{\"k\":[3]}]",
              "[\n"
              "  [\n"
              "    1,\n"
              "    [\n"
              "      2\n"
              "    ]\n"
              "  ],\n"
              "  {\n"
              "    \"k\": [\n"
              "      3\n"
              "    ]\n"
              "  }\n"
              "]",
              "json nested pretty");

    /* ---- JSON: エラー位置と理由 ---- */
    error_is("", JX_DET_EMPTY, 1, 1, "json empty");
    error_is("   ", JX_DET_EMPTY, 0, 0, "json blank");
    error_is("{\"a\":}", JX_DET_EXPECT_VALUE, 1, 6,
             "json missing value");
    error_is("{\"a\" 1}", JX_DET_EXPECT_COLON, 1, 6,
             "json missing colon");
    error_is("{a:1}", JX_DET_EXPECT_KEY, 1, 2,
             "json unquoted key");
    error_is("[1 2]", JX_DET_EXPECT_COMMA, 1, 4,
             "json missing comma");
    error_is("[1,]", JX_DET_EXPECT_VALUE, 1, 4,
             "json trailing comma");
    error_is("{\"a\":1} x", JX_DET_TRAILING, 1, 9,
             "json trailing content");
    error_is("\"abc", JX_DET_BAD_STRING, 1, 1,
             "json unclosed string");
    error_is("\"a\\qb\"", JX_DET_BAD_ESCAPE, 1, 3,
             "json bad escape");
    error_is("\"\\ud83d x\"", JX_DET_BAD_UNICODE, 0, 0,
             "json lone high surrogate");
    error_is("\"\\ude00\"", JX_DET_BAD_UNICODE, 0, 0,
             "json lone low surrogate");
    error_is("\"\\u00zz\"", JX_DET_BAD_UNICODE, 0, 0,
             "json bad hex");
    error_is("01", JX_DET_BAD_NUMBER, 0, 0,
             "json leading zero");
    error_is("1.", JX_DET_BAD_NUMBER, 0, 0,
             "json fraction needs digits");
    error_is("1e+", JX_DET_BAD_NUMBER, 0, 0,
             "json exponent needs digits");
    error_is("-", JX_DET_BAD_NUMBER, 0, 0,
             "json lone minus");
    error_is("tru", JX_DET_BAD_LITERAL, 1, 1,
             "json bad literal");
    error_is("truex", JX_DET_BAD_LITERAL, 0, 0,
             "json literal suffix");
    error_is("\"a\tb\"", JX_DET_CONTROL_CHAR, 1, 3,
             "json raw tab in string");
    /* 複数行の位置 (3 行目)。 */
    error_is("{\n  \"a\": 1,\n  \"b\": @\n}",
             JX_DET_EXPECT_VALUE, 3, 8,
             "json error line and column");

    /* ---- JSON: 上限 ---- */
    {
        static char deep[512];
        int i = 0;
        for (int k = 0; k < 100; k++) {
            deep[i++] = '[';
        }
        deep[i++] = '1';
        for (int k = 0; k < 100; k++) {
            deep[i++] = ']';
        }
        deep[i] = '\0';
        error_is(deep, JX_DET_TOO_DEEP, 0, 0,
                 "json depth limit");
    }
    {
        static char deep[256];
        int i = 0;
        for (int k = 0; k < 60; k++) {
            deep[i++] = '[';
        }
        deep[i++] = '1';
        for (int k = 0; k < 60; k++) {
            deep[i++] = ']';
        }
        deep[i] = '\0';
        check(jx_parse(&doc, deep, strlen(deep),
                       JX_FMT_AUTO) == JX_OK,
              "json 60 deep ok");
    }
    {
        static char big[JX_MAX_INPUT + 64];
        memset(big, ' ', sizeof(big) - 1);
        big[0] = '[';
        big[sizeof(big) - 1] = '\0';
        int rc = jx_parse(&doc, big, strlen(big),
                          JX_FMT_AUTO);
        check(rc == JX_ERR_LIMIT &&
                  doc.err_detail == JX_DET_TOO_BIG,
              "json input size limit");
    }
    {
        /* ノード上限: 小さい数値を大量に並べる。 */
        static char many[32768];
        int i = 0;
        many[i++] = '[';
        for (int k = 0; k < 6000; k++) {
            if (k > 0) {
                many[i++] = ',';
            }
            many[i++] = '1';
        }
        many[i++] = ']';
        many[i] = '\0';
        error_is(many, JX_DET_TOO_MANY_NODES, 0, 0,
                 "json node limit");
    }

    /* ---- XML: 基本と整形 ---- */
    pretty_is("<root><item id=\"1\">a</item>"
              "<item id=\"2\">b</item></root>",
              "<root>\n"
              "  <item id=\"1\">a</item>\n"
              "  <item id=\"2\">b</item>\n"
              "</root>",
              "xml pretty elements");
    minified_is("<root>\n  <a> x </a>\n  <b/>\n</root>",
                "<root><a> x </a><b/></root>",
                "xml minify drops inter-element ws");
    pretty_is("<a/>", "<a/>", "xml empty element");
    pretty_is("<a></a>", "<a/>", "xml empty pair");
    pretty_is("<a> </a>", "<a> </a>",
              "xml whitespace-only text kept");
    pretty_is("<p>Hello <b>world</b> !</p>",
              "<p>Hello <b>world</b> !</p>",
              "xml mixed content stays inline");
    pretty_is("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
              "<root/>",
              "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              "<root/>",
              "xml declaration kept");
    pretty_is("<!-- note --><root><!-- in --></root>",
              "<!-- note -->\n"
              "<root>\n"
              "  <!-- in -->\n"
              "</root>",
              "xml comments");
    pretty_is("<a><![CDATA[x < y & z]]></a>",
              "<a><![CDATA[x < y & z]]></a>", "xml cdata");
    pretty_is("<?pi data?><root/>",
              "<?pi data?>\n<root/>",
              "xml processing instruction");
    pretty_is("<!DOCTYPE root><root/>",
              "<!DOCTYPE root>\n<root/>",
              "xml plain doctype");
    /* 実体参照と数値文字参照の復号・再出力。 */
    pretty_is("<a title=\"x &amp; &quot;y&quot;\">"
              "&lt;tag&gt; &amp; &#65;&#x42;</a>",
              "<a title=\"x &amp; &quot;y&quot;\">"
              "&lt;tag&gt; &amp; AB</a>",
              "xml entities decoded");
    pretty_is("<a>&#x3042;</a>",
              "<a>\xe3\x81\x82</a>",
              "xml numeric charref japanese");
    /* 名前空間は接頭辞込みの名前のまま。 */
    pretty_is("<ns:root xmlns:ns=\"urn:x\">"
              "<ns:item/></ns:root>",
              "<ns:root xmlns:ns=\"urn:x\">\n"
              "  <ns:item/>\n"
              "</ns:root>",
              "xml namespace prefix as name");
    /* 属性の単一引用符と空白正規化。 */
    pretty_is("<a b='1' c=\"x\ty\"/>",
              "<a b=\"1\" c=\"x y\"/>",
              "xml attr quote and ws normalize");
    /* 改行コードの正規化。 */
    minified_is("<a>x\r\ny\rz</a>", "<a>x\ny\nz</a>",
                "xml line ending normalize");
    /* 入れ子の整形。 */
    pretty_is("<a><b><c>deep</c></b><d/></a>",
              "<a>\n"
              "  <b>\n"
              "    <c>deep</c>\n"
              "  </b>\n"
              "  <d/>\n"
              "</a>",
              "xml nested pretty");

    /* ---- XML: エラー位置と理由 ---- */
    error_is("<a><b></a></b>", JX_DET_MISMATCH_TAG, 1, 7,
             "xml mismatched tag");
    error_is("<a><b>", JX_DET_UNCLOSED_TAG, 0, 0,
             "xml unclosed element");
    error_is("<a b=1/>", JX_DET_BAD_ATTR, 0, 0,
             "xml unquoted attr");
    error_is("<a b=\"1\" b=\"2\"/>", JX_DET_DUP_ATTR, 0, 0,
             "xml duplicate attr");
    error_is("<a>&nbsp;</a>", JX_DET_UNKNOWN_ENTITY, 1, 4,
             "xml unknown entity refused");
    error_is("<a>&amp</a>", JX_DET_BAD_ENTITY, 0, 0,
             "xml entity without semicolon");
    error_is("<a>&#0;</a>", JX_DET_BAD_CHARREF, 0, 0,
             "xml charref zero");
    error_is("<a>&#xD800;</a>", JX_DET_BAD_CHARREF, 0, 0,
             "xml charref surrogate");
    error_is("<!DOCTYPE a SYSTEM \"x.dtd\"><a/>",
             JX_DET_EXTERNAL_DTD, 0, 0,
             "xml external dtd refused");
    error_is("<!DOCTYPE a [<!ENTITY e \"v\">]><a>&e;</a>",
             JX_DET_EXTERNAL_DTD, 0, 0,
             "xml entity declaration refused");
    error_is("<a/>text", JX_DET_TEXT_OUTSIDE, 1, 5,
             "xml text outside root");
    error_is("<a/><b/>", JX_DET_MULTI_ROOT, 1, 5,
             "xml multiple roots");
    error_is("<!-- only -->", JX_DET_NO_ROOT, 0, 0,
             "xml no root");
    error_is("<a><!-- x -- y --></a>", JX_DET_BAD_COMMENT,
             0, 0, "xml two hyphens in comment");
    error_is("<a><![CDATA[x</a>", JX_DET_BAD_CDATA, 0, 0,
             "xml unclosed cdata");
    error_is("<1a/>", JX_DET_BAD_NAME, 1, 2,
             "xml bad element name");
    error_is("<?xml version=\"1.0\" encoding=\"Shift_JIS\"?>"
             "<a/>",
             JX_DET_ENCODING, 0, 0,
             "xml unsupported encoding refused");
    error_is("<a>x]]>y</a>", JX_DET_BAD_MARKUP, 0, 0,
             "xml cdata end in text");
    error_is("<a b=\"x<y\"/>", JX_DET_BAD_ATTR, 0, 0,
             "xml lt in attr value");
    /* 複数行の位置。 */
    error_is("<root>\n  <item>\n</root>",
             JX_DET_MISMATCH_TAG, 3, 1,
             "xml error line and column");

    /* ---- XML: 上限 ---- */
    {
        static char deep[2048];
        int i = 0;
        for (int k = 0; k < 100; k++) {
            memcpy(deep + i, "<a>", 3);
            i += 3;
        }
        for (int k = 0; k < 100; k++) {
            memcpy(deep + i, "</a>", 4);
            i += 4;
        }
        deep[i] = '\0';
        error_is(deep, JX_DET_TOO_DEEP, 0, 0,
                 "xml depth limit");
    }

    /* ---- 形式の強制と自動判定 ---- */
    check(jx_parse(&doc, "<a/>", 4, JX_FMT_JSON) != JX_OK,
          "forced json rejects xml");
    check(jx_parse(&doc, "{}", 2, JX_FMT_XML) != JX_OK,
          "forced xml rejects json");
    check(jx_parse(&doc, "  <a/>", 6, JX_FMT_AUTO) ==
                  JX_OK &&
              doc.format == JX_FMT_XML,
          "auto detects xml");
    check(jx_parse(&doc, " [1]", 4, JX_FMT_AUTO) == JX_OK &&
              doc.format == JX_FMT_JSON,
          "auto detects json");

    /* ---- ノード構造 ---- */
    {
        const char *input = "{\"k\":[1,\"x\"]}";
        check(jx_parse(&doc, input, strlen(input),
                       JX_FMT_AUTO) == JX_OK,
              "structure parse");
        int root = doc.root;
        check(doc.nodes[root].kind == JX_OBJECT,
              "structure root object");
        int member = doc.nodes[root].first_child;
        uint32_t klen = 0;
        const char *key = jx_node_str(&doc, member, &klen);
        check(member >= 0 && klen == 1 && key[0] == 'k',
              "structure member key");
        int arr = doc.nodes[member].first_child;
        check(arr >= 0 &&
                  doc.nodes[arr].kind == JX_ARRAY,
              "structure array value");
        int first = doc.nodes[arr].first_child;
        int second =
            first >= 0 ? doc.nodes[first].next_sibling : -1;
        check(first >= 0 &&
                  doc.nodes[first].kind == JX_NUMBER &&
                  second >= 0 &&
                  doc.nodes[second].kind == JX_STRING,
              "structure array children");
    }

    /* ---- 出力バッファ不足は黙って成功にしない ---- */
    {
        const char *input = "{\"aaaaaaaaaaaaaaaaaaaa\":1}";
        check(jx_parse(&doc, input, strlen(input),
                       JX_FMT_AUTO) == JX_OK,
              "overflow parse");
        char small[8];
        check(jx_format_pretty(&doc, small,
                               sizeof(small)) == -1,
              "pretty overflow reported");
        check(jx_format_minified(&doc, small,
                                 sizeof(small)) == -1,
              "minified overflow reported");
    }

    /* ---- 行・列 (日本語の列は文字数) ---- */
    {
        const char *input =
            "{\"\xe3\x81\x82\": @}";
        int rc = jx_parse(&doc, input, strlen(input),
                          JX_FMT_AUTO);
        check(rc != JX_OK && doc.err_line == 1 &&
                  doc.err_col == 7,
              "column counts characters");
    }

    printf("test_jsonxml: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
