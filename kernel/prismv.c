/* PrismOS — Prism-V stage 1: VM モニタコア (純粋ロジック)
 *
 * ソフトウェアエミュレーション方式の x86 インタプリタ。
 * 方式の判断と対応範囲は prismv.h の冒頭に書いた。
 * ここは命令デコードと仮想デバイスの実装。
 *
 * 設計メモ:
 *   - 1 命令ずつ解釈する素直なインタプリタ。速度より
 *     正しさと隔離を優先する (実測値は報告に書く)。
 *   - ゲストメモリへの読み書きはすべて mem_read /
 *     mem_write を通し、範囲検査する。0xB8000 の
 *     テキスト画面だけは画面バッファへ振り分ける。
 *   - BIOS サービスは割り込みベクタが初期スタブ
 *     (F000:E000) を指している間だけ横取りする。
 *     ゲストが自分のハンドラを登録したらそちらへ
 *     飛ぶ (本物の割り込み経路)。
 */
#include "prismv.h"

/* EFLAGS のビット。 */
#define FL_CF 0x0001u
#define FL_PF 0x0004u
#define FL_AF 0x0010u
#define FL_ZF 0x0040u
#define FL_SF 0x0080u
#define FL_TF 0x0100u
#define FL_IF 0x0200u
#define FL_DF 0x0400u
#define FL_OF 0x0800u

/* BIOS スタブの置き場所 (ベクタ初期値)。 */
#define BIOS_STUB_SEG 0xF000u
#define BIOS_STUB_OFF 0xE000u

#define VGA_TEXT_BASE 0xB8000u
#define VGA_TEXT_SIZE (PRISMV_SCREEN_COLS * PRISMV_SCREEN_ROWS * 2)

/* タイマティック 1 回あたりの命令数 (約 18.2Hz の
 * つもり。実時間ではなく命令数で数える決定的な近似)。 */
#define INSNS_PER_TICK 100000u

static void vm_memset(void *dst, int v, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) {
        d[i] = (uint8_t)v;
    }
}

static void vm_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
}

/* ---- ゲストメモリ (範囲検査つき) ---- */

static uint8_t mem_read8(prismv_vm *vm, uint32_t addr) {
    if (addr >= VGA_TEXT_BASE &&
        addr < VGA_TEXT_BASE + VGA_TEXT_SIZE) {
        return vm->screen[addr - VGA_TEXT_BASE];
    }
    if (addr < vm->mem_size) {
        return vm->mem[addr];
    }
    vm->mem_faults++;
    return 0;
}

static void mem_write8(prismv_vm *vm, uint32_t addr, uint8_t v) {
    if (addr >= VGA_TEXT_BASE &&
        addr < VGA_TEXT_BASE + VGA_TEXT_SIZE) {
        vm->screen[addr - VGA_TEXT_BASE] = v;
        vm->screen_dirty = 1;
        return;
    }
    if (addr < vm->mem_size) {
        vm->mem[addr] = v;
        return;
    }
    vm->mem_faults++;
}

static uint32_t mem_read(prismv_vm *vm, uint32_t addr, int size) {
    uint32_t v = 0;
    for (int i = size - 1; i >= 0; i--) {
        v = (v << 8) | mem_read8(vm, addr + (uint32_t)i);
    }
    return v;
}

static void mem_write(prismv_vm *vm, uint32_t addr, uint32_t v,
                      int size) {
    for (int i = 0; i < size; i++) {
        mem_write8(vm, addr + (uint32_t)i,
                   (uint8_t)(v >> (8 * i)));
    }
}

/* ---- レジスタ ---- */

/* 8 ビットレジスタ: 0-3 は下位 (AL CL DL BL)、
 * 4-7 は上位 (AH CH DH BH)。REX は無いので従来通り。 */
static uint32_t reg_read(prismv_vm *vm, int reg, int size) {
    if (size == 1) {
        if (reg < 4) {
            return vm->regs[reg] & 0xFFu;
        }
        return (vm->regs[reg - 4] >> 8) & 0xFFu;
    }
    if (size == 2) {
        return vm->regs[reg] & 0xFFFFu;
    }
    return vm->regs[reg];
}

static void reg_write(prismv_vm *vm, int reg, int size,
                      uint32_t v) {
    if (size == 1) {
        if (reg < 4) {
            vm->regs[reg] =
                (vm->regs[reg] & ~0xFFu) | (v & 0xFFu);
        } else {
            vm->regs[reg - 4] =
                (vm->regs[reg - 4] & ~0xFF00u) |
                ((v & 0xFFu) << 8);
        }
        return;
    }
    if (size == 2) {
        vm->regs[reg] =
            (vm->regs[reg] & ~0xFFFFu) | (v & 0xFFFFu);
        return;
    }
    vm->regs[reg] = v;
}

static int flag_get(const prismv_vm *vm, uint32_t bit) {
    return (vm->eflags & bit) != 0;
}

static void flag_set(prismv_vm *vm, uint32_t bit, int on) {
    if (on) {
        vm->eflags |= bit;
    } else {
        vm->eflags &= ~bit;
    }
}

/* 結果値から SF/ZF/PF を立てる。 */
static void flags_szp(prismv_vm *vm, uint32_t result, int size) {
    uint32_t mask = size == 1 ? 0xFFu
                    : size == 2 ? 0xFFFFu
                                : 0xFFFFFFFFu;
    uint32_t sign = size == 1 ? 0x80u
                    : size == 2 ? 0x8000u
                                : 0x80000000u;
    result &= mask;
    flag_set(vm, FL_SF, (result & sign) != 0);
    flag_set(vm, FL_ZF, result == 0);
    uint32_t p = result & 0xFFu;
    p ^= p >> 4;
    p ^= p >> 2;
    p ^= p >> 1;
    flag_set(vm, FL_PF, (p & 1u) == 0);
}

/* ---- スタック ---- */

static int stack_addr_size(const prismv_vm *vm) {
    return vm->seg32[PRISMV_SS] ? 4 : 2;
}

static void push_val(prismv_vm *vm, uint32_t v, int size) {
    int asz = stack_addr_size(vm);
    uint32_t sp = vm->regs[PRISMV_ESP];
    if (asz == 2) {
        sp = (sp - (uint32_t)size) & 0xFFFFu;
        vm->regs[PRISMV_ESP] =
            (vm->regs[PRISMV_ESP] & ~0xFFFFu) | sp;
    } else {
        sp -= (uint32_t)size;
        vm->regs[PRISMV_ESP] = sp;
    }
    mem_write(vm, vm->seg_base[PRISMV_SS] + sp, v, size);
}

static uint32_t pop_val(prismv_vm *vm, int size) {
    int asz = stack_addr_size(vm);
    uint32_t sp = vm->regs[PRISMV_ESP];
    uint32_t addr = vm->seg_base[PRISMV_SS] +
                    (asz == 2 ? (sp & 0xFFFFu) : sp);
    uint32_t v = mem_read(vm, addr, size);
    if (asz == 2) {
        sp = (sp + (uint32_t)size) & 0xFFFFu;
        vm->regs[PRISMV_ESP] =
            (vm->regs[PRISMV_ESP] & ~0xFFFFu) | sp;
    } else {
        vm->regs[PRISMV_ESP] = sp + (uint32_t)size;
    }
    return v;
}

/* ---- 画面 ---- */

static void screen_clear(prismv_vm *vm) {
    for (int i = 0; i < PRISMV_SCREEN_COLS * PRISMV_SCREEN_ROWS;
         i++) {
        vm->screen[i * 2] = ' ';
        vm->screen[i * 2 + 1] = 0x07;
    }
    vm->cursor_x = 0;
    vm->cursor_y = 0;
    vm->screen_dirty = 1;
}

static void screen_scroll_up(prismv_vm *vm) {
    int row_bytes = PRISMV_SCREEN_COLS * 2;
    for (int r = 0; r < PRISMV_SCREEN_ROWS - 1; r++) {
        vm_memcpy(&vm->screen[r * row_bytes],
                  &vm->screen[(r + 1) * row_bytes],
                  (size_t)row_bytes);
    }
    uint8_t *last =
        &vm->screen[(PRISMV_SCREEN_ROWS - 1) * row_bytes];
    for (int i = 0; i < PRISMV_SCREEN_COLS; i++) {
        last[i * 2] = ' ';
        last[i * 2 + 1] = 0x07;
    }
    vm->screen_dirty = 1;
}

/* BIOS テレタイプ 1 文字。 */
static void screen_putc(prismv_vm *vm, uint8_t c) {
    if (c == '\r') {
        vm->cursor_x = 0;
        return;
    }
    if (c == '\n') {
        vm->cursor_y++;
    } else if (c == '\b') {
        if (vm->cursor_x > 0) {
            vm->cursor_x--;
        }
        return;
    } else if (c == 0x07) {
        return; /* ベルは鳴らさない */
    } else {
        int idx = (vm->cursor_y * PRISMV_SCREEN_COLS +
                   vm->cursor_x) * 2;
        if (idx >= 0 && idx + 1 < (int)sizeof(vm->screen)) {
            vm->screen[idx] = c;
            vm->screen[idx + 1] = 0x07;
        }
        vm->cursor_x++;
        if (vm->cursor_x >= PRISMV_SCREEN_COLS) {
            vm->cursor_x = 0;
            vm->cursor_y++;
        }
    }
    if (vm->cursor_y >= PRISMV_SCREEN_ROWS) {
        screen_scroll_up(vm);
        vm->cursor_y = PRISMV_SCREEN_ROWS - 1;
    }
    vm->screen_dirty = 1;
}

int prismv_screen_line(const prismv_vm *vm, int row,
                       char *buf, int cap) {
    if (vm == NULL || buf == NULL || cap <= 0 ||
        row < 0 || row >= PRISMV_SCREEN_ROWS) {
        return 0;
    }
    int last = -1;
    for (int c = 0; c < PRISMV_SCREEN_COLS; c++) {
        uint8_t ch =
            vm->screen[(row * PRISMV_SCREEN_COLS + c) * 2];
        if (ch != ' ' && ch != 0) {
            last = c;
        }
    }
    int n = 0;
    for (int c = 0; c <= last && n + 1 < cap; c++) {
        uint8_t ch =
            vm->screen[(row * PRISMV_SCREEN_COLS + c) * 2];
        buf[n++] = (char)(ch == 0 ? ' ' : ch);
    }
    buf[n] = '\0';
    return n;
}

/* ---- キーボード / シリアル ---- */

void prismv_key(prismv_vm *vm, uint8_t ascii, uint8_t scan) {
    if (vm == NULL) {
        return;
    }
    int next = (vm->key_tail + 1) % PRISMV_KEY_QUEUE;
    if (next == vm->key_head) {
        return; /* 満杯なら捨てる */
    }
    vm->keys[vm->key_tail].ascii = ascii;
    vm->keys[vm->key_tail].scan = scan;
    vm->key_tail = next;
    vm->blocked = 0;
    vm->irq_pending |= (uint16_t)(1u << 1); /* IRQ1 */
}

static int key_available(const prismv_vm *vm) {
    return vm->key_head != vm->key_tail;
}

static int key_pop(prismv_vm *vm, uint8_t *ascii, uint8_t *scan) {
    if (!key_available(vm)) {
        return 0;
    }
    *ascii = vm->keys[vm->key_head].ascii;
    *scan = vm->keys[vm->key_head].scan;
    vm->key_head = (vm->key_head + 1) % PRISMV_KEY_QUEUE;
    return 1;
}

static void serial_out(prismv_vm *vm, uint8_t byte) {
    int next = (vm->serial_tail + 1) % PRISMV_SERIAL_CAP;
    if (next == vm->serial_head) {
        return;
    }
    vm->serial[vm->serial_tail] = (char)byte;
    vm->serial_tail = next;
}

int prismv_serial_read(prismv_vm *vm, char *buf, int cap) {
    if (vm == NULL || buf == NULL || cap <= 0) {
        return 0;
    }
    int n = 0;
    while (vm->serial_head != vm->serial_tail && n < cap) {
        buf[n++] = vm->serial[vm->serial_head];
        vm->serial_head =
            (vm->serial_head + 1) % PRISMV_SERIAL_CAP;
    }
    return n;
}

void prismv_serial_in(prismv_vm *vm, uint8_t byte) {
    if (vm == NULL) {
        return;
    }
    int next = (vm->serial_in_tail + 1) % 64;
    if (next == vm->serial_in_head) {
        return;
    }
    vm->serial_in[vm->serial_in_tail] = byte;
    vm->serial_in_tail = next;
    vm->blocked = 0;
}

/* ---- BIOS サービス (ベクタがスタブの間だけ) ---- */

/* ディスク形状: CHS 変換用の固定値。 */
#define DISK_HEADS 16
#define DISK_SPT 63

