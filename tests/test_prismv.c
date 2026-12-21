/* PrismOS — Prism-V エミュレータのホストテスト。
 * 小さな手書きブートセクタを実際に実行し、命令・
 * フラグ・画面・キー・ディスク・隔離・プロテクト
 * モード遷移を期待値と照合する。 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "prismv.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

static uint8_t mem_buf[1024 * 1024];
static uint8_t disk_buf[64 * 1024];
static prismv_vm vm;

/* コードをブートセクタとして載せて起動する。 */
static void boot_code(const uint8_t *code, size_t n) {
    memset(disk_buf, 0, sizeof(disk_buf));
    memcpy(disk_buf, code, n);
    disk_buf[510] = 0x55;
    disk_buf[511] = 0xAA;
    prismv_init(&vm, mem_buf, sizeof(mem_buf),
                disk_buf, sizeof(disk_buf));
    prismv_reset(&vm);
}

static int screen_has(const char *needle) {
    char line[96];
    for (int row = 0; row < PRISMV_SCREEN_ROWS; row++) {
        prismv_screen_line(&vm, row, line, sizeof(line));
        if (strstr(line, needle) != NULL) {
            return 1;
        }
    }
    return 0;
}

int main(void) {
    /* MOV/ADD/CMP/JE: 2+3=5 なら 'Y' を出す。 */
    static const uint8_t t_alu[] = {
        0xB8, 0x02, 0x00,       /* mov ax,2 */
        0x83, 0xC0, 0x03,       /* add ax,3 */
        0x83, 0xF8, 0x05,       /* cmp ax,5 */
        0x75, 0x06,             /* jne +6 */
        0xB0, 'Y',              /* mov al,'Y' */
        0xEB, 0x02,             /* jmp +2 */
        0xB0, 'N',              /* mov al,'N' */
        0xB4, 0x0E, 0xCD, 0x10, /* int 10h */
        0xF4,                   /* hlt (IF=0 なので停止) */
    };
    boot_code(t_alu, sizeof(t_alu));
    check(vm.state == PRISMV_RUNNING, "alu boot running");
    prismv_run(&vm, 10000);
    check(vm.state == PRISMV_HALTED, "alu halted");
    check(screen_has("Y"), "alu 2+3=5 prints Y");
    check(vm.regs[PRISMV_EAX] == ('Y' | (0x0E << 8)),
          "alu eax value");

    /* スタックと CALL/RET、シフト、乗除算。 */
    static const uint8_t t_stack[] = {
        0x31, 0xC0, 0x8E, 0xD0, 0xBC, 0x00, 0x7C, /* ss:sp */
        0xB8, 0x07, 0x00,       /* mov ax,7 */
        0xE8, 0x10, 0x00,       /* call +16 */
        0x83, 0xF8, 0x2A,       /* cmp ax,42 */
        0x75, 0x06,             /* jne */
        0xB0, 'S', 0xEB, 0x02, 0xB0, 'X',
        0xB4, 0x0E, 0xCD, 0x10, 0xF4,
        /* sub: ax = ax*6 (shl+add) */
        0x89, 0xC3,             /* mov bx,ax */
        0xD1, 0xE0,             /* shl ax,1 */
        0xD1, 0xE0,             /* shl ax,1 */
        0x01, 0xD8,             /* add ax,bx */
        0x01, 0xD8,             /* add ax,bx -> 7*6 */
        0xC3,                   /* ret */
    };
    boot_code(t_stack, sizeof(t_stack));
    prismv_run(&vm, 10000);
    check(screen_has("S"), "call/shift 7*6=42");

    /* 文字列命令 REP MOVSB で画面へ直接書く。 */
    static const uint8_t t_string[] = {
        0x31, 0xC0, 0x8E, 0xD8, /* ds=0 */
        0xB8, 0x00, 0xB8, 0x8E, 0xC0, /* es=0xB800 */
        0xFC,                   /* cld */
        0xBE, 0x15, 0x7C,       /* mov si,0x7c15 */
        0x31, 0xFF,             /* xor di,di */
        0xB9, 0x06, 0x00,       /* mov cx,6 */
        0xF3, 0xA4,             /* rep movsb */
        0xF4,
        'H', 0x1F, 'i', 0x1F, '!', 0x1F,
    };
    boot_code(t_string, sizeof(t_string));
    prismv_run(&vm, 10000);
    check(screen_has("Hi!"), "rep movsb to VGA text");

    /* 32 ビット演算 (0x66) と 0x67 アドレス指定。 */
    static const uint8_t t_32[] = {
        0x66, 0xB8, 0x00, 0x00, 0x01, 0x00, /* mov eax,65536 */
        0x66, 0x83, 0xC0, 0x01,             /* add eax,1 */
        0x66, 0x3D, 0x01, 0x00, 0x01, 0x00, /* cmp eax,65537 */
        0x75, 0x06,
        0xB0, 'T', 0xEB, 0x02, 0xB0, 'X',
        0xB4, 0x0E, 0xCD, 0x10, 0xF4,
    };
    boot_code(t_32, sizeof(t_32));
    prismv_run(&vm, 10000);
    check(screen_has("T"), "32-bit operand prefix");

    /* 未対応命令はフォルトで止まる (推測実行しない)。 */
    static const uint8_t t_bad[] = {0x82, 0xF4};
    boot_code(t_bad, sizeof(t_bad));
    prismv_run(&vm, 100);
    check(vm.state == PRISMV_FAULT &&
              vm.fault == PRISMV_FAULT_OPCODE,
          "unsupported opcode faults");

    /* 署名の無いイメージは起動失敗。 */
    memset(disk_buf, 0, sizeof(disk_buf));
    prismv_init(&vm, mem_buf, sizeof(mem_buf),
                disk_buf, sizeof(disk_buf));
    check(prismv_reset(&vm) == PRISMV_FAULT &&
              vm.fault == PRISMV_FAULT_NO_BOOT,
          "no boot signature faults");

    /* 隔離: ゲストメモリ範囲外への書き込みは捨てられ、
     * 数えられる。ホスト側バッファ外は触らない。 */
    static const uint8_t t_iso[] = {
        0xB8, 0xFF, 0xFF,       /* mov ax,0xFFFF */
        0x8E, 0xD8,             /* mov ds,ax (base 0xF0000) */
        0xC6, 0x06, 0xFF, 0xFF, 0x41, /* mov [0xFFFF],0x41
                                       -> 0xFFFFF 範囲外 */
        0xB0, 'I', 0xB4, 0x0E, 0xCD, 0x10,
        0xF4,
    };
    boot_code(t_iso, sizeof(t_iso));
    prismv_run(&vm, 10000);
    check(vm.mem_faults > 0, "out-of-range write counted");
    check(screen_has("I"), "guest survives oob write");

    /* プロテクトモード: GDT を置き、CR0.PE を立て、
     * 32 ビットコードセグメントへ遠ジャンプして
     * 'P' をシリアルへ出す。 */
    static const uint8_t t_pm[] = {
        0xFA,                   /* cli */
        0x31, 0xC0, 0x8E, 0xD8, 0x8E, 0xC0, 0x8E, 0xD0,
        0xBC, 0x00, 0x7C,
        /* lgdt [0x7c26] */
        0x0F, 0x01, 0x16, 0x26, 0x7C,
        /* mov eax,cr0 / or eax,1 / mov cr0,eax */
        0x0F, 0x20, 0xC0,
        0x66, 0x83, 0xC8, 0x01,
        0x0F, 0x22, 0xC0,
        /* jmp far 0x08:0x7c40 */
        0xEA, 0x40, 0x7C, 0x08, 0x00,
        0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
        /* 0x7c26: gdtr (limit 23, base 0x7c2e) */
        0x17, 0x00, 0x2E, 0x7C, 0x00, 0x00,
        0x90, 0x90,
        /* 0x7c38: GDT null, code32, data32 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0x00, 0x00, 0x00, 0x9A, 0xCF, 0x00,
        0xFF, 0xFF, 0x00, 0x00, 0x00, 0x92, 0xCF, 0x00,
        /* 0x7c50... 実際は 0x7c40 から 16 バイトずれる。
         * 下の配置で 0x7c40 に来るよう調整済み。 */
    };
    /* 上の配置は手計算がずれやすいので、実行前に
     * ジャンプ先を実位置へ書き換える。 */
    {
        uint8_t code[256];
        memset(code, 0x90, sizeof(code));
        memcpy(code, t_pm, sizeof(t_pm));
        /* 32 ビットコード: mov dx,0x3F8; mov al,'P';
         * out dx,al; hlt; jmp $ */
        static const uint8_t pm_code[] = {
            0xBA, 0xF8, 0x03, 0x00, 0x00,
            0xB0, 'P', 0xEE, 0xF4, 0xEB, 0xFD,
        };
        size_t pm_off = 0x60;
        memcpy(code + pm_off, pm_code, sizeof(pm_code));
        /* far jump のオフセット欄 (0x1B) を実位置へ。 */
        uint32_t target = 0x7C00u + (uint32_t)pm_off;
        code[0x1C] = (uint8_t)target;
        code[0x1D] = (uint8_t)(target >> 8);
        boot_code(code, sizeof(code));
        prismv_run(&vm, 100000);
        char ser[16];
        int n = prismv_serial_read(&vm, ser, sizeof(ser) - 1);
        ser[n > 0 ? n : 0] = '\0';
        check(strstr(ser, "P") != NULL,
              "protected mode far jump + serial");
        check(vm.seg32[PRISMV_CS] == 1,
              "32-bit code segment active");
    }

    /* ページング有効化はフォルト (黙って無視しない)。 */
    static const uint8_t t_pg[] = {
        0x0F, 0x20, 0xC0,                   /* mov eax,cr0 */
        0x66, 0x0D, 0x00, 0x00, 0x00, 0x80, /* or eax,PG */
        0x0F, 0x22, 0xC0,                   /* mov cr0,eax */
        0xF4,
    };
    boot_code(t_pg, sizeof(t_pg));
    prismv_run(&vm, 1000);
    check(vm.state == PRISMV_FAULT &&
              vm.fault == PRISMV_FAULT_PAGING,
          "paging attempt faults");

    /* 付属デモゲスト: 起動・画面・ディスク・キー・
     * シリアル・停止まで通しで確かめる。 */
    {
        static uint8_t demo[4096];
        int img = prismv_demo_image(demo, sizeof(demo));
        check(img == 1024, "demo image size");
        check(demo[510] == 0x55 && demo[511] == 0xAA,
              "demo boot signature");
        prismv_init(&vm, mem_buf, sizeof(mem_buf),
                    demo, (uint32_t)img);
        check(prismv_reset(&vm) == PRISMV_RUNNING,
              "demo boots");
        prismv_run(&vm, 1000000);
        check(screen_has("Prism-V demo guest booted."),
              "demo int10h output");
        check(screen_has("VGA text memory write OK"),
              "demo VGA direct write");
        check(screen_has("Sector 2 read via int 13h OK."),
              "demo int13h sector read");
        check(screen_has("Type keys (q = quit):"),
              "demo key prompt");
        check(vm.blocked == 1, "demo waits for key");
        prismv_key(&vm, 'a', 0x1E);
        prismv_run(&vm, 100000);
        check(screen_has("Type keys (q = quit): a"),
              "demo echoes key");
        prismv_key(&vm, 'q', 0x10);
        prismv_run(&vm, 100000);
        check(screen_has("Demo guest done. Halting."),
              "demo quits on q");
        char ser[32];
        int n = prismv_serial_read(&vm, ser, sizeof(ser) - 1);
        ser[n > 0 ? n : 0] = '\0';
        check(strcmp(ser, "PV\n") == 0, "demo serial output");
        /* HLT ループ: 割り込み待ちで止まっている。 */
        prismv_run(&vm, 100000);
        check(vm.state == PRISMV_RUNNING && vm.blocked == 2,
              "demo hlt waits");
    }

    /* 速度の実測 (報告用。合否には使わない)。
     * ループ命令を 2,000 万回実行する。 */
    {
        static const uint8_t t_loop[] = {
            0x66, 0xB9, 0x00, 0x00, 0x00, 0x01, /* mov ecx,
                                                   0x1000000 */
            0x66, 0x49,                         /* dec ecx */
            0x75, 0xFC,                         /* jne -4 */
            0xF4,
        };
        boot_code(t_loop, sizeof(t_loop));
        clock_t t0 = clock();
        while (vm.state == PRISMV_RUNNING) {
            prismv_run(&vm, 1000000);
        }
        clock_t t1 = clock();
        double sec = (double)(t1 - t0) / CLOCKS_PER_SEC;
        printf("prismv speed: %llu insns in %.3f s "
               "(%.1f M insns/s)\n",
               (unsigned long long)vm.insns, sec,
               sec > 0 ? (double)vm.insns / sec / 1e6 : 0.0);
        check(vm.state == PRISMV_HALTED, "loop finishes");
    }

    printf("test_prismv: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
