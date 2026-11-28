/* PrismOS — GUI ゲストの異常系実証 2 (27H2 段階 4)。
 *
 * 親窓に BUTTON 子コントロールを持ち、クリックで届く
 * WM_COMMAND の処理中にアドレス 0 へ書き込む細工ゲスト。
 * コントロールの通知経路 (ホスト → 親の WndProc) の中で
 * 落ちても、サンドボックスがゲストだけを終わらせて
 * シェルが生き続けることを確かめるために使う。
 * 配置は guiguest2 と同じ: .text = RVA 0x1000、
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
    movq $40, 32(%rsp)
    movq $30, 40(%rsp)
    movq $320, 48(%rsp)
    movq $240, 56(%rsp)
    movq $0, 64(%rsp)           /* parent */
    movq $0, 72(%rsp)           /* menu */
    movq $0, 80(%rsp)           /* hInstance */
    movq $0, 88(%rsp)           /* param */
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail
    mov %rax, hwnd(%rip)
    /* BUTTON 子 "HIT" (20,20) 100x36、ID 201 */
    xor %ecx, %ecx
    lea cls_button(%rip), %rdx
    lea txt_hit(%rip), %r8
    mov $0x50000000, %r9d       /* WS_CHILD | WS_VISIBLE */
    movq $20, 32(%rsp)
    movq $20, 40(%rsp)
    movq $100, 48(%rsp)
    movq $36, 56(%rsp)
    mov hwnd(%rip), %rax
    mov %rax, 64(%rsp)          /* parent */
    movq $201, 72(%rsp)         /* menu = コントロール ID */
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail
    /* "evil2: up\n" を出す */
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rcx
    lea upmsg(%rip), %rdx
    mov $upmsg_len, %r8d
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
msgloop:
    lea msgbuf(%rip), %rcx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_GetMessageA(%rip)
    test %rax, %rax
    jle exitloop
    lea msgbuf(%rip), %rcx
    call *__imp_TranslateMessage(%rip)
    lea msgbuf(%rip), %rcx
    call *__imp_DispatchMessageA(%rip)
    jmp msgloop
exitloop:
    xor %ecx, %ecx
    call *__imp_ExitProcess(%rip)
fail:
    mov $33, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

    .globl wndproc
wndproc:
    cmp $0x0111, %edx           /* WM_COMMAND */
    je crash
    cmp $0x0002, %edx           /* WM_DESTROY */
    je wp_destroy
    sub $56, %rsp
    call *__imp_DefWindowProcA(%rip)
    add $56, %rsp
    ret
wp_destroy:
    sub $56, %rsp
    xor %ecx, %ecx
    call *__imp_PostQuitMessage(%rip)
    add $56, %rsp
    xor %eax, %eax
    ret
crash:
    xor %eax, %eax
    movl $1, (%rax)             /* アドレス 0 へ書く → 落ちる */
    ret

classname:
    .ascii "PrismEvil2Win"
    .byte 0
title:
    .ascii "EVIL2"
    .byte 0
cls_button:
    .ascii "BUTTON"
    .byte 0
txt_hit:
    .ascii "HIT"
    .byte 0
upmsg:
    .ascii "evil2: up\n"
    .set upmsg_len, . - upmsg

    .section .idata,"aw"
    .org 0x00
    .long 0x2040, 0, 0, 0x2340, 0x2100   /* KERNEL32 */
    .long 0x2060, 0, 0, 0x2360, 0x2120   /* USER32 */
    .long 0, 0, 0, 0, 0
    /* ILT */
    .org 0x40
    .quad 0x2180, 0x21A0, 0x21C0, 0
    .org 0x60
    .quad 0x21E0, 0x2200, 0x2220, 0x2240, 0x2260, 0x2280
    .quad 0x22A0, 0x22C0, 0x22E0, 0x2300, 0
    /* IAT */
    .org 0x100
    .globl __imp_GetStdHandle
    .set __imp_GetStdHandle, 0x140002100
    .quad 0x2180
    .globl __imp_WriteFile
    .set __imp_WriteFile, 0x140002108
    .quad 0x21A0
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002110
    .quad 0x21C0
    .quad 0
    .org 0x120
    .globl __imp_RegisterClassExA
    .set __imp_RegisterClassExA, 0x140002120
    .quad 0x21E0
    .globl __imp_CreateWindowExA
    .set __imp_CreateWindowExA, 0x140002128
    .quad 0x2200
    .globl __imp_ShowWindow
    .set __imp_ShowWindow, 0x140002130
    .quad 0x2220
    .globl __imp_UpdateWindow
    .set __imp_UpdateWindow, 0x140002138
    .quad 0x2240
    .globl __imp_GetMessageA
    .set __imp_GetMessageA, 0x140002140
    .quad 0x2260
    .globl __imp_TranslateMessage
    .set __imp_TranslateMessage, 0x140002148
    .quad 0x2280
    .globl __imp_DispatchMessageA
    .set __imp_DispatchMessageA, 0x140002150
    .quad 0x22A0
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002158
    .quad 0x22C0
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x140002160
    .quad 0x22E0
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x140002168
    .quad 0x2300
    .quad 0
    /* hint/name */
    .org 0x180
    .short 0
    .ascii "GetStdHandle"
    .byte 0
    .org 0x1A0
    .short 0
    .ascii "WriteFile"
    .byte 0
    .org 0x1C0
    .short 0
    .ascii "ExitProcess"
    .byte 0
    .org 0x1E0
    .short 0
    .ascii "RegisterClassExA"
    .byte 0
    .org 0x200
    .short 0
    .ascii "CreateWindowExA"
    .byte 0
    .org 0x220
    .short 0
    .ascii "ShowWindow"
    .byte 0
    .org 0x240
    .short 0
    .ascii "UpdateWindow"
    .byte 0
    .org 0x260
    .short 0
    .ascii "GetMessageA"
    .byte 0
    .org 0x280
    .short 0
    .ascii "TranslateMessage"
    .byte 0
    .org 0x2A0
    .short 0
    .ascii "DispatchMessageA"
    .byte 0
    .org 0x2C0
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x2E0
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x300
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    /* DLL 名 */
    .org 0x340
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0x360
    .ascii "USER32.dll"
    .byte 0
    /* データ */
    .org 0x400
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
    .quad 6
    .quad 0
    .quad classname
    .quad 0
    .globl msgbuf
msgbuf:
    .space 48
    .globl hwnd
hwnd:
    .quad 0
    .globl written
written:
    .quad 0

