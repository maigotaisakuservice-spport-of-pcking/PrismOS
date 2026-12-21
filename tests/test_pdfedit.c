/* PrismOS — PDF 編集 (kernel/pdfcore.c のライタ) の
 * ホストテスト。結合・分割・回転・並び替え・削除・
 * スタンプ追記の出力を再解析し、ページ数・抽出
 * テキスト・寸法が一致することを確かめる。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pdfcore.h"
#include "../shell/sample_pdf.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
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
static void b_obj(builder *b, int num, const char *body) {
    char head[32];
    snprintf(head, sizeof(head), "%d 0 obj\n", num);
    b->offsets[num] = b->len;
    b_put(b, head);
    b_put(b, body);
    b_put(b, "\nendobj\n");
}
static void b_stream(builder *b, int num, const char *dict,
                     const char *data) {
    char head[256];
    b->offsets[num] = b->len;
    snprintf(head, sizeof(head),
             "%d 0 obj\n<< %s /Length %zu >>\nstream\n",
             num, dict, strlen(data));
    b_put(b, head);
    b_put(b, data);
    b_put(b, "\nendstream\nendobj\n");
}
static void b_finish(builder *b, int nobj) {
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
             "trailer\n<< /Size %d /Root 1 0 R >>\n"
             "startxref\n%zu\n%%%%EOF\n",
             nobj + 1, xref);
    b_put(b, line);
}

/* 文書 A: 2 ページ。MediaBox と Resources は
 * Pages ノードから継承する (継承の引き継ぎ確認)。 */
