/* PrismOS — GUI ゲストの異常系実証 (27H2 段階 3)。
 *
 * WndProc が WM_CREATE の処理中にアドレス 0 へ書き込む
 * 細工ゲスト。CreateWindowExA の呼び出しの中で落ちるので、
 * ランナーの WndProc 呼び出し経路 (入れ子の入口) から
 * サンドボックスのフォルト処理でゲストだけが終わり、
 * シェルが生き続けることを確かめるために使う。
 * クラッシュしなかった場合は終了コード 32 で終わる
 * (テスト側はそれを失敗として扱う)。
 * 配置は guiguest と同じ: .text = RVA 0x1000、
 * .idata = RVA 0x2000、イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $248, %rsp
    lea wc(%rip), %rcx
    call *__imp_RegisterClassExA(%rip)
    test %rax, %rax
    je fail
    xor %ecx, %ecx
    lea classname(%rip), %rdx
    lea title(%rip), %r8
    mov $0x10000000, %r9d       /* WS_VISIBLE */
    movq $0, 32(%rsp)
    movq $0, 40(%rsp)
    movq $200, 48(%rsp)
    movq $150, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    /* ここへ戻ってきたらクラッシュしなかった (異常)。 */
    mov $32, %ecx
    call *__imp_ExitProcess(%rip)
fail:
    mov $33, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

    .globl wndproc
wndproc:
    cmp $1, %edx                /* WM_CREATE */
    je crash
    sub $56, %rsp
    call *__imp_DefWindowProcA(%rip)
    add $56, %rsp
    ret
crash:
    xor %eax, %eax
    movl $1, (%rax)             /* アドレス 0 へ書く → 落ちる */
    ret

classname:
    .ascii "PrismEvilWin"
    .byte 0
title:
    .ascii "EVIL"
    .byte 0

    .section .idata,"aw"
    .org 0x00
    .long 0x2040, 0, 0, 0x2200, 0x2100   /* KERNEL32 */
    .long 0x2060, 0, 0, 0x2220, 0x2120   /* USER32 */
    .long 0, 0, 0, 0, 0
    /* ILT */
    .org 0x40
    .quad 0x2180, 0
    .org 0x60
    .quad 0x21A0, 0x21C0, 0x21E0, 0
    /* IAT */
    .org 0x100
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002100
    .quad 0x2180
    .quad 0
    .org 0x120
    .globl __imp_RegisterClassExA
    .set __imp_RegisterClassExA, 0x140002120
    .quad 0x21A0
    .globl __imp_CreateWindowExA
    .set __imp_CreateWindowExA, 0x140002128
    .quad 0x21C0
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002130
    .quad 0x21E0
    .quad 0
    /* hint/name */
    .org 0x180
    .short 0
    .ascii "ExitProcess"
    .byte 0
    .org 0x1A0
    .short 0
    .ascii "RegisterClassExA"
    .byte 0
    .org 0x1C0
    .short 0
    .ascii "CreateWindowExA"
    .byte 0
    .org 0x1E0
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    /* DLL 名 */
    .org 0x200
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0x220
    .ascii "USER32.dll"
    .byte 0
    /* データ */
    .org 0x280
    .globl wc
wc:
    .long 80
    .long 0
    .quad wndproc
    .long 0
    .long 0
    .quad 0
    .quad 0
    .quad 0
    .quad 0
    .quad 0
    .quad classname
    .quad 0
