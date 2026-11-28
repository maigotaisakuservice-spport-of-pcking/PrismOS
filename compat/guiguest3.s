/* PrismOS — メニュー・LISTBOX・共通ダイアログを使う
 * PE ゲスト (27H2 段階 5)。
 *
 * 本物の GUI アプリとして:
 *   メニューバー (File: 開く/区切り/終了、Help: About) を
 *   付け、LISTBOX に 3 項目を入れて数を数え (LB_GETCOUNT)、
 *   項目のクリックで LBN_SELCHANGE を受けて選択を報告し、
 *   File→開く で GetOpenFileNameA (フィルタ *.txt、
 *   初期名 about.txt) を開いて選ばれたパスを報告する。
 * WndProc の動作:
 *   WM_PAINT: 全面を濃い青灰色で塗る。
 *   WM_COMMAND: ID 201 は開くダイアログ、ID 202 は終了、
 *     ID 203 は STATIC を "ABOUT" に変えて報告、
 *     ID 301 の LBN_SELCHANGE は選択項目を報告。
 *   WM_KEYDOWN: 'Q' は SendMessage(WM_CLOSE) で閉じる。
 *   WM_CLOSE: DestroyWindow。WM_DESTROY: PostQuitMessage。
 * 終了コード: 正常 0、クラス登録失敗 30、親作成失敗 31、
 * メニュー作成 36、項目追加 37、SetMenu 38、LISTBOX
 * 作成 39、STATIC 作成 40、項目追加 41、個数不一致 42。
 * 配置は build-gui3pe-guest.py のリンカスクリプトと一致:
 *   .text = RVA 0x1000、.idata = RVA 0x2000、
 *   イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $248, %rsp
    /* RegisterClassExA(&wc) */
    lea wc(%rip), %rcx
    call *__imp_RegisterClassExA(%rip)
    test %rax, %rax
    je fail30
    /* CreateWindowExA(0, class, title, style, 40, 30,
       480, 340, 0, 0, 0, 0) */
    xor %ecx, %ecx
    lea classname(%rip), %rdx
    lea title(%rip), %r8
    mov $0x10CF0000, %r9d       /* WS_OVERLAPPEDWINDOW | WS_VISIBLE */
    movq $40, 32(%rsp)          /* x */
    movq $30, 40(%rsp)          /* y */
    movq $480, 48(%rsp)         /* w */
    movq $340, 56(%rsp)         /* h */
    movq $0, 64(%rsp)           /* parent */
    movq $0, 72(%rsp)           /* menu */
    movq $0, 80(%rsp)           /* hInstance */
    movq $0, 88(%rsp)           /* param */
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail31
    mov %rax, hwnd(%rip)
    /* メニュー組み立て */
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail36
    mov %rax, hfile(%rip)
    mov %rax, %rcx
    xor %edx, %edx              /* MF_STRING */
    mov $201, %r8
    lea mi_open(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    mov hfile(%rip), %rcx
    mov $0x800, %edx            /* MF_SEPARATOR */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    mov hfile(%rip), %rcx
    xor %edx, %edx
    mov $202, %r8
    lea mi_exit(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail36
    mov %rax, hhelp(%rip)
    mov %rax, %rcx
    xor %edx, %edx
    mov $203, %r8
    lea mi_about(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    call *__imp_CreateMenu(%rip)
    test %rax, %rax
    je fail36
    mov %rax, hbar(%rip)
    mov %rax, %rcx
    mov $0x10, %edx             /* MF_POPUP */
    mov hfile(%rip), %r8
    lea mi_file(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    mov hbar(%rip), %rcx
    mov $0x10, %edx
    mov hhelp(%rip), %r8
    lea mi_help(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    /* SetMenu(hwnd, hbar) */
    mov hwnd(%rip), %rcx
    mov hbar(%rip), %rdx
    call *__imp_SetMenu(%rip)
    test %rax, %rax
    je fail38
    /* LISTBOX 子 (20,40) 200x120、ID 301 */
    lea cls_listbox(%rip), %rax
    mov %rax, cc_class(%rip)
    movq $0, cc_name(%rip)
    movq $0x50000000, cc_style(%rip)
    movq $20, cc_x(%rip)
    movq $40, cc_y(%rip)
    movq $200, cc_w(%rip)
    movq $120, cc_h(%rip)
    movq $301, cc_id(%rip)
    call mkchild
    test %rax, %rax
    je fail39
    mov %rax, hlist(%rip)
    /* STATIC 子 "READY" (20,180) 300x36、ID 302 */
    lea cls_static(%rip), %rax
    mov %rax, cc_class(%rip)
    lea txt_ready(%rip), %rax
    mov %rax, cc_name(%rip)
    movq $0x50000000, cc_style(%rip)
    movq $20, cc_x(%rip)
    movq $180, cc_y(%rip)
    movq $300, cc_w(%rip)
    movq $36, cc_h(%rip)
    movq $302, cc_id(%rip)
    call mkchild
    test %rax, %rax
    je fail40
    mov %rax, hstatic(%rip)
    /* LB_ADDSTRING x3 (戻り値は 0, 1, 2 のはず) */
    mov hlist(%rip), %rcx
    mov $0x180, %edx            /* LB_ADDSTRING */
    xor %r8d, %r8d
    lea lb_one(%rip), %r9
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail41
    mov hlist(%rip), %rcx
    mov $0x180, %edx
    xor %r8d, %r8d
    lea lb_two(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail41
    mov hlist(%rip), %rcx
    mov $0x180, %edx
    xor %r8d, %r8d
    lea lb_three(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail41
    /* LB_GETCOUNT == 3 を確かめて報告する */
    mov hlist(%rip), %rcx
    mov $0x18B, %edx            /* LB_GETCOUNT */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $3, %rax
    jne fail42
    lea cntmsg(%rip), %rdi
    mov $cntmsg_len, %rsi
    call print
    /* LB_SETCURSEL 0 */
    mov hlist(%rip), %rcx
    mov $0x186, %edx            /* LB_SETCURSEL */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    /* ShowWindow(hwnd, 1) / UpdateWindow(hwnd) */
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
    lea donemsg(%rip), %rdi
    mov $donemsg_len, %rsi
    call print
    xor %ecx, %ecx
    call *__imp_ExitProcess(%rip)
fail30:
    mov $30, %ecx
    call *__imp_ExitProcess(%rip)
fail31:
    mov $31, %ecx
    call *__imp_ExitProcess(%rip)
fail36:
    mov $36, %ecx
    call *__imp_ExitProcess(%rip)
fail37:
    mov $37, %ecx
    call *__imp_ExitProcess(%rip)
fail38:
    mov $38, %ecx
    call *__imp_ExitProcess(%rip)
fail39:
    mov $39, %ecx
    call *__imp_ExitProcess(%rip)
fail40:
    mov $40, %ecx
    call *__imp_ExitProcess(%rip)
fail41:
    mov $41, %ecx
    call *__imp_ExitProcess(%rip)
fail42:
    mov $42, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

/* 子窓を作る (cc_* の全域変数から引数を取る)。 */
mkchild:
    sub $248, %rsp
    xor %ecx, %ecx
    mov cc_class(%rip), %rdx
    mov cc_name(%rip), %r8
    mov cc_style(%rip), %r9d
    mov cc_x(%rip), %rax
    mov %rax, 32(%rsp)
    mov cc_y(%rip), %rax
    mov %rax, 40(%rsp)
    mov cc_w(%rip), %rax
    mov %rax, 48(%rsp)
    mov cc_h(%rip), %rax
    mov %rax, 56(%rsp)
    mov hwnd(%rip), %rax
    mov %rax, 64(%rsp)
    mov cc_id(%rip), %rax
    mov %rax, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    add $248, %rsp
    ret

/* 標準出力へ書く (rdi = 文字列、rsi = 長さ)。 */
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

/* ---- WndProc (rcx=hwnd, rdx=msg, r8=wp, r9=lp) ---- */
    .globl wndproc
wndproc:
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    sub $248, %rsp
    mov %rcx, %rbx
    mov %rdx, %r12
    mov %r8, %r13
    mov %r9, %r14
    cmp $0x000F, %r12d          /* WM_PAINT */
    je wp_paint
    cmp $0x0111, %r12d          /* WM_COMMAND */
    je wp_command
    cmp $0x0100, %r12d          /* WM_KEYDOWN */
    je wp_key
    cmp $0x0010, %r12d          /* WM_CLOSE */
    je wp_close
    cmp $0x0002, %r12d          /* WM_DESTROY */
    je wp_destroy
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wp_paint:
    mov %rbx, %rcx
    lea ps(%rip), %rdx
    call *__imp_BeginPaint(%rip)
    mov %rax, %r15
    mov $0x2E4053, %ecx
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, 160(%rsp)
    mov %r15, %rcx
    lea clientrect(%rip), %rdx
    mov %rax, %r8
    call *__imp_FillRect(%rip)
    mov 160(%rsp), %rcx
    call *__imp_DeleteObject(%rip)
    mov %rbx, %rcx
    lea ps(%rip), %rdx
    call *__imp_EndPaint(%rip)
    xor %eax, %eax
    jmp wp_done
wp_command:
    mov %r13d, %eax
    shr $16, %eax
    cmp $1, %eax                /* LBN_SELCHANGE */
    je wc_selchange_check
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $201, %eax
    je wc_open
    cmp $202, %eax
    je wc_exit
    cmp $203, %eax
    je wc_about
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wc_selchange_check:
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $301, %eax              /* LISTBOX の ID */
    je wc_selchange
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wc_selchange:
    /* LB_GETCURSEL → LB_GETTEXT で選択を報告する */
    mov hlist(%rip), %rcx
    mov $0x188, %edx            /* LB_GETCURSEL */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    mov %rax, 168(%rsp)         /* idx */
    add $'0', %al
    mov %al, selmsg+10(%rip)
    mov hlist(%rip), %rcx
    mov $0x189, %edx            /* LB_GETTEXT */
    mov 168(%rsp), %r8
    lea textbuf(%rip), %r9
    call *__imp_SendMessageA(%rip)
    lea selmsg(%rip), %rdi
    mov $12, %rsi
    call print
    lea textbuf(%rip), %rsi
    xor %eax, %eax
1:  cmpb $0, (%rsi,%rax)
    je 2f
    inc %rax
    jmp 1b
2:  mov %rsi, %rdi
    mov %rax, %rsi
    call print
    lea newline(%rip), %rdi
    mov $1, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wc_open:
    /* OPENFILENAMEA を組み立てて GetOpenFileNameA */
    mov %rbx, ofn+8(%rip)       /* hwndOwner */
    lea ofn(%rip), %rcx
    call *__imp_GetOpenFileNameA(%rip)
    test %rax, %rax
    je 4f
    lea pickprefix(%rip), %rdi
    mov $13, %rsi               /* "gui3: picked=" は 13 文字 */
    call print
    lea filebuf(%rip), %rsi
    xor %eax, %eax
1:  cmpb $0, (%rsi,%rax)
    je 2f
    inc %rax
    jmp 1b
2:  mov %rsi, %rdi
    mov %rax, %rsi
    call print
    lea newline(%rip), %rdi
    mov $1, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
4:  lea cancelmsg(%rip), %rdi
    mov $cancelmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wc_exit:
    mov %rbx, %rcx
    mov $0x0010, %edx           /* WM_CLOSE */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    xor %eax, %eax
    jmp wp_done
wc_about:
    mov hstatic(%rip), %rcx
    lea txt_about(%rip), %rdx
    call *__imp_SetWindowTextA(%rip)
    lea aboutmsg(%rip), %rdi
    mov $aboutmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_key:
    cmp $0x51, %r13d            /* 'Q' */
    je wc_exit
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wp_close:
    mov %rbx, %rcx
    call *__imp_DestroyWindow(%rip)
    xor %eax, %eax
    jmp wp_done
wp_destroy:
    xor %ecx, %ecx
    call *__imp_PostQuitMessage(%rip)
    xor %eax, %eax
    jmp wp_done
wp_done:
    add $248, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    ret

classname:
    .ascii "PrismGui3Win"
    .byte 0
title:
    .ascii "GUI3 PE"
    .byte 0
cls_listbox:
    .ascii "LISTBOX"
    .byte 0
cls_static:
    .ascii "STATIC"
    .byte 0
txt_ready:
    .ascii "READY"
    .byte 0
txt_about:
    .ascii "ABOUT"
    .byte 0
mi_file:
    .ascii "File"
    .byte 0
mi_help:
    .ascii "Help"
    .byte 0
mi_open:
    .ascii "Open..."
    .byte 0
mi_exit:
    .ascii "Exit"
    .byte 0
mi_about:
    .ascii "About"
    .byte 0
lb_one:
    .ascii "one"
    .byte 0
lb_two:
    .ascii "two"
    .byte 0
lb_three:
    .ascii "three"
    .byte 0
ofntitle:
    .ascii "Open"
    .byte 0
newline:
    .ascii "\n"
    .byte 0
upmsg:
    .ascii "gui3: up\n"
    .set upmsg_len, . - upmsg
donemsg:
    .ascii "gui3: done\n"
    .set donemsg_len, . - donemsg
cntmsg:
    .ascii "gui3: lbcount=3\n"
    .set cntmsg_len, . - cntmsg
pickprefix:
    .ascii "gui3: picked="
cancelmsg:
    .ascii "gui3: open cancelled\n"
    .set cancelmsg_len, . - cancelmsg
aboutmsg:
    .ascii "gui3: cmd=203\n"
    .set aboutmsg_len, . - aboutmsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2B00, 0x2300   /* KERNEL32.dll */
    .long 0x2140, 0, 0, 0x2B20, 0x2340   /* USER32.dll */
    .long 0x2200, 0, 0, 0x2B40, 0x2440   /* GDI32.dll */
    .long 0x2220, 0, 0, 0x2B60, 0x2460   /* COMDLG32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll */
    .org 0x100
    .quad 0x2500, 0x2520, 0x2540, 0
    /* ILT USER32.dll */
    .org 0x140
    .quad 0x2560, 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0x26E0, 0x2700, 0x2720, 0x2740, 0x2760, 0x2780
    .quad 0x27A0, 0x27C0, 0
    /* ILT GDI32.dll */
    .org 0x200
    .quad 0x2820, 0x2840, 0
    /* ILT COMDLG32.dll */
    .org 0x220
    .quad 0x2860, 0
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
    .globl __imp_SendMessageA
    .set __imp_SendMessageA, 0x140002378
    .quad 0x2640
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x140002380
    .quad 0x2660
    .globl __imp_BeginPaint
    .set __imp_BeginPaint, 0x140002388
    .quad 0x2680
    .globl __imp_EndPaint
    .set __imp_EndPaint, 0x140002390
    .quad 0x26A0
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002398
    .quad 0x26C0
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x1400023A0
    .quad 0x26E0
    .globl __imp_FillRect
    .set __imp_FillRect, 0x1400023A8
    .quad 0x2700
    .globl __imp_SetWindowTextA
    .set __imp_SetWindowTextA, 0x1400023B0
    .quad 0x2720
    .globl __imp_GetWindowTextA
    .set __imp_GetWindowTextA, 0x1400023B8
    .quad 0x2740
    .globl __imp_CreateMenu
    .set __imp_CreateMenu, 0x1400023C0
    .quad 0x2760
    .globl __imp_CreatePopupMenu
    .set __imp_CreatePopupMenu, 0x1400023C8
    .quad 0x2780
    .globl __imp_AppendMenuA
    .set __imp_AppendMenuA, 0x1400023D0
    .quad 0x27A0
    .globl __imp_SetMenu
    .set __imp_SetMenu, 0x1400023D8
    .quad 0x27C0
    .quad 0
    /* IAT GDI32.dll */
    .org 0x440
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002440
    .quad 0x2820
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002448
    .quad 0x2840
    .quad 0
    /* IAT COMDLG32.dll */
    .org 0x460
    .globl __imp_GetOpenFileNameA
    .set __imp_GetOpenFileNameA, 0x140002460
    .quad 0x2860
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
    .ascii "SendMessageA"
    .byte 0
    .org 0x660
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x680
    .short 0
    .ascii "BeginPaint"
    .byte 0
    .org 0x6A0
    .short 0
    .ascii "EndPaint"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x6E0
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x700
    .short 0
    .ascii "FillRect"
    .byte 0
    .org 0x720
    .short 0
    .ascii "SetWindowTextA"
    .byte 0
    .org 0x740
    .short 0
    .ascii "GetWindowTextA"
    .byte 0
    .org 0x760
    .short 0
    .ascii "CreateMenu"
    .byte 0
    .org 0x780
    .short 0
    .ascii "CreatePopupMenu"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "AppendMenuA"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "SetMenu"
    .byte 0
    .org 0x820
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x840
    .short 0
    .ascii "DeleteObject"
    .byte 0
    .org 0x860
    .short 0
    .ascii "GetOpenFileNameA"
    .byte 0
    /* DLL names */
    .org 0xB00
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0xB20
    .ascii "USER32.dll"
    .byte 0
    .org 0xB40
    .ascii "GDI32.dll"
    .byte 0
    .org 0xB60
    .ascii "COMDLG32.dll"
    .byte 0

    /* ---- データ (0xC00 から) ---- */
    .org 0xC00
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
    .globl ps
ps:
    .space 72
    .globl msgbuf
msgbuf:
    .space 48
    .globl clientrect
clientrect:
    .long 0, 0, 480, 340
    .globl ofn
ofn:
    .long 160                   /* lStructSize */
    .long 0
    .quad 0                     /* hwndOwner (実行時に設定) */
    .quad 0                     /* hInstance */
    .quad offilter              /* lpstrFilter */
    .quad 0                     /* lpstrCustomFilter */
    .long 0                     /* nMaxCustFilter */
    .long 1                     /* nFilterIndex */
    .quad filebuf               /* lpstrFile */
    .long 128                   /* nMaxFile */
    .long 0
    .quad 0                     /* lpstrFileTitle */
    .long 0                     /* nMaxFileTitle */
    .long 0
    .quad 0                     /* lpstrInitialDir */
    .quad ofntitle              /* lpstrTitle */
    .long 0                     /* Flags */
    .long 0
    .short 0                    /* nFileOffset */
    .short 0                    /* nFileExtension */
    .long 0
    .quad 0                     /* lpstrDefExt */
    .quad 0                     /* lCustData */
    .quad 0                     /* lpfnHook */
    .quad 0                     /* lpTemplateName */
    .quad 0                     /* pvReserved */
    .long 0                     /* dwReserved */
    .long 0                     /* FlagsEx */
    .globl offilter
offilter:
    .ascii "Text files"
    .byte 0
    .ascii "*.txt"
    .byte 0, 0
    .globl filebuf
filebuf:
    .ascii "about.txt"
    .byte 0
    .space 118
    .globl textbuf
textbuf:
    .space 64
    /* 選択報告の型文字列は書き換えるので .idata (書き込み
     * 可) に置く。.text は読み取り専用に載る。 */
    .globl selmsg
selmsg:
    .ascii "gui3: sel=0:"
    .byte 0
    .space 4
    .globl hwnd
hwnd:
    .quad 0
    .globl hfile
hfile:
    .quad 0
    .globl hhelp
hhelp:
    .quad 0
    .globl hbar
hbar:
    .quad 0
    .globl hlist
hlist:
    .quad 0
    .globl hstatic
hstatic:
    .quad 0
    .globl cc_class
cc_class:
    .quad 0
    .globl cc_name
cc_name:
    .quad 0
    .globl cc_style
cc_style:
    .quad 0
    .globl cc_x
cc_x:
    .quad 0
    .globl cc_y
cc_y:
    .quad 0
    .globl cc_w
cc_w:
    .quad 0
    .globl cc_h
cc_h:
    .quad 0
    .globl cc_id
cc_id:
    .quad 0
    .globl written
written:
    .quad 0
