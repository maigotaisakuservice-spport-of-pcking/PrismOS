/* PrismOS — アンインストーラーの純粋ロジック
 *
 * 110 本プログラム第 32 弾。Store 導入記録
 * (store-installed.txt、1 行 "name version file")
 * の解釈と、削除対象ファイル名の安全判定。
 * 組み込みアプリはシステムイメージの一部であり
 * ここでは削除できない (非表示・許可リストとは
 * 別物で、それらは行わない)。削除できるのは
 * Store 導入分だけで、記録が保護ファイルや
 * 組み込みファイルを指していたら削除を拒否する。
 */
#ifndef PRISM_UNINSTCORE_H
#define PRISM_UNINSTCORE_H

#include <stddef.h>
#include <stdint.h>

#define UNINSTCORE_MAX 64
#define UNINSTCORE_NAME_CAP 25
#define UNINSTCORE_VERSION_CAP 16
#define UNINSTCORE_FILE_CAP 32

typedef struct {
    char name[UNINSTCORE_NAME_CAP];
    char version[UNINSTCORE_VERSION_CAP];
    char file[UNINSTCORE_FILE_CAP];
} uninstcore_entry;

typedef struct {
    uninstcore_entry entries[UNINSTCORE_MAX];
    int count;
    int corrupt;  /* 解釈できなかった行の数 */
    int overflow; /* 上限を超えて保持できなかった件数 */
} uninstcore_state;

/* 導入記録テキストを解釈する。重複名は最初の行を
 * 正とし、壊れた行は数える。 */
void uninstcore_parse(const char *text, size_t len,
                      uninstcore_state *state);

/* 名前の位置。無ければ -1。 */
int uninstcore_find(const uninstcore_state *state,
                    const char *name);

/* 削除対象として安全なファイル名か。英数字と ._- 
 * のみ、先頭 '.' 不可、保護ファイル名と *.key は
 * 不可。組み込みファイルかどうかの判定は呼び出し
 * 側 (VFS の表を持つシェル) が行う。 */
int uninstcore_file_safe(const char *file);

#endif /* PRISM_UNINSTCORE_H */
