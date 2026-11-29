/* PrismOS — PE ゲスト第 4 弾 (互換トラック段階 C2 の実証)。
 *
 * CRT 起動列と msvcrt ホスト実装を実機で確かめる:
 *   - TLS コールバックがエントリ前に 2 つとも呼ばれ、
 *     引数 (hModule = イメージベース、理由 = 1) が正しく、
 *     コールバック内から WriteFile で出力できること。
 *   - mainCRTStartup 相当の列: __getmainargs (argc /
 *     argv / envp の形)、_initterm_e と _initterm
 *     (初期化関数が実際に呼ばれること)。
 *   - msvcrt 本体: printf、malloc / free、fopen /
 *     fprintf / fclose / fgets (書いて読み戻す)。
 *   - SSE 探査: pxor / movq が通れば "sse ok" を出す
 *     (この層で浮動小数点命令が使えるかの実測)。
 *   - atexit が exit(23) で LIFO に走り、終了コード
 *     23 が保たれること。
 * 失敗時は 41 以降の固有の終了コードで終わる。
 * 配置は build-pe4-guest.py のリンカスクリプトと一致:
 *   .text = RVA 0x1000、.idata = RVA 0x2000、
 *   イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $56, %rsp
    mov $-11, %ecx              /* STD_OUTPUT_HANDLE */
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rbx              /* 標準出力ハンドル */
    mov %rax, stdout_h(%rip)

    lea msg_up(%rip), %rsi
    mov $msg_up_len, %ecx
    call print_msg

    /* ---- TLS コールバックの事後確認 ---- */
    cmpq $1, cb1_flag(%rip)
    jne fail41
    cmpq $1, cb2_flag(%rip)
    jne fail42
    mov $0x140000000, %rax
    cmp %rax, cb1_hmod(%rip)
    jne fail43
    cmpq $1, cb1_reason(%rip)
    jne fail43

    /* ---- __getmainargs ---- */
    lea argc_out(%rip), %rcx
    lea argv_out(%rip), %rdx
    lea envp_out(%rip), %r8
    xor %r9d, %r9d              /* ワイルドカード展開なし */
    movq $0, 32(%rsp)           /* startupinfo = NULL */
    call *__imp___getmainargs(%rip)
    test %eax, %eax
    jnz fail44
    cmpl $1, argc_out(%rip)
    jl fail44
    movq argv_out(%rip), %rax
    movslq argc_out(%rip), %rcx
    cmpq $0, (%rax, %rcx, 8)    /* argv[argc] == NULL */
    jne fail44

    /* ---- _initterm_e / _initterm ---- */
    lea init_table(%rip), %rcx
    lea init_table + 16(%rip), %rdx
    call *__imp__initterm_e(%rip)
    test %eax, %eax
    jnz fail45
    cmpq $1, init_flag(%rip)
    jne fail45
    lea init2_table(%rip), %rcx
    lea init2_table + 16(%rip), %rdx
    call *__imp__initterm(%rip)
    cmpq $1, init2_flag(%rip)
    jne fail46

    /* ---- printf ---- */
    lea fmt_printf(%rip), %rcx
    mov $42, %edx
    lea str_ok(%rip), %r8
    call *__imp_printf(%rip)
    test %eax, %eax
    js fail47

    /* ---- malloc / free ---- */
    mov $32, %ecx
    call *__imp_malloc(%rip)
    test %rax, %rax
    jz fail48
    mov %rax, %r12
    movabs $0x4847464544434241, %rax /* "ABCDEFGH" */
    mov %rax, (%r12)
    cmp %rax, (%r12)
    jne fail48
    mov %r12, %rcx
    call *__imp_free(%rip)

    /* ---- stdio ファイル往復 ---- */
    lea fname(%rip), %rcx
    lea mode_w(%rip), %rdx
    call *__imp_fopen(%rip)
    test %rax, %rax
    jz fail49
    mov %rax, %r12
    mov %r12, %rcx
    lea fmt_file(%rip), %rdx
    mov $7, %r8d
    call *__imp_fprintf(%rip)
    test %eax, %eax
    js fail50
    mov %r12, %rcx
    call *__imp_fclose(%rip)
    test %eax, %eax
    jnz fail51
    lea fname(%rip), %rcx
    lea mode_r(%rip), %rdx
    call *__imp_fopen(%rip)
    test %rax, %rax
    jz fail52
    mov %rax, %r12
    lea fgets_buf(%rip), %rcx
    mov $128, %edx
    mov %r12, %r8
    call *__imp_fgets(%rip)
    lea fgets_buf(%rip), %rcx
    cmp %rcx, %rax
    jne fail52
    lea fgets_buf(%rip), %rsi
    lea expect_file(%rip), %rdi
    mov $11, %ecx
