/* PrismOS — PDF ビューアー中核 (kernel/pdfcore.c) の
 * ホストテスト。組み込みサンプル PDF の解析・描画・
 * 抽出、xref ストリーム/オブジェクトストリーム、
 * 壊れた xref の再構築、暗号化の拒否、悪意ある入力
 * への耐性、ML-DSA 署名の検証を確かめる。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pdfcore.h"
#include "../shell/mldsa.h"
#include "../shell/sample_pdf.h"
#include "../shell/sha3.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

static pdf_doc doc;

/* 描画シンク: 数と代表値を集める。 */
static int n_rect;
static int n_fill;
static int n_line;
static int n_text;
static int n_image;
static int img_w;
static int img_h;
static uint32_t rect_rgb_seen;
static char text_seen[8192];

static void sink_reset(void) {
    n_rect = n_fill = n_line = n_text = n_image = 0;
    img_w = img_h = 0;
    rect_rgb_seen = 0;
    text_seen[0] = '\0';
}
static void s_rect(void *u, pdf_fx x, pdf_fx y, pdf_fx w,
                   pdf_fx h, uint32_t rgb) {
    (void)u; (void)x; (void)y; (void)w; (void)h;
    n_rect++;
    if (rgb == 0xD82626) rect_rgb_seen = rgb;
}
static void s_fill(void *u, const pdf_pt *pts,
                   const int *subs, int n_sub, int eo,
                   uint32_t rgb) {
    (void)u; (void)pts; (void)subs; (void)n_sub; (void)eo;
    (void)rgb;
    n_fill++;
}
static void s_line(void *u, pdf_fx a, pdf_fx b, pdf_fx c,
                   pdf_fx d, pdf_fx w, uint32_t rgb) {
    (void)u; (void)a; (void)b; (void)c; (void)d; (void)w;
    (void)rgb;
    n_line++;
}
static void s_text(void *u, pdf_fx x, pdf_fx y, pdf_fx size,
                   uint32_t rgb, int bold, int italic,
                   const char *utf8, int len) {
    (void)u; (void)x; (void)y; (void)size; (void)rgb;
    (void)bold; (void)italic;
    n_text++;
    size_t cur = strlen(text_seen);
    if (cur + (size_t)len + 2 < sizeof(text_seen)) {
        memcpy(text_seen + cur, utf8, (size_t)len);
        text_seen[cur + len] = '|';
        text_seen[cur + len + 1] = '\0';
    }
}
static void s_image(void *u, pdf_fx x, pdf_fx y, pdf_fx w,
                    pdf_fx h, const uint8_t *rgb, int iw,
                    int ih) {
    (void)u; (void)x; (void)y; (void)w; (void)h; (void)rgb;
    n_image++;
    img_w = iw;
    img_h = ih;
}
static const pdf_sink sink = {s_rect, s_fill, s_line, s_text,
                              s_image};

static void test_sample(void) {
    int rc = pdf_open(&doc, prism_sample_pdf,
                      prism_sample_pdf_len);
    check(rc == PDF_OK, "sample opens");
    check(doc.page_count == 2, "sample has 2 pages");
    check(strcmp(doc.title, "PrismOS Sample Document") == 0,
          "sample title");
    check(strcmp(doc.author, "Tekipaki PC inc.") == 0,
          "sample author");
    check(doc.outline_count == 2, "sample outline count");
    if (doc.outline_count == 2) {
        check(doc.outline[0].page == 0, "outline 0 page");
        check(doc.outline[1].page == 1, "outline 1 page");
        check(strcmp(doc.outline[1].title, "Second page") ==
                  0,
              "outline 1 title");
    }
    pdf_fx w = 0, h = 0;
    check(pdf_page_size(&doc, 0, &w, &h) == PDF_OK &&
              w == PDF_FX(420) && h == PDF_FX(595),
          "page size 420x595");
    sink_reset();
    int warn = pdf_render_page(&doc, 0, &sink, NULL);
    check(warn >= 0, "page 1 renders");
    check(n_rect >= 3, "page 1 rects drawn");
    check(rect_rgb_seen != 0, "page 1 red rect color");
    check(n_text >= 5, "page 1 text runs");
    check(strstr(text_seen, "PrismOS PDF Viewer") != NULL,
          "page 1 title text");
    check(strstr(text_seen, "Kerning") != NULL,
          "page 1 TJ text");
    check(n_image == 1 && img_w == 16 && img_h == 16,
          "page 1 image XObject");
    check(n_line > 0, "page 1 strokes");
    char out[4096];
    int n = pdf_extract_text(&doc, 0, out, sizeof(out));
    check(n > 0 && strstr(out, "built-in PDF viewer") != NULL,
          "page 1 extract");
    check(strstr(out, "Page 1 of 2") != NULL,
          "page 1 extract footer");
    sink_reset();
    warn = pdf_render_page(&doc, 1, &sink, NULL);
    check(warn >= 0, "page 2 renders");
    check(strstr(text_seen, "Second page") != NULL,
          "page 2 title text");
    check(strstr(text_seen, "Rotated text") != NULL,
          "page 2 rotated text");
    n = pdf_extract_text(&doc, 1, out, sizeof(out));
    check(n > 0 && strstr(out, "Outlines, zoom") != NULL,
          "page 2 extract");
    check(pdf_render_page(&doc, 5, &sink, NULL) ==
              PDF_ERR_RANGE,
          "page out of range");
}

