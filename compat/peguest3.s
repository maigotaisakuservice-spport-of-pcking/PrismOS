/* PrismOS — PE ゲスト第 3 弾 (互換トラック段階 C1 の実証)。
 *
 * ローダー基盤の拡張を実機で確かめる:
 *   - 最小 TEB: gs 相対で Self (+0x30)、スタック範囲
 *     (+0x08/+0x10、SizeOfStackReserve 1 MB が反映される)、
 *     TLS 配列 (+0x58)、PEB への参照 (+0x60) を読む。
 *   - TLS: _tls_index が 0 に解決され、TLS 配列の
 *     スロット 0 が指すブロックにテンプレートが複写され、
 *     ゼロ埋め部分が 0 で、ブロックが書き込み可能な
 *     独立した複写であること。コールバックは段階 C2 で
 *     起動列が有効化され、エントリ前に実際に呼ばれる
 *     (このゲストでも呼ばれたことを確認する)。
 *   - PEB: ImageBase (+0x10)、プロセスパラメータ
 *     (+0x20) の ImagePathName、プロセスヒープ (+0x30)。
 *   - ヒープ: HeapAlloc / HeapFree (実解放と再利用) /
 *     HeapReAlloc (中身の保持) / HeapSize、無効な
 *     ポインタの解放が 0 で失敗すること。
 * 各検査は成功時に 1 行出し、失敗時は 41 以降の固有の
 * 終了コードで終わる。全て通れば ExitProcess(13)。
 * 配置は build-pe3-guest.py のリンカスクリプトと一致:
 *   .text = RVA 0x1000、.idata = RVA 0x2000、
 *   イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $56, %rsp
    mov $-11, %ecx              /* STD_OUTPUT_HANDLE */
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rbx              /* 標準出力ハンドル */

    lea msg_up(%rip), %rsi
    mov $msg_up_len, %ecx
    call print_msg

    /* ---- TEB ---- */
    movq %gs:0x30, %rax         /* TEB Self */
    cmp %rax, 0x30(%rax)        /* [TEB+0x30] == TEB 自身 */
    jne fail41
    movq %gs:0x08, %rax         /* StackBase */
    movq %gs:0x10, %rcx         /* StackLimit */
    cmp %rcx, %rax
    jbe fail42                  /* Base > Limit */
    mov %rax, %rdx
    sub %rcx, %rdx
    cmp $0x100000, %rdx         /* 予約 1 MB がそのまま範囲 */
    jne fail42
    cmp %rsp, %rcx
    ja fail42                   /* Limit <= rsp */
    cmp %rsp, %rax
    jbe fail42                  /* rsp < Base */
    movq %gs:0x58, %r12         /* TLS 配列 */
    test %r12, %r12
    jz fail43
    movq (%r12), %r13           /* スロット 0 = TLS ブロック */
    test %r13, %r13
    jz fail43
    lea msg_teb(%rip), %rsi
    mov $msg_teb_len, %ecx
    call print_msg

    /* ---- TLS ---- */
    cmpl $0, tls_index(%rip)    /* _tls_index は 0 に解決 */
    jne fail44
    lea tls_template(%rip), %rsi
    mov %r13, %rdi
    mov $16, %ecx
1:  movzbq (%rsi), %rax
    cmp %al, (%rdi)
    jne fail45                  /* テンプレート複写 */
    inc %rsi
    inc %rdi
    dec %ecx
    jnz 1b
    mov $8, %ecx