1:  movzbq (%rsi), %rax
    cmp %al, (%rdi)
    jne fail53
    inc %rsi
    inc %rdi
    dec %ecx
    jnz 1b
    mov %r12, %rcx
    call *__imp_fclose(%rip)

    /* ---- SSE 探査 ---- */
    pxor %xmm0, %xmm0
    movq %xmm0, %rax
    lea msg_sse(%rip), %rsi
    mov $msg_sse_len, %ecx
    call print_msg

    /* ---- atexit + exit(23) ---- */
    lea atexit_handler(%rip), %rcx
    call *__imp_atexit(%rip)
    test %eax, %eax
    jnz fail54
    lea msg_done(%rip), %rcx
    call *__imp_printf(%rip)
    mov $23, %ecx
    call *__imp_exit(%rip)
1:  hlt
    jmp 1b

/* WriteFile(rbx, rsi, rcx) の小さなラッパ。 */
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

/* TLS コールバック 1: 引数を記録し、WriteFile で出す。 */
tls_cb1:
    movq %rcx, cb1_hmod(%rip)
    movq %rdx, cb1_reason(%rip)
    movq $1, cb1_flag(%rip)
    sub $56, %rsp
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rcx
    lea msg_cb1(%rip), %rdx
    mov $msg_cb1_len, %r8d
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
    add $56, %rsp
    ret

/* TLS コールバック 2: フラグを立てて出す。 */
tls_cb2:
    movq $1, cb2_flag(%rip)
    sub $56, %rsp
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rcx
    lea msg_cb2(%rip), %rdx
    mov $msg_cb2_len, %r8d
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
    add $56, %rsp
    ret

/* _initterm_e から呼ばれる初期化関数。 */
init_fn:
    movq $1, init_flag(%rip)
    xor %eax, %eax
    ret

/* _initterm から呼ばれる初期化関数。 */
init2_fn:
    movq $1, init2_flag(%rip)
    ret

/* exit(23) のときに走る終了ハンドラ。 */
atexit_handler:
    sub $56, %rsp
    mov stdout_h(%rip), %rcx
    lea msg_atexit(%rip), %rdx
    mov $msg_atexit_len, %r8d
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
    add $56, %rsp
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

msg_cb1:
    .ascii "tls cb1\n"
    .set msg_cb1_len, . - msg_cb1
msg_cb2:
    .ascii "tls cb2\n"
    .set msg_cb2_len, . - msg_cb2
msg_up:
    .ascii "crt: up\n"
    .set msg_up_len, . - msg_up
msg_sse:
    .ascii "sse ok\n"
    .set msg_sse_len, . - msg_sse
msg_atexit:
    .ascii "atexit ok\n"
    .set msg_atexit_len, . - msg_atexit
fmt_printf:
    .asciz "crt printf %d %s\n"
str_ok:
    .asciz "ok"
fname:
    .asciz "crtout.txt"
mode_w:
    .asciz "w"
mode_r:
    .asciz "r"
fmt_file:
    .asciz "crt file %d\n"
expect_file:
    .ascii "crt file 7\n"