/* 小さな PDF を組み立てる道具。 */
typedef struct {
    char buf[65536];
    size_t len;
    size_t offsets[32];
} builder;

static void b_put(builder *b, const char *s) {
    size_t n = strlen(s);
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = '\0';
}
static void b_putn(builder *b, const void *p, size_t n) {
    memcpy(b->buf + b->len, p, n);
    b->len += n;
    b->buf[b->len] = '\0';
}
static void b_obj(builder *b, int num, const char *body) {
    char head[32];
    snprintf(head, sizeof(head), "%d 0 obj\n", num);
    b->offsets[num] = b->len;
    b_put(b, head);
    b_put(b, body);
    b_put(b, "\nendobj\n");
}
static void b_finish(builder *b, int nobj, const char *trailer) {
    size_t xref = b->len;
    char line[128];
    snprintf(line, sizeof(line), "xref\n0 %d\n", nobj + 1);
    b_put(b, line);
    b_put(b, "0000000000 65535 f \n");
    for (int i = 1; i <= nobj; i++) {
        snprintf(line, sizeof(line), "%010zu 00000 n \n",
                 b->offsets[i]);
        b_put(b, line);
    }
    snprintf(line, sizeof(line),
             "trailer\n<< /Size %d %s >>\nstartxref\n%zu\n"
             "%%%%EOF\n",
             nobj + 1, trailer, xref);
    b_put(b, line);
}

