/* PrismOS — PE ゲスト第 7 弾 (互換トラック段階 C3 の悪性系)。
 *
 * 動的解決の失敗経路が「可視に失敗」することを確かめる:
 *   - 未対応 DLL 名での LoadLibraryA は NULL を返し、
 *     GetLastError が 126 になること (パス付きの偽名、
 *     実在しそうな他社 DLL 名も同様)。
 *   - 実在しない関数名での GetProcAddress は NULL +
 *     エラー 127、序数指定は NULL + 127、壊れた
 *     ハンドルでは NULL + 6 になること。
 *   - FreeLibrary に壊れたハンドルを渡すと 0 が返る
 *     こと。
 *   - 拡張子を省略した "user32" は補完されて成功する
 *     こと (正規の経路は生きている)。
 * 期待と違う結果が 1 つでもあれば 81 以降の固有
 * コードで終了する。全て期待通りなら
 * "evildyn: all rejected as expected" を出して
 * ExitProcess(0)。
 * 配置は build-pe7-guest.py と一致:
 *   .text = RVA 0x1000、.idata = RVA 0x2000、
 *   イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $56, %rsp
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rbx
    mov %rax, stdout_h(%rip)

    lea msg_up(%rip), %rsi
    mov $msg_up_len, %ecx
    call print_msg

    /* 1. 未対応 DLL 名 → NULL + 126 */
    lea dll_fake(%rip), %rcx
    call *__imp_LoadLibraryA(%rip)
    test %rax, %rax
    jnz fail81
    call *__imp_GetLastError(%rip)
    cmp $126, %eax
    jne fail82

    /* 2. パス付きの偽名 → NULL + 126 (ファイル名部分で
     *    照合しても対象外) */
    lea dll_path(%rip), %rcx
    call *__imp_LoadLibraryA(%rip)
    test %rax, %rax
    jnz fail81
    call *__imp_GetLastError(%rip)
    cmp $126, %eax
    jne fail82

    /* 3. 実在しない関数名 → NULL + 127 */
    lea dll_kernel32(%rip), %rcx
    call *__imp_LoadLibraryA(%rip)
    test %rax, %rax
    jz fail83
    mov %rax, %r12
    mov %r12, %rcx
    lea fn_fake(%rip), %rdx
    call *__imp_GetProcAddress(%rip)
    test %rax, %rax
    jnz fail84
    call *__imp_GetLastError(%rip)
    cmp $127, %eax
    jne fail85

    /* 4. 序数指定 → NULL + 127 */
    mov %r12, %rcx
    mov $5, %rdx
    call *__imp_GetProcAddress(%rip)
    test %rax, %rax
    jnz fail84
    call *__imp_GetLastError(%rip)
    cmp $127, %eax
    jne fail85

    /* 5. 壊れたハンドル → NULL + 6 */
    mov $0x1234, %rcx
    lea fn_strlen(%rip), %rdx
    call *__imp_GetProcAddress(%rip)
    test %rax, %rax
    jnz fail84
    call *__imp_GetLastError(%rip)
    cmp $6, %eax
    jne fail86

    /* 6. FreeLibrary に壊れたハンドル → 0 */
    mov $0x1234, %rcx
    call *__imp_FreeLibrary(%rip)
    test %eax, %eax
    jnz fail87

    /* 7. 拡張子省略の正規名は成功する */
    lea dll_user32_short(%rip), %rcx
    call *__imp_LoadLibraryA(%rip)
    test %rax, %rax
    jz fail88

    /* 8. 正規ハンドルの FreeLibrary は 1 */
    mov %r12, %rcx
    call *__imp_FreeLibrary(%rip)
    cmp $1, %eax
    jne fail89

    lea msg_ok(%rip), %rsi
    mov $msg_ok_len, %ecx
    call print_msg

    xor %ecx, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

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

fail81:
    mov $81, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail82:
    mov $82, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail83:
    mov $83, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail84:
    mov $84, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail85:
    mov $85, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail86:
    mov $86, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail87:
    mov $87, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail88:
    mov $88, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail89:
    mov $89, %ecx
    call *__imp_ExitProcess(%rip)
    hlt

msg_up:
    .ascii "evildyn: up\n"
    .set msg_up_len, . - msg_up
msg_ok:
    .ascii "evildyn: all rejected as expected\n"
    .set msg_ok_len, . - msg_ok
dll_fake:
    .asciz "nosuchdll.dll"
dll_path:
    .asciz "C:\\fake\\evil.dll"
dll_kernel32:
    .asciz "KERNEL32.dll"
dll_user32_short:
    .asciz "user32"
fn_fake:
    .asciz "NoSuchFunctionXYZ"
fn_strlen:
    .asciz "strlen"

    /* ---- インポート (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    .org 0x00
    .long 0x2100                /* KERNEL32 ILT */
    .long 0
    .long 0
    .long 0x2600                /* KERNEL32 名 */
    .long 0x2180                /* KERNEL32 IAT */
    .org 0x14
    .long 0, 0, 0, 0, 0         /* 終端ディスクリプタ */
    /* KERNEL32 ILT (0x2100): 7 関数 + 終端 */
    .org 0x100
    .quad 0x2400
    .quad 0x2420
    .quad 0x2440
    .quad 0x2460
    .quad 0x2480
    .quad 0x24A0
    .quad 0x24C0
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
    .globl __imp_LoadLibraryA
    .set __imp_LoadLibraryA, 0x140002198
    .quad 0x2460
    .globl __imp_GetProcAddress
    .set __imp_GetProcAddress, 0x1400021A0
    .quad 0x2480
    .globl __imp_GetLastError
    .set __imp_GetLastError, 0x1400021A8
    .quad 0x24A0
    .globl __imp_FreeLibrary
    .set __imp_FreeLibrary, 0x1400021B0
    .quad 0x24C0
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
    .ascii "LoadLibraryA"
    .byte 0
    .org 0x480
    .short 0
    .ascii "GetProcAddress"
    .byte 0
    .org 0x4A0
    .short 0
    .ascii "GetLastError"
    .byte 0
    .org 0x4C0
    .short 0
    .ascii "FreeLibrary"
    .byte 0
    /* DLL 名 */
    .org 0x600
    .ascii "KERNEL32.dll"
    .byte 0
    /* 作業領域 */
    .org 0x700
    .globl written
written:
    .quad 0
    .globl stdout_h
stdout_h:
    .quad 0
    .org 0x800
