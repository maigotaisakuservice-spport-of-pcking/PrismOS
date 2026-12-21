/* PrismOS — Prism-V stage 1: VM モニタコア (純粋ロジック)
 *
 * 110 本プログラムの第 10 弾。段階式の VM ソフトで、
 * stage 1 は「VM モニタコア + 単純なゲスト起動」、
 * stage 2 は管理アプリの拡充。他 OS の ISO をそのまま
 * 動かすのはその先の話で、ここには含めない。
 *
 * 方式の判断 (2026-12-13 実測):
 *   検証環境は QEMU のソフトウェアエミュレーション
 *   (TCG)。CPUID の実測は vmx=0 / svm=1 で、AMD-V
 *   のビット自体は見えるが、TCG 上でのネスト実行は
 *   検証できていない。実測結果は管理アプリと
 *   シェルの "prismv info" に出す。検証できない
 *   ハイパーバイザコードを書いて完成とはしない
 *   ため、stage 1 はソフトウェアエミュレーション
 *   方式で実装する。実機でハードウェア仮想化が
 *   使える場合の将来拡張として、実行バックエンド
 *   の境界は prismv_backend に切り分けてある
 *   (未検証コードは本番経路に入れない)。
 *
 * ゲスト CPU は x86 の実用サブセット:
 *   - 16 ビット実モードが主。0x66/0x67 プレフィックス
 *     で 32 ビット演算・アドレス指定も扱う。
 *   - 基本的なプロテクトモード (CR0.PE、GDT からの
 *     セグメント記述子読み込み、遠ジャンプ)。
 *     ページング (CR0.PG) は未対応で、立てようと
 *     するとフォルト状態になる (黙って無視しない)。
 *   - 未対応命令はフォルト状態にして止める。
 *     推測で実行しない。
 *
 * 仮想デバイス (単純なゲストが起動できる最小構成):
 *   - VGA テキスト画面 80x25 (0xB8000 への直接書き込み
 *     と BIOS int 10h テレタイプの両方)。
 *   - キーボード (int 16h とポート 0x60/0x64)。
 *   - ディスク (int 13h CHS / 拡張読み書き。イメージは
 *     ホスト側バッファで、範囲外はエラー)。
 *   - タイマ (int 1Ah のティック、IRQ0)、PIC
 *     (0x20/0x21/0xA0/0xA1 のマスクと EOI)、PIT
 *     (0x40-0x43、分周比の保持)、シリアル COM1
 *     (0x3F8、出力はホストが回収するリング)、
 *     CMOS (0x70/0x71、時刻はホストが設定)。
 *   - ATA / ネットワーク / グラフィックスモードは
 *     未対応。
 *
 * 隔離: ゲストメモリはホストが渡したバッファだけ。
 * すべての読み書きは範囲検査し、範囲外は数えて
 * 捨てる (ホストメモリは壊せない)。ディスクも
 * 渡されたイメージの範囲内だけ。
 *
 * ハードウェアに触らない純粋ロジックなので、
 * ホスト単体テスト (tests/test_prismv.c) と
 * カーネル (desktop.c の管理アプリ委譲) で同じ
 * ソースを使う。浮動小数点は使わない。
 */
#ifndef PRISM_PRISMV_H
#define PRISM_PRISMV_H

#include <stddef.h>
#include <stdint.h>

/* 実行バックエンド。stage 1 はエミュレーションのみ。
 * ハードウェア仮想化が実機で検証できたら、ここに
 * 追加して切り替える。 */
enum prismv_backend {
    PRISMV_BACKEND_EMU = 0
};

/* VM の状態。 */
enum prismv_state {
    PRISMV_STOPPED = 0, /* 未起動 / 停止済み */
    PRISMV_RUNNING = 1, /* 実行可能 */
    PRISMV_HALTED = 2,  /* HLT で停止 (リセットで再開) */
    PRISMV_FAULT = 3    /* 未対応命令・起動失敗などで停止 */
};

/* フォルト理由。 */
enum prismv_fault {
    PRISMV_FAULT_NONE = 0,
    PRISMV_FAULT_NO_BOOT = 1,  /* ブートセクタが無い/署名なし */
    PRISMV_FAULT_OPCODE = 2,   /* 未対応命令 */
    PRISMV_FAULT_PAGING = 3,   /* ページング有効化を試みた */
    PRISMV_FAULT_DIV0 = 4,     /* 0 除算 (ベクタ未設定時) */
    PRISMV_FAULT_BAD_SEG = 5   /* 不正なセグメント記述子 */
};

#define PRISMV_SCREEN_COLS 80
#define PRISMV_SCREEN_ROWS 25
#define PRISMV_KEY_QUEUE 32
#define PRISMV_SERIAL_CAP 4096

