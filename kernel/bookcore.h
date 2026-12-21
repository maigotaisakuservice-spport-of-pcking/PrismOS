/* PrismOS — 読書管理の純粋ロジック
 *
 * 本の登録・進捗・評価・メモと、TSV 形式での保存/読込、
 * 検索・並び替え。タブと改行は題名等から取り除く。
 */
#ifndef PRISM_BOOKCORE_H
#define PRISM_BOOKCORE_H

#include <stddef.h>
#include <stdint.h>

#define BOOK_MAX 64
#define BOOK_TITLE_MAX 64
#define BOOK_AUTHOR_MAX 48
#define BOOK_MEMO_MAX 96

typedef struct {
    char title[BOOK_TITLE_MAX];
    char author[BOOK_AUTHOR_MAX];
    char memo[BOOK_MEMO_MAX];
    int pages;  /* 総ページ数 (0=不明) */
    int read;   /* 読んだページ */
    int rating; /* 0=未評価、1..5 */
} book_entry;

typedef struct {
    book_entry books[BOOK_MAX];
    int count;
} book_list;

void book_init(book_list *list);
/* 追加。戻り値は index、満杯/題名空は -1。 */
int book_add(book_list *list, const char *title,
             const char *author, int pages);
int book_remove(book_list *list, int index);
/* 進捗更新 (0..pages に丸める)。 */
void book_set_read(book_list *list, int index, int read);
void book_set_rating(book_list *list, int index, int rating);
/* 読了率パーミル。pages が 0 なら 0。 */
int book_progress_permille(const book_entry *b);
/* 題名・著者の部分一致 (ASCII は大小無視)。件数を返し
 * index を out へ書く。空クエリは全件。 */
int book_search(const book_list *list, const char *query,
                int *out, int out_cap);
/* 並び替え: 0=題名、1=評価降順、2=進捗降順。 */
void book_sort(book_list *list, int mode);
/* TSV 保存/読込。戻り値は書いた/読んだ件数相当。 */
int book_serialize(const book_list *list, char *buf, size_t cap);
int book_parse(book_list *list, const char *buf, size_t len);

#endif /* PRISM_BOOKCORE_H */