static void test_encrypted_and_broken(void) {
    static builder b;
    memset(&b, 0, sizeof(b));
    b_put(&b, "%PDF-1.4\n");
    b_obj(&b, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    b_obj(&b, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    b_obj(&b, 3,
          "<< /Type /Page /Parent 2 0 R "
          "/MediaBox [0 0 200 200] >>");
    b_obj(&b, 4, "<< /Filter /Standard /V 1 /R 2 >>");
    b_finish(&b, 4, "/Root 1 0 R /Encrypt 4 0 R");
    int rc = pdf_open(&doc, (const uint8_t *)b.buf, b.len);
    check(rc == PDF_ERR_ENCRYPTED, "encrypted refused");

    /* startxref を壊すと再構築で開ける。 */
    static builder b2;
    memset(&b2, 0, sizeof(b2));
    b_put(&b2, "%PDF-1.4\n");
    b_obj(&b2, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    b_obj(&b2, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    b_obj(&b2, 3,
          "<< /Type /Page /Parent 2 0 R "
          "/MediaBox [0 0 200 200] /Contents 4 0 R "
          "/Resources << /Font << /F1 5 0 R >> >> >>");
    const char *content =
        "BT /F1 12 Tf 20 100 Td (Rebuilt xref) Tj ET";
    char obj[256];
    snprintf(obj, sizeof(obj),
             "<< /Length %zu >>\nstream\n%s\nendstream",
             strlen(content), content);
    b_obj(&b2, 4, obj);
    b_obj(&b2, 5,
          "<< /Type /Font /Subtype /Type1 "
          "/BaseFont /Helvetica >>");
    b_put(&b2, "startxref\n99999\n%%EOF\n");
    rc = pdf_open(&doc, (const uint8_t *)b2.buf, b2.len);
    check(rc == PDF_OK, "broken xref rebuilt");
    check((doc.warnings & PDF_WARN_XREF_REBUILT) != 0,
          "rebuild warning set");
    char out[1024];
    int n = pdf_extract_text(&doc, 0, out, sizeof(out));
    check(n > 0 && strstr(out, "Rebuilt xref") != NULL,
          "rebuilt doc extracts");
}

static void test_xref_stream_objstm(void) {
    /* オブジェクト 3 (ページ) と 5 (フォント) を
     * オブジェクトストリーム 6 に入れ、xref ストリーム
     * 7 で指す。圧縮なし (フィルタ無し) で組む。 */
    static builder b;
    memset(&b, 0, sizeof(b));
    b_put(&b, "%PDF-1.5\n");
    b_obj(&b, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    b_obj(&b, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    const char *content =
        "BT /F1 12 Tf 20 100 Td (ObjStm page) Tj ET";
    char obj[256];
    snprintf(obj, sizeof(obj),
             "<< /Length %zu >>\nstream\n%s\nendstream",
             strlen(content), content);
    b_obj(&b, 4, obj);
    /* objstm 本体: ヘッダ "3 0 5 <off> " + 本体 2 つ。 */
    const char *page_obj =
        "<< /Type /Page /Parent 2 0 R "
        "/MediaBox [0 0 200 200] /Contents 4 0 R "
        "/Resources << /Font << /F1 5 0 R >> >> >>";
    const char *font_obj =
        "<< /Type /Font /Subtype /Type1 "
        "/BaseFont /Helvetica-Bold >>";
    char header[64];
    snprintf(header, sizeof(header), "3 0 5 %zu ",
             strlen(page_obj) + 1);
    char body[1024];
    snprintf(body, sizeof(body), "%s%s %s", header, page_obj,
             font_obj);
    char stm[1200];
    snprintf(stm, sizeof(stm),
             "<< /Type /ObjStm /N 2 /First %zu /Length %zu >>"
             "\nstream\n%s\nendstream",
             strlen(header), strlen(body), body);
    b_obj(&b, 6, stm);
    /* xref ストリーム: W [1 4 2]、0..7 の 8 項目。 */
    size_t xref_off = b.len;
    b.offsets[7] = xref_off;
    unsigned char entries[8 * 7];
    memset(entries, 0, sizeof(entries));
    struct {
        int type;
        int f2;
        int f3;
    } ent[8] = {
        {0, 0, 65535}, {1, 0, 0}, {1, 0, 0}, {2, 6, 0},
        {1, 0, 0},     {2, 6, 1}, {1, 0, 0}, {1, 0, 0},
    };
    ent[1].f2 = (int)b.offsets[1];
    ent[2].f2 = (int)b.offsets[2];
    ent[4].f2 = (int)b.offsets[4];
    ent[6].f2 = (int)b.offsets[6];
    ent[7].f2 = (int)xref_off;
    for (int i = 0; i < 8; i++) {
        unsigned char *e = entries + i * 7;
        e[0] = (unsigned char)ent[i].type;
        e[1] = (unsigned char)(ent[i].f2 >> 24);
        e[2] = (unsigned char)(ent[i].f2 >> 16);
        e[3] = (unsigned char)(ent[i].f2 >> 8);
        e[4] = (unsigned char)ent[i].f2;
        e[5] = (unsigned char)(ent[i].f3 >> 8);
        e[6] = (unsigned char)ent[i].f3;
    }
    char xhead[256];
    snprintf(xhead, sizeof(xhead),
             "7 0 obj\n<< /Type /XRef /Size 8 /Root 1 0 R "
             "/W [1 4 2] /Length %zu >>\nstream\n",
             sizeof(entries));
    b_put(&b, xhead);
    b_putn(&b, entries, sizeof(entries));
    char tail[128];
    snprintf(tail, sizeof(tail),
             "\nendstream\nendobj\nstartxref\n%zu\n%%%%EOF\n",
             xref_off);
    b_put(&b, tail);
    int rc = pdf_open(&doc, (const uint8_t *)b.buf, b.len);
    check(rc == PDF_OK, "xref stream opens");
    check(doc.page_count == 1, "objstm page counted");
    char out[1024];
    int n = pdf_extract_text(&doc, 0, out, sizeof(out));
    check(n > 0 && strstr(out, "ObjStm page") != NULL,
          "objstm page extracts");
    sink_reset();
    pdf_render_page(&doc, 0, &sink, NULL);
    check(strstr(text_seen, "ObjStm page") != NULL,
          "objstm page renders");
}

static void test_malicious(void) {
    /* ページツリーの循環。 */
    static builder b;
    memset(&b, 0, sizeof(b));
    b_put(&b, "%PDF-1.4\n");
    b_obj(&b, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    b_obj(&b, 2,
          "<< /Type /Pages /Kids [2 0 R 3 0 R] /Count 2 >>");
    b_obj(&b, 3,
          "<< /Type /Page /Parent 2 0 R "
          "/MediaBox [0 0 200 200] >>");
    b_finish(&b, 3, "/Root 1 0 R");
    int rc = pdf_open(&doc, (const uint8_t *)b.buf, b.len);
    check(rc == PDF_OK && doc.page_count == 1,
          "cyclic page tree contained");

    /* 巨大な Length のストリーム。 */
    static builder b2;
    memset(&b2, 0, sizeof(b2));
    b_put(&b2, "%PDF-1.4\n");
    b_obj(&b2, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    b_obj(&b2, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    b_obj(&b2, 3,
          "<< /Type /Page /Parent 2 0 R "
          "/MediaBox [0 0 200 200] /Contents 4 0 R >>");
    b_obj(&b2, 4,
          "<< /Length 999999999 /Filter /FlateDecode >>\n"
          "stream\nabc\nendstream");
    b_finish(&b2, 4, "/Root 1 0 R");
    rc = pdf_open(&doc, (const uint8_t *)b2.buf, b2.len);
    check(rc == PDF_OK, "huge length opens");
    sink_reset();
    pdf_render_page(&doc, 0, &sink, NULL);
    check(1, "huge length render returns");

    /* ゴミと切り捨て。 */
    check(pdf_open(&doc, (const uint8_t *)"hello world hello "
                                           "world hello world",
                   33) == PDF_ERR_NOT_PDF,
          "garbage refused");
    rc = pdf_open(&doc, prism_sample_pdf, 200);
    check(rc != PDF_OK || doc.page_count >= 0,
          "truncated sample contained");
    /* 深い入れ子配列。 */
    static char deep[8192];
    strcpy(deep, "%PDF-1.4\n1 0 obj\n");
    size_t pos = strlen(deep);
    for (int i = 0; i < 500; i++) deep[pos++] = '[';
    for (int i = 0; i < 500; i++) deep[pos++] = ']';
    strcpy(deep + pos, "\nendobj\nstartxref\n9\n%%EOF\n");
    rc = pdf_open(&doc, (const uint8_t *)deep, strlen(deep));
    check(rc != PDF_OK, "deep nesting refused safely");
}

static void hex_encode(char *out, const uint8_t *in, size_t n) {
    static const char hexd[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = hexd[in[i] >> 4];
        out[i * 2 + 1] = hexd[in[i] & 15];
    }
    out[n * 2] = '\0';
}

static void test_signature(void) {
    uint8_t seed[MLDSA44_SEED_LEN];
    for (int i = 0; i < MLDSA44_SEED_LEN; i++)
        seed[i] = (uint8_t)(i * 7 + 1);
    static uint8_t pk[MLDSA44_PK_LEN];
    static uint8_t sk[MLDSA44_SK_LEN];
    check(mldsa44_keygen_from_seed(seed, pk, sk) == 0,
          "mldsa keygen");
    static char pk_hex[MLDSA44_PK_LEN * 2 + 1];
    hex_encode(pk_hex, pk, MLDSA44_PK_LEN);

    /* 署名辞書つき PDF を組み、Contents の穴を後から
     * 埋める。ByteRange は固定幅で書いて位置を保つ。 */
    static builder b;
    memset(&b, 0, sizeof(b));
    b_put(&b, "%PDF-1.4\n");
    b_obj(&b, 1,
          "<< /Type /Catalog /Pages 2 0 R "
          "/AcroForm << /Fields [6 0 R] /SigFlags 3 >> >>");
    b_obj(&b, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    b_obj(&b, 3,
          "<< /Type /Page /Parent 2 0 R "
          "/MediaBox [0 0 200 200] /Contents 4 0 R "
          "/Resources << /Font << /F1 5 0 R >> >> >>");
    const char *content =
        "BT /F1 12 Tf 20 100 Td (Signed doc) Tj ET";
    char obj[256];
    snprintf(obj, sizeof(obj),
             "<< /Length %zu >>\nstream\n%s\nendstream",
             strlen(content), content);
    b_obj(&b, 4, obj);
    b_obj(&b, 5,
          "<< /Type /Font /Subtype /Type1 "
          "/BaseFont /Helvetica >>");
    b_obj(&b, 6,
          "<< /FT /Sig /T (Signature1) /V 7 0 R "
          "/Rect [0 0 0 0] >>");
    /* 7: 署名辞書。ByteRange と Contents の位置を記録。 */
    b.offsets[7] = b.len;
    b_put(&b, "7 0 obj\n<< /Type /Sig /Filter /PrismOS "
              "/SubFilter /PrismMLDSA /Name (Tekipaki PC) "
              "/Reason (approval) /ByteRange [");
    size_t br_pos = b.len;
    b_put(&b, "0000000000 0000000000 0000000000 0000000000");
    b_put(&b, "] /Contents <");
    size_t contents_pos = b.len;
    for (int i = 0; i < MLDSA44_SIG_LEN * 2; i++) {
        b.buf[b.len++] = '0';
    }
    b.buf[b.len] = '\0';
    b_put(&b, "> /PrismPubKey <");
    b_put(&b, pk_hex);
    b_put(&b, "> >>\nendobj\n");
    b_finish(&b, 7, "/Root 1 0 R");

    /* ByteRange: [0, contents前, contents後, 残り]。
     * 穴は <hex> 全体とする。 */
    size_t hole_start = contents_pos - 1;
    size_t hole_end = contents_pos + MLDSA44_SIG_LEN * 2 + 1;
    char br[64];
    snprintf(br, sizeof(br), "%010zu %010zu %010zu %010zu",
             (size_t)0, hole_start, hole_end,
             b.len - hole_end);
    memcpy(b.buf + br_pos, br, strlen(br));

    uint8_t digest[32];
    shake_ctx ctx;
    shake256_init(&ctx);
    shake_absorb(&ctx, (const uint8_t *)b.buf, hole_start);
    shake_absorb(&ctx, (const uint8_t *)b.buf + hole_end,
                 b.len - hole_end);
    shake_finalize(&ctx, 0x06);
    shake_squeeze(&ctx, digest, 32);
    static uint8_t sig[MLDSA44_SIG_LEN];
    check(mldsa44_sign(sk, digest, sizeof(digest), sig) == 0,
          "mldsa sign");
    static char sig_hex[MLDSA44_SIG_LEN * 2 + 1];
    hex_encode(sig_hex, sig, MLDSA44_SIG_LEN);
    memcpy(b.buf + contents_pos, sig_hex, MLDSA44_SIG_LEN * 2);

    int rc = pdf_open(&doc, (const uint8_t *)b.buf, b.len);
    check(rc == PDF_OK, "signed pdf opens");
    check(doc.sig.present == 1, "signature present");
    check(doc.sig.prism_format == 1, "signature prism format");
    check(doc.sig.byte_range_ok == 1, "byte range ok");
    check(doc.sig.verified == 1, "signature verified");
    check(doc.sig.modified_after == 0, "not modified after");
    check(strcmp(doc.sig.name, "Tekipaki PC") == 0,
          "signature name");

    /* 本文を 1 バイト変えると検証に失敗する。 */
    char *hit = strstr(b.buf, "Signed doc");
    check(hit != NULL, "signed content found");
    hit[0] = 'X';
    rc = pdf_open(&doc, (const uint8_t *)b.buf, b.len);
    check(rc == PDF_OK && doc.sig.verified == 0,
          "tampered signature rejected");
    hit[0] = 'S';

    /* 末尾への追記は modified_after になる。 */
    b_put(&b, "% appended\n");
    rc = pdf_open(&doc, (const uint8_t *)b.buf, b.len);
    check(rc == PDF_OK && doc.sig.modified_after == 1,
          "appended data detected");
    check(doc.sig.verified == 1,
          "original range still verifies");
}

int main(void) {
    test_sample();
    test_encrypted_and_broken();
    test_xref_stream_objstm();
    test_malicious();
    test_signature();
    printf("test_pdfview: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
