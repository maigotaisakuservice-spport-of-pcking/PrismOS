/* PrismOS — 細工 PE ゲスト (互換トラック段階 C2)。
 *
 * TLS コールバックの中でアドレス 0 へ書く。起動列の
 * コールバック実行中でも、死ぬのはゲストだけで互換
 * 層は生き残ることを確かめる。コールバックが死ぬ
 * ため、エントリの "evilcrt: alive" は出ないのが
 * 正しい振る舞い。
 * 配置は build-pe5-guest.py のリンカスクリプトと一致:
 *   .text = RVA 0x1000、.idata = RVA 0x2000、
 *   イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $56, %rsp
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rbx
    lea msg_alive(%rip), %rsi
    mov $msg_alive_len, %ecx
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

/* TLS コールバック: ここで落ちる。 */
evil_cb:
    movl $1, (0)
    ret

msg_alive:
    .ascii "evilcrt: alive\n"
    .set msg_alive_len, . - msg_alive

    /* ---- インポートと TLS (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    .org 0x00
    .long 0x2100                /* ILT */
    .long 0
    .long 0
    .long 0x2480                /* DLL 名 */
    .long 0x2180                /* IAT */
    .org 0x14
    .long 0, 0, 0, 0, 0
    .org 0x100
    .quad 0x21C0
    .quad 0x21E0
    .quad 0x2200
    .quad 0
    .org 0x180
    .globl __imp_GetStdHandle
    .set __imp_GetStdHandle, 0x140002180
    .quad 0x21C0
    .globl __imp_WriteFile
    .set __imp_WriteFile, 0x140002188
    .quad 0x21E0
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002190
    .quad 0x2200
    .quad 0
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
    .org 0x480
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0x4A0
    .globl written
written:
    .quad 0
    /* TLS ディレクトリ (RVA 0x2500) */
    .org 0x500
    .globl tls_dir
tls_dir:
    .quad 0x140002540
    .quad 0x140002548
    .quad 0x140002560
    .quad 0x140002580
    .long 0
    .long 0
    .org 0x540
    .globl tls_template
tls_template:
    .ascii "EVILC2!!"
    .org 0x560
    .globl tls_index
tls_index:
    .long 0xFFFFFFFF
    .org 0x580
    .quad evil_cb
    .quad 0
