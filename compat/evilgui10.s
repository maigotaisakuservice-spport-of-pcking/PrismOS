/* PrismOS — メニューの WM_DRAWITEM の処理中に
 * 落ちる PE ゲスト (27H2 段階 15 の封じ込め
 * 確認用)。
 *
 * 窓を作って "evil10: ready" と報告し、
 * MF_OWNERDRAW のポップアップ項目を持つ
 * バーメニューを SetMenu する。測定のあと
 * バー項目の WM_DRAWITEM 配送で
 * "evil10: draw" と出してからアドレス 0 へ
 * 書く。メニューのオーナードローという新しい
 * コールバック経路の中で落ちてもゲストだけが
 * 終わり、シェルと互換レイヤーが生き続ける
 * ことを compat-test が確かめる。
 * 配置は build-evilgui10-guest.py と一致:
 * .text = RVA 0x1000、.idata = RVA 0x2000、
 * ベース 0x140000000。 */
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
    mov $0x10CF0000, %r9d
    movq $40, 32(%rsp)
    movq $30, 40(%rsp)
    movq $360, 48(%rsp)
    movq $280, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail
    mov %rax, hwnd(%rip)
    mov %rax, %rcx
    mov $1, %edx
    call *__imp_ShowWindow(%rip)
    mov hwnd(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    lea upmsg(%rip), %rdi
    mov $upmsg_len, %rsi
    call print
    /* バーメニューとオーナードローの
     * ポップアップ項目を作る。 */
    call *__imp_CreateMenu(%rip)
    test %rax, %rax
    je fail
    mov %rax, bar10(%rip)
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail
    mov %rax, sub10(%rip)
    mov %rax, %rcx
    mov $0x100, %edx            /* MF_OWNERDRAW */
    mov $501, %r8
    mov $0xD501, %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail
    mov bar10(%rip), %rcx
    mov $0x110, %edx            /* POPUP | OWNERDRAW */
    mov sub10(%rip), %r8
    mov $0xD500, %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail
    mov hwnd(%rip), %rcx
    mov bar10(%rip), %rdx
    call *__imp_SetMenu(%rip)
    /* ここへは戻らない (WndProc の中で落ちる)。 */
    xor %ecx, %ecx
    call *__imp_ExitProcess(%rip)
fail:
    mov $37, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

print:
    sub $88, %rsp
    mov %rdi, 40(%rsp)
    mov %rsi, 48(%rsp)
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rcx
    mov 40(%rsp), %rdx
    mov 48(%rsp), %r8d
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
    add $88, %rsp
    ret

/* ---- WndProc ---- */
    .globl wndproc
wndproc:
    push %rbx
    push %r12
    push %r13
    push %r14
    sub $104, %rsp
    mov %rcx, %rbx
    mov %rdx, %r12
    mov %r8, %r13
    mov %r9, %r14
    cmp $0x002C, %r12d          /* WM_MEASUREITEM */
    je wp_measure
    cmp $0x002B, %r12d          /* WM_DRAWITEM */
    je wp_draw
    cmp $0x0002, %r12d          /* WM_DESTROY */
    je wp_destroy
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wp_measure:
    movl $100, 12(%r14)         /* itemWidth */
    movl $20, 16(%r14)          /* itemHeight */
    mov $1, %eax
    jmp wp_done
wp_draw:
    lea drawmsg(%rip), %rdi
    mov $drawmsg_len, %rsi
    call print
    /* ここで落ちる: アドレス 0 への書き込み。 */
    xor %eax, %eax
    mov %rax, (%rax)
    xor %eax, %eax
    jmp wp_done
wp_destroy:
    xor %ecx, %ecx
    call *__imp_PostQuitMessage(%rip)
    xor %eax, %eax
    jmp wp_done
wp_done:
    add $104, %rsp
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    ret

classname:
    .ascii "PrismEvilGui10Win"
    .byte 0
title:
    .ascii "EVIL10"
    .byte 0
upmsg:
    .ascii "evil10: ready\n"
    .set upmsg_len, . - upmsg
drawmsg:
    .ascii "evil10: draw\n"
    .set drawmsg_len, . - drawmsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2D00, 0x2300   /* KERNEL32.dll */
    .long 0x2120, 0, 0, 0x2D20, 0x2320   /* USER32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll (3 本) */
    .org 0x100
    .quad 0x2500, 0x2520, 0x2540, 0
    /* ILT USER32.dll (11 本) */
    .org 0x120
    .quad 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0
    /* IAT KERNEL32.dll */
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
    .quad 0
    /* IAT USER32.dll */
    .org 0x320
    .globl __imp_RegisterClassExA
    .set __imp_RegisterClassExA, 0x140002320
    .quad 0x2580
    .globl __imp_CreateWindowExA
    .set __imp_CreateWindowExA, 0x140002328
    .quad 0x25A0
    .globl __imp_ShowWindow
    .set __imp_ShowWindow, 0x140002330
    .quad 0x25C0
    .globl __imp_UpdateWindow
    .set __imp_UpdateWindow, 0x140002338
    .quad 0x25E0
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002340
    .quad 0x2600
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x140002348
    .quad 0x2620
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x140002350
    .quad 0x2640
    .globl __imp_CreateMenu
    .set __imp_CreateMenu, 0x140002358
    .quad 0x2660
    .globl __imp_CreatePopupMenu
    .set __imp_CreatePopupMenu, 0x140002360
    .quad 0x2680
    .globl __imp_AppendMenuA
    .set __imp_AppendMenuA, 0x140002368
    .quad 0x26A0
    .globl __imp_SetMenu
    .set __imp_SetMenu, 0x140002370
    .quad 0x26C0
    .quad 0
    /* hint/name */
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
    .org 0x580
    .short 0
    .ascii "RegisterClassExA"
    .byte 0
    .org 0x5A0
    .short 0
    .ascii "CreateWindowExA"
    .byte 0
    .org 0x5C0
    .short 0
    .ascii "ShowWindow"
    .byte 0
    .org 0x5E0
    .short 0
    .ascii "UpdateWindow"
    .byte 0
    .org 0x600
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x620
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x640
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x660
    .short 0
    .ascii "CreateMenu"
    .byte 0
    .org 0x680
    .short 0
    .ascii "CreatePopupMenu"
    .byte 0
    .org 0x6A0
    .short 0
    .ascii "AppendMenuA"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "SetMenu"
    .byte 0
    /* DLL names */
    .org 0xD00
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0xD20
    .ascii "USER32.dll"
    .byte 0

    /* ---- データ (0xE00 から) ---- */
    .org 0xE00
    .globl wc
wc:
    .long 80                    /* cbSize */
    .long 0                     /* style */
    .quad wndproc               /* lpfnWndProc */
    .long 0
    .long 0
    .quad 0
    .quad 0
    .quad 0
    .quad 6                     /* hbrBackground */
    .quad 0
    .quad classname
    .quad 0
    .globl msgbuf
msgbuf:
    .space 48
    .globl hwnd
hwnd:
    .quad 0
    .globl bar10
bar10:
    .quad 0
    .globl sub10
sub10:
    .quad 0
    .globl written
written:
    .quad 0
