/* PrismOS — PE ゲスト第 9 弾 (互換トラック段階 C4 の悪性系)。
 *
 * 誰も立てないイベントを無期限に待つ。協調スケジューラ
 * は「動けるスレッドが無く、期限付きの待ちも無い」こと
 * を検出して行き詰まりと判断し、ランナーがゲストを
 * 終了させる (層は生き残る)。待ちから戻ってしまった
 * 場合は 52 で終了するので、テスト側は「戻らなかった」
 * ことも含めて確認できる。
 * 配置は build-pe9-guest.py と一致:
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

    xor %ecx, %ecx
    mov $1, %rdx
    xor %r8, %r8
    xor %r9, %r9
    call *__imp_CreateEventA(%rip)
    test %rax, %rax
    jz fail51
    mov %rax, %r12

    lea msg_wait(%rip), %rsi
    mov $msg_wait_len, %ecx
    call print_msg

    mov %r12, %rcx
    mov $-1, %rdx
    call *__imp_WaitForSingleObject(%rip)

    /* 戻ってきてはいけない。戻ったら 52 で終わる。 */
    mov $52, %ecx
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

fail51:
    mov $51, %ecx
    call *__imp_ExitProcess(%rip)
    hlt

msg_up:
    .ascii "evildead: up\n"
    .set msg_up_len, . - msg_up
msg_wait:
    .ascii "evildead: waiting forever\n"
    .set msg_wait_len, . - msg_wait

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
    /* KERNEL32 ILT (0x2100): 5 関数 + 終端 */
    .org 0x100
    .quad 0x2400
    .quad 0x2420
    .quad 0x2440
    .quad 0x2460
    .quad 0x2480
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
    .globl __imp_CreateEventA
    .set __imp_CreateEventA, 0x140002198
    .quad 0x2460
    .globl __imp_WaitForSingleObject
    .set __imp_WaitForSingleObject, 0x1400021A0
    .quad 0x2480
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
    .ascii "CreateEventA"
    .byte 0
    .org 0x480
    .short 0
    .ascii "WaitForSingleObject"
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
