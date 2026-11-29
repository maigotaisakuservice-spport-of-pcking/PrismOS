/* PrismOS — PE ゲスト第 6 弾 (互換トラック段階 C3 の実証)。
 *
 * UCRT 風の分割インポートと動的解決を実機で確かめる:
 *   - api-ms-win-crt-* 群 (runtime / stdio / heap /
 *     string / environment / time) と VCRUNTIME140.dll
 *     からのインポートが、C2 の CRT 実装へ振り分け
 *     られて起動列を通ること。
 *   - UCRT 風の起動列: _set_app_type →
 *     _configure_narrow_argv →
 *     _initialize_narrow_environment → __p__environ /
 *     __p___argc / __p___argv / __p___wargv の実体
 *     への書き込み → _initterm_e / _initterm →
 *     _crt_atexit。
 *   - __acrt_iob_func + __stdio_common_vfprintf で
 *     実際に出力できること。
 *   - VCRUNTIME140 の memcpy と __security_cookie /
 *     __security_check_cookie の照合。
 *   - _tzset 後に __tzname[0] が "UTC" を指すこと。
 *   - LoadLibraryA / GetProcAddress (ホスト DLL のみ)
 *     経由の呼び出しが、インポート経由と同じ結果を
 *     返すこと。
 * 成功時は exit(29)。失敗時は 61 以降の固有コード。
 * 配置は build-pe6-guest.py と一致:
 *   .text = RVA 0x1000、.idata = RVA 0x2000、
 *   イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $72, %rsp
    mov $-11, %ecx              /* STD_OUTPUT_HANDLE */
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rbx              /* 標準出力ハンドル */
    mov %rax, stdout_h(%rip)

    lea msg_up(%rip), %rsi
    mov $msg_up_len, %ecx
    call print_msg

    /* ---- UCRT 風の起動列 ---- */
    xor %ecx, %ecx              /* _crt_app_type: コンソール */
    call *__imp__set_app_type(%rip)
    xor %ecx, %ecx              /* _crt_argv_no_arguments */
    call *__imp__configure_narrow_argv(%rip)
    test %eax, %eax
    jnz fail61
    call *__imp__initialize_narrow_environment(%rip)
    test %eax, %eax
    jnz fail62
    call *__imp___p__environ(%rip)
    test %rax, %rax
    jz fail63
    cmpq $0, (%rax)             /* _environ は配列を指す */
    je fail63
    /* argc / argv / wargv の実体へ書き込む。 */
    call *__imp___p___argc(%rip)
    test %rax, %rax
    jz fail64
    mov %rax, %r12              /* int* __argc */
    movl $1, (%r12)
    call *__imp___p___argv(%rip)
    test %rax, %rax
    jz fail64
    lea my_argv(%rip), %rcx
    mov %rcx, (%rax)            /* *__argv = my_argv */
    call *__imp___p___wargv(%rip)
    test %rax, %rax
    jz fail64
    lea my_wargv(%rip), %rcx
    mov %rcx, (%rax)            /* *__wargv = my_wargv */
    cmpl $1, (%r12)             /* 書き込んだ argc が読める */
    jne fail64

    /* ---- _initterm_e / _initterm ---- */
    lea init_table(%rip), %rcx
    lea init_table + 16(%rip), %rdx
    call *__imp__initterm_e(%rip)
    test %eax, %eax
    jnz fail65
    cmpq $1, init_flag(%rip)
    jne fail65
    lea init2_table(%rip), %rcx
    lea init2_table + 16(%rip), %rdx
    call *__imp__initterm(%rip)
    cmpq $1, init2_flag(%rip)
    jne fail66

    /* ---- _crt_atexit ---- */
    lea atexit_handler(%rip), %rcx
    call *__imp__crt_atexit(%rip)
    test %eax, %eax
    jnz fail67

    /* ---- __stdio_common_vfprintf ---- */
    mov $1, %ecx                /* stdout の番号 */
    call *__imp___acrt_iob_func(%rip)
    test %rax, %rax
    jz fail68
    mov %rax, %r12              /* FILE* (stdout) */
    /* va_list スロット列をスタックに作る。 */
    movq $42, 40(%rsp)
    lea str_ok(%rip), %rax
    movq %rax, 48(%rsp)
    xor %ecx, %ecx              /* options = 0 */
    mov %r12, %rdx              /* stream */
    lea fmt_stdio(%rip), %r8    /* format */
    xor %r9d, %r9d              /* locale = NULL */
    lea 40(%rsp), %rax
    movq %rax, 32(%rsp)         /* 第 5 引数 = va_list */
    call *__imp___stdio_common_vfprintf(%rip)
    cmp $17, %eax               /* "ucrt stdio 42 ok\n" */
    jne fail69

    /* ---- heap + VCRUNTIME memcpy + string strlen ---- */
    mov $32, %ecx
    call *__imp_malloc(%rip)
    test %rax, %rax
    jz fail70
    mov %rax, %r12
    mov %r12, %rcx              /* dest */
    lea str_src(%rip), %rdx     /* src */
    mov $9, %r8d                /* "copy-ok!\0" */
    call *__imp_memcpy(%rip)
    cmp %r12, %rax
    jne fail70
    mov %r12, %rcx
    call *__imp_strlen(%rip)
    cmp $8, %rax
    jne fail71
    mov %r12, %rcx
    call *__imp_free(%rip)

    /* ---- セキュリティクッキー ---- */
    mov __imp___security_cookie(%rip), %rax
    test %rax, %rax
    jz fail72
    mov (%rax), %rcx            /* クッキー実体の値 */
    test %rcx, %rcx
    jz fail72
    call *__imp___security_check_cookie(%rip)
    /* 一致したので生きて戻ってくる。 */

    /* ---- _tzset と __tzname ---- */
    call *__imp__tzset(%rip)
    mov __imp___tzname(%rip), %rax
    test %rax, %rax
    jz fail73
    mov (%rax), %rsi            /* _tzname[0] */
    test %rsi, %rsi
    jz fail73
    lea expect_utc(%rip), %rdi
    mov $3, %ecx
