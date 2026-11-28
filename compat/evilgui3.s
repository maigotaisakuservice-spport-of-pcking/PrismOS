/* PrismOS — メニューコマンド処理で落ちる PE ゲスト
 * (27H2 段階 5 の封じ込め確認用)。
 *
 * メニューバー (Menu → Boom、ID 666) を付け、WM_COMMAND
 * (666) の処理中にアドレス 0 へ書く。メニュー通知の
 * 経路の中で落ちてもゲストだけが終わり、シェルと互換
 * レイヤーが生き続けることを compat-test が確かめる。
 * 配置は build-evilgui3-guest.py と一致: .text = RVA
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
    movq $480, 48(%rsp)
    movq $340, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail
    mov %rax, hwnd(%rip)
    /* ポップアップ (Boom, ID 666) とバー (Menu) */
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail
    mov %rax, hpop(%rip)
    mov %rax, %rcx
    xor %edx, %edx
    mov $666, %r8
    lea mi_boom(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail
    call *__imp_CreateMenu(%rip)
    test %rax, %rax
    je fail
    mov %rax, hbar(%rip)
    mov %rax, %rcx
    mov $0x10, %edx             /* MF_POPUP */
    mov hpop(%rip), %r8
    lea mi_menu(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail
    mov hwnd(%rip), %rcx
    mov hbar(%rip), %rdx
    call *__imp_SetMenu(%rip)
    test %rax, %rax
    je fail
    mov hwnd(%rip), %rcx
    mov $1, %edx
    call *__imp_ShowWindow(%rip)
    mov hwnd(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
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
    mov $36, %ecx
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
    sub $104, %rsp
    mov %rcx, %rbx
    mov %rdx, %r12
    mov %r8, %r13
    cmp $0x0111, %r12d          /* WM_COMMAND */
    je wp_command
    cmp $0x0002, %r12d          /* WM_DESTROY */
    je wp_destroy
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r9, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wp_command:
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $666, %eax
    je wp_boom
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    xor %r9d, %r9d
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wp_boom:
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
    pop %r13
    pop %r12
    pop %rbx
    ret

classname:
    .ascii "PrismEvil3Win"
    .byte 0
title:
    .ascii "EVIL3 PE"
    .byte 0
mi_menu:
    .ascii "Menu"
    .byte 0
mi_boom:
    .ascii "Boom"
    .byte 0
upmsg:
    .ascii "evil3: up\n"
    .set upmsg_len, . - upmsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2060, 0, 0, 0x2560, 0x2180   /* KERNEL32.dll */
    .long 0x2080, 0, 0, 0x2580, 0x21A0   /* USER32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll */
    .org 0x60
    .quad 0x2280, 0x22A0, 0x22C0, 0
    /* ILT USER32.dll */
    .org 0x80
    .quad 0x22E0, 0x2300, 0x2320, 0x2340, 0x2360, 0x2380
    .quad 0x23A0, 0x23C0, 0x23E0, 0x2400, 0x2420, 0x2440
    .quad 0x2460, 0x2480, 0
    /* IAT KERNEL32.dll */
    .org 0x180
    .globl __imp_GetStdHandle
    .set __imp_GetStdHandle, 0x140002180
    .quad 0x2280
    .globl __imp_WriteFile
    .set __imp_WriteFile, 0x140002188
    .quad 0x22A0
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002190
    .quad 0x22C0
    .quad 0
    /* IAT USER32.dll */
    .org 0x1A0
    .globl __imp_RegisterClassExA
    .set __imp_RegisterClassExA, 0x1400021A0
    .quad 0x22E0
    .globl __imp_CreateWindowExA
    .set __imp_CreateWindowExA, 0x1400021A8
    .quad 0x2300
    .globl __imp_ShowWindow
    .set __imp_ShowWindow, 0x1400021B0
    .quad 0x2320
    .globl __imp_UpdateWindow
    .set __imp_UpdateWindow, 0x1400021B8
    .quad 0x2340
    .globl __imp_GetMessageA
    .set __imp_GetMessageA, 0x1400021C0
    .quad 0x2360
    .globl __imp_TranslateMessage
    .set __imp_TranslateMessage, 0x1400021C8
    .quad 0x2380
    .globl __imp_DispatchMessageA
    .set __imp_DispatchMessageA, 0x1400021D0
    .quad 0x23A0
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x1400021D8
    .quad 0x23C0
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x1400021E0
    .quad 0x23E0
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x1400021E8
    .quad 0x2400
    .globl __imp_CreateMenu
    .set __imp_CreateMenu, 0x1400021F0
    .quad 0x2420
    .globl __imp_CreatePopupMenu
    .set __imp_CreatePopupMenu, 0x1400021F8
    .quad 0x2440
    .globl __imp_AppendMenuA
    .set __imp_AppendMenuA, 0x140002200
    .quad 0x2460
    .globl __imp_SetMenu
    .set __imp_SetMenu, 0x140002208
    .quad 0x2480
    .quad 0
    /* hint/name */
    .org 0x280
    .short 0
    .ascii "GetStdHandle"
    .byte 0
    .org 0x2A0
    .short 0
    .ascii "WriteFile"
    .byte 0
    .org 0x2C0
    .short 0
    .ascii "ExitProcess"
    .byte 0
    .org 0x2E0
    .short 0
    .ascii "RegisterClassExA"
    .byte 0
    .org 0x300
    .short 0
    .ascii "CreateWindowExA"
    .byte 0
    .org 0x320
    .short 0
    .ascii "ShowWindow"
    .byte 0
    .org 0x340
    .short 0
    .ascii "UpdateWindow"
    .byte 0
    .org 0x360
    .short 0
    .ascii "GetMessageA"
    .byte 0
    .org 0x380
    .short 0
    .ascii "TranslateMessage"
    .byte 0
    .org 0x3A0
    .short 0
    .ascii "DispatchMessageA"
    .byte 0
    .org 0x3C0
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x3E0
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x400
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x420
    .short 0
    .ascii "CreateMenu"
    .byte 0
    .org 0x440
    .short 0
    .ascii "CreatePopupMenu"
    .byte 0
    .org 0x460
    .short 0
    .ascii "AppendMenuA"
    .byte 0
    .org 0x480
    .short 0
    .ascii "SetMenu"
    .byte 0
    /* DLL names */
    .org 0x560
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0x580
    .ascii "USER32.dll"
    .byte 0

    /* ---- データ (0x600 から) ---- */
    .org 0x600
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
    .globl hpop
hpop:
    .quad 0
    .globl hbar
hbar:
    .quad 0
    .globl written
written:
    .quad 0
