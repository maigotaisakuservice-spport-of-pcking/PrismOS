/* PrismOS — EPUB 解析の純粋ロジック。
 * container.xml から OPF を見つけ、OPF の manifest と
 * spine から章順を取り、XHTML をプレーンテキストへ
 * 変換する。CSS・画像・スクリプトは扱わない
 * (画面に明記)。整数演算のみ。 */
#ifndef PRISM_EPUBCORE_H
#define PRISM_EPUBCORE_H

#include <stddef.h>

#define EPUB_MAX_CHAPTERS 32
#define EPUB_PATH_MAX 96
#define EPUB_TITLE_MAX 128

typedef struct {
    char title[EPUB_TITLE_MAX];
    char chapters[EPUB_MAX_CHAPTERS][EPUB_PATH_MAX];
    int chapter_count;
} epub_book;

/* container.xml から OPF のパスを取り出す。成功で 0。 */
int epub_find_opf(const char *xml, size_t len, char *out,
                  size_t cap);
/* OPF を解析する。opf_path は章パスの相対解決に使う。 */
int epub_parse_opf(const char *opf, size_t len,
                   const char *opf_path, epub_book *book);
/* XHTML をテキストへ。戻り値は書いた長さ。 */
int epub_xhtml_text(const char *xhtml, size_t len, char *out,
                    size_t cap);

#endif