1:  movzbq (%rsi), %rax
    cmp %al, (%rdi)
    jne fail73
    inc %rsi
    inc %rdi
    dec %ecx
    jnz 1b

    /* ---- 動的解決: インポート経由と一致すること ---- */
    lea dll_ucrtbase(%rip), %rcx
    call *__imp_LoadLibraryA(%rip)
    test %rax, %rax
    jz fail74
    mov %rax, %r12              /* ucrtbase の擬似ハンドル */
    mov %r12, %rcx
    lea fn_strlen(%rip), %rdx
    call *__imp_GetProcAddress(%rip)
    test %rax, %rax
    jz fail75
    mov %rax, %r13              /* 動的 strlen */
    lea str_dyn(%rip), %rcx
    call *%r13
    cmp $7, %rax
    jne fail76
    lea str_dyn(%rip), %rcx
    call *__imp_strlen(%rip)    /* インポート経由 */
    cmp $7, %rax
    jne fail76
    /* KERNEL32 の GetStdHandle も動的に取る。 */
    lea dll_kernel32(%rip), %rcx
    call *__imp_LoadLibraryA(%rip)
    test %rax, %rax
    jz fail74
    mov %rax, %rcx
    lea fn_getstd(%rip), %rdx
    call *__imp_GetProcAddress(%rip)
    test %rax, %rax
    jz fail75
    mov $-11, %ecx
    call *%rax
    cmp %rbx, %rax              /* インポート経由と同値 */
    jne fail77
    mov %r12, %rcx
    call *__imp_FreeLibrary(%rip)
    cmp $1, %eax
    jne fail78

    lea msg_done(%rip), %rsi
    mov $msg_done_len, %ecx
    call print_msg

    mov $29, %ecx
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

init_fn:
    movq $1, init_flag(%rip)
    xor %eax, %eax
    ret

init2_fn:
    movq $1, init2_flag(%rip)
    ret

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

fail61:
    mov $61, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail62:
    mov $62, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail63:
    mov $63, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail64:
    mov $64, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail65:
    mov $65, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail66:
    mov $66, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail67:
    mov $67, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail68:
    mov $68, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail69:
    mov $69, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail70:
    mov $70, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail71:
    mov $71, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail72:
    mov $72, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail73:
    mov $73, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail74:
    mov $74, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail75:
    mov $75, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail76:
    mov $76, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail77:
    mov $77, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail78:
    mov $78, %ecx
    call *__imp_ExitProcess(%rip)
    hlt

