/* PrismOS — 重複ファイル検索の純粋ロジック
 *
 * 110 本プログラム第 35 弾。サイズが一致し、内容
 * ハッシュ (SHA-256、シェル側で計算) も一致する
 * ファイルを重複グループにまとめる。無駄容量は
 * 1 部を残したときの残り全部の合計。
 */
#ifndef PRISM_DUPCORE_H
#define PRISM_DUPCORE_H

#include <stddef.h>
#include <stdint.h>

#define DUPCORE_MAX_ENTRIES 320 /* = PRISM_VFS_MAX_FILES: every VFS file must be scannable, user files sit after the built-ins */
#define DUPCORE_MAX_GROUPS 64

typedef struct {
    char name[32];
    uint64_t size;
    uint8_t hash[32];
    uint32_t builtin;   /* 組み込み (削除不可) */
    uint32_t has_hash;  /* ハッシュ計算済み */
} dupcore_entry;

typedef struct {
    uint64_t size;
    uint32_t count;     /* グループ内の件数 */
    uint32_t first;     /* 並び替え後の先頭位置 */
    uint64_t waste;     /* 1 部を残したときの無駄容量 */
} dupcore_group;

/* entries を (サイズ降順、ハッシュ、名前) に並び替え、
 * サイズとハッシュが一致する 2 件以上の集まりを
 * groups へ書く。ハッシュ未計算と 0 バイトは対象外
 * (空ファイル同士は重複として数えない)。
 * 戻り値はグループ数 (上限 DUPCORE_MAX_GROUPS)。 */
int dupcore_group_entries(dupcore_entry *entries, int count,
                          dupcore_group *groups,
                          uint64_t *total_waste);

#endif