static void build_a(builder *b) {
    memset(b, 0, sizeof(*b));
    b_put(b, "%PDF-1.4\n");
    b_obj(b, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    b_obj(b, 2,
          "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 "
          "/MediaBox [0 0 300 400] "
          "/Resources << /Font << /F1 7 0 R >> >> >>");
    b_obj(b, 3,
          "<< /Type /Page /Parent 2 0 R "
          "/Contents 5 0 R >>");
    b_obj(b, 4,
          "<< /Type /Page /Parent 2 0 R "
          "/Contents 6 0 R >>");
    b_stream(b, 5, "",
             "BT /F1 24 Tf 40 300 Td (Alpha page) Tj ET");
    b_stream(b, 6, "",
             "BT /F1 24 Tf 40 300 Td (Beta page) Tj ET");
    b_obj(b, 7,
          "<< /Type /Font /Subtype /Type1 "
          "/BaseFont /Helvetica /Encoding "
          "/WinAnsiEncoding >>");
    b_finish(b, 7);
}

/* 文書 B: 1 ページ、回転 90 度つき。 */
static void build_b(builder *b) {
    memset(b, 0, sizeof(*b));
    b_put(b, "%PDF-1.4\n");
    b_obj(b, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    b_obj(b, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    b_obj(b, 3,
          "<< /Type /Page /Parent 2 0 R /Rotate 90 "
          "/MediaBox [0 0 200 500] "
          "/Resources << /Font << /F1 5 0 R >> >> "
          "/Contents 4 0 R >>");
    b_stream(b, 4, "",
             "BT /F1 24 Tf 40 300 Td (Gamma page) Tj ET");
    b_obj(b, 5,
          "<< /Type /Font /Subtype /Type1 "
          "/BaseFont /Helvetica-Bold /Encoding "
          "/WinAnsiEncoding >>");
    b_finish(b, 5);
}

static pdf_doc doc_a;
static pdf_doc doc_b;
static pdf_doc doc_out;
static uint8_t out_buf[262144];

static int write_and_open(const pdf_page_src *srcs, int n) {
    size_t out_len = 0;
    int rc = pdf_write_pages(srcs, n, out_buf,
                             sizeof(out_buf), &out_len);
    if (rc != PDF_OK) return rc;
    check(out_len > 100 && memcmp(out_buf, "%PDF-", 5) == 0,
          "output has PDF header");
    int has_eof = 0;
    for (size_t i = 0; i + 5 <= out_len; i++) {
        if (memcmp(out_buf + i, "%%EOF", 5) == 0) {
            has_eof = 1;
            break;
        }
    }
    check(has_eof, "output has EOF marker");
    return pdf_open(&doc_out, out_buf, out_len);
}

static int page_has_text(int page, const char *needle) {
    static char text[8192];
    int n = pdf_extract_text(&doc_out, page, text,
                             sizeof(text));
    return n > 0 && strstr(text, needle) != NULL;
}

int main(void) {
    static builder ba;
    static builder bb;
    build_a(&ba);
    build_b(&bb);
    check(pdf_open(&doc_a, (const uint8_t *)ba.buf, ba.len) ==
              PDF_OK,
          "doc A opens");
    check(doc_a.page_count == 2, "doc A has 2 pages");
    check(pdf_open(&doc_b, (const uint8_t *)bb.buf, bb.len) ==
              PDF_OK,
          "doc B opens");
    check(doc_b.page_count == 1, "doc B has 1 page");

    /* 結合: A 全ページ + B。 */
    {
        pdf_page_src srcs[3] = {
            {&doc_a, 0, 0, NULL},
            {&doc_a, 1, 0, NULL},
            {&doc_b, 0, 0, NULL},
        };
        check(write_and_open(srcs, 3) == PDF_OK,
              "merge writes and reopens");
        check(doc_out.page_count == 3, "merge has 3 pages");
        check(page_has_text(0, "Alpha page"),
              "merge page 1 text");
        check(page_has_text(1, "Beta page"),
              "merge page 2 text");
        check(page_has_text(2, "Gamma page"),
              "merge page 3 text");
        pdf_fx w = 0, h = 0;
        check(pdf_page_size(&doc_out, 0, &w, &h) == PDF_OK &&
                  w == PDF_FX(300) && h == PDF_FX(400),
              "inherited mediabox kept");
        check(pdf_page_size(&doc_out, 2, &w, &h) == PDF_OK &&
                  w == PDF_FX(500) && h == PDF_FX(200),
              "rotated page size kept");
    }

    /* 分割: A の 2 ページ目だけ抽出。 */
    {
        pdf_page_src srcs[1] = {{&doc_a, 1, 0, NULL}};
        check(write_and_open(srcs, 1) == PDF_OK,
              "split writes and reopens");
        check(doc_out.page_count == 1, "split has 1 page");
        check(page_has_text(0, "Beta page"),
              "split page text");
    }

    /* 並び替えと削除: A を逆順に。 */
    {
        pdf_page_src srcs[2] = {
            {&doc_a, 1, 0, NULL},
            {&doc_a, 0, 0, NULL},
        };
        check(write_and_open(srcs, 2) == PDF_OK,
              "reorder writes and reopens");
        check(page_has_text(0, "Beta page") &&
                  page_has_text(1, "Alpha page"),
              "reorder swapped texts");
    }

    /* 回転: A p1 に +90、B (既に 90) に +90 で 180。 */
    {
        pdf_page_src srcs[2] = {
            {&doc_a, 0, 90, NULL},
            {&doc_b, 0, 90, NULL},
        };
        check(write_and_open(srcs, 2) == PDF_OK,
              "rotate writes and reopens");
        pdf_fx w = 0, h = 0;
        check(pdf_page_size(&doc_out, 0, &w, &h) == PDF_OK &&
                  w == PDF_FX(400) && h == PDF_FX(300),
              "rotate 90 swaps size");
        check(pdf_page_size(&doc_out, 1, &w, &h) == PDF_OK &&
                  w == PDF_FX(200) && h == PDF_FX(500),
              "rotate to 180 restores size");
        check(page_has_text(0, "Alpha page"),
              "rotated page text kept");
    }

    /* スタンプ追記。 */
    {
        pdf_page_src srcs[1] = {
            {&doc_a, 0, 0, "APPROVED (ok)"},
        };
        check(write_and_open(srcs, 1) == PDF_OK,
              "stamp writes and reopens");
        check(page_has_text(0, "Alpha page"),
              "stamp keeps original text");
        check(page_has_text(0, "APPROVED (ok)"),
              "stamp text present");
    }

    /* サンプル PDF 同士の結合 (圧縮ストリーム含む)。 */
    {
        static pdf_doc doc_s1;
        static pdf_doc doc_s2;
        check(pdf_open(&doc_s1, prism_sample_pdf,
                       prism_sample_pdf_len) == PDF_OK,
              "sample 1 opens");
        check(pdf_open(&doc_s2, prism_sample_pdf,
                       prism_sample_pdf_len) == PDF_OK,
              "sample 2 opens");
        pdf_page_src srcs[4] = {
            {&doc_s1, 0, 0, NULL},
            {&doc_s1, 1, 0, NULL},
            {&doc_s2, 0, 0, NULL},
            {&doc_s2, 1, 0, "COPY"},
        };
        check(write_and_open(srcs, 4) == PDF_OK,
              "sample merge writes and reopens");
        check(doc_out.page_count == 4,
              "sample merge has 4 pages");
        check(page_has_text(0, "PrismOS PDF Viewer"),
              "sample merge page 1 text");
        check(page_has_text(3, "Second page"),
              "sample merge page 4 text");
        check(page_has_text(3, "COPY"),
              "sample merge stamp text");
    }

    /* エラー系。 */
    {
        size_t out_len = 0;
        pdf_page_src bad_page[1] = {{&doc_a, 5, 0, NULL}};
        check(pdf_write_pages(bad_page, 1, out_buf,
                              sizeof(out_buf), &out_len) ==
                  PDF_ERR_RANGE,
              "page out of range refused");
        pdf_page_src bad_rot[1] = {{&doc_a, 0, 45, NULL}};
        check(pdf_write_pages(bad_rot, 1, out_buf,
                              sizeof(out_buf), &out_len) ==
                  PDF_ERR_RANGE,
              "rotate 45 refused");
        pdf_page_src bad_stamp[1] = {
            {&doc_a, 0, 0, "\xE3\x81\x82"},
        };
        check(pdf_write_pages(bad_stamp, 1, out_buf,
                              sizeof(out_buf), &out_len) ==
                  PDF_ERR_RANGE,
              "non-ASCII stamp refused");
        pdf_page_src one[1] = {{&doc_a, 0, 0, NULL}};
        check(pdf_write_pages(one, 0, out_buf,
                              sizeof(out_buf), &out_len) ==
                  PDF_ERR_RANGE,
              "zero pages refused");
        check(pdf_write_pages(one, 1, out_buf, 64,
                              &out_len) == PDF_ERR_TOO_BIG,
              "tiny output buffer refused");
        doc_a.encrypted = 1;
        check(pdf_write_pages(one, 1, out_buf,
                              sizeof(out_buf), &out_len) ==
                  PDF_ERR_ENCRYPTED,
              "encrypted input refused");
        doc_a.encrypted = 0;
    }

    /* ぶら下がり参照は壊れた出力を出さず拒否。 */
    {
        static builder bd;
        memset(&bd, 0, sizeof(bd));
        b_put(&bd, "%PDF-1.4\n");
        b_obj(&bd, 1, "<< /Type /Catalog /Pages 2 0 R >>");
        b_obj(&bd, 2,
              "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
        b_obj(&bd, 3,
              "<< /Type /Page /Parent 2 0 R "
              "/MediaBox [0 0 200 200] "
              "/Contents 99 0 R >>");
        b_finish(&bd, 3);
        static pdf_doc doc_d;
        check(pdf_open(&doc_d, (const uint8_t *)bd.buf,
                       bd.len) == PDF_OK,
              "dangling doc opens");
        pdf_page_src srcs[1] = {{&doc_d, 0, 0, NULL}};
        size_t out_len = 0;
        check(pdf_write_pages(srcs, 1, out_buf,
                              sizeof(out_buf), &out_len) ==
                  PDF_ERR_BROKEN,
              "dangling reference refused");
    }

    printf("test_pdfedit: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