msg_up:
    .ascii "ucrt: up\n"
    .set msg_up_len, . - msg_up
msg_done:
    .ascii "ucrt main done\n"
    .set msg_done_len, . - msg_done
msg_atexit:
    .ascii "ucrt atexit ok\n"
    .set msg_atexit_len, . - msg_atexit
fmt_stdio:
    .asciz "ucrt stdio %d %s\n"
str_ok:
    .asciz "ok"
str_src:
    .asciz "copy-ok!"
str_dyn:
    .asciz "dynamic"
expect_utc:
    .ascii "UTC"
dll_ucrtbase:
    .asciz "ucrtbase.dll"
dll_kernel32:
    .asciz "KERNEL32.dll"
fn_strlen:
    .asciz "strlen"
fn_getstd:
    .asciz "GetStdHandle"
prog_name:
    .asciz "ucrt-pe.exe"
wprog_name:
    .short 'u','c','r','t','-','p','e','.','e','x','e',0

    /* ---- インポート (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* ディスクリプタ (8 DLL + 終端、各 20 バイト) */
    .org 0x0
    .long 0x2100                /* KERNEL32 ILT */
    .long 0
    .long 0
    .long 0x2900                /* KERNEL32 名 */
    .long 0x2300                /* KERNEL32 IAT */
    .org 0x14
    .long 0x2140                /* crt-runtime ILT */
    .long 0
    .long 0
    .long 0x2920                /* crt-runtime 名 */
    .long 0x2340                /* crt-runtime IAT */
    .org 0x28
    .long 0x2198                /* crt-stdio ILT */
    .long 0
    .long 0
    .long 0x2960                /* crt-stdio 名 */
    .long 0x2398                /* crt-stdio IAT */
    .org 0x3C
    .long 0x21B8                /* crt-heap ILT */
    .long 0
    .long 0
    .long 0x29A0                /* crt-heap 名 */
    .long 0x23B8                /* crt-heap IAT */
    .org 0x50
    .long 0x21D0                /* crt-string ILT */
    .long 0
    .long 0
    .long 0x29E0                /* crt-string 名 */
    .long 0x23D0                /* crt-string IAT */
    .org 0x64
    .long 0x21E0                /* crt-environment ILT */
    .long 0
    .long 0
    .long 0x2A20                /* crt-environment 名 */
    .long 0x23E0                /* crt-environment IAT */
    .org 0x78
    .long 0x21F0                /* crt-time ILT */
    .long 0
    .long 0
    .long 0x2A60                /* crt-time 名 */
    .long 0x23F0                /* crt-time IAT */
    .org 0x8C
    .long 0x2208                /* VCRUNTIME140 ILT */
    .long 0
    .long 0
    .long 0x2AA0                /* VCRUNTIME140 名 */
    .long 0x2408                /* VCRUNTIME140 IAT */
    .org 0xA0
    .long 0, 0, 0, 0, 0         /* 終端ディスクリプタ */
    /* KERNEL32 ILT (0x2100): 7 関数 + 終端 */
    .org 0x100
    .quad 0x2500
    .quad 0x2520
    .quad 0x2540
    .quad 0x2560
    .quad 0x2580
    .quad 0x25A0
    .quad 0x25C0
    .quad 0
    /* crt-runtime ILT (0x2140): 10 関数 + 終端 */
    .org 0x140
    .quad 0x25E0
    .quad 0x2600
    .quad 0x2620
    .quad 0x2640
    .quad 0x2660
    .quad 0x2680
    .quad 0x26C0
    .quad 0x26E0
    .quad 0x2700
    .quad 0x2720
    .quad 0
    /* crt-stdio ILT (0x2198): 3 関数 + 終端 */
    .org 0x198
    .quad 0x2740
    .quad 0x2760
    .quad 0x2780
    .quad 0
    /* crt-heap ILT (0x21B8): 2 関数 + 終端 */
    .org 0x1B8
    .quad 0x27A0
    .quad 0x27C0
    .quad 0
    /* crt-string ILT (0x21D0): 1 関数 + 終端 */
    .org 0x1D0
    .quad 0x27E0
    .quad 0
    /* crt-environment ILT (0x21E0): 1 関数 + 終端 */
    .org 0x1E0
    .quad 0x2800
    .quad 0
    /* crt-time ILT (0x21F0): 2 関数 + 終端 */
    .org 0x1F0
    .quad 0x2820
    .quad 0x2840
    .quad 0
    /* VCRUNTIME140 ILT (0x2208): 3 関数 + 終端 */
    .org 0x208
    .quad 0x2860
    .quad 0x2880
    .quad 0x28A0
    .quad 0
    /* KERNEL32 IAT (0x2300) */
    .org 0x300
    .globl __imp_GetStdHandle
    .set __imp_GetStdHandle, 0x140002300
    .quad 0x2500
    .globl __imp_WriteFile
    .set __imp_WriteFile, 0x140002308
    .quad 0x2520
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002310
    .quad 0x2540
    .globl __imp_LoadLibraryA
    .set __imp_LoadLibraryA, 0x140002318
    .quad 0x2560
    .globl __imp_GetProcAddress
    .set __imp_GetProcAddress, 0x140002320
    .quad 0x2580
    .globl __imp_GetLastError
    .set __imp_GetLastError, 0x140002328
    .quad 0x25A0
    .globl __imp_FreeLibrary
    .set __imp_FreeLibrary, 0x140002330
    .quad 0x25C0
    .quad 0
    /* crt-runtime IAT (0x2340) */
    .org 0x340
    .globl __imp__set_app_type
    .set __imp__set_app_type, 0x140002340
    .quad 0x25E0
    .globl __imp__configure_narrow_argv
    .set __imp__configure_narrow_argv, 0x140002348
    .quad 0x2600
    .globl __imp___p___argc
    .set __imp___p___argc, 0x140002350
    .quad 0x2620
    .globl __imp___p___argv
    .set __imp___p___argv, 0x140002358
    .quad 0x2640
    .globl __imp___p___wargv
    .set __imp___p___wargv, 0x140002360
    .quad 0x2660
    .globl __imp__initialize_narrow_environment
    .set __imp__initialize_narrow_environment, 0x140002368
    .quad 0x2680
    .globl __imp__initterm_e
    .set __imp__initterm_e, 0x140002370
    .quad 0x26C0
    .globl __imp__initterm
    .set __imp__initterm, 0x140002378
    .quad 0x26E0
    .globl __imp__crt_atexit
    .set __imp__crt_atexit, 0x140002380
    .quad 0x2700
    .globl __imp_exit
    .set __imp_exit, 0x140002388
    .quad 0x2720
    .quad 0
    /* crt-stdio IAT (0x2398) */
    .org 0x398
    .globl __imp___acrt_iob_func
    .set __imp___acrt_iob_func, 0x140002398
    .quad 0x2740
    .globl __imp___stdio_common_vfprintf
    .set __imp___stdio_common_vfprintf, 0x1400023A0
    .quad 0x2760
    .globl __imp___p__fmode
    .set __imp___p__fmode, 0x1400023A8
    .quad 0x2780
    .quad 0
    /* crt-heap IAT (0x23B8) */
    .org 0x3B8
    .globl __imp_malloc
    .set __imp_malloc, 0x1400023B8
    .quad 0x27A0
    .globl __imp_free
    .set __imp_free, 0x1400023C0
    .quad 0x27C0
    .quad 0
    /* crt-string IAT (0x23D0) */
    .org 0x3D0
    .globl __imp_strlen
    .set __imp_strlen, 0x1400023D0
    .quad 0x27E0
    .quad 0
    /* crt-environment IAT (0x23E0) */
    .org 0x3E0
    .globl __imp___p__environ
    .set __imp___p__environ, 0x1400023E0
    .quad 0x2800
    .quad 0
    /* crt-time IAT (0x23F0) */
    .org 0x3F0
    .globl __imp__tzset
    .set __imp__tzset, 0x1400023F0
    .quad 0x2820
    .globl __imp___tzname
    .set __imp___tzname, 0x1400023F8
    .quad 0x2840
    .quad 0
    /* VCRUNTIME140 IAT (0x2408) */
    .org 0x408
    .globl __imp_memcpy
    .set __imp_memcpy, 0x140002408
    .quad 0x2860
    .globl __imp___security_check_cookie
    .set __imp___security_check_cookie, 0x140002410
    .quad 0x2880
    .globl __imp___security_cookie
    .set __imp___security_cookie, 0x140002418
    .quad 0x28A0
    .quad 0
    /* hint/name (0x2500 から 0x20 刻み) */
    .org 0x500
    .short 0
    .ascii "GetStdHandle"
    .byte 0
    .org 0x520
    .short 0
    .ascii "WriteFile"
    .byte 0
    .org 0x540
    .short 0
    .ascii "ExitProcess"
    .byte 0
    .org 0x560
    .short 0
    .ascii "LoadLibraryA"
    .byte 0
    .org 0x580
    .short 0
    .ascii "GetProcAddress"
    .byte 0
    .org 0x5A0
    .short 0
    .ascii "GetLastError"
    .byte 0
    .org 0x5C0
    .short 0
    .ascii "FreeLibrary"
    .byte 0
    .org 0x5E0
    .short 0
    .ascii "_set_app_type"
    .byte 0
    .org 0x600
    .short 0
    .ascii "_configure_narrow_argv"
    .byte 0
    .org 0x620
    .short 0
    .ascii "__p___argc"
    .byte 0
    .org 0x640
    .short 0
    .ascii "__p___argv"
    .byte 0
    .org 0x660
    .short 0
    .ascii "__p___wargv"
    .byte 0
    .org 0x680
    .short 0
    .ascii "_initialize_narrow_environment"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "_initterm_e"
    .byte 0
    .org 0x6E0
    .short 0
    .ascii "_initterm"
    .byte 0
    .org 0x700
    .short 0
    .ascii "_crt_atexit"
    .byte 0
    .org 0x720
    .short 0
    .ascii "exit"
    .byte 0
    .org 0x740
    .short 0
    .ascii "__acrt_iob_func"
    .byte 0
    .org 0x760
    .short 0
    .ascii "__stdio_common_vfprintf"
    .byte 0
    .org 0x780
    .short 0
    .ascii "__p__fmode"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "malloc"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "free"
    .byte 0
    .org 0x7E0
    .short 0
    .ascii "strlen"
    .byte 0
    .org 0x800
    .short 0
    .ascii "__p__environ"
    .byte 0
    .org 0x820
    .short 0
    .ascii "_tzset"
    .byte 0
    .org 0x840
    .short 0
    .ascii "__tzname"
    .byte 0
    .org 0x860
    .short 0
    .ascii "memcpy"
    .byte 0
    .org 0x880
    .short 0
    .ascii "__security_check_cookie"
    .byte 0
    .org 0x8A0
    .short 0
    .ascii "__security_cookie"
    .byte 0
    /* DLL 名 */
    .org 0x900
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0x920
    .ascii "api-ms-win-crt-runtime-l1-1-0.dll"
    .byte 0
    .org 0x960
    .ascii "api-ms-win-crt-stdio-l1-1-0.dll"
    .byte 0
    .org 0x9A0
    .ascii "api-ms-win-crt-heap-l1-1-0.dll"
    .byte 0
    .org 0x9E0
    .ascii "api-ms-win-crt-string-l1-1-0.dll"
    .byte 0
    .org 0xA20
    .ascii "api-ms-win-crt-environment-l1-1-0.dll"
    .byte 0
    .org 0xA60
    .ascii "api-ms-win-crt-time-l1-1-0.dll"
    .byte 0
    .org 0xAA0
    .ascii "VCRUNTIME140.dll"
    .byte 0
    /* 作業領域 */
    .org 0xB00
    .globl written
written:
    .quad 0
    .globl stdout_h
stdout_h:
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
    .globl my_argv
my_argv:
    .quad prog_name
    .quad 0
    .globl my_wargv
my_wargv:
    .quad wprog_name
    .quad 0
    .org 0xC00