2:  cmpb $0, (%rdi)
    jne fail46                  /* ゼロ埋め */
    inc %rdi
    dec %ecx
    jnz 2b
    movl $0xDEADBEEF, (%r13)    /* ブロックへ書ける */
    cmpl $0xDEADBEEF, (%r13)
    jne fail47
    cmpl $0xDEADBEEF, tls_template(%rip)
    je fail47                   /* イメージ自体とは別物 */
    cmpq $1, cb_flag(%rip)      /* コールバック実行済み
                                 * (段階 C2 で有効化) */
    jne fail48
    lea msg_tls(%rip), %rsi
    mov $msg_tls_len, %ecx
    call print_msg

    /* ---- PEB ---- */
    movq %gs:0x60, %r14         /* PEB */
    test %r14, %r14
    jz fail49
    mov $0x140000000, %rax
    cmp %rax, 0x10(%r14)            /* ImageBase */
    jne fail49
    cmpq $0, 0x30(%r14)             /* ProcessHeap */
    je fail49
    movq 0x20(%r14), %r15           /* ProcessParameters */
    test %r15, %r15
    jz fail50
    cmpw $26, 0x60(%r15)            /* ImagePathName.Length */
    jne fail50
    movq 0x68(%r15), %rax           /* ImagePathName.Buffer */
    cmpw $'h', (%rax)
    jne fail50
    cmpw $'e', 2(%rax)
    jne fail50
    lea msg_peb(%rip), %rsi
    mov $msg_peb_len, %ecx
    call print_msg

    /* ---- ヒープ ---- */
    call *__imp_GetProcessHeap(%rip)
    test %rax, %rax
    jz fail51
    mov %rax, %r15              /* ヒープハンドル */
    mov %r15, %rcx
    xor %edx, %edx
    mov $100, %r8d
    call *__imp_HeapAlloc(%rip)
    test %rax, %rax
    jz fail52
    mov %rax, %r12              /* p1 */
    mov %r12, %rdi
    mov $100, %ecx
3:  movb $0x41, (%rdi)
    inc %rdi
    dec %ecx
    jnz 3b
    mov %r15, %rcx
    xor %edx, %edx
    mov $100, %r8d
    call *__imp_HeapAlloc(%rip)
    test %rax, %rax
    jz fail52
    mov %rax, %r13              /* p2 */
    cmp %r12, %r13
    jbe fail52                  /* p2 は p1 の後ろ */
    mov %r13, %rdi
    mov $100, %ecx
4:  movb $0x42, (%rdi)
    inc %rdi
    dec %ecx
    jnz 4b
    mov %r15, %rcx
    xor %edx, %edx
    mov %r13, %r8
    call *__imp_HeapSize(%rip)
    cmp $100, %rax
    jb fail53
    mov %r15, %rcx
    xor %edx, %edx
    mov %r12, %r8
    call *__imp_HeapFree(%rip)
    cmp $1, %rax
    jne fail54                  /* 実解放 */
    mov %r15, %rcx
    xor %edx, %edx
    mov $50, %r8d
    call *__imp_HeapAlloc(%rip)
    cmp %r12, %rax
    jne fail55                  /* 解放した場所が再利用される */
    mov %r15, %rcx
    xor %edx, %edx
    mov %r13, %r8
    mov $4000, %r9d
    call *__imp_HeapReAlloc(%rip)
    test %rax, %rax
    jz fail56
    mov %rax, %r13
    mov $100, %ecx
5:  cmpb $0x42, (%r13)
    jne fail56                  /* 拡大で中身が保たれる */
    inc %r13
    dec %ecx
    jnz 5b
    mov %r15, %rcx
    xor %edx, %edx
    mov $0x12345, %r8
    call *__imp_HeapFree(%rip)
    test %rax, %rax
    jnz fail57                  /* 無効な解放は 0 で失敗 */
    lea msg_heap(%rip), %rsi
    mov $msg_heap_len, %ecx
    call print_msg

    mov $13, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

/* WriteFile(rbx, rsi, rcx) の小さなラッパ。
 * 入力: rsi = 文字列、rcx = 長さ。 */
print_msg:
    sub $56, %rsp
    mov %rcx, %r8
    mov %rsi, %rdx
    mov %rbx, %rcx
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
    add $56, %rsp
    ret

/* TLS コールバック (段階 C2 の起動列でエントリ前に
 * 呼ばれる。フラグを立ててゲスト側の検査で確かめる)。 */
tls_cb:
    movq $1, cb_flag(%rip)
    ret

fail41:
    mov $41, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail42:
    mov $42, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail43:
    mov $43, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail44:
    mov $44, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail45:
    mov $45, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail46:
    mov $46, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail47:
    mov $47, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail48:
    mov $48, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail49:
    mov $49, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail50:
    mov $50, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail51:
    mov $51, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail52:
    mov $52, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail53:
    mov $53, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail54:
    mov $54, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail55:
    mov $55, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail56:
    mov $56, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail57:
    mov $57, %ecx
    call *__imp_ExitProcess(%rip)
    hlt

msg_up:
    .ascii "pe3: up\n"
    .set msg_up_len, . - msg_up