msg_done:
    .asciz "crt main done\n"

    /* ---- インポートと TLS (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* ディスクリプタ (2 DLL + 終端) */
    .org 0x00
    .long 0x2100                /* KERNEL32 ILT */
    .long 0
    .long 0
    .long 0x2600                /* KERNEL32 名 */
    .long 0x2180                /* KERNEL32 IAT */
    .org 0x14
    .long 0x2280                /* msvcrt ILT */
    .long 0
    .long 0
    .long 0x2620                /* msvcrt 名 */
    .long 0x2300                /* msvcrt IAT */
    .org 0x28
    .long 0, 0, 0, 0, 0         /* 終端ディスクリプタ */
    /* KERNEL32 ILT (0x2100) */
    .org 0x100
    .quad 0x2400
    .quad 0x2420
    .quad 0x2440
    .quad 0
    /* KERNEL32 IAT (0x2180) */
    .org 0x180
    .globl __imp_GetStdHandle
    .set __imp_GetStdHandle, 0x140002180
    .quad 0x2400
    .globl __imp_WriteFile
    .set __imp_WriteFile, 0x140002188
    .quad 0x2420
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002190
    .quad 0x2440
    .quad 0
    /* msvcrt ILT (0x2280) */
    .org 0x280
    .quad 0x2460
    .quad 0x2480
    .quad 0x24A0
    .quad 0x24C0
    .quad 0x24E0
    .quad 0x2500
    .quad 0x2520
    .quad 0x2540
    .quad 0x2560
    .quad 0x2580
    .quad 0x25A0
    .quad 0x25C0
    .quad 0
    /* msvcrt IAT (0x2300) */
    .org 0x300
    .globl __imp___getmainargs
    .set __imp___getmainargs, 0x140002300
    .quad 0x2460
    .globl __imp__initterm_e
    .set __imp__initterm_e, 0x140002308
    .quad 0x2480
    .globl __imp__initterm
    .set __imp__initterm, 0x140002310
    .quad 0x24A0
    .globl __imp_printf
    .set __imp_printf, 0x140002318
    .quad 0x24C0
    .globl __imp_malloc
    .set __imp_malloc, 0x140002320
    .quad 0x24E0
    .globl __imp_free
    .set __imp_free, 0x140002328
    .quad 0x2500
    .globl __imp_fopen
    .set __imp_fopen, 0x140002330
    .quad 0x2520
    .globl __imp_fprintf
    .set __imp_fprintf, 0x140002338
    .quad 0x2540
    .globl __imp_fclose
    .set __imp_fclose, 0x140002340
    .quad 0x2560
    .globl __imp_fgets
    .set __imp_fgets, 0x140002348
    .quad 0x2580
    .globl __imp_atexit
    .set __imp_atexit, 0x140002350
    .quad 0x25A0
    .globl __imp_exit
    .set __imp_exit, 0x140002358
    .quad 0x25C0
    .quad 0
    /* hint/name (0x2400 から 0x20 刻み) */
    .org 0x400
    .short 0
    .ascii "GetStdHandle"
    .byte 0
    .org 0x420
    .short 0
    .ascii "WriteFile"
    .byte 0
    .org 0x440
    .short 0
    .ascii "ExitProcess"
    .byte 0
    .org 0x460
    .short 0
    .ascii "__getmainargs"
    .byte 0
    .org 0x480
    .short 0
    .ascii "_initterm_e"
    .byte 0
    .org 0x4A0
    .short 0
    .ascii "_initterm"
    .byte 0
    .org 0x4C0
    .short 0
    .ascii "printf"
    .byte 0
    .org 0x4E0
    .short 0
    .ascii "malloc"
    .byte 0
    .org 0x500
    .short 0
    .ascii "free"
    .byte 0
    .org 0x520
    .short 0
    .ascii "fopen"
    .byte 0
    .org 0x540
    .short 0
    .ascii "fprintf"
    .byte 0
    .org 0x560
    .short 0
    .ascii "fclose"
    .byte 0
    .org 0x580
    .short 0
    .ascii "fgets"
    .byte 0
    .org 0x5A0
    .short 0
    .ascii "atexit"
    .byte 0
    .org 0x5C0
    .short 0
    .ascii "exit"
    .byte 0
    /* DLL 名 */
    .org 0x600
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0x620
    .ascii "msvcrt.dll"
    .byte 0
    /* TLS ディレクトリ (RVA 0x2800) */
    .org 0x800
    .globl tls_dir
tls_dir:
    .quad 0x140002840           /* StartAddressOfRawData */
    .quad 0x140002848           /* EndAddressOfRawData */
    .quad 0x140002860           /* AddressOfIndex */
    .quad 0x140002880           /* AddressOfCallBacks */
    .long 8                     /* SizeOfZeroFill */
    .long 0                     /* Characteristics */
    /* TLS テンプレート (RVA 0x2840、8 バイト) */
    .org 0x840
    .globl tls_template
tls_template:
    .ascii "C2TLS!!"
    .byte 0
    /* _tls_index (RVA 0x2860) */
    .org 0x860
    .globl tls_index
tls_index:
    .long 0xFFFFFFFF
    /* TLS コールバック配列 (RVA 0x2880) */
    .org 0x880
    .quad tls_cb1
    .quad tls_cb2
    .quad 0
    /* 作業領域 */
    .org 0x900
    .globl written
written:
    .quad 0
    .globl stdout_h
stdout_h:
    .quad 0
    .globl argc_out
argc_out:
    .long 0
    .long 0
    .globl argv_out
argv_out:
    .quad 0
    .globl envp_out
envp_out:
    .quad 0
    .globl cb1_flag
cb1_flag:
    .quad 0
    .globl cb2_flag
cb2_flag:
    .quad 0
    .globl cb1_hmod
cb1_hmod:
    .quad 0
    .globl cb1_reason
cb1_reason:
    .quad 0
    .globl init_flag
init_flag:
    .quad 0
    .globl init2_flag
init2_flag:
    .quad 0
    .globl init_table
init_table:
    .quad init_fn
    .quad 0
    .globl init2_table
init2_table:
    .quad init2_fn
    .quad 0
    .globl fgets_buf
fgets_buf:
    .org 0xA00
