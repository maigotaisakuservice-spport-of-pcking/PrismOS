/* PrismOS — TIMERPROC の中で落ちる PE ゲスト
 * (27H2 段階 7 の封じ込め確認用)。
 *
 * 窓を作り、TIMERPROC 付きのタイマーを張る。約 1 秒
 * 後に DispatchMessage 経由でコールバックが呼ばれ、
 * 報告してからアドレス 0 へ書く。タイマーのコール
 * バック経路の中で落ちてもゲストだけが終わり、シェル
 * と互換レイヤーが生き続けることを compat-test が
 * 確かめる。
 * 配置は build-evilgui5-guest.py と一致: .text = RVA
 * 0x1000、.idata = RVA 0x2000、ベース 0x140000000。 */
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
    /* TIMERPROC 付きタイマー (ID 1、1000ms) */
    mov hwnd(%rip), %rcx
    mov $1, %edx
    mov $1000, %r8d
    lea evilproc(%rip), %r9
    call *__imp_SetTimer(%rip)
    cmp $1, %rax
    jne fail
    lea upmsg(%rip), %rdi
    mov $upmsg_len, %rsi
    call print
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

/* ---- TIMERPROC: 報告してから落ちる ---- */
    .globl evilproc
evilproc:
    sub $40, %rsp
    lea procmsg(%rip), %rdi
    mov $procmsg_len, %rsi
    call print
    /* ここで落ちる: アドレス 0 への書き込み。 */
    xor %eax, %eax
    mov %rax, (%rax)
    add $40, %rsp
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
    cmp $0x0002, %r12d          /* WM_DESTROY */
    je wp_destroy
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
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
    .ascii "PrismEvil5Win"
    .byte 0
title:
    .ascii "EVIL5 PE"
    .byte 0
upmsg:
    .ascii "evil5: ready\n"
    .set upmsg_len, . - upmsg
procmsg:
    .ascii "evil5: proc\n"
    .set procmsg_len, . - procmsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2B00, 0x2300   /* KERNEL32.dll */
    .long 0x2140, 0, 0, 0x2B20, 0x2340   /* USER32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll */
    .org 0x100
    .quad 0x2500, 0x2520, 0x2540, 0
    /* ILT USER32.dll (11 本) */
    .org 0x140
    .quad 0x2560, 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0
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
    .org 0x340
    .globl __imp_RegisterClassExA
    .set __imp_RegisterClassExA, 0x140002340
    .quad 0x2560
    .globl __imp_CreateWindowExA
    .set __imp_CreateWindowExA, 0x140002348
    .quad 0x2580
    .globl __imp_ShowWindow
    .set __imp_ShowWindow, 0x140002350
    .quad 0x25A0
    .globl __imp_UpdateWindow
    .set __imp_UpdateWindow, 0x140002358
    .quad 0x25C0
    .globl __imp_GetMessageA
    .set __imp_GetMessageA, 0x140002360
    .quad 0x25E0
    .globl __imp_TranslateMessage
    .set __imp_TranslateMessage, 0x140002368
    .quad 0x2600
    .globl __imp_DispatchMessageA
    .set __imp_DispatchMessageA, 0x140002370
    .quad 0x2620
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x140002378
    .quad 0x2640
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002380
    .quad 0x2660
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x140002388
    .quad 0x2680
    .globl __imp_SetTimer
    .set __imp_SetTimer, 0x140002390
    .quad 0x26A0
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
    .org 0x560
    .short 0
    .ascii "RegisterClassExA"
    .byte 0
    .org 0x580
    .short 0
    .ascii "CreateWindowExA"
    .byte 0
    .org 0x5A0
    .short 0
    .ascii "ShowWindow"
    .byte 0
    .org 0x5C0
    .short 0
    .ascii "UpdateWindow"
    .byte 0
    .org 0x5E0
    .short 0
    .ascii "GetMessageA"
    .byte 0
    .org 0x600
    .short 0
    .ascii "TranslateMessage"
    .byte 0
    .org 0x620
    .short 0
    .ascii "DispatchMessageA"
    .byte 0
    .org 0x640
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x660
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x680
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x6A0
    .short 0
    .ascii "SetTimer"
    .byte 0
    /* DLL names */
    .org 0xB00
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0xB20
    .ascii "USER32.dll"
    .byte 0

    /* ---- データ (0xC00 から) ---- */
    .org 0xC00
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
    .globl ps
ps:
    .space 72
    .globl msgbuf
msgbuf:
    .space 48
    .globl hwnd
hwnd:
    .quad 0
    .globl written
written:
    .quad 0
