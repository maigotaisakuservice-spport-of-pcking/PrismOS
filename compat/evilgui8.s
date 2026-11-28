/* PrismOS — CBN_SELCHANGE の処理中に落ちる PE
 * ゲスト (27H2 段階 10 の封じ込め確認用)。
 *
 * 窓を作って DialogBoxParamA で COMBOBOX 601
 * (CBS_DROPDOWN) だけを持つモーダルダイアログを
 * 開く。WM_INITDIALOG で項目を 3 つ足して
 * "evil8: init" と報告し、テストがドロップ一覧の
 * 項目をクリックすると CBN_SELCHANGE の処理中に
 * アドレス 0 へ書く。コンボの新しい通知経路の中で
 * 落ちてもゲストだけが終わり、シェルと互換
 * レイヤーが生き続けることを compat-test が
 * 確かめる。
 * 配置は build-evilgui8-guest.py と一致: .text =
 * RVA 0x1000、.idata = RVA 0x2000、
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
    /* DialogBoxParamA(0, tmpl, hwnd, dlgproc, 0) */
    xor %ecx, %ecx
    lea tmpl(%rip), %rdx
    mov hwnd(%rip), %r8
    lea dlgproc(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_DialogBoxParamA(%rip)
    /* ここへは戻らない (DlgProc の中で落ちる)。 */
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

/* ---- DlgProc ---- */
    .globl dlgproc
dlgproc:
    push %rbx
    push %r12
    push %r13
    push %r14
    sub $104, %rsp
    mov %rcx, %rbx
    mov %rdx, %r12
    mov %r8, %r13
    mov %r9, %r14
    cmp $0x0110, %r12d          /* WM_INITDIALOG */
    je dp_init
    cmp $0x0111, %r12d          /* WM_COMMAND */
    je dp_cmd
    xor %eax, %eax
    jmp dp_done
dp_init:
    /* GetDlgItem(hwnd, 601) へ aa / bb / cc。 */
    mov %rbx, %rcx
    mov $601, %edx
    call *__imp_GetDlgItem(%rip)
    mov %rax, 40(%rsp)
    mov %rax, %rcx
    mov $0x143, %edx            /* CB_ADDSTRING */
    xor %r8d, %r8d
    lea str_aa(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov 40(%rsp), %rcx
    mov $0x143, %edx
    xor %r8d, %r8d
    lea str_bb(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov 40(%rsp), %rcx
    mov $0x143, %edx
    xor %r8d, %r8d
    lea str_cc(%rip), %r9
    call *__imp_SendMessageA(%rip)
    lea initmsg(%rip), %rdi
    mov $initmsg_len, %rsi
    call print
    mov $1, %eax
    jmp dp_done
dp_cmd:
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $601, %eax              /* コンボ */
    jne dp_done_x
    mov %r13, %rax
    shr $16, %rax
    and $0xFFFF, %eax
    cmp $1, %eax                /* CBN_SELCHANGE */
    jne dp_done_x
    lea cmdmsg(%rip), %rdi
    mov $cmdmsg_len, %rsi
    call print
    /* ここで落ちる: アドレス 0 への書き込み。 */
    xor %eax, %eax
    mov %rax, (%rax)
    xor %eax, %eax
    jmp dp_done
dp_done_x:
    xor %eax, %eax
    jmp dp_done
dp_done:
    add $104, %rsp
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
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
    .ascii "PrismEvilGui8Win"
    .byte 0
title:
    .ascii "EVIL8"
    .byte 0
str_aa:
    .ascii "aa"
    .byte 0
str_bb:
    .ascii "bb"
    .byte 0
str_cc:
    .ascii "cc"
    .byte 0
upmsg:
    .ascii "evil8: ready\n"
    .set upmsg_len, . - upmsg
initmsg:
    .ascii "evil8: init\n"
    .set initmsg_len, . - initmsg
cmdmsg:
    .ascii "evil8: selchg\n"
    .set cmdmsg_len, . - cmdmsg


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
    /* ILT USER32.dll (13 本) */
    .org 0x120
    .quad 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0x26E0, 0x2700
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
    .globl __imp_GetMessageA
    .set __imp_GetMessageA, 0x140002340
    .quad 0x2600
    .globl __imp_TranslateMessage
    .set __imp_TranslateMessage, 0x140002348
    .quad 0x2620
    .globl __imp_DispatchMessageA
    .set __imp_DispatchMessageA, 0x140002350
    .quad 0x2640
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x140002358
    .quad 0x2660
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002360
    .quad 0x2680
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x140002368
    .quad 0x26A0
    .globl __imp_DialogBoxParamA
    .set __imp_DialogBoxParamA, 0x140002370
    .quad 0x26C0
    .globl __imp_SendMessageA
    .set __imp_SendMessageA, 0x140002378
    .quad 0x26E0
    .globl __imp_GetDlgItem
    .set __imp_GetDlgItem, 0x140002380
    .quad 0x2700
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
    .ascii "GetMessageA"
    .byte 0
    .org 0x620
    .short 0
    .ascii "TranslateMessage"
    .byte 0
    .org 0x640
    .short 0
    .ascii "DispatchMessageA"
    .byte 0
    .org 0x660
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x680
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x6A0
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "DialogBoxParamA"
    .byte 0
    .org 0x6E0
    .short 0
    .ascii "SendMessageA"
    .byte 0
    .org 0x700
    .short 0
    .ascii "GetDlgItem"
    .byte 0
    /* DLL names */
    .org 0xD00
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0xD20
    .ascii "USER32.dll"
    .byte 0

    /* ---- データ (0xE00 から)。先頭はダイアログ
     * テンプレート (項目は .balign 4)。 ---- */
    .org 0xE00
    .globl tmpl
tmpl:
    .long 0x90000040            /* POPUP | VISIBLE | DS_SETFONT */
    .long 0
    .short 1                    /* cdit */
    .short 30, 20, 170, 110
    .short 0
    .short 0
    .short 'E', '8', 0
    .short 8
    .short 'T', 'e', 's', 't', 'F', 'a', 'c', 'e', 0
    /* 項目 1: COMBOBOX ID 601、(10,10) 100x40、
     * CBS_DROPDOWN */
    .balign 4
    .long 0x50000002, 0
    .short 10, 10, 100, 40, 601
    .short 0xFFFF, 0x85
    .short 0
    .short 0
    .globl wc
wc:
    .long 80                    /* cbSize */
    .long 0                     /* style */
    .quad wndproc               /* lpfnWndProc */
    .long 0                     /* cbClsExtra */
    .long 0                     /* cbWndExtra */
    .quad 0                     /* hInstance */
    .quad 0                     /* hIcon */
    .quad 0                     /* hCursor */
    .quad 6                     /* hbrBackground = COLOR_WINDOW+1 */
    .quad 0                     /* lpszMenuName */
    .quad classname             /* lpszClassName */
    .quad 0                     /* hIconSm */
    .globl msgbuf
msgbuf:
    .space 48
    .globl hwnd
hwnd:
    .quad 0
    .globl written
written:
    .quad 0
