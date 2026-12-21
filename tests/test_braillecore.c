/* braillecore の単体テスト。期待値は日本語点字の
 * 点番号から独立に求めたマスク (点1=0x01、点2=
 * 0x02、点3=0x04、点4=0x08、点5=0x10、点6=0x20)。 */
#include <stdio.h>
#include <string.h>
#include "braillecore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, \
                       __LINE__, #cond); } } while (0)

/* 変換結果が期待セル列と一致するか。 */
static int cells_eq(const char *text,
                    const uint8_t *expect, int expect_n) {
    uint8_t cells[256];
    int unsupported = -1;
    int n = braille_from_text(text, cells, 256,
                              &unsupported);
    if (n != expect_n) {
        printf("cells_eq %s: n=%d expect %d\n", text, n,
               expect_n);
        return 0;
    }
    for (int i = 0; i < n; i++) {
        if (cells[i] != expect[i]) {
            printf("cells_eq %s: [%d]=0x%02X expect "
                   "0x%02X\n", text, i, cells[i],
                   expect[i]);
            return 0;
        }
    }
    return 1;
}

#define CELLS(text, ...) do { \
    static const uint8_t exp_[] = {__VA_ARGS__}; \
    CHECK(cells_eq(text, exp_, \
                   (int)sizeof(exp_))); } while (0)

/* 往復: text -> セル -> text が一致するか。 */
static int roundtrip(const char *text) {
    uint8_t cells[256];
    char back[512];
    int n = braille_from_text(text, cells, 256, NULL);
    if (n < 0) {
        return 0;
    }
    int unknown = -1;
    int len = braille_to_text(cells, n, back,
                              (int)sizeof(back), &unknown);
    if (len < 0 || unknown != 0 ||
        strcmp(back, text) != 0) {
        printf("roundtrip %s -> %s (unknown %d)\n",
               text, back, unknown);
        return 0;
    }
    return 1;
}

