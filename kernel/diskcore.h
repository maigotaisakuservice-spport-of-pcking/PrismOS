/* PrismOS — ディスク使用量アナライザーの純粋ロジック
 *
 * 110 本プログラム第 33 弾。VFS の実ファイル名と
 * 実サイズから、カテゴリ別合計と大きいファイル
 * 順の一覧を作る。ファイルの中身は読まない。
 * 保護ファイルはカテゴリ合計にだけ数え、名前は
 * 大きいファイル一覧に出さない (呼び出し側が
 * show_name=0 で渡す)。浮動小数点は使わない。
 */
#ifndef PRISM_DISKCORE_H
#define PRISM_DISKCORE_H

#include <stddef.h>
#include <stdint.h>

#define DISKCORE_CATS 9
#define DISKCORE_LARGEST 12
#define DISKCORE_NAME_CAP 32

enum {
    DISKCORE_CAT_APPS = 0,
    DISKCORE_CAT_IMAGES,
    DISKCORE_CAT_AUDIO,
    DISKCORE_CAT_VIDEO,
    DISKCORE_CAT_DOCS,
    DISKCORE_CAT_ARCHIVES,
    DISKCORE_CAT_DATA,
    DISKCORE_CAT_PROTECTED,
    DISKCORE_CAT_OTHER
};

typedef struct {
    char name[DISKCORE_NAME_CAP];
    uint64_t size;
    uint32_t cat;
} diskcore_big;

typedef struct {
    uint64_t cat_bytes[DISKCORE_CATS];
    uint32_t cat_count[DISKCORE_CATS];
    uint64_t total_bytes;
    uint32_t total_count;
    uint64_t builtin_bytes;
    uint32_t builtin_count;
    uint64_t user_bytes;
    uint32_t user_count;
    diskcore_big largest[DISKCORE_LARGEST];
    int largest_count;
} diskcore_state;

/* 拡張子による分類。保護ファイルは呼び出し側が
 * is_protected=1 で渡し、常に保護カテゴリになる。 */
uint32_t diskcore_classify(const char *name,
                           int is_protected);

void diskcore_init(diskcore_state *state);

/* 1 ファイル分を加える。show_name=0 のファイルは
 * 合計にだけ入り、大きいファイル一覧には出ない。 */
void diskcore_add(diskcore_state *state, const char *name,
                  uint64_t size, uint32_t cat, int is_builtin,
                  int show_name);

/* 全体に対する割合 (千分率、0..1000)。 */
uint32_t diskcore_permille(uint64_t part, uint64_t total);

#endif /* PRISM_DISKCORE_H */
