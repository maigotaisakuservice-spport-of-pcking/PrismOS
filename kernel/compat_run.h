/* PrismOS — 互換レイヤーのランナー (カーネル側)
 *
 * VFS の実行ファイルを読み、ELF を載せ、スタックを組んで
 * 入口を呼ぶ。ゲストの出力はシリアルと画面の両方に出す。
 * 終了コードを返す。失敗した理由はシリアルに出す。
 *
 * ゲストはサンドボックスで動かす: リング 3 + ゲスト専用の
 * ページテーブル (kernel/sandbox.c)。ゲストがカーネルの
 * メモリを触るとページフォルトになり、ゲストだけが
 * 終わってカーネルは生き続ける。暴走したゲストは
 * ウォッチドッグ (約 5 秒) が止める。
 */
#ifndef PRISM_COMPAT_RUN_H
#define PRISM_COMPAT_RUN_H

#include <stddef.h>
#include <stdint.h>

#include "../shell/compat.h"

/* ゲストが異常終了させられたときの終了コード (通常の
 * exit コードと区別できる大きな負数)。 */
#define COMPAT_KILL_FAULT (-1001)
#define COMPAT_KILL_WATCHDOG (-1002)

/* SEH 配送可能なフォルトで区間が終わったときの印
 * (段階 C5)。IDT が全レジスタを compat_seh_ctx へ
 * 捕捉してから compat_guest_bail する。ランナーは
 * pe_seh_fault_begin へ渡して配送を始める。 */
#define COMPAT_SEH_FAULT (-2002)

/* 捕捉されたフォルト文脈 (段階 C5)。regs は
 * compat_gate.S の保存並び (汎用 15 + RIP/CS/
 * RFLAGS/RSP/SS)。 */
typedef struct {
    uint64_t regs[20];
    uint32_t vector;
    uint32_t error_code;
    uint64_t cr2;
} compat_seh_ctx;

/* 直近の SEH フォルトの捕捉先と、配送を武装するか
 * (PE ゲストの実行中だけ 1)。実体は compat_run.c。 */
extern compat_seh_ctx g_compat_seh_ctx;
extern volatile int compat_seh_armed;

/* HHDM のずれを覚える (kmain が起動時に呼ぶ)。 */
void compat_set_hhdm(uint64_t hhdm_offset);

/* ゲスト実行中は 1。kernel/sandbox.c が実体を持つ。 */
extern volatile int compat_guest_active;

/* ゲストを見捨ててランナーへ戻る (アセンブリ、戻らない)。
 * 例外ハンドラとウォッチドッグが使う。code は
 * compat_call_entry の戻り値になる。 */
void compat_guest_bail(int code);

/* ゲストのフォルトがゲスト自身の登録範囲内で起きたか
 * (ディスパッチャがゲストのページを触って落ちた場合に
 * ゲストのせいにするための判定)。 */
int compat_guest_addr_in_range(uint64_t addr);

/* VFS の実行ファイルを動かす。0 = 動かした (終了コードを
 * *exit_code に入れる)、-1 = ファイルが無い、-2 = ELF では
 * ない・対応していない、-3 = メモリが足りない。 */
int compat_run_file(const char *name, const char *const *args, int nargs,
                    int *exit_code);

/* ---- GUI セッション (kernel/guisess.c) 用の部品 ----
 * セッション層が互換ランナーと同じローダとコピー経路を
 * 使うための公開関数。ゲストスタックの配置は互換ゲストと
 * 同じ。 */
#define COMPAT_GUEST_STACK_VA 0x00007F0000000000ULL

/* 静的 ELF (動的リンクなし) をサンドボックスへ載せる。
 * 0 = 成功 (*out_pml4 / *out_stack_phys / img を埋める)。 */
int compat_sandbox_load_static(const uint8_t *data, size_t len,
                               uint64_t *out_pml4,
                               uint64_t *out_stack_phys,
                               compat_image *img);
/* sandbox_destroy の別名 (スタックページもテーブル経由で
 * 解放される)。 */
void compat_sandbox_unload(uint64_t pml4);
/* ゲストメモリとのコピー (ページ単位で HHDM 経由)。 */
int compat_guest_copy_in(uint64_t pml4, uint64_t dst_va,
                         const uint8_t *src, size_t len);
int compat_guest_copy_out(uint64_t pml4, uint64_t src_va, uint8_t *dst,
                          size_t len);

/* 次のゲスト実行で fd 0 から読ませる内容を設定する
 * (シェルのパイプ用)。NULL/0 で解除。 */
void compat_set_stdin(const char *data, size_t len);

/* ELF の情報をテキストで出す。0 = 成功、-1 = ファイルが無い、
 * -2 = ELF ではない・対応していない。 */
int compat_info_file(const char *name, char *out, size_t out_cap);

/* 名前が互換アプリ (".elf" で終わる) かどうか。 */
int compat_is_app(const char *name);

#endif /* PRISM_COMPAT_RUN_H */