msg_teb:
    .ascii "teb ok\n"
    .set msg_teb_len, . - msg_teb
msg_tls:
    .ascii "tls ok\n"
    .set msg_tls_len, . - msg_tls
msg_peb:
    .ascii "peb ok\n"
    .set msg_peb_len, . - msg_peb
msg_heap:
    .ascii "heap ok\n"
    .set msg_heap_len, . - msg_heap

    /* ---- インポートと TLS (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* ディスクリプタ (1 DLL + 終端) */
    .org 0x00
    .long 0x2040                /* OriginalFirstThunk (ILT) */
    .long 0                     /* TimeDateStamp */
    .long 0                     /* ForwarderChain */
    .long 0x2480                /* Name */
    .long 0x2100                /* FirstThunk (IAT) */
    .org 0x14
    .long 0, 0, 0, 0, 0         /* 終端ディスクリプタ */
    /* ILT (0x2040) */
    .org 0x40
    .quad 0x21C0
    .quad 0x21E0
    .quad 0x2200
    .quad 0x2220
    .quad 0x2240
    .quad 0x2260
    .quad 0x2280
    .quad 0x22A0
    .quad 0
    /* IAT (0x2100) */
    .org 0x100
    .globl __imp_GetStdHandle
    .set __imp_GetStdHandle, 0x140002100
    .quad 0x21C0
    .globl __imp_WriteFile
    .set __imp_WriteFile, 0x140002108
    .quad 0x21E0
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002110
    .quad 0x2200
    .globl __imp_GetProcessHeap
    .set __imp_GetProcessHeap, 0x140002118
    .quad 0x2220
    .globl __imp_HeapAlloc
    .set __imp_HeapAlloc, 0x140002120
    .quad 0x2240
    .globl __imp_HeapFree
    .set __imp_HeapFree, 0x140002128
    .quad 0x2260
    .globl __imp_HeapReAlloc
    .set __imp_HeapReAlloc, 0x140002130
    .quad 0x2280
    .globl __imp_HeapSize
    .set __imp_HeapSize, 0x140002138
    .quad 0x22A0
    .quad 0
    /* hint/name (0x21C0 から 0x20 刻み) */
    .org 0x1C0
    .short 0
    .ascii "GetStdHandle"
    .byte 0
    .org 0x1E0
    .short 0
    .ascii "WriteFile"
    .byte 0
    .org 0x200
    .short 0
    .ascii "ExitProcess"
    .byte 0
    .org 0x220
    .short 0
    .ascii "GetProcessHeap"
    .byte 0
    .org 0x240
    .short 0
    .ascii "HeapAlloc"
    .byte 0
    .org 0x260
    .short 0
    .ascii "HeapFree"
    .byte 0
    .org 0x280
    .short 0
    .ascii "HeapReAlloc"
    .byte 0
    .org 0x2A0
    .short 0
    .ascii "HeapSize"
    .byte 0
    /* DLL 名 */
    .org 0x480
    .ascii "KERNEL32.dll"
    .byte 0
    /* 作業領域 */
    .org 0x4A0
    .globl written
written:
    .quad 0
    /* TLS ディレクトリ (RVA 0x2500)。
     * フィールドは仮想アドレスで書く。 */
    .org 0x500
    .globl tls_dir
tls_dir:
    .quad 0x140002540           /* StartAddressOfRawData */
    .quad 0x140002550           /* EndAddressOfRawData */
    .quad 0x140002560           /* AddressOfIndex */
    .quad 0x140002580           /* AddressOfCallBacks */
    .long 8                     /* SizeOfZeroFill */
    .long 0                     /* Characteristics */
    /* TLS テンプレート (RVA 0x2540、16 バイト) */
    .org 0x540
    .globl tls_template
tls_template:
    .ascii "PrismTLS-C1-1234"
    /* _tls_index (RVA 0x2560)。ローダーが 0 を書く前の
     * 初期値はセンチネル。 */
    .org 0x560
    .globl tls_index
tls_index:
    .long 0xFFFFFFFF
    /* TLS コールバック配列 (RVA 0x2580) */
    .org 0x580
    .quad tls_cb
    .quad 0
    /* コールバックが呼ばれたら立つフラグ */
    .org 0x5A0
    .globl cb_flag
cb_flag:
    .quad 0