/* レジスタ番号 (x86 の符号化順)。 */
enum {
    PRISMV_EAX = 0, PRISMV_ECX, PRISMV_EDX, PRISMV_EBX,
    PRISMV_ESP, PRISMV_EBP, PRISMV_ESI, PRISMV_EDI
};
/* セグメント番号。 */
enum {
    PRISMV_ES = 0, PRISMV_CS, PRISMV_SS, PRISMV_DS,
    PRISMV_FS, PRISMV_GS
};

typedef struct {
    /* ホスト所有バッファ。mem はゲスト物理メモリ、
     * disk はディスクイメージ (書き込みはここへ)。 */
    uint8_t *mem;
    uint32_t mem_size;
    uint8_t *disk;
    uint32_t disk_size;

    uint32_t regs[8];
    uint32_t eip;
    uint32_t eflags;
    uint16_t seg[6];
    uint32_t seg_base[6];
    uint32_t seg_limit[6];
    int seg32[6]; /* D/B ビット (既定の演算幅) */
    uint32_t cr0;
    uint32_t gdtr_base;
    uint32_t gdtr_limit;
    uint32_t idtr_base;
    uint32_t idtr_limit;

    int state;      /* enum prismv_state */
    int fault;      /* enum prismv_fault */
    uint32_t fault_ip;    /* フォルト時の CS:EIP 線形アドレス */
    uint32_t fault_opcode;
    int blocked;    /* キー入力待ち / HLT 割り込み待ち */

    uint64_t insns;       /* 実行した命令数 */
    uint32_t ticks;       /* タイマティック (約 18.2Hz) */
    uint32_t insn_since_tick;
    uint32_t mem_faults;  /* 範囲外アクセスの回数 */

    /* VGA テキスト画面 (文字 + 属性)。 */
    uint8_t screen[PRISMV_SCREEN_COLS * PRISMV_SCREEN_ROWS * 2];
    int cursor_x;
    int cursor_y;
    int screen_dirty;

    /* キーボードキュー (ASCII + スキャンコード)。 */
    struct {
        uint8_t ascii;
        uint8_t scan;
    } keys[PRISMV_KEY_QUEUE];
    int key_head;
    int key_tail;

    /* シリアル出力リング (ホストが回収)。 */
    char serial[PRISMV_SERIAL_CAP];
    int serial_head;
    int serial_tail;
    /* シリアル入力キュー。 */
    uint8_t serial_in[64];
    int serial_in_head;
    int serial_in_tail;

    uint8_t pic_mask[2];   /* 主 / 従 PIC のマスク */
    uint16_t irq_pending;  /* 保留中の IRQ (ビット = IRQ 番号) */
    uint16_t pit_divisor;
    uint8_t pit_latch_lo;
    int pit_phase;
    uint8_t crt_index;
    uint8_t cmos_index;
    /* CMOS / int 1Ah 用の時刻 (ホストが設定する)。
     * 既定は 2026-01-01 00:00:00。 */
    int rtc_year, rtc_month, rtc_day;
    int rtc_hour, rtc_minute, rtc_second;

    int boot_drive; /* DL に渡す値 (0x80 = 固定ディスク) */
} prismv_vm;

/* バッファを結び付けて初期化する (まだ起動しない)。 */
void prismv_init(prismv_vm *vm, uint8_t *mem, uint32_t mem_size,
                 uint8_t *disk, uint32_t disk_size);

/* リセットしてブートセクタを 0x7C00 へ載せる。
 * 成功したら PRISMV_RUNNING、署名が無ければ
 * PRISMV_FAULT (PRISMV_FAULT_NO_BOOT) を返す。 */
int prismv_reset(prismv_vm *vm);

/* 最大 max_insns 命令だけ実行する。キー待ち・HLT・
 * フォルトで早めに戻ることがある。戻り値は状態。 */
int prismv_run(prismv_vm *vm, uint32_t max_insns);

/* キーを 1 つ渡す (ASCII とスキャンコード)。 */
void prismv_key(prismv_vm *vm, uint8_t ascii, uint8_t scan);

/* シリアル入力を 1 バイト渡す。 */
void prismv_serial_in(prismv_vm *vm, uint8_t byte);

/* シリアル出力を回収する。読めたバイト数を返す。 */
int prismv_serial_read(prismv_vm *vm, char *buf, int cap);

/* 画面の 1 行を文字列にする (末尾の空白は落とす)。
 * buf には NUL 終端で入る。文字数を返す。 */
int prismv_screen_line(const prismv_vm *vm, int row,
                       char *buf, int cap);

/* 付属デモゲストのディスクイメージを作る。
 * buf をゼロ埋めし、ブートセクタと第 2 セクタの
 * メッセージを置く。必要な容量は 1024 バイト以上。
 * 書いたイメージ容量 (1024) を返す。足りなければ -1。 */
int prismv_demo_image(uint8_t *buf, uint32_t cap);

#endif /* PRISM_PRISMV_H */
