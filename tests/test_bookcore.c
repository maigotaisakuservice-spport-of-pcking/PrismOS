/* bookcore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "bookcore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    book_list list;
    book_init(&list);
    CHECK(list.count == 0);
    CHECK(book_add(&list, "Kokoro", "Soseki", 300) == 0);
    CHECK(book_add(&list, "Botchan", "Soseki", 200) == 1);
    CHECK(book_add(&list, "Dune", "Herbert", 600) == 2);
    CHECK(book_add(&list, "", "x", 1) == -1);
    book_set_read(&list, 0, 150);
    CHECK(book_progress_permille(&list.books[0]) == 500);
    book_set_read(&list, 0, 9999);
    CHECK(list.books[0].read == 300);
    book_set_read(&list, 0, -5);
    CHECK(list.books[0].read == 0);
    book_set_read(&list, 0, 150);
    book_set_rating(&list, 0, 5);
    book_set_rating(&list, 1, 9);
    CHECK(list.books[1].rating == 5);
    int idx[8];
    CHECK(book_search(&list, "soseki", idx, 8) == 2);
    CHECK(book_search(&list, "DUN", idx, 8) == 1 && idx[0] == 2);
    CHECK(book_search(&list, "", idx, 8) == 3);
    CHECK(book_search(&list, "zzz", idx, 8) == 0);
    /* 保存と読み戻し。 */
    strcpy(list.books[0].memo, "great");
    char buf[4096];
    int n = book_serialize(&list, buf, sizeof(buf));
    CHECK(n > 0);
    book_list back;
    CHECK(book_parse(&back, buf, (size_t)n) == 3);
    CHECK(strcmp(back.books[0].title, "Kokoro") == 0);
    CHECK(back.books[0].pages == 300 && back.books[0].read == 150);
    CHECK(back.books[0].rating == 5);
    CHECK(strcmp(back.books[0].memo, "great") == 0);
    /* 並び替え。 */
    book_sort(&back, 0);
    CHECK(strcmp(back.books[0].title, "Botchan") == 0);
    book_sort(&back, 2);
    CHECK(strcmp(back.books[0].title, "Kokoro") == 0);
    CHECK(book_remove(&back, 0) == 0 && back.count == 2);
    CHECK(book_remove(&back, 9) == -1);
    /* タブ入り題名は空白化される。 */
    book_init(&list);
    book_add(&list, "a\tb", "c\nd", 10);
    CHECK(strcmp(list.books[0].title, "a b") == 0);
    CHECK(strcmp(list.books[0].author, "c d") == 0);
    printf("test_bookcore: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