int main(void) {
    /* 母音: あ=1、い=1・2、う=1・4、え=1・2・4、
     * お=2・4 の点。 */
    CELLS("あ", 0x01);
    CELLS("い", 0x03);
    CELLS("う", 0x09);
    CELLS("え", 0x0B);
    CELLS("お", 0x0A);
    CELLS("あいうえお", 0x01, 0x03, 0x09, 0x0B, 0x0A);
    /* 子音行: か=+6、さ=+5・6、た=+3・5、な=+3、
     * は=+3・6、ま=+3・5・6、ら=+5。 */
    CELLS("か", 0x21);
    CELLS("き", 0x23);
    CELLS("さ", 0x31);
    CELLS("し", 0x33);
    CELLS("た", 0x15);
    CELLS("ち", 0x17);
    CELLS("つ", 0x1D);
    CELLS("な", 0x05);
    CELLS("に", 0x07);
    CELLS("は", 0x25);
    CELLS("ふ", 0x2D);
    CELLS("ま", 0x35);
    CELLS("ら", 0x11);
    CELLS("り", 0x13);
    /* や行・わ行・ん・っ・ー。 */
    CELLS("や", 0x0C);
    CELLS("ゆ", 0x2C);
    CELLS("よ", 0x1C);
    CELLS("わ", 0x04);
    CELLS("を", 0x14);
    CELLS("ん", 0x34);
    CELLS("っ", 0x02);
    CELLS("ー", 0x12);
    /* 濁音=濁点 (5の点) 前置、半濁音=半濁点
     * (6の点) 前置。 */
    CELLS("が", 0x10, 0x21);
    CELLS("ぎ", 0x10, 0x23);
    CELLS("ざ", 0x10, 0x31);
    CELLS("じ", 0x10, 0x33);
    CELLS("だ", 0x10, 0x15);
    CELLS("ぢ", 0x10, 0x17);
    CELLS("ば", 0x10, 0x25);
    CELLS("ぱ", 0x20, 0x25);
    CELLS("ぴ", 0x20, 0x27);
    CELLS("ぷ", 0x20, 0x2D);
    /* 拗音=拗音符 (4の点) + ア/ウ/オ段清音。 */
    CELLS("きゃ", 0x08, 0x21);
    CELLS("きゅ", 0x08, 0x29);
    CELLS("きょ", 0x08, 0x2A);
    CELLS("しゃ", 0x08, 0x31);
    CELLS("ちゃ", 0x08, 0x15);
    CELLS("にゃ", 0x08, 0x05);
    CELLS("ひゃ", 0x08, 0x25);
    CELLS("みゃ", 0x08, 0x35);
    CELLS("りゃ", 0x08, 0x11);
    CELLS("しぇ", 0x08, 0x3B);
    /* 拗濁音=4・5の点、拗半濁音=4・6の点。 */
    CELLS("ぎゃ", 0x18, 0x21);
    CELLS("じゃ", 0x18, 0x31);
    CELLS("ぢゃ", 0x18, 0x15);
    CELLS("びゃ", 0x18, 0x25);
    CELLS("ぴゃ", 0x28, 0x25);
    /* カタカナはひらがなと同等。 */
    CELLS("カタカナ", 0x21, 0x15, 0x21, 0x05);
    CELLS("ガ", 0x10, 0x21);
    CELLS("キャ", 0x08, 0x21);
    CELLS("パ", 0x20, 0x25);
    CELLS("ッ", 0x02);
    CELLS("ン", 0x34);
    /* 英字: 外字符 (5・6) 前置、大文字は大字符
     * (6の点) を各文字に前置。a=1、b=1・2、
     * z=1・3・5・6 の点。 */
    CELLS("a", 0x30, 0x01);
    CELLS("abc", 0x30, 0x01, 0x03, 0x09);
    CELLS("A", 0x30, 0x20, 0x01);
    CELLS("Ab", 0x30, 0x20, 0x01, 0x03);
    CELLS("z", 0x30, 0x35);
    CELLS("w", 0x30, 0x3A);
    /* 英字列は空白で終わり、次は外字符から。 */
    CELLS("a b", 0x30, 0x01, 0x00, 0x30, 0x03);
    /* 数字: 数符 (3・4・5・6) + a-j 対応。
     * 1=a、2=b、9=i、0=j。 */
    CELLS("1", 0x3C, 0x01);
    CELLS("123", 0x3C, 0x01, 0x03, 0x09);
    CELLS("90", 0x3C, 0x0A, 0x1A);
    CELLS("2026", 0x3C, 0x03, 0x1A, 0x03, 0x0B);
    /* 小数点・位取りカンマは数符を継続。 */
    CELLS("3.14", 0x3C, 0x09, 0x32, 0x01, 0x19);
    CELLS("1,000", 0x3C, 0x01, 0x02, 0x1A, 0x1A, 0x1A);
    /* 数字+ア行/ラ行は第一つなぎ符 (3・6)。 */
    CELLS("1あ", 0x3C, 0x01, 0x24, 0x01);
    CELLS("1ら", 0x3C, 0x01, 0x24, 0x11);
    /* 数字+カ行は重ならないのでつなぎ符なし。 */
    CELLS("1か", 0x3C, 0x01, 0x21);
    /* 記号: 、=5・6、。=2・5・6、・=5、？=2・6、
     * ！=2・3・5。文末ではマスあけなし。 */
    CELLS("、", 0x30);
    CELLS("。", 0x32);
    CELLS("・", 0x10);
    CELLS("？", 0x22);
    CELLS("！", 0x16);
    /* 、。. の後ろはマスあけ (空白マス)。 */
    CELLS("あ、い", 0x01, 0x30, 0x00, 0x03);
    CELLS("あ。い", 0x01, 0x32, 0x00, 0x03);
    CELLS("あ・い", 0x01, 0x10, 0x00, 0x03);
    /* 空白。 */
    CELLS("あ い", 0x01, 0x00, 0x03);
    {
        uint8_t cells[4];
        CHECK(braille_from_text("", cells, 4, NULL) == 0);
    }
    /* サンプル文 (アプリの初期文)。 */
    CELLS("きょうは てんきです。",
          0x08, 0x2A, 0x09, 0x25, 0x00, 0x1F,
          0x34, 0x23, 0x10, 0x1F, 0x39, 0x32);

    /* 未対応文字 (漢字) は ？ セル + カウント。 */
    {
        uint8_t cells[16];
        int unsupported = -1;
        int n = braille_from_text("漢字あ", cells, 16,
                                  &unsupported);
        CHECK(n == 3);
        CHECK(unsupported == 2);
        CHECK(cells[0] == 0x22 && cells[1] == 0x22 &&
              cells[2] == 0x01);
        n = braille_from_text("あ", cells, 16,
                              &unsupported);
        CHECK(n == 1 && unsupported == 0);
        /* 容量不足は -1。 */
        CHECK(braille_from_text("あいう", cells, 2,
                                NULL) == -1);
        CHECK(braille_from_text(NULL, cells, 16,
                                NULL) == -1);
    }

    /* 往復一致が成り立つ範囲。 */
    CHECK(roundtrip("あいうえお"));
    CHECK(roundtrip("かきくけこ さしすせそ"));
    CHECK(roundtrip("たちつてと なにぬねの"));
    CHECK(roundtrip("はひふへほ まみむめも"));
    CHECK(roundtrip("やゆよ らりるれろ わをん"));
    CHECK(roundtrip("がぎぐげご ざじずぜぞ"));
    CHECK(roundtrip("だぢづでど ばびぶべぼ"));
    CHECK(roundtrip("ぱぴぷぺぽ"));
    CHECK(roundtrip("きゃきゅきょ しゃしゅしょ"));
    CHECK(roundtrip("ちゃにゃひゃみゃりゃ"));
    CHECK(roundtrip("ぎゃじゃぢゃびゃぴゃ"));
    CHECK(roundtrip("きょうは てんきです。"));
    CHECK(roundtrip("がっこう"));
    CHECK(roundtrip("ずっと まって"));
    CHECK(roundtrip("らーめん"));
    CHECK(roundtrip("abc xyz"));
    CHECK(roundtrip("AbC"));
    CHECK(roundtrip("Hello"));
    CHECK(roundtrip("123 456"));
    CHECK(roundtrip("3.14"));
    CHECK(roundtrip("1,000"));
    CHECK(roundtrip("1あ 2ら 3か"));
    CHECK(roundtrip("a1b2"));
    CHECK(roundtrip("B1"));
    CHECK(roundtrip("てんき？ はれ！"));
    CHECK(roundtrip(""));
    /* カタカナはひらがなに戻る。 */
    {
        uint8_t cells[64];
        char back[128];
        int n = braille_from_text("カタカナ", cells, 64,
                                  NULL);
        CHECK(braille_to_text(cells, n, back,
                              (int)sizeof(back),
                              NULL) > 0);
        CHECK(strcmp(back, "かたかな") == 0);
    }
    /* 、の後のマスあけは空白として戻る。 */
    {
        uint8_t cells[64];
        char back[128];
        int n = braille_from_text("あ、い", cells, 64,
                                  NULL);
        CHECK(braille_to_text(cells, n, back,
                              (int)sizeof(back),
                              NULL) > 0);
        CHECK(strcmp(back, "あ、 い") == 0);
    }
    /* 逆変換の単体: 大字符+英字、数符+数字、
     * 濁点+か、拗音符+か。 */
    {
        char back[128];
        static const uint8_t cap_a[] = {0x20, 0x01};
        CHECK(braille_to_text(cap_a, 2, back,
                              (int)sizeof(back),
                              NULL) == 1);
        CHECK(strcmp(back, "A") == 0);
        static const uint8_t num_1[] = {0x3C, 0x01};
        CHECK(braille_to_text(num_1, 2, back,
                              (int)sizeof(back),
                              NULL) == 1);
        CHECK(strcmp(back, "1") == 0);
        static const uint8_t ga[] = {0x10, 0x21};
        CHECK(braille_to_text(ga, 2, back,
                              (int)sizeof(back),
                              NULL) == 3);
        CHECK(strcmp(back, "が") == 0);
        static const uint8_t kya[] = {0x08, 0x21};
        CHECK(braille_to_text(kya, 2, back,
                              (int)sizeof(back),
                              NULL) == 6);
        CHECK(strcmp(back, "きゃ") == 0);
        /* 解釈できないセルは '?' + カウント。 */
        static const uint8_t bad[] = {0x26, 0x01};
        int unknown = -1;
        CHECK(braille_to_text(bad, 2, back,
                              (int)sizeof(back),
                              &unknown) > 0);
        CHECK(unknown == 1);
        CHECK(strcmp(back, "?あ") == 0);
        /* 容量不足は -1。 */
        static const uint8_t ai[] = {0x01, 0x03};
        CHECK(braille_to_text(ai, 2, back, 4,
                              NULL) == -1);
    }
    /* 点番号表記と Unicode 点字。 */
    {
        char dots[16];
        CHECK(braille_cell_dots(0x01, dots,
                                (int)sizeof(dots)) == 1);
        CHECK(strcmp(dots, "1") == 0);
        CHECK(braille_cell_dots(0x15, dots,
                                (int)sizeof(dots)) == 5);
        CHECK(strcmp(dots, "1-3-5") == 0);
        CHECK(braille_cell_dots(0x00, dots,
                                (int)sizeof(dots)) == 5);
        CHECK(strcmp(dots, "blank") == 0);
        CHECK(braille_cell_dots(0x3F, dots, 4) == -1);
        char uni[4];
        braille_cell_unicode(0x01, uni);
        /* U+2801 の UTF-8。 */
        CHECK((unsigned char)uni[0] == 0xE2 &&
              (unsigned char)uni[1] == 0xA0 &&
              (unsigned char)uni[2] == 0x81 &&
              uni[3] == '\0');
        braille_cell_unicode(0x00, uni);
        CHECK((unsigned char)uni[2] == 0x80);
    }

    printf("test_braillecore: %d checks, %d failures\n",
           checks, failures);
    return failures == 0 ? 0 : 1;
}