static uint8_t to_bcd(int v) {
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

/* int 13h: 成功したら CF=0、失敗したら CF=1 + AH=状態。 */
static void bios_disk(prismv_vm *vm) {
    uint32_t eax = vm->regs[PRISMV_EAX];
    int ah = (int)((eax >> 8) & 0xFFu);
    if (ah == 0x00) { /* リセット */
        flag_set(vm, FL_CF, 0);
        reg_write(vm, PRISMV_EAX, 1, 0); /* AL */
        vm->regs[PRISMV_EAX] &= ~0xFF00u;
        return;
    }
    if (ah == 0x08) { /* パラメータ取得 */
        uint32_t sectors = vm->disk_size / 512u;
        uint32_t cyl = sectors / (DISK_HEADS * DISK_SPT);
        if (cyl > 1024) {
            cyl = 1024;
        }
        if (cyl == 0) {
            cyl = 1;
        }
        /* CH = シリンダ下位, CL = セクタ + シリンダ上位 */
        uint32_t c = cyl - 1;
        vm->regs[PRISMV_ECX] =
            (vm->regs[PRISMV_ECX] & ~0xFFFFu) |
            ((c & 0xFFu) << 8) | ((c >> 2) & 0xC0u) | DISK_SPT;
        vm->regs[PRISMV_EDX] =
            (vm->regs[PRISMV_EDX] & ~0xFF00u) |
            ((uint32_t)(DISK_HEADS - 1) << 8);
        vm->regs[PRISMV_EAX] &= ~0xFF00u;
        flag_set(vm, FL_CF, 0);
        return;
    }
    uint32_t lba;
    uint32_t count;
    uint32_t buf_addr;
    int write = 0;
    if (ah == 0x02 || ah == 0x03) {
        count = eax & 0xFFu;
        uint32_t ecx = vm->regs[PRISMV_ECX];
        uint32_t edx = vm->regs[PRISMV_EDX];
        uint32_t cyl = ((ecx >> 8) & 0xFFu) |
                       ((ecx & 0xC0u) << 2);
        uint32_t sector = ecx & 0x3Fu;
        uint32_t head = (edx >> 8) & 0xFFu;
        if (sector == 0 || count == 0) {
            flag_set(vm, FL_CF, 1);
            vm->regs[PRISMV_EAX] =
                (vm->regs[PRISMV_EAX] & ~0xFF00u) | (1u << 8);
            return;
        }
        lba = (cyl * DISK_HEADS + head) * DISK_SPT +
              (sector - 1);
        buf_addr = vm->seg_base[PRISMV_ES] +
                   (vm->regs[PRISMV_EBX] & 0xFFFFu);
        write = (ah == 0x03);
    } else if (ah == 0x42 || ah == 0x43) {
        /* 拡張読み書き: DS:SI のパケット。 */
        uint32_t pkt = vm->seg_base[PRISMV_DS] +
                       (vm->regs[PRISMV_ESI] & 0xFFFFu);
        count = mem_read(vm, pkt + 2, 2);
        uint32_t off = mem_read(vm, pkt + 4, 2);
        uint32_t seg = mem_read(vm, pkt + 6, 2);
        lba = mem_read(vm, pkt + 8, 4);
        buf_addr = seg * 16u + off;
        write = (ah == 0x43);
        if (count == 0) {
            flag_set(vm, FL_CF, 1);
            vm->regs[PRISMV_EAX] =
                (vm->regs[PRISMV_EAX] & ~0xFF00u) | (1u << 8);
            return;
        }
    } else {
        flag_set(vm, FL_CF, 1);
        vm->regs[PRISMV_EAX] =
            (vm->regs[PRISMV_EAX] & ~0xFF00u) | (1u << 8);
        return;
    }
    uint32_t bytes = count * 512u;
    if ((uint64_t)lba * 512u + bytes > vm->disk_size) {
        flag_set(vm, FL_CF, 1);
        vm->regs[PRISMV_EAX] =
            (vm->regs[PRISMV_EAX] & ~0xFF00u) | (4u << 8);
        return;
    }
    for (uint32_t i = 0; i < bytes; i++) {
        if (write) {
            vm->disk[lba * 512u + i] =
                mem_read8(vm, buf_addr + i);
        } else {
            mem_write8(vm, buf_addr + i,
                       vm->disk[lba * 512u + i]);
        }
    }
    flag_set(vm, FL_CF, 0);
    vm->regs[PRISMV_EAX] =
        (vm->regs[PRISMV_EAX] & ~0xFFFFu) | (count & 0xFFu);
}

/* BIOS 割り込みを横取りして処理する。戻り値:
 * 0 = 処理した、1 = キー待ちで止める (EIP は INT のまま)。 */
static int bios_int(prismv_vm *vm, int n) {
    uint32_t eax = vm->regs[PRISMV_EAX];
    int ah = (int)((eax >> 8) & 0xFFu);
    int al = (int)(eax & 0xFFu);
    switch (n) {
    case 0x10: /* 画面 */
        if (ah == 0x0E) {
            screen_putc(vm, (uint8_t)al);
        } else if (ah == 0x00) {
            screen_clear(vm);
        } else if (ah == 0x02) {
            int row = (int)((vm->regs[PRISMV_EDX] >> 8) & 0xFFu);
            int col = (int)(vm->regs[PRISMV_EDX] & 0xFFu);
            if (row < PRISMV_SCREEN_ROWS) {
                vm->cursor_y = row;
            }
            if (col < PRISMV_SCREEN_COLS) {
                vm->cursor_x = col;
            }
        } else if (ah == 0x03) {
            vm->regs[PRISMV_EDX] =
                (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                ((uint32_t)vm->cursor_y << 8) |
                (uint32_t)vm->cursor_x;
            vm->regs[PRISMV_ECX] =
                (vm->regs[PRISMV_ECX] & ~0xFFFFu) | 0x0607u;
        } else if (ah == 0x0F) {
            vm->regs[PRISMV_EAX] =
                (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                (80u << 8) | 3u;
            vm->regs[PRISMV_EBX] &= ~0xFF00u;
        } else if (ah == 0x09 || ah == 0x0A) {
            int count = (int)(vm->regs[PRISMV_ECX] & 0xFFFFu);
            int attr = ah == 0x09
                           ? (int)(vm->regs[PRISMV_EBX] & 0xFFu)
                           : 0x07;
            int x = vm->cursor_x;
            int y = vm->cursor_y;
            for (int i = 0; i < count; i++) {
                int idx = (y * PRISMV_SCREEN_COLS + x) * 2;
                if (idx + 1 < (int)sizeof(vm->screen)) {
                    vm->screen[idx] = (uint8_t)al;
                    vm->screen[idx + 1] = (uint8_t)attr;
                }
                x++;
                if (x >= PRISMV_SCREEN_COLS) {
                    x = 0;
                    y++;
                    if (y >= PRISMV_SCREEN_ROWS) {
                        break;
                    }
                }
            }
            vm->screen_dirty = 1;
        } else if (ah == 0x13) {
            int count = (int)(vm->regs[PRISMV_ECX] & 0xFFFFu);
            uint32_t addr = vm->seg_base[PRISMV_ES] +
                            (vm->regs[PRISMV_EBP] & 0xFFFFu);
            for (int i = 0; i < count; i++) {
                screen_putc(vm, mem_read8(vm, addr + (uint32_t)i));
            }
        } else if (ah == 0x06 || ah == 0x07) {
            if (al == 0) {
                screen_clear(vm);
            }
        }
        return 0;
    case 0x13: /* ディスク */
        bios_disk(vm);
        return 0;
    case 0x16: /* キーボード */
        if (ah == 0x00 || ah == 0x10) {
            uint8_t ascii, scan;
            if (!key_pop(vm, &ascii, &scan)) {
                vm->blocked = 1;
                return 1; /* EIP を INT のままにして待つ */
            }
            vm->regs[PRISMV_EAX] =
                (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                ((uint32_t)scan << 8) | ascii;
        } else if (ah == 0x01 || ah == 0x11) {
            if (key_available(vm)) {
                flag_set(vm, FL_ZF, 0);
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                    ((uint32_t)vm->keys[vm->key_head].scan << 8) |
                    vm->keys[vm->key_head].ascii;
            } else {
                flag_set(vm, FL_ZF, 1);
            }
        } else if (ah == 0x02 || ah == 0x12) {
            reg_write(vm, PRISMV_EAX, 1, 0);
        }
        return 0;
    case 0x1A: /* 時刻 */
        if (ah == 0x00) {
            vm->regs[PRISMV_ECX] =
                (vm->regs[PRISMV_ECX] & ~0xFFFFu) |
                ((vm->ticks >> 16) & 0xFFFFu);
            vm->regs[PRISMV_EDX] =
                (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                (vm->ticks & 0xFFFFu);
            reg_write(vm, PRISMV_EAX, 1, 0);
        } else if (ah == 0x02) {
            vm->regs[PRISMV_ECX] =
                (vm->regs[PRISMV_ECX] & ~0xFFFFu) |
                ((uint32_t)to_bcd(vm->rtc_hour) << 8) |
                to_bcd(vm->rtc_minute);
            vm->regs[PRISMV_EDX] =
                (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                ((uint32_t)to_bcd(vm->rtc_second) << 8);
            flag_set(vm, FL_CF, 0);
        } else if (ah == 0x04) {
            vm->regs[PRISMV_ECX] =
                (vm->regs[PRISMV_ECX] & ~0xFFFFu) |
                ((uint32_t)to_bcd(vm->rtc_year / 100) << 8) |
                to_bcd(vm->rtc_year % 100);
            vm->regs[PRISMV_EDX] =
                (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                ((uint32_t)to_bcd(vm->rtc_month) << 8) |
                to_bcd(vm->rtc_day);
            flag_set(vm, FL_CF, 0);
        }
        return 0;
    case 0x11: /* 機器構成 */
        vm->regs[PRISMV_EAX] =
            (vm->regs[PRISMV_EAX] & ~0xFFFFu) | 0x0021u;
        return 0;
    case 0x12: /* 基本メモリ KB */
        vm->regs[PRISMV_EAX] =
            (vm->regs[PRISMV_EAX] & ~0xFFFFu) | 640u;
        return 0;
    case 0x15:
        if (ah == 0x88) {
            uint32_t ext = vm->mem_size > 1024u * 1024u
                               ? (vm->mem_size - 1024u * 1024u) /
                                     1024u
                               : 0;
            if (ext > 0xFFFFu) {
                ext = 0xFFFFu;
            }
            vm->regs[PRISMV_EAX] =
                (vm->regs[PRISMV_EAX] & ~0xFFFFu) | ext;
            flag_set(vm, FL_CF, 0);
        } else {
            flag_set(vm, FL_CF, 1);
        }
        return 0;
    case 0x18: /* ブート失敗 */
        vm->state = PRISMV_FAULT;
        vm->fault = PRISMV_FAULT_NO_BOOT;
        return 0;
    case 0x19: /* 再起動 */
        (void)prismv_reset(vm);
        return 0;
    default:
        /* その他 (1C タイマフック等) は何もしない。 */
        return 0;
    }
}

/* ---- ポート入出力 ---- */

static uint32_t port_in(prismv_vm *vm, uint16_t port, int size) {
    uint32_t v = 0;
    for (int i = 0; i < size; i++) {
        uint16_t p = (uint16_t)(port + i);
        uint8_t b = 0xFF;
        if (p == 0x21) {
            b = vm->pic_mask[0];
        } else if (p == 0xA1) {
            b = vm->pic_mask[1];
        } else if (p == 0x40) {
            b = (uint8_t)(vm->ticks & 0xFFu);
        } else if (p == 0x60) {
            uint8_t ascii, scan;
            b = key_pop(vm, &ascii, &scan) ? scan : 0;
        } else if (p == 0x64) {
            b = key_available(vm) ? 0x01 : 0x00;
        } else if (p == 0x3F8) {
            if (vm->serial_in_head != vm->serial_in_tail) {
                b = vm->serial_in[vm->serial_in_head];
                vm->serial_in_head =
                    (vm->serial_in_head + 1) % 64;
            } else {
                b = 0;
            }
        } else if (p == 0x3FD) {
            b = 0x60; /* 送信可能 */
            if (vm->serial_in_head != vm->serial_in_tail) {
                b |= 0x01;
            }
        } else if (p == 0x3D5) {
            if (vm->crt_index == 0x0E) {
                b = (uint8_t)(((vm->cursor_y *
                                    PRISMV_SCREEN_COLS +
                                vm->cursor_x) >>
                               8) &
                              0xFF);
            } else if (vm->crt_index == 0x0F) {
                b = (uint8_t)((vm->cursor_y *
                                   PRISMV_SCREEN_COLS +
                               vm->cursor_x) &
                              0xFF);
            } else {
                b = 0;
            }
        } else if (p == 0x71) {
            switch (vm->cmos_index & 0x7Fu) {
            case 0x00: b = to_bcd(vm->rtc_second); break;
            case 0x02: b = to_bcd(vm->rtc_minute); break;
            case 0x04: b = to_bcd(vm->rtc_hour); break;
            case 0x07: b = to_bcd(vm->rtc_day); break;
            case 0x08: b = to_bcd(vm->rtc_month); break;
            case 0x09: b = to_bcd(vm->rtc_year % 100); break;
            case 0x32: b = to_bcd(vm->rtc_year / 100); break;
            case 0x0A: b = 0x26; break;
            case 0x0B: b = 0x02; break;
            default: b = 0; break;
            }
        } else if (p == 0x92) {
            b = 0x02; /* A20 有効として返す */
        }
        v |= (uint32_t)b << (8 * i);
    }
    return v;
}

static void port_out(prismv_vm *vm, uint16_t port, uint32_t val,
                     int size) {
    for (int i = 0; i < size; i++) {
        uint16_t p = (uint16_t)(port + i);
        uint8_t b = (uint8_t)(val >> (8 * i));
        if (p == 0x21) {
            vm->pic_mask[0] = b;
        } else if (p == 0xA1) {
            vm->pic_mask[1] = b;
        } else if (p == 0x20 || p == 0xA0) {
            /* EOI: 保留は配送時に消しているので何もしない。 */
        } else if (p == 0x43) {
            vm->pit_phase = 0;
        } else if (p == 0x40) {
            if (vm->pit_phase == 0) {
                vm->pit_latch_lo = b;
                vm->pit_phase = 1;
            } else {
                vm->pit_divisor =
                    (uint16_t)(vm->pit_latch_lo | (b << 8));
                vm->pit_phase = 0;
            }
        } else if (p == 0x3F8) {
            serial_out(vm, b);
        } else if (p == 0x3D4) {
            vm->crt_index = b;
        } else if (p == 0x3D5) {
            int pos = vm->cursor_y * PRISMV_SCREEN_COLS +
                      vm->cursor_x;
            if (vm->crt_index == 0x0E) {
                pos = (pos & 0xFF) | (b << 8);
            } else if (vm->crt_index == 0x0F) {
                pos = (pos & 0xFF00) | b;
            }
            if (pos < PRISMV_SCREEN_COLS * PRISMV_SCREEN_ROWS) {
                vm->cursor_x = pos % PRISMV_SCREEN_COLS;
                vm->cursor_y = pos / PRISMV_SCREEN_COLS;
            }
        } else if (p == 0x70) {
            vm->cmos_index = b;
        }
        /* その他のポート書き込みは捨てる。 */
    }
}

/* ---- セグメント ---- */

/* セレクタを読み込む。実モードは base = sel * 16。
 * プロテクトモードは GDT の記述子を読む。失敗したら -1。 */
static int seg_load(prismv_vm *vm, int seg, uint16_t sel) {
    vm->seg[seg] = sel;
    if ((vm->cr0 & 1u) == 0) {
        vm->seg_base[seg] = (uint32_t)sel * 16u;
        vm->seg_limit[seg] = 0xFFFFu;
        vm->seg32[seg] = 0;
        return 0;
    }
    if ((sel & 0xFFF8u) == 0) {
        /* ヌルセレクタ (CS/SS 以外で許容)。 */
        vm->seg_base[seg] = 0;
        vm->seg_limit[seg] = 0;
        vm->seg32[seg] = 0;
        return seg == PRISMV_CS || seg == PRISMV_SS ? -1 : 0;
    }
    if (sel & 4u) {
        return -1; /* LDT は未対応 */
    }
    uint32_t off = sel & 0xFFF8u;
    if (off + 7 > vm->gdtr_limit) {
        return -1;
    }
    uint32_t d0 = mem_read(vm, vm->gdtr_base + off, 4);
    uint32_t d1 = mem_read(vm, vm->gdtr_base + off + 4, 4);
    if ((d1 & (1u << 15)) == 0) {
        return -1; /* 不在 */
    }
    uint32_t base = ((d0 >> 16) & 0xFFFFu) |
                    ((d1 & 0xFFu) << 16) |
                    (d1 & 0xFF000000u);
    uint32_t limit = (d0 & 0xFFFFu) | (d1 & 0xF0000u);
    if (d1 & (1u << 23)) {
        limit = (limit << 12) | 0xFFFu;
    }
    vm->seg_base[seg] = base;
    vm->seg_limit[seg] = limit;
    vm->seg32[seg] = (d1 & (1u << 22)) != 0;
    return 0;
}

/* ---- 割り込み配送 ---- */

/* ベクタへ飛ぶ (実モードの IVT 経由)。呼び出し側で
 * 戻り先を積んであること。 */
static void jump_vector(prismv_vm *vm, int n) {
    uint32_t off = mem_read(vm, (uint32_t)n * 4u, 2);
    uint32_t seg = mem_read(vm, (uint32_t)n * 4u + 2u, 2);
    vm->seg[PRISMV_CS] = (uint16_t)seg;
    vm->seg_base[PRISMV_CS] = seg * 16u;
    vm->seg32[PRISMV_CS] = 0;
    vm->eip = off;
}

static int vector_is_stub(prismv_vm *vm, int n) {
    uint32_t off = mem_read(vm, (uint32_t)n * 4u, 2);
    uint32_t seg = mem_read(vm, (uint32_t)n * 4u + 2u, 2);
    return seg == BIOS_STUB_SEG && off == BIOS_STUB_OFF;
}

/* INT 命令。キー待ちで止める場合は 1 を返す
 * (EIP は INT 命令の先頭に戻してある)。 */
static int do_int(prismv_vm *vm, int n, uint32_t insn_start) {
    if ((vm->cr0 & 1u) == 0 && vector_is_stub(vm, n)) {
        if (bios_int(vm, n) != 0) {
            vm->eip = insn_start;
            return 1;
        }
        return 0;
    }
    /* ゲストのハンドラへ。本物の割り込み経路。 */
    int osz = vm->seg32[PRISMV_CS] ? 4 : 2;
    push_val(vm, vm->eflags, osz);
    push_val(vm, vm->seg[PRISMV_CS], osz);
    push_val(vm, vm->eip, osz);
    flag_set(vm, FL_IF, 0);
    flag_set(vm, FL_TF, 0);
    if ((vm->cr0 & 1u) == 0) {
        jump_vector(vm, n);
    } else {
        /* プロテクトモードの IDT (ゲート記述子)。 */
        uint32_t off = (uint32_t)n * 8u;
        if (off + 7 > vm->idtr_limit) {
            vm->state = PRISMV_FAULT;
            vm->fault = PRISMV_FAULT_BAD_SEG;
            return 0;
        }
        uint32_t d0 = mem_read(vm, vm->idtr_base + off, 4);
        uint32_t d1 = mem_read(vm, vm->idtr_base + off + 4, 4);
        uint32_t target = (d0 & 0xFFFFu) | (d1 & 0xFFFF0000u);
        uint16_t sel = (uint16_t)((d0 >> 16) & 0xFFFFu);
        if (seg_load(vm, PRISMV_CS, sel) != 0) {
            vm->state = PRISMV_FAULT;
            vm->fault = PRISMV_FAULT_BAD_SEG;
            return 0;
        }
        vm->eip = target;
    }
    return 0;
}

/* 保留 IRQ を 1 つ配送する。配送したら 1。 */
static int deliver_irq(prismv_vm *vm) {
    if (!flag_get(vm, FL_IF)) {
        return 0;
    }
    uint16_t unmasked =
        (uint16_t)(vm->irq_pending &
                   ~((uint16_t)vm->pic_mask[0] |
                     ((uint16_t)vm->pic_mask[1] << 8)));
    if (unmasked == 0) {
        return 0;
    }
    int irq = 0;
    while ((unmasked & (uint16_t)(1u << irq)) == 0) {
        irq++;
    }
    vm->irq_pending &= (uint16_t)~(1u << irq);
    int vec = irq < 8 ? 0x08 + irq : 0x70 + (irq - 8);
    if ((vm->cr0 & 1u) == 0 && vector_is_stub(vm, vec)) {
        return 1; /* 既定ハンドラは EOI だけ = 何もしない */
    }
    if ((vm->cr0 & 1u) != 0) {
        (void)do_int(vm, vec, vm->eip);
    } else {
        int osz = vm->seg32[PRISMV_CS] ? 4 : 2;
        push_val(vm, vm->eflags, osz);
        push_val(vm, vm->seg[PRISMV_CS], osz);
        push_val(vm, vm->eip, osz);
        flag_set(vm, FL_IF, 0);
        flag_set(vm, FL_TF, 0);
        jump_vector(vm, vec);
    }
    vm->blocked = 0;
    return 1;
}

/* ---- 命令デコード ---- */

typedef struct {
    int seg_override; /* -1 = なし */
    int op32;         /* 演算幅 32 ビットか */
    int addr32;       /* アドレス幅 32 ビットか */
    int rep;          /* 0 なし 1 REPE 2 REPNE */
} prefix_t;

static uint8_t fetch8(prismv_vm *vm) {
    uint32_t addr = vm->seg_base[PRISMV_CS] + vm->eip;
    uint8_t v = mem_read8(vm, addr);
    vm->eip = vm->seg32[PRISMV_CS]
                  ? vm->eip + 1u
                  : (vm->eip + 1u) & 0xFFFFu;
    return v;
}

static uint32_t fetch(prismv_vm *vm, int size) {
    uint32_t v = 0;
    for (int i = 0; i < size; i++) {
        v |= (uint32_t)fetch8(vm) << (8 * i);
    }
    return v;
}

static int32_t fetch_s(prismv_vm *vm, int size) {
    uint32_t v = fetch(vm, size);
    if (size == 1) {
        return (int8_t)v;
    }
    if (size == 2) {
        return (int16_t)v;
    }
    return (int32_t)v;
}

/* ModRM オペランド。 */
typedef struct {
    int reg;        /* reg フィールド */
    int is_mem;
    int rm_reg;     /* レジスタ番号 (is_mem=0 のとき) */
    uint32_t addr;  /* 線形アドレス (is_mem=1 のとき) */
} operand_t;

static void decode_modrm(prismv_vm *vm, const prefix_t *pfx,
                         operand_t *out) {
    uint8_t modrm = fetch8(vm);
    int mod = modrm >> 6;
    out->reg = (modrm >> 3) & 7;
    int rm = modrm & 7;
    out->is_mem = 0;
    out->rm_reg = rm;
    out->addr = 0;
    if (mod == 3) {
        return;
    }
    out->is_mem = 1;
    uint32_t ea = 0;
    int seg = PRISMV_DS;
    if (!pfx->addr32) {
        /* 16 ビットアドレス指定。 */
        static const int8_t base_reg[8] = {
            PRISMV_EBX, PRISMV_EBX, PRISMV_EBP, PRISMV_EBP,
            PRISMV_ESI, PRISMV_EDI, PRISMV_EBP, PRISMV_EBX};
        static const int8_t index_reg[8] = {
            PRISMV_ESI, PRISMV_EDI, PRISMV_ESI, PRISMV_EDI,
            -1, -1, -1, -1};
        if (mod == 0 && rm == 6) {
            ea = fetch(vm, 2);
        } else {
            ea = vm->regs[base_reg[rm]] & 0xFFFFu;
            if (index_reg[rm] >= 0) {
                ea += vm->regs[index_reg[rm]] & 0xFFFFu;
            }
            if (base_reg[rm] == PRISMV_EBP) {
                seg = PRISMV_SS;
            }
            if (mod == 1) {
                ea = (uint32_t)((int32_t)ea + fetch_s(vm, 1));
            } else if (mod == 2) {
                ea = (uint32_t)((int32_t)ea + fetch_s(vm, 2));
            }
            ea &= 0xFFFFu;
        }
    } else {
        /* 32 ビットアドレス指定 (SIB 含む)。 */
        if (rm == 4) {
            uint8_t sib = fetch8(vm);
            int scale = sib >> 6;
            int index = (sib >> 3) & 7;
            int base = sib & 7;
            if (index != 4) {
                ea += vm->regs[index] << scale;
            }
            if (base == 5 && mod == 0) {
                ea += fetch(vm, 4);
            } else {
                ea += vm->regs[base];
                if (base == PRISMV_ESP || base == PRISMV_EBP) {
                    seg = PRISMV_SS;
                }
            }
        } else if (mod == 0 && rm == 5) {
            ea = fetch(vm, 4);
        } else {
            ea = vm->regs[rm];
            if (rm == PRISMV_EBP) {
                seg = PRISMV_SS;
            }
        }
        if (mod == 1) {
            ea = (uint32_t)((int32_t)ea + fetch_s(vm, 1));
        } else if (mod == 2) {
            ea = (uint32_t)((int32_t)ea + fetch_s(vm, 4));
        }
    }
    if (pfx->seg_override >= 0) {
        seg = pfx->seg_override;
    }
    out->addr = vm->seg_base[seg] + ea;
}

static uint32_t operand_read(prismv_vm *vm, const operand_t *op,
                             int size) {
    if (op->is_mem) {
        return mem_read(vm, op->addr, size);
    }
    return reg_read(vm, op->rm_reg, size);
}

static void operand_write(prismv_vm *vm, const operand_t *op,
                          int size, uint32_t v) {
    if (op->is_mem) {
        mem_write(vm, op->addr, v, size);
    } else {
        reg_write(vm, op->rm_reg, size, v);
    }
}

/* ---- ALU ---- */

/* op: 0 ADD 1 OR 2 ADC 3 SBB 4 AND 5 SUB 6 XOR 7 CMP */
static uint32_t alu_op(prismv_vm *vm, int op, uint32_t a,
                       uint32_t b, int size) {
    uint32_t mask = size == 1 ? 0xFFu
                    : size == 2 ? 0xFFFFu
                                : 0xFFFFFFFFu;
    uint32_t sign = size == 1 ? 0x80u
                    : size == 2 ? 0x8000u
                                : 0x80000000u;
    a &= mask;
    b &= mask;
    uint32_t result = 0;
    int cf = flag_get(vm, FL_CF);
    switch (op) {
    case 0: /* ADD */
    case 2: { /* ADC */
        uint64_t full = (uint64_t)a + b + (op == 2 ? cf : 0);
        result = (uint32_t)full & mask;
        flag_set(vm, FL_CF, full > mask);
        flag_set(vm, FL_OF,
                 ((a ^ result) & (b ^ result) & sign) != 0);
        flag_set(vm, FL_AF,
                 ((a & 0xFu) + (b & 0xFu) +
                  (op == 2 ? (uint32_t)cf : 0u)) > 0xFu);
        break;
    }
    case 5: /* SUB */
    case 7: /* CMP */
    case 3: { /* SBB */
        uint32_t sub = b + (op == 3 ? (uint32_t)cf : 0u);
        result = (a - sub) & mask;
        flag_set(vm, FL_CF, (uint64_t)a < (uint64_t)sub);
        flag_set(vm, FL_OF,
                 ((a ^ b) & (a ^ result) & sign) != 0);
        flag_set(vm, FL_AF, (a & 0xFu) < (sub & 0xFu));
        break;
    }
    case 1: /* OR */
        result = (a | b) & mask;
        flag_set(vm, FL_CF, 0);
        flag_set(vm, FL_OF, 0);
        flag_set(vm, FL_AF, 0);
        break;
    case 4: /* AND */
        result = (a & b) & mask;
        flag_set(vm, FL_CF, 0);
        flag_set(vm, FL_OF, 0);
        flag_set(vm, FL_AF, 0);
        break;
    default: /* XOR */
        result = (a ^ b) & mask;
        flag_set(vm, FL_CF, 0);
        flag_set(vm, FL_OF, 0);
        flag_set(vm, FL_AF, 0);
        break;
    }
    flags_szp(vm, result, size);
    return result;
}

static int cond_true(const prismv_vm *vm, int cc) {
    int cf = flag_get(vm, FL_CF);
    int pf = flag_get(vm, FL_PF);
    int zf = flag_get(vm, FL_ZF);
    int sf = flag_get(vm, FL_SF);
    int of = flag_get(vm, FL_OF);
    switch (cc & 0xF) {
    case 0x0: return of;
    case 0x1: return !of;
    case 0x2: return cf;
    case 0x3: return !cf;
    case 0x4: return zf;
    case 0x5: return !zf;
    case 0x6: return cf || zf;
    case 0x7: return !cf && !zf;
    case 0x8: return sf;
    case 0x9: return !sf;
    case 0xA: return pf;
    case 0xB: return !pf;
    case 0xC: return sf != of;
    case 0xD: return sf == of;
    case 0xE: return zf || (sf != of);
    default: return !zf && (sf == of);
    }
}

static void set_fault(prismv_vm *vm, int fault, uint32_t opcode,
                      uint32_t insn_start) {
    vm->state = PRISMV_FAULT;
    vm->fault = fault;
    vm->fault_opcode = opcode;
    vm->fault_ip = vm->seg_base[PRISMV_CS] + insn_start;
}

/* ---- 1 命令実行 ---- */

static int op_size(const prefix_t *pfx, int byte_op) {
    if (byte_op) {
        return 1;
    }
    return pfx->op32 ? 4 : 2;
}

/* シフト/ローテート。op は ModRM reg フィールド。 */
static uint32_t shift_op(prismv_vm *vm, int op, uint32_t v,
                         int count, int size) {
    uint32_t mask = size == 1 ? 0xFFu
                    : size == 2 ? 0xFFFFu
                                : 0xFFFFFFFFu;
    int bits = size * 8;
    v &= mask;
    if (count == 0) {
        return v;
    }
    uint32_t result = v;
    int cf = flag_get(vm, FL_CF);
    switch (op) {
    case 0: /* ROL */
        count %= bits;
        if (count != 0) {
            result = ((v << count) | (v >> (bits - count))) &
                     mask;
            cf = (int)(result & 1u);
        }
        break;
    case 1: /* ROR */
        count %= bits;
        if (count != 0) {
            result = ((v >> count) | (v << (bits - count))) &
                     mask;
            cf = (result & (1u << (bits - 1))) != 0;
        }
        break;
    case 2: { /* RCL */
        int total = bits + 1;
        count %= total;
        uint64_t wide = ((uint64_t)cf << bits) | v;
        if (count != 0) {
            wide = ((wide << count) |
                    (wide >> (total - count))) &
                   ((1ull << total) - 1u);
        }
        result = (uint32_t)wide & mask;
        cf = (int)((wide >> bits) & 1u);
        break;
    }
    case 3: { /* RCR */
        int total = bits + 1;
        count %= total;
        uint64_t wide = ((uint64_t)cf << bits) | v;
        if (count != 0) {
            wide = ((wide >> count) |
                    (wide << (total - count))) &
                   ((1ull << total) - 1u);
        }
        result = (uint32_t)wide & mask;
        cf = (int)((wide >> bits) & 1u);
        break;
    }
    case 4: /* SHL */
    case 6:
        if (count >= bits) {
            cf = count == bits ? (int)(v & 1u) : 0;
            result = 0;
        } else {
            cf = (v >> (bits - count)) & 1u;
            result = (v << count) & mask;
        }
        break;
    case 5: /* SHR */
        if (count >= bits) {
            cf = count == bits
                     ? (v & (1u << (bits - 1))) != 0
                     : 0;
            result = 0;
        } else {
            cf = (v >> (count - 1)) & 1u;
            result = v >> count;
        }
        break;
    default: { /* SAR */
        int32_t sv = size == 1 ? (int8_t)v
                     : size == 2 ? (int16_t)v
                                 : (int32_t)v;
        if (count >= bits) {
            result = sv < 0 ? mask : 0;
            cf = sv < 0;
        } else {
            cf = (int)(((uint32_t)sv >> (count - 1)) & 1u);
            result = (uint32_t)(sv >> count) & mask;
        }
        break;
    }
    }
    flag_set(vm, FL_CF, cf);
    if (op >= 4) {
        flags_szp(vm, result, size);
        flag_set(vm, FL_AF, 0);
    }
    if (count == 1) {
        /* OF は 1 ビットシフトのときだけ定義される。 */
        int msb = (result & (1u << (bits - 1))) != 0;
        if (op == 4 || op == 6 || op == 0 || op == 2) {
            flag_set(vm, FL_OF, msb != cf);
        } else if (op == 5) {
            flag_set(vm, FL_OF,
                     (v & (1u << (bits - 1))) != 0);
        } else if (op == 7) {
            flag_set(vm, FL_OF, 0);
        } else if (op == 1 || op == 3) {
            int msb2 = (result & (1u << (bits - 2))) != 0;
            flag_set(vm, FL_OF, msb != msb2);
        }
    }
    return result;
}

/* 文字列命令 1 回分。繰り返しは呼び出し側。 */
static void string_op(prismv_vm *vm, const prefix_t *pfx,
                      int opcode) {
    int size = op_size(pfx, (opcode & 1) == 0);
    int step = size;
    if (flag_get(vm, FL_DF)) {
        step = -step;
    }
    int addr32 = pfx->addr32;
    uint32_t si = addr32 ? vm->regs[PRISMV_ESI]
                         : vm->regs[PRISMV_ESI] & 0xFFFFu;
    uint32_t di = addr32 ? vm->regs[PRISMV_EDI]
                         : vm->regs[PRISMV_EDI] & 0xFFFFu;
    int src_seg = pfx->seg_override >= 0 ? pfx->seg_override
                                         : PRISMV_DS;
    uint32_t src = vm->seg_base[src_seg] + si;
    uint32_t dst = vm->seg_base[PRISMV_ES] + di;
    switch (opcode) {
    case 0xA4: case 0xA5: /* MOVS */
        mem_write(vm, dst, mem_read(vm, src, size), size);
        si = (uint32_t)((int32_t)si + step);
        di = (uint32_t)((int32_t)di + step);
        break;
    case 0xA6: case 0xA7: /* CMPS */
        (void)alu_op(vm, 7, mem_read(vm, src, size),
                     mem_read(vm, dst, size), size);
        si = (uint32_t)((int32_t)si + step);
        di = (uint32_t)((int32_t)di + step);
        break;
    case 0xAA: case 0xAB: /* STOS */
        mem_write(vm, dst,
                  reg_read(vm, PRISMV_EAX, size), size);
        di = (uint32_t)((int32_t)di + step);
        break;
    case 0xAC: case 0xAD: /* LODS */
        reg_write(vm, PRISMV_EAX, size,
                  mem_read(vm, src, size));
        si = (uint32_t)((int32_t)si + step);
        break;
    default: /* SCAS AE/AF */
        (void)alu_op(vm, 7, reg_read(vm, PRISMV_EAX, size),
                     mem_read(vm, dst, size), size);
        di = (uint32_t)((int32_t)di + step);
        break;
    }
    if (addr32) {
        vm->regs[PRISMV_ESI] = si;
        vm->regs[PRISMV_EDI] = di;
    } else {
        vm->regs[PRISMV_ESI] =
            (vm->regs[PRISMV_ESI] & ~0xFFFFu) | (si & 0xFFFFu);
        vm->regs[PRISMV_EDI] =
            (vm->regs[PRISMV_EDI] & ~0xFFFFu) | (di & 0xFFFFu);
    }
}

/* 遠ジャンプ/コールのセグメント読み込みつき遷移。 */
static int far_jump(prismv_vm *vm, uint16_t sel, uint32_t off,
                    uint32_t insn_start) {
    if (seg_load(vm, PRISMV_CS, sel) != 0) {
        set_fault(vm, PRISMV_FAULT_BAD_SEG, 0xEA, insn_start);
        return -1;
    }
    vm->eip = vm->seg32[PRISMV_CS] ? off : off & 0xFFFFu;
    return 0;
}

static void step(prismv_vm *vm) {
    uint32_t insn_start = vm->eip;
    prefix_t pfx;
    pfx.seg_override = -1;
    pfx.op32 = vm->seg32[PRISMV_CS];
    pfx.addr32 = vm->seg32[PRISMV_CS];
    pfx.rep = 0;
    int opcode;
    for (;;) {
        opcode = fetch8(vm);
        if (opcode == 0x26) {
            pfx.seg_override = PRISMV_ES;
        } else if (opcode == 0x2E) {
            pfx.seg_override = PRISMV_CS;
        } else if (opcode == 0x36) {
            pfx.seg_override = PRISMV_SS;
        } else if (opcode == 0x3E) {
            pfx.seg_override = PRISMV_DS;
        } else if (opcode == 0x64) {
            pfx.seg_override = PRISMV_FS;
        } else if (opcode == 0x65) {
            pfx.seg_override = PRISMV_GS;
        } else if (opcode == 0x66) {
            pfx.op32 = !vm->seg32[PRISMV_CS];
        } else if (opcode == 0x67) {
            pfx.addr32 = !vm->seg32[PRISMV_CS];
        } else if (opcode == 0xF2) {
            pfx.rep = 2;
        } else if (opcode == 0xF3) {
            pfx.rep = 1;
        } else if (opcode == 0xF0) {
            /* LOCK: 単一 CPU なので無視。 */
        } else {
            break;
        }
    }
    vm->insns++;

    /* ALU 主形式 00-3D (op = opcode >> 3)。 */
    if (opcode < 0x40 && (opcode & 7) < 6 &&
        !((opcode & 7) == 4 && opcode >= 0x20 &&
          opcode < 0x28) &&
        opcode != 0x0F) {
        int op = opcode >> 3;
        int form = opcode & 7;
        if (form <= 3) {
            int size = op_size(&pfx, (form & 1) == 0);
            operand_t o;
            decode_modrm(vm, &pfx, &o);
            uint32_t rm_val = operand_read(vm, &o, size);
            uint32_t reg_val = reg_read(vm, o.reg, size);
            uint32_t result;
            if (form < 2) {
                result = alu_op(vm, op, rm_val, reg_val, size);
                if (op != 7) {
                    operand_write(vm, &o, size, result);
                }
            } else {
                result = alu_op(vm, op, reg_val, rm_val, size);
                if (op != 7) {
                    reg_write(vm, o.reg, size, result);
                }
            }
            return;
        }
        /* form 4/5: アキュムレータと即値。 */
        int size = op_size(&pfx, form == 4);
        uint32_t imm = fetch(vm, size);
        uint32_t acc = reg_read(vm, PRISMV_EAX, size);
        uint32_t result = alu_op(vm, op, acc, imm, size);
        if (op != 7) {
            reg_write(vm, PRISMV_EAX, size, result);
        }
        return;
    }

    switch (opcode) {
    /* セグメント PUSH/POP */
    case 0x06: case 0x0E: case 0x16: case 0x1E:
        push_val(vm, vm->seg[opcode >> 3], op_size(&pfx, 0));
        return;
    case 0x07: case 0x17: case 0x1F: {
        uint16_t sel =
            (uint16_t)pop_val(vm, op_size(&pfx, 0));
        if (seg_load(vm, opcode >> 3, sel) != 0) {
            set_fault(vm, PRISMV_FAULT_BAD_SEG, opcode,
                      insn_start);
        }
        return;
    }
    case 0x0F: { /* 2 バイト命令 */
        int op2 = fetch8(vm);
        if (op2 >= 0x80 && op2 <= 0x8F) { /* Jcc rel */
            int size = pfx.op32 ? 4 : 2;
            int32_t rel = fetch_s(vm, size);
            if (cond_true(vm, op2 & 0xF)) {
                vm->eip = (uint32_t)((int32_t)vm->eip + rel);
                if (!vm->seg32[PRISMV_CS]) {
                    vm->eip &= 0xFFFFu;
                }
            }
            return;
        }
        if (op2 >= 0x90 && op2 <= 0x9F) { /* SETcc */
            operand_t o;
            decode_modrm(vm, &pfx, &o);
            operand_write(vm, &o, 1,
                          cond_true(vm, op2 & 0xF) ? 1u : 0u);
            return;
        }
        switch (op2) {
        case 0xB6: case 0xB7: /* MOVZX */
        case 0xBE: case 0xBF: { /* MOVSX */
            int src_size = (op2 & 1) ? 2 : 1;
            operand_t o;
            decode_modrm(vm, &pfx, &o);
            uint32_t v = operand_read(vm, &o, src_size);
            if (op2 >= 0xBE) {
                if (src_size == 1 && (v & 0x80u)) {
                    v |= 0xFFFFFF00u;
                } else if (src_size == 2 && (v & 0x8000u)) {
                    v |= 0xFFFF0000u;
                }
            }
            reg_write(vm, o.reg, op_size(&pfx, 0), v);
            return;
        }
        case 0xAF: { /* IMUL r, r/m */
            int size = op_size(&pfx, 0);
            operand_t o;
            decode_modrm(vm, &pfx, &o);
            int32_t a = size == 2
                            ? (int16_t)reg_read(vm, o.reg, 2)
                            : (int32_t)reg_read(vm, o.reg, 4);
            int32_t b = size == 2
                            ? (int16_t)operand_read(vm, &o, 2)
                            : (int32_t)operand_read(vm, &o, 4);
            int64_t full = (int64_t)a * b;
            reg_write(vm, o.reg, size, (uint32_t)full);
            int overflow =
                size == 2
                    ? (full < -32768 || full > 32767)
                    : (full < -2147483648LL ||
                       full > 2147483647LL);
            flag_set(vm, FL_CF, overflow);
            flag_set(vm, FL_OF, overflow);
            flags_szp(vm, (uint32_t)full, size);
            return;
        }
        case 0xA2: { /* CPUID: 仮想化は無いと正直に返す */
            uint32_t leaf = vm->regs[PRISMV_EAX];
            if (leaf == 0) {
                vm->regs[PRISMV_EAX] = 1;
                /* "PrismVEmu   " */
                vm->regs[PRISMV_EBX] = 0x73697250u;
                vm->regs[PRISMV_EDX] = 0x6D456956u;
                vm->regs[PRISMV_ECX] = 0x20202075u;
            } else if (leaf == 1) {
                vm->regs[PRISMV_EAX] = 0x00000663u;
                vm->regs[PRISMV_EBX] = 0;
                vm->regs[PRISMV_ECX] = 0; /* VMX なし */
                vm->regs[PRISMV_EDX] = 0x00000010u; /* TSC */
            } else {
                vm->regs[PRISMV_EAX] = 0;
                vm->regs[PRISMV_EBX] = 0;
                vm->regs[PRISMV_ECX] = 0;
                vm->regs[PRISMV_EDX] = 0;
            }
            return;
        }
        case 0x31: /* RDTSC: 命令数を返す */
            vm->regs[PRISMV_EAX] = (uint32_t)vm->insns;
            vm->regs[PRISMV_EDX] = (uint32_t)(vm->insns >> 32);
            return;
        case 0x01: { /* グループ 7: LGDT/LIDT/LMSW 等 */
            operand_t o;
            decode_modrm(vm, &pfx, &o);
            if (o.reg == 2 || o.reg == 3) {
                if (!o.is_mem) {
                    set_fault(vm, PRISMV_FAULT_OPCODE,
                              0x0F01, insn_start);
                    return;
                }
                uint32_t limit = mem_read(vm, o.addr, 2);
                uint32_t base = mem_read(vm, o.addr + 2,
                                         pfx.op32 ? 4 : 3);
                if (o.reg == 2) {
                    vm->gdtr_limit = limit;
                    vm->gdtr_base = base;
                } else {
                    vm->idtr_limit = limit;
                    vm->idtr_base = base;
                }
                return;
            }
            if (o.reg == 6) { /* LMSW */
                uint32_t v = operand_read(vm, &o, 2);
                vm->cr0 = (vm->cr0 & ~0xFu) | (v & 0xFu);
                return;
            }
            set_fault(vm, PRISMV_FAULT_OPCODE, 0x0F01,
                      insn_start);
            return;
        }
        case 0x20: { /* MOV r, CRn */
            operand_t o;
            decode_modrm(vm, &pfx, &o);
            uint32_t v = o.reg == 0 ? vm->cr0 : 0;
            reg_write(vm, o.rm_reg, 4, v);
            return;
        }
        case 0x22: { /* MOV CRn, r */
            operand_t o;
            decode_modrm(vm, &pfx, &o);
            if (o.reg != 0) {
                set_fault(vm, PRISMV_FAULT_OPCODE, 0x0F22,
                          insn_start);
                return;
            }
            uint32_t v = reg_read(vm, o.rm_reg, 4);
            if (v & 0x80000000u) {
                set_fault(vm, PRISMV_FAULT_PAGING, 0x0F22,
                          insn_start);
                return;
            }
            vm->cr0 = v;
            return;
        }
        case 0x06: /* CLTS */
        case 0x08: /* INVD */
        case 0x09: /* WBINVD */
            return;
        case 0xA0: case 0xA8: /* PUSH FS / GS */
            push_val(vm,
                     vm->seg[op2 == 0xA8 ? PRISMV_GS
                                          : PRISMV_FS],
                     op_size(&pfx, 0));
            return;
        case 0xA1: case 0xA9: { /* POP FS / GS */
            uint16_t sel =
                (uint16_t)pop_val(vm, op_size(&pfx, 0));
            if (seg_load(vm,
                         op2 == 0xA9 ? PRISMV_GS : PRISMV_FS,
                         sel) != 0) {
                set_fault(vm, PRISMV_FAULT_BAD_SEG,
                          0x0F00u | (uint32_t)op2,
                          insn_start);
            }
            return;
        }
        default:
            break;
        }
        set_fault(vm, PRISMV_FAULT_OPCODE,
                  0x0F00u | (uint32_t)op2, insn_start);
        return;
    }
    default:
        break;
    }

    /* INC/DEC/PUSH/POP レジスタ */
    if (opcode >= 0x40 && opcode <= 0x47) {
        int size = op_size(&pfx, 0);
        int cf = flag_get(vm, FL_CF);
        uint32_t v = alu_op(vm, 0,
                            reg_read(vm, opcode & 7, size), 1,
                            size);
        reg_write(vm, opcode & 7, size, v);
        flag_set(vm, FL_CF, cf);
        return;
    }
    if (opcode >= 0x48 && opcode <= 0x4F) {
        int size = op_size(&pfx, 0);
        int cf = flag_get(vm, FL_CF);
        uint32_t v = alu_op(vm, 5,
                            reg_read(vm, opcode & 7, size), 1,
                            size);
        reg_write(vm, opcode & 7, size, v);
        flag_set(vm, FL_CF, cf);
        return;
    }
    if (opcode >= 0x50 && opcode <= 0x57) {
        push_val(vm, reg_read(vm, opcode & 7, 4),
                 op_size(&pfx, 0));
        return;
    }
    if (opcode >= 0x58 && opcode <= 0x5F) {
        uint32_t v = pop_val(vm, op_size(&pfx, 0));
        reg_write(vm, opcode & 7, op_size(&pfx, 0), v);
        return;
    }
    if (opcode >= 0x70 && opcode <= 0x7F) { /* Jcc rel8 */
        int32_t rel = fetch_s(vm, 1);
        if (cond_true(vm, opcode & 0xF)) {
            vm->eip = (uint32_t)((int32_t)vm->eip + rel);
            if (!vm->seg32[PRISMV_CS]) {
                vm->eip &= 0xFFFFu;
            }
        }
        return;
    }
    if (opcode >= 0xB0 && opcode <= 0xB7) { /* MOV r8, imm8 */
        reg_write(vm, opcode & 7, 1, fetch(vm, 1));
        return;
    }
    if (opcode >= 0xB8 && opcode <= 0xBF) { /* MOV r, imm */
        int size = op_size(&pfx, 0);
        reg_write(vm, opcode & 7, size, fetch(vm, size));
        return;
    }
    if (opcode >= 0x91 && opcode <= 0x97) { /* XCHG AX, r */
        int size = op_size(&pfx, 0);
        uint32_t a = reg_read(vm, PRISMV_EAX, size);
        uint32_t b = reg_read(vm, opcode & 7, size);
        reg_write(vm, PRISMV_EAX, size, b);
        reg_write(vm, opcode & 7, size, a);
        return;
    }

    switch (opcode) {
    case 0x60: { /* PUSHA */
        int size = op_size(&pfx, 0);
        uint32_t sp = vm->regs[PRISMV_ESP];
        for (int r = 0; r < 8; r++) {
            push_val(vm,
                     r == PRISMV_ESP
                         ? sp
                         : reg_read(vm, r, 4),
                     size);
        }
        return;
    }
    case 0x61: { /* POPA */
        int size = op_size(&pfx, 0);
        for (int r = 7; r >= 0; r--) {
            uint32_t v = pop_val(vm, size);
            if (r != PRISMV_ESP) {
                reg_write(vm, r, size, v);
            }
        }
        return;
    }
    case 0x68: /* PUSH imm */
        push_val(vm, fetch(vm, op_size(&pfx, 0)),
                 op_size(&pfx, 0));
        return;
    case 0x6A: /* PUSH imm8 (符号拡張) */
        push_val(vm, (uint32_t)fetch_s(vm, 1),
                 op_size(&pfx, 0));
        return;
    case 0x69: case 0x6B: { /* IMUL r, r/m, imm */
        int size = op_size(&pfx, 0);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        int32_t imm = opcode == 0x69 ? fetch_s(vm, size)
                                     : fetch_s(vm, 1);
        int32_t b = size == 2
                        ? (int16_t)operand_read(vm, &o, 2)
                        : (int32_t)operand_read(vm, &o, 4);
        int64_t full = (int64_t)b * imm;
        reg_write(vm, o.reg, size, (uint32_t)full);
        int overflow = size == 2
                           ? (full < -32768 || full > 32767)
                           : (full < -2147483648LL ||
                              full > 2147483647LL);
        flag_set(vm, FL_CF, overflow);
        flag_set(vm, FL_OF, overflow);
        flags_szp(vm, (uint32_t)full, size);
        return;
    }
    case 0x80: case 0x81: case 0x83: { /* ALU r/m, imm */
        int size = op_size(&pfx, opcode == 0x80);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        uint32_t imm = opcode == 0x83
                           ? (uint32_t)fetch_s(vm, 1)
                           : fetch(vm, size);
        uint32_t result =
            alu_op(vm, o.reg, operand_read(vm, &o, size),
                   imm, size);
        if (o.reg != 7) {
            operand_write(vm, &o, size, result);
        }
        return;
    }
    case 0x84: case 0x85: { /* TEST */
        int size = op_size(&pfx, opcode == 0x84);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        (void)alu_op(vm, 4, operand_read(vm, &o, size),
                     reg_read(vm, o.reg, size), size);
        return;
    }
    case 0x86: case 0x87: { /* XCHG */
        int size = op_size(&pfx, opcode == 0x86);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        uint32_t a = operand_read(vm, &o, size);
        uint32_t b = reg_read(vm, o.reg, size);
        operand_write(vm, &o, size, b);
        reg_write(vm, o.reg, size, a);
        return;
    }
    case 0x88: case 0x89: case 0x8A: case 0x8B: { /* MOV */
        int size = op_size(&pfx, (opcode & 1) == 0);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        if (opcode < 0x8A) {
            operand_write(vm, &o, size,
                          reg_read(vm, o.reg, size));
        } else {
            reg_write(vm, o.reg, size,
                      operand_read(vm, &o, size));
        }
        return;
    }
    case 0x8C: { /* MOV r/m, seg */
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        if (o.reg > 5) {
            set_fault(vm, PRISMV_FAULT_OPCODE, opcode,
                      insn_start);
            return;
        }
        operand_write(vm, &o, 2, vm->seg[o.reg]);
        return;
    }
    case 0x8D: { /* LEA */
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        if (!o.is_mem) {
            set_fault(vm, PRISMV_FAULT_OPCODE, opcode,
                      insn_start);
            return;
        }
        /* セグメント基底を引いた実効アドレス。 */
        int seg = pfx.seg_override >= 0 ? pfx.seg_override
                                        : PRISMV_DS;
        uint32_t ea = o.addr - vm->seg_base[seg];
        if (o.addr >= vm->seg_base[PRISMV_SS] &&
            pfx.seg_override < 0) {
            /* SS 基底で計算された場合の補正は近似:
             * 基底が 0 の通常ケースでは一致する。 */
        }
        reg_write(vm, o.reg, op_size(&pfx, 0), ea);
        return;
    }
    case 0x8E: { /* MOV seg, r/m */
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        if (o.reg > 5 || o.reg == PRISMV_CS) {
            set_fault(vm, PRISMV_FAULT_OPCODE, opcode,
                      insn_start);
            return;
        }
        uint16_t sel =
            (uint16_t)operand_read(vm, &o, 2);
        if (seg_load(vm, o.reg, sel) != 0) {
            set_fault(vm, PRISMV_FAULT_BAD_SEG, opcode,
                      insn_start);
        }
        return;
    }
    case 0x8F: { /* POP r/m */
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        uint32_t v = pop_val(vm, op_size(&pfx, 0));
        operand_write(vm, &o, op_size(&pfx, 0), v);
        return;
    }
    case 0x90: /* NOP */
        return;
    case 0x98: /* CBW / CWDE */
        if (pfx.op32) {
            vm->regs[PRISMV_EAX] =
                (uint32_t)(int32_t)(int16_t)vm->regs[PRISMV_EAX];
        } else {
            uint32_t al = vm->regs[PRISMV_EAX] & 0xFFu;
            vm->regs[PRISMV_EAX] =
                (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                (al & 0x80u ? 0xFF00u | al : al);
        }
        return;
    case 0x99: /* CWD / CDQ */
        if (pfx.op32) {
            vm->regs[PRISMV_EDX] =
                (vm->regs[PRISMV_EAX] & 0x80000000u)
                    ? 0xFFFFFFFFu
                    : 0;
        } else {
            vm->regs[PRISMV_EDX] =
                (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                ((vm->regs[PRISMV_EAX] & 0x8000u) ? 0xFFFFu
                                                  : 0u);
        }
        return;
    case 0x9A: { /* CALL far */
        int size = pfx.op32 ? 4 : 2;
        uint32_t off = fetch(vm, size);
        uint16_t sel = (uint16_t)fetch(vm, 2);
        push_val(vm, vm->seg[PRISMV_CS], op_size(&pfx, 0));
        push_val(vm, vm->eip, op_size(&pfx, 0));
        (void)far_jump(vm, sel, off, insn_start);
        return;
    }
    case 0x9B: /* WAIT */
        return;
    case 0x9C: /* PUSHF */
        push_val(vm, vm->eflags, op_size(&pfx, 0));
        return;
    case 0x9D: { /* POPF */
        uint32_t v = pop_val(vm, op_size(&pfx, 0));
        vm->eflags = (v & 0x0FD5u) | 0x0002u;
        return;
    }
    case 0x9E: { /* SAHF */
        uint32_t ah = (vm->regs[PRISMV_EAX] >> 8) & 0xFFu;
        vm->eflags = (vm->eflags & ~0xD5u) | (ah & 0xD5u) |
                     0x0002u;
        return;
    }
    case 0x9F: /* LAHF */
        vm->regs[PRISMV_EAX] =
            (vm->regs[PRISMV_EAX] & ~0xFF00u) |
            ((vm->eflags & 0xD5u) << 8);
        return;
    case 0xA0: case 0xA1: case 0xA2: case 0xA3: {
        int size = op_size(&pfx, (opcode & 1) == 0);
        uint32_t ea = fetch(vm, pfx.addr32 ? 4 : 2);
        int seg = pfx.seg_override >= 0 ? pfx.seg_override
                                        : PRISMV_DS;
        uint32_t addr = vm->seg_base[seg] + ea;
        if (opcode < 0xA2) {
            reg_write(vm, PRISMV_EAX, size,
                      mem_read(vm, addr, size));
        } else {
            mem_write(vm, addr,
                      reg_read(vm, PRISMV_EAX, size), size);
        }
        return;
    }
    case 0xA4: case 0xA5: case 0xA6: case 0xA7:
    case 0xAA: case 0xAB: case 0xAC: case 0xAD:
    case 0xAE: case 0xAF: {
        if (pfx.rep == 0) {
            string_op(vm, &pfx, opcode);
            return;
        }
        /* REP: CX が 0 になるまで。暴走防止に上限を
         * 設け、残りは次のスライスで続ける形には
         * しない (1 命令で完結させるが上限で止める)。 */
        int addr32 = pfx.addr32;
        uint32_t count = addr32
                             ? vm->regs[PRISMV_ECX]
                             : vm->regs[PRISMV_ECX] & 0xFFFFu;
        uint32_t limit = 1000000u;
        while (count != 0 && limit-- > 0) {
            string_op(vm, &pfx, opcode);
            count--;
            if ((opcode == 0xA6 || opcode == 0xA7 ||
                 opcode == 0xAE || opcode == 0xAF)) {
                int zf = flag_get(vm, FL_ZF);
                if (pfx.rep == 1 && !zf) {
                    break;
                }
                if (pfx.rep == 2 && zf) {
                    break;
                }
            }
        }
        if (addr32) {
            vm->regs[PRISMV_ECX] = count;
        } else {
            vm->regs[PRISMV_ECX] =
                (vm->regs[PRISMV_ECX] & ~0xFFFFu) |
                (count & 0xFFFFu);
        }
        vm->insns += 1;
        return;
    }
    case 0xA8: case 0xA9: { /* TEST AL/AX, imm */
        int size = op_size(&pfx, opcode == 0xA8);
        uint32_t imm = fetch(vm, size);
        (void)alu_op(vm, 4, reg_read(vm, PRISMV_EAX, size),
                     imm, size);
        return;
    }
    case 0xC0: case 0xC1: case 0xD0: case 0xD1:
    case 0xD2: case 0xD3: { /* シフト */
        int size = op_size(&pfx, (opcode & 1) == 0);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        int count;
        if (opcode == 0xC0 || opcode == 0xC1) {
            count = fetch(vm, 1) & 31;
        } else if (opcode == 0xD0 || opcode == 0xD1) {
            count = 1;
        } else {
            count = (int)(vm->regs[PRISMV_ECX] & 31u);
        }
        uint32_t v = shift_op(vm, o.reg,
                              operand_read(vm, &o, size),
                              count, size);
        operand_write(vm, &o, size, v);
        return;
    }
    case 0xC2: { /* RET imm16 */
        uint32_t imm = fetch(vm, 2);
        vm->eip = pop_val(vm, op_size(&pfx, 0));
        if (!vm->seg32[PRISMV_CS]) {
            vm->eip &= 0xFFFFu;
        }
        vm->regs[PRISMV_ESP] += imm;
        return;
    }
    case 0xC3: /* RET */
        vm->eip = pop_val(vm, op_size(&pfx, 0));
        if (!vm->seg32[PRISMV_CS]) {
            vm->eip &= 0xFFFFu;
        }
        return;
    case 0xC4: case 0xC5: { /* LES / LDS */
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        if (!o.is_mem) {
            set_fault(vm, PRISMV_FAULT_OPCODE, opcode,
                      insn_start);
            return;
        }
        int size = op_size(&pfx, 0);
        uint32_t off = mem_read(vm, o.addr, size);
        uint16_t sel =
            (uint16_t)mem_read(vm, o.addr + (uint32_t)size, 2);
        reg_write(vm, o.reg, size, off);
        int seg = opcode == 0xC4 ? PRISMV_ES : PRISMV_DS;
        if (seg_load(vm, seg, sel) != 0) {
            set_fault(vm, PRISMV_FAULT_BAD_SEG, opcode,
                      insn_start);
        }
        return;
    }
    case 0xC6: case 0xC7: { /* MOV r/m, imm */
        int size = op_size(&pfx, opcode == 0xC6);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        if (o.reg != 0) {
            set_fault(vm, PRISMV_FAULT_OPCODE, opcode,
                      insn_start);
            return;
        }
        operand_write(vm, &o, size, fetch(vm, size));
        return;
    }
    case 0xC8: { /* ENTER */
        uint32_t frame = fetch(vm, 2);
        int level = (int)(fetch(vm, 1) & 31u);
        int size = op_size(&pfx, 0);
        push_val(vm, reg_read(vm, PRISMV_EBP, 4), size);
        uint32_t frame_ptr = vm->regs[PRISMV_ESP];
        if (level > 0) {
            for (int i = 1; i < level; i++) {
                uint32_t bp = reg_read(vm, PRISMV_EBP, 4) -
                              (uint32_t)(i * size);
                uint32_t v = mem_read(
                    vm, vm->seg_base[PRISMV_SS] + bp, size);
                push_val(vm, v, size);
            }
            push_val(vm, frame_ptr, size);
        }
        reg_write(vm, PRISMV_EBP, size, frame_ptr);
        vm->regs[PRISMV_ESP] -= frame;
        return;
    }
    case 0xC9: /* LEAVE */
        vm->regs[PRISMV_ESP] = vm->regs[PRISMV_EBP];
        reg_write(vm, PRISMV_EBP, op_size(&pfx, 0),
                  pop_val(vm, op_size(&pfx, 0)));
        return;
    case 0xCA: { /* RETF imm16 */
        uint32_t imm = fetch(vm, 2);
        uint32_t off = pop_val(vm, op_size(&pfx, 0));
        uint16_t sel =
            (uint16_t)pop_val(vm, op_size(&pfx, 0));
        vm->regs[PRISMV_ESP] += imm;
        (void)far_jump(vm, sel, off, insn_start);
        return;
    }
    case 0xCB: { /* RETF */
        uint32_t off = pop_val(vm, op_size(&pfx, 0));
        uint16_t sel =
            (uint16_t)pop_val(vm, op_size(&pfx, 0));
        (void)far_jump(vm, sel, off, insn_start);
        return;
    }
    case 0xCC: /* INT3 */
        (void)do_int(vm, 3, insn_start);
        return;
    case 0xCD: { /* INT imm8 */
        int n = fetch(vm, 1);
        (void)do_int(vm, n, insn_start);
        return;
    }
    case 0xCE: /* INTO */
        if (flag_get(vm, FL_OF)) {
            (void)do_int(vm, 4, insn_start);
        }
        return;
    case 0xCF: { /* IRET */
        int size = op_size(&pfx, 0);
        uint32_t off = pop_val(vm, size);
        uint16_t sel = (uint16_t)pop_val(vm, size);
        uint32_t flags = pop_val(vm, size);
        vm->eflags = (flags & 0x0FD5u) | 0x0002u;
        (void)far_jump(vm, sel, off, insn_start);
        return;
    }
    case 0xD4: /* AAM */
        (void)fetch(vm, 1);
        {
            uint32_t al = vm->regs[PRISMV_EAX] & 0xFFu;
            vm->regs[PRISMV_EAX] =
                (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                ((al / 10u) << 8) | (al % 10u);
            flags_szp(vm, al % 10u, 1);
        }
        return;
    case 0xD5: /* AAD */
        (void)fetch(vm, 1);
        {
            uint32_t ah = (vm->regs[PRISMV_EAX] >> 8) & 0xFFu;
            uint32_t al = vm->regs[PRISMV_EAX] & 0xFFu;
            uint32_t v = (ah * 10u + al) & 0xFFu;
            vm->regs[PRISMV_EAX] =
                (vm->regs[PRISMV_EAX] & ~0xFFFFu) | v;
            flags_szp(vm, v, 1);
        }
        return;
    case 0xD6: /* SALC (未定義命令の実挙動) */
        reg_write(vm, PRISMV_EAX, 1,
                  flag_get(vm, FL_CF) ? 0xFFu : 0u);
        return;
    case 0xD7: { /* XLAT */
        int seg = pfx.seg_override >= 0 ? pfx.seg_override
                                        : PRISMV_DS;
        uint32_t ea = (vm->regs[PRISMV_EBX] & 0xFFFFu) +
                      (vm->regs[PRISMV_EAX] & 0xFFu);
        reg_write(vm, PRISMV_EAX, 1,
                  mem_read8(vm, vm->seg_base[seg] + ea));
        return;
    }
    case 0xE0: case 0xE1: case 0xE2: { /* LOOPNE/LOOPE/LOOP */
        int32_t rel = fetch_s(vm, 1);
        uint32_t count;
        if (pfx.addr32) {
            count = --vm->regs[PRISMV_ECX];
        } else {
            count = (vm->regs[PRISMV_ECX] - 1u) & 0xFFFFu;
            vm->regs[PRISMV_ECX] =
                (vm->regs[PRISMV_ECX] & ~0xFFFFu) | count;
        }
        int take = count != 0;
        if (opcode == 0xE0) {
            take = take && !flag_get(vm, FL_ZF);
        } else if (opcode == 0xE1) {
            take = take && flag_get(vm, FL_ZF);
        }
        if (take) {
            vm->eip = (uint32_t)((int32_t)vm->eip + rel);
            if (!vm->seg32[PRISMV_CS]) {
                vm->eip &= 0xFFFFu;
            }
        }
        return;
    }
    case 0xE3: { /* JCXZ / JECXZ */
        int32_t rel = fetch_s(vm, 1);
        uint32_t count = pfx.addr32
                             ? vm->regs[PRISMV_ECX]
                             : vm->regs[PRISMV_ECX] & 0xFFFFu;
        if (count == 0) {
            vm->eip = (uint32_t)((int32_t)vm->eip + rel);
            if (!vm->seg32[PRISMV_CS]) {
                vm->eip &= 0xFFFFu;
            }
        }
        return;
    }
    case 0xE4: case 0xE5: /* IN AL/AX, imm8 */
        reg_write(vm, PRISMV_EAX, op_size(&pfx, opcode == 0xE4),
                  port_in(vm, (uint16_t)fetch(vm, 1),
                          op_size(&pfx, opcode == 0xE4)));
        return;
    case 0xE6: case 0xE7: { /* OUT imm8, AL/AX */
        uint16_t port = (uint16_t)fetch(vm, 1);
        port_out(vm, port,
                 reg_read(vm, PRISMV_EAX,
                          op_size(&pfx, opcode == 0xE6)),
                 op_size(&pfx, opcode == 0xE6));
        return;
    }
    case 0xE8: { /* CALL rel */
        int size = pfx.op32 ? 4 : 2;
        int32_t rel = fetch_s(vm, size);
        push_val(vm, vm->eip, op_size(&pfx, 0));
        vm->eip = (uint32_t)((int32_t)vm->eip + rel);
        if (!vm->seg32[PRISMV_CS]) {
            vm->eip &= 0xFFFFu;
        }
        return;
    }
    case 0xE9: { /* JMP rel */
        int size = pfx.op32 ? 4 : 2;
        int32_t rel = fetch_s(vm, size);
        vm->eip = (uint32_t)((int32_t)vm->eip + rel);
        if (!vm->seg32[PRISMV_CS]) {
            vm->eip &= 0xFFFFu;
        }
        return;
    }
    case 0xEA: { /* JMP far */
        int size = pfx.op32 ? 4 : 2;
        uint32_t off = fetch(vm, size);
        uint16_t sel = (uint16_t)fetch(vm, 2);
        (void)far_jump(vm, sel, off, insn_start);
        return;
    }
    case 0xEB: { /* JMP rel8 */
        int32_t rel = fetch_s(vm, 1);
        vm->eip = (uint32_t)((int32_t)vm->eip + rel);
        if (!vm->seg32[PRISMV_CS]) {
            vm->eip &= 0xFFFFu;
        }
        return;
    }
    case 0xEC: case 0xED: /* IN AL/AX, DX */
        reg_write(vm, PRISMV_EAX, op_size(&pfx, opcode == 0xEC),
                  port_in(vm,
                          (uint16_t)(vm->regs[PRISMV_EDX] &
                                     0xFFFFu),
                          op_size(&pfx, opcode == 0xEC)));
        return;
    case 0xEE: case 0xEF: /* OUT DX, AL/AX */
        port_out(vm,
                 (uint16_t)(vm->regs[PRISMV_EDX] & 0xFFFFu),
                 reg_read(vm, PRISMV_EAX,
                          op_size(&pfx, opcode == 0xEE)),
                 op_size(&pfx, opcode == 0xEE));
        return;
    case 0xF1: /* INT1 */
        (void)do_int(vm, 1, insn_start);
        return;
    case 0xF4: /* HLT */
        if (flag_get(vm, FL_IF)) {
            vm->blocked = 2; /* 割り込み待ち */
        } else {
            vm->state = PRISMV_HALTED;
        }
        return;
    case 0xF5: /* CMC */
        flag_set(vm, FL_CF, !flag_get(vm, FL_CF));
        return;
    case 0xF6: case 0xF7: { /* グループ 3 */
        int size = op_size(&pfx, opcode == 0xF6);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        uint32_t v = operand_read(vm, &o, size);
        switch (o.reg) {
        case 0: /* TEST imm */
            (void)alu_op(vm, 4, v, fetch(vm, size), size);
            return;
        case 2: /* NOT */
            operand_write(vm, &o, size, ~v);
            return;
        case 3: { /* NEG */
            uint32_t r = alu_op(vm, 5, 0, v, size);
            operand_write(vm, &o, size, r);
            flag_set(vm, FL_CF, v != 0);
            return;
        }
        case 4: { /* MUL */
            if (size == 1) {
                uint32_t full =
                    (vm->regs[PRISMV_EAX] & 0xFFu) * v;
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) | full;
                flag_set(vm, FL_CF, full > 0xFFu);
                flag_set(vm, FL_OF, full > 0xFFu);
            } else if (size == 2) {
                uint32_t full =
                    (vm->regs[PRISMV_EAX] & 0xFFFFu) * v;
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                    (full & 0xFFFFu);
                vm->regs[PRISMV_EDX] =
                    (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                    (full >> 16);
                flag_set(vm, FL_CF, full > 0xFFFFu);
                flag_set(vm, FL_OF, full > 0xFFFFu);
            } else {
                uint64_t full =
                    (uint64_t)vm->regs[PRISMV_EAX] * v;
                vm->regs[PRISMV_EAX] = (uint32_t)full;
                vm->regs[PRISMV_EDX] = (uint32_t)(full >> 32);
                flag_set(vm, FL_CF, full > 0xFFFFFFFFull);
                flag_set(vm, FL_OF, full > 0xFFFFFFFFull);
            }
            return;
        }
        case 5: { /* IMUL */
            if (size == 1) {
                int32_t full =
                    (int8_t)(vm->regs[PRISMV_EAX] & 0xFFu) *
                    (int8_t)v;
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                    ((uint32_t)full & 0xFFFFu);
                int ov = full < -128 || full > 127;
                flag_set(vm, FL_CF, ov);
                flag_set(vm, FL_OF, ov);
            } else if (size == 2) {
                int32_t full =
                    (int16_t)(vm->regs[PRISMV_EAX] & 0xFFFFu) *
                    (int16_t)v;
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                    ((uint32_t)full & 0xFFFFu);
                vm->regs[PRISMV_EDX] =
                    (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                    (((uint32_t)full >> 16) & 0xFFFFu);
                int ov = full < -32768 || full > 32767;
                flag_set(vm, FL_CF, ov);
                flag_set(vm, FL_OF, ov);
            } else {
                int64_t full =
                    (int64_t)(int32_t)vm->regs[PRISMV_EAX] *
                    (int32_t)v;
                vm->regs[PRISMV_EAX] = (uint32_t)full;
                vm->regs[PRISMV_EDX] =
                    (uint32_t)((uint64_t)full >> 32);
                int ov = full < -2147483648LL ||
                         full > 2147483647LL;
                flag_set(vm, FL_CF, ov);
                flag_set(vm, FL_OF, ov);
            }
            return;
        }
        case 6: { /* DIV */
            if (v == 0) {
                if ((vm->cr0 & 1u) == 0 &&
                    !vector_is_stub(vm, 0)) {
                    (void)do_int(vm, 0, insn_start);
                } else {
                    set_fault(vm, PRISMV_FAULT_DIV0, opcode,
                              insn_start);
                }
                return;
            }
            if (size == 1) {
                uint32_t dividend =
                    vm->regs[PRISMV_EAX] & 0xFFFFu;
                uint32_t q = dividend / v;
                if (q > 0xFFu) {
                    set_fault(vm, PRISMV_FAULT_DIV0, opcode,
                              insn_start);
                    return;
                }
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                    ((dividend % v) << 8) | q;
            } else if (size == 2) {
                uint32_t dividend =
                    ((vm->regs[PRISMV_EDX] & 0xFFFFu) << 16) |
                    (vm->regs[PRISMV_EAX] & 0xFFFFu);
                uint32_t q = dividend / v;
                if (q > 0xFFFFu) {
                    set_fault(vm, PRISMV_FAULT_DIV0, opcode,
                              insn_start);
                    return;
                }
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) | q;
                vm->regs[PRISMV_EDX] =
                    (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                    (dividend % v);
            } else {
                uint64_t dividend =
                    ((uint64_t)vm->regs[PRISMV_EDX] << 32) |
                    vm->regs[PRISMV_EAX];
                uint64_t q = dividend / v;
                if (q > 0xFFFFFFFFull) {
                    set_fault(vm, PRISMV_FAULT_DIV0, opcode,
                              insn_start);
                    return;
                }
                vm->regs[PRISMV_EAX] = (uint32_t)q;
                vm->regs[PRISMV_EDX] =
                    (uint32_t)(dividend % v);
            }
            return;
        }
        case 7: { /* IDIV */
            if (v == 0) {
                set_fault(vm, PRISMV_FAULT_DIV0, opcode,
                          insn_start);
                return;
            }
            if (size == 1) {
                int32_t dividend =
                    (int16_t)(vm->regs[PRISMV_EAX] & 0xFFFFu);
                int32_t q = dividend / (int8_t)v;
                if (q < -128 || q > 127) {
                    set_fault(vm, PRISMV_FAULT_DIV0, opcode,
                              insn_start);
                    return;
                }
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                    (((uint32_t)(dividend % (int8_t)v) &
                      0xFFu)
                     << 8) |
                    ((uint32_t)q & 0xFFu);
            } else if (size == 2) {
                int32_t dividend = (int32_t)(
                    ((vm->regs[PRISMV_EDX] & 0xFFFFu) << 16) |
                    (vm->regs[PRISMV_EAX] & 0xFFFFu));
                int32_t q = dividend / (int16_t)v;
                if (q < -32768 || q > 32767) {
                    set_fault(vm, PRISMV_FAULT_DIV0, opcode,
                              insn_start);
                    return;
                }
                vm->regs[PRISMV_EAX] =
                    (vm->regs[PRISMV_EAX] & ~0xFFFFu) |
                    ((uint32_t)q & 0xFFFFu);
                vm->regs[PRISMV_EDX] =
                    (vm->regs[PRISMV_EDX] & ~0xFFFFu) |
                    ((uint32_t)(dividend % (int16_t)v) &
                     0xFFFFu);
            } else {
                int64_t dividend = (int64_t)(
                    ((uint64_t)vm->regs[PRISMV_EDX] << 32) |
                    vm->regs[PRISMV_EAX]);
                int64_t q = dividend / (int32_t)v;
                if (q < -2147483648LL || q > 2147483647LL) {
                    set_fault(vm, PRISMV_FAULT_DIV0, opcode,
                              insn_start);
                    return;
                }
                vm->regs[PRISMV_EAX] = (uint32_t)q;
                vm->regs[PRISMV_EDX] =
                    (uint32_t)(dividend % (int32_t)v);
            }
            return;
        }
        default:
            set_fault(vm, PRISMV_FAULT_OPCODE, opcode,
                      insn_start);
            return;
        }
    }
    case 0xF8: /* CLC */
        flag_set(vm, FL_CF, 0);
        return;
    case 0xF9: /* STC */
        flag_set(vm, FL_CF, 1);
        return;
    case 0xFA: /* CLI */
        flag_set(vm, FL_IF, 0);
        return;
    case 0xFB: /* STI */
        flag_set(vm, FL_IF, 1);
        return;
    case 0xFC: /* CLD */
        flag_set(vm, FL_DF, 0);
        return;
    case 0xFD: /* STD */
        flag_set(vm, FL_DF, 1);
        return;
    case 0xFE: case 0xFF: { /* グループ 4/5 */
        int size = op_size(&pfx, opcode == 0xFE);
        operand_t o;
        decode_modrm(vm, &pfx, &o);
        switch (o.reg) {
        case 0: { /* INC */
            int cf = flag_get(vm, FL_CF);
            uint32_t r = alu_op(vm, 0,
                                operand_read(vm, &o, size), 1,
                                size);
            operand_write(vm, &o, size, r);
            flag_set(vm, FL_CF, cf);
            return;
        }
        case 1: { /* DEC */
            int cf = flag_get(vm, FL_CF);
            uint32_t r = alu_op(vm, 5,
                                operand_read(vm, &o, size), 1,
                                size);
            operand_write(vm, &o, size, r);
            flag_set(vm, FL_CF, cf);
            return;
        }
        case 2: /* CALL near 間接 */
            if (opcode == 0xFE) {
                break;
            }
            push_val(vm, vm->eip, op_size(&pfx, 0));
            vm->eip = operand_read(vm, &o, op_size(&pfx, 0));
            if (!vm->seg32[PRISMV_CS]) {
                vm->eip &= 0xFFFFu;
            }
            return;
        case 3: { /* CALL far 間接 */
            if (opcode == 0xFE || !o.is_mem) {
                break;
            }
            int osz = op_size(&pfx, 0);
            uint32_t off = mem_read(vm, o.addr, osz);
            uint16_t sel =
                (uint16_t)mem_read(vm, o.addr + (uint32_t)osz,
                                   2);
            push_val(vm, vm->seg[PRISMV_CS], osz);
            push_val(vm, vm->eip, osz);
            (void)far_jump(vm, sel, off, insn_start);
            return;
        }
        case 4: /* JMP near 間接 */
            if (opcode == 0xFE) {
                break;
            }
            vm->eip = operand_read(vm, &o, op_size(&pfx, 0));
            if (!vm->seg32[PRISMV_CS]) {
                vm->eip &= 0xFFFFu;
            }
            return;
        case 5: { /* JMP far 間接 */
            if (opcode == 0xFE || !o.is_mem) {
                break;
            }
            int osz = op_size(&pfx, 0);
            uint32_t off = mem_read(vm, o.addr, osz);
            uint16_t sel =
                (uint16_t)mem_read(vm, o.addr + (uint32_t)osz,
                                   2);
            (void)far_jump(vm, sel, off, insn_start);
            return;
        }
        case 6: /* PUSH r/m */
            if (opcode == 0xFE) {
                break;
            }
            push_val(vm,
                     operand_read(vm, &o, op_size(&pfx, 0)),
                     op_size(&pfx, 0));
            return;
        default:
            break;
        }
        set_fault(vm, PRISMV_FAULT_OPCODE, opcode,
                  insn_start);
        return;
    }
    default:
        set_fault(vm, PRISMV_FAULT_OPCODE, opcode,
                  insn_start);
        return;
    }
}

/* ---- 公開 API ---- */

void prismv_init(prismv_vm *vm, uint8_t *mem, uint32_t mem_size,
                 uint8_t *disk, uint32_t disk_size) {
    vm_memset(vm, 0, sizeof(*vm));
    vm->mem = mem;
    vm->mem_size = mem_size;
    vm->disk = disk;
    vm->disk_size = disk_size;
    vm->state = PRISMV_STOPPED;
    vm->boot_drive = 0x80;
    vm->rtc_year = 2026;
    vm->rtc_month = 1;
    vm->rtc_day = 1;
    vm->pit_divisor = 0; /* 0 = 65536 */
}

int prismv_reset(prismv_vm *vm) {
    uint8_t *mem = vm->mem;
    uint32_t mem_size = vm->mem_size;
    uint8_t *disk = vm->disk;
    uint32_t disk_size = vm->disk_size;
    uint8_t drive = vm->boot_drive;
    int year = vm->rtc_year;
    int month = vm->rtc_month;
    int day = vm->rtc_day;
    int hour = vm->rtc_hour;
    int minute = vm->rtc_minute;
    int second = vm->rtc_second;
    vm_memset(vm, 0, sizeof(*vm));
    vm->mem = mem;
    vm->mem_size = mem_size;
    vm->disk = disk;
    vm->disk_size = disk_size;
    vm->boot_drive = drive;
    vm->rtc_year = year;
    vm->rtc_month = month;
    vm->rtc_day = day;
    vm->rtc_hour = hour;
    vm->rtc_minute = minute;
    vm->rtc_second = second;
    vm->pit_divisor = 0; /* 0 = 65536 */
    vm->pic_mask[0] = 0xFF;
    vm->pic_mask[1] = 0xFF;
    if (mem != NULL) {
        vm_memset(mem, 0, mem_size);
    }
    screen_clear(vm);
    /* IVT: 全ベクタを BIOS スタブへ。 */
    for (int i = 0; i < 256; i++) {
        mem_write(vm, (uint32_t)i * 4u, BIOS_STUB_OFF, 2);
        mem_write(vm, (uint32_t)i * 4u + 2u, BIOS_STUB_SEG, 2);
    }
    /* BIOS データ領域の最低限。 */
    mem_write(vm, 0x413, 640, 2);       /* 基本メモリ KB */
    mem_write(vm, 0x449, 3, 1);         /* ビデオモード */
    mem_write(vm, 0x44A, 80, 2);        /* 桁数 */
    mem_write(vm, 0x462, 0, 1);         /* 表示ページ */
    mem_write(vm, 0x484, 24, 1);        /* 行数-1 */
    /* スタブ実体: IRET。 */
    mem_write8(vm,
               ((uint32_t)BIOS_STUB_SEG << 4) + BIOS_STUB_OFF,
               0xCF);
    /* CPU リセット状態。 */
    for (int i = 0; i < 6; i++) {
        vm->seg[i] = 0;
        vm->seg_base[i] = 0;
        vm->seg_limit[i] = 0xFFFFu;
        vm->seg32[i] = 0;
    }
    vm->eflags = 0x0002u;
    vm->regs[PRISMV_ESP] = 0x7C00u;
    vm->regs[PRISMV_EDX] = drive;
    vm->state = PRISMV_RUNNING;
    vm->fault = PRISMV_FAULT_NONE;
    /* ブートセクタ読み込み。 */
    if (disk == NULL || disk_size < 512 ||
        disk[510] != 0x55 || disk[511] != 0xAA) {
        vm->state = PRISMV_FAULT;
        vm->fault = PRISMV_FAULT_NO_BOOT;
        const char *msg = "No bootable disk image.\r\n";
        for (int i = 0; msg[i] != 0; i++) {
            screen_putc(vm, (uint8_t)msg[i]);
        }
        return vm->state;
    }
    for (int i = 0; i < 512; i++) {
        mem_write8(vm, 0x7C00u + (uint32_t)i, disk[i]);
    }
    vm->seg[PRISMV_CS] = 0;
    vm->seg_base[PRISMV_CS] = 0;
    vm->eip = 0x7C00u;
    return vm->state;
}

int prismv_run(prismv_vm *vm, uint32_t max_insns) {
    if (vm->state != PRISMV_RUNNING) {
        return vm->state;
    }
    uint32_t executed = 0;
    while (executed < max_insns) {
        if (vm->state != PRISMV_RUNNING) {
            break;
        }
        if (vm->blocked == 1) {
            break; /* キー入力待ち */
        }
        if (vm->blocked == 2) {
            /* HLT 待ち: IRQ が来れば起きる。 */
            if (deliver_irq(vm)) {
                vm->blocked = 0;
                continue;
            }
            break;
        }
        if (deliver_irq(vm)) {
            executed++;
            continue;
        }
        step(vm);
        executed++;
        /* タイマ: 命令数で決定的に刻む。 */
        if (++vm->insn_since_tick >= INSNS_PER_TICK) {
            vm->insn_since_tick = 0;
            vm->ticks++;
            vm->irq_pending |= 1u; /* IRQ0 */
            mem_write(vm, 0x46C, vm->ticks, 4);
        }
    }
    return vm->state;
}

/* ---- 付属デモゲスト ----
 *
 * 手書きの 16 ビットブートセクタ。画面出力 (int 10h と
 * 0xB8000 直接書き)、ディスク読み取り (int 13h で
 * 2 セクタ目)、キーボード入力 (int 16h エコー、q で
 * 終了)、シリアル出力を行い、最後に HLT する。
 * 以下のバイト列はこのソースのアセンブル結果:
 *
 *   bits 16 / org 0x7c00
 *   cli; xor ax,ax; mov ds,ax; mov es,ax; mov ss,ax
 *   mov sp,0x7c00; sti; cld; mov [bootdrv],dl
 *   mov si,msg1; call print
 *   mov ax,0xB800; mov es,ax; mov di,320; mov si,msg2
 *   mov ah,0x1F
 * .vga: lodsb; test al,al; jz .vgadone; stosw; jmp .vga
 * .vgadone: xor ax,ax; mov es,ax
 *   mov ah,2; mov al,1; mov ch,0; mov cl,2; mov dh,0
 *   mov dl,[bootdrv]; mov bx,0x7e00; int 0x13; jc .diskerr
 *   mov si,0x7e00; call print; jmp .keys
 * .diskerr: mov si,msgerr; call print
 * .keys: mov si,msg3; call print
 * .kloop: xor ah,ah; int 0x16; cmp al,'q'; je .done
 *   cmp al,13; je .nl; mov ah,0x0E; xor bh,bh; int 0x10
 *   jmp .kloop
 * .nl: mov si,crlf; call print; jmp .kloop
 * .done: mov si,msg4; call print
 *   mov dx,0x3F8; mov al,'P'; out dx,al
 *   mov al,'V'; out dx,al; mov al,10; out dx,al
 * .hang: hlt; jmp .hang
 * print: lodsb; test al,al; jz .ret
 *   mov ah,0x0E; xor bh,bh; int 0x10; jmp print
 * .ret: ret
 * msg1 "Prism-V demo guest booted.\r\n"
 * msg2 "VGA text memory write OK"
 * msg3 "Type keys (q = quit): "
 * msg4 "\r\nDemo guest done. Halting.\r\n"
 * msgerr "Disk read failed.\r\n"
 * crlf "\r\n", bootdrv db 0, 署名 0xAA55,
 * 2 セクタ目 "Sector 2 read via int 13h OK.\r\n"
 */
static const uint8_t demo_code[] = {
    0xFA, 0x31, 0xC0, 0x8E, 0xD8, 0x8E, 0xC0, 0x8E, 0xD0, 0xBC, 0x00, 0x7C,
    0xFB, 0xFC, 0x88, 0x16, 0x1B, 0x7D, 0xBE, 0x99, 0x7C, 0xE8, 0x73, 0x00,
    0xB8, 0x00, 0xB8, 0x8E, 0xC0, 0xBF, 0x80, 0x02, 0xBE, 0xB6, 0x7C, 0xB4,
    0x1F, 0xAC, 0x84, 0xC0, 0x74, 0x03, 0xAB, 0xEB, 0xF8, 0x31, 0xC0, 0x8E,
    0xC0, 0xB4, 0x02, 0xB0, 0x01, 0xB5, 0x00, 0xB1, 0x02, 0xB6, 0x00, 0x8A,
    0x16, 0x1B, 0x7D, 0xBB, 0x00, 0x7E, 0xCD, 0x13, 0x72, 0x08, 0xBE, 0x00,
    0x7E, 0xE8, 0x3F, 0x00, 0xEB, 0x06, 0xBE, 0x04, 0x7D, 0xE8, 0x37, 0x00,
    0xBE, 0xCF, 0x7C, 0xE8, 0x31, 0x00, 0x30, 0xE4, 0xCD, 0x16, 0x3C, 0x71,
    0x74, 0x14, 0x3C, 0x0D, 0x74, 0x08, 0xB4, 0x0E, 0x30, 0xFF, 0xCD, 0x10,
    0xEB, 0xEC, 0xBE, 0x18, 0x7D, 0xE8, 0x17, 0x00, 0xEB, 0xE4, 0xBE, 0xE6,
    0x7C, 0xE8, 0x0F, 0x00, 0xBA, 0xF8, 0x03, 0xB0, 0x50, 0xEE, 0xB0, 0x56,
    0xEE, 0xB0, 0x0A, 0xEE, 0xF4, 0xEB, 0xFD, 0xAC, 0x84, 0xC0, 0x74, 0x08,
    0xB4, 0x0E, 0x30, 0xFF, 0xCD, 0x10, 0xEB, 0xF3, 0xC3, 0x50, 0x72, 0x69,
    0x73, 0x6D, 0x2D, 0x56, 0x20, 0x64, 0x65, 0x6D, 0x6F, 0x20, 0x67, 0x75,
    0x65, 0x73, 0x74, 0x20, 0x62, 0x6F, 0x6F, 0x74, 0x65, 0x64, 0x2E, 0x0D,
    0x0A, 0x00, 0x56, 0x47, 0x41, 0x20, 0x74, 0x65, 0x78, 0x74, 0x20, 0x6D,
    0x65, 0x6D, 0x6F, 0x72, 0x79, 0x20, 0x77, 0x72, 0x69, 0x74, 0x65, 0x20,
    0x4F, 0x4B, 0x00, 0x54, 0x79, 0x70, 0x65, 0x20, 0x6B, 0x65, 0x79, 0x73,
    0x20, 0x28, 0x71, 0x20, 0x3D, 0x20, 0x71, 0x75, 0x69, 0x74, 0x29, 0x3A,
    0x20, 0x00, 0x0D, 0x0A, 0x44, 0x65, 0x6D, 0x6F, 0x20, 0x67, 0x75, 0x65,
    0x73, 0x74, 0x20, 0x64, 0x6F, 0x6E, 0x65, 0x2E, 0x20, 0x48, 0x61, 0x6C,
    0x74, 0x69, 0x6E, 0x67, 0x2E, 0x0D, 0x0A, 0x00, 0x44, 0x69, 0x73, 0x6B,
    0x20, 0x72, 0x65, 0x61, 0x64, 0x20, 0x66, 0x61, 0x69, 0x6C, 0x65, 0x64,
    0x2E, 0x0D, 0x0A, 0x00, 0x0D, 0x0A, 0x00, 0x00,
};

static const char demo_sector2[] =
    "Sector 2 read via int 13h OK.\r\n";

int prismv_demo_image(uint8_t *buf, uint32_t cap) {
    if (buf == NULL || cap < 1024) {
        return -1;
    }
    vm_memset(buf, 0, 1024);
    vm_memcpy(buf, demo_code, sizeof(demo_code));
    buf[510] = 0x55;
    buf[511] = 0xAA;
    vm_memcpy(buf + 512, demo_sector2,
              sizeof(demo_sector2) - 1);
    return 1024;
}
