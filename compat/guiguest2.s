/* PrismOS — 子窓とコントロールを使う PE ゲスト (27H2 段階 4)。
 *
 * 親窓の中に EDIT / BUTTON / STATIC / チェックボックスの
 * 子コントロールを作る本物の GUI アプリ:
 *   EDIT に打った文字を BUTTON のクリックで STATIC へ
 *   写し (WM_COMMAND / BN_CLICKED)、チェックボックスは
 *   BM_GETCHECK で状態を読み、最後に MessageBoxA を
 *   出して IDOK で戻ることを報告する。
 * WndProc の動作:
 *   WM_PAINT: 全面を濃い青灰色で塗る。
 *   WM_COMMAND: ID 102 (ボタン) は EDIT の中身を STATIC
 *     へ写して標準出力へ出し、MessageBoxA を開く。
 *     ID 104 (チェックボックス) は BM_GETCHECK の結果を
 *     標準出力へ出す。その他は DefWindowProcA。
 *   WM_KEYDOWN: 'Q' は SendMessage(WM_CLOSE) で閉じる。
 *   WM_CLOSE: DestroyWindow。WM_DESTROY: PostQuitMessage。
 * 終了コード: 正常 0、クラス登録失敗 30、親作成失敗 31、
 * 子の作成失敗 32 (EDIT) / 33 (BUTTON) / 34 (STATIC) /
 * 35 (チェックボックス)。
 * 配置は build-gui2pe-guest.py のリンカスクリプトと一致:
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
    /* EDIT 子 (20,20) 200x36、ID 101 */
    lea cls_edit(%rip), %rax
    mov %rax, cc_class(%rip)
    movq $0, cc_name(%rip)
    movq $0x50000000, cc_style(%rip)
    movq $20, cc_x(%rip)
    movq $20, cc_y(%rip)
    movq $200, cc_w(%rip)
    movq $36, cc_h(%rip)
    movq $101, cc_id(%rip)
    call mkchild
    test %rax, %rax
    je fail32
    mov %rax, hedit(%rip)
    /* BUTTON 子 "SET" (240,20) 80x36、ID 102 */
    lea cls_button(%rip), %rax
    mov %rax, cc_class(%rip)
    lea txt_set(%rip), %rax
    mov %rax, cc_name(%rip)
    movq $0x50000000, cc_style(%rip)
    movq $240, cc_x(%rip)
    movq $20, cc_y(%rip)
    movq $80, cc_w(%rip)
    movq $36, cc_h(%rip)
    movq $102, cc_id(%rip)
    call mkchild
    test %rax, %rax
    je fail33
    mov %rax, hbtn(%rip)
    /* STATIC 子 "EMPTY" (20,76) 300x36、ID 103 */
    lea cls_static(%rip), %rax
    mov %rax, cc_class(%rip)
    lea txt_empty(%rip), %rax
    mov %rax, cc_name(%rip)
    movq $0x50000000, cc_style(%rip)
    movq $20, cc_x(%rip)
    movq $76, cc_y(%rip)
    movq $300, cc_w(%rip)
    movq $36, cc_h(%rip)
    movq $103, cc_id(%rip)
    call mkchild
    test %rax, %rax
    je fail34
    mov %rax, hstatic(%rip)
    /* チェックボックス "CHK" (340,20) 100x36、ID 104 */
    lea cls_button(%rip), %rax
    mov %rax, cc_class(%rip)
    lea txt_chk(%rip), %rax
    mov %rax, cc_name(%rip)
    movq $0x50000003, cc_style(%rip) /* CHILD|VISIBLE|AUTOCHECKBOX */
    movq $340, cc_x(%rip)
    movq $20, cc_y(%rip)
    movq $100, cc_w(%rip)
    movq $36, cc_h(%rip)
    movq $104, cc_id(%rip)
    call mkchild
    test %rax, %rax
    je fail35
    mov %rax, hcheck(%rip)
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
    jle exitloop                /* 0 = WM_QUIT、負 = エラー */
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
fail32:
    mov $32, %ecx
    call *__imp_ExitProcess(%rip)
fail33:
    mov $33, %ecx
    call *__imp_ExitProcess(%rip)
fail34:
    mov $34, %ecx
    call *__imp_ExitProcess(%rip)
fail35:
    mov $35, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

/* 子窓を作る (cc_* の全域変数から引数を取る)。
 * 戻り値は CreateWindowExA の結果。 */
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
    mov %rcx, %rbx              /* hwnd */
    mov %rdx, %r12              /* msg */
    mov %r8, %r13               /* wParam */
    mov %r9, %r14               /* lParam */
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
    mov %rax, %r15              /* hdc */
    mov $0x2E4053, %ecx
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, 160(%rsp)         /* brush */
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
    and $0xFFFF, %eax           /* コントロール ID */
    cmp $102, %eax
    je wc_button
    cmp $104, %eax
    je wc_check
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wc_button:
    /* GetWindowTextA(hedit, textbuf, 64) */
    mov hedit(%rip), %rcx
    lea textbuf(%rip), %rdx
    mov $64, %r8d
    call *__imp_GetWindowTextA(%rip)
    /* SetWindowTextA(hstatic, textbuf) */
    mov hstatic(%rip), %rcx
    lea textbuf(%rip), %rdx
    call *__imp_SetWindowTextA(%rip)
    /* "gui2: static=" + textbuf + "\n" を出す */
    lea statprefix(%rip), %rdi
    mov $13, %rsi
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
    /* MessageBoxA(hwnd, "Applied", "GUI2", MB_OK) */
    mov %rbx, %rcx
    lea mbtext(%rip), %rdx
    lea mbcap(%rip), %r8
    xor %r9d, %r9d
    call *__imp_MessageBoxA(%rip)
    cmp $1, %rax                /* IDOK */
    jne 3f
    lea mbokmsg(%rip), %rdi
    mov $mbokmsg_len, %rsi
    call print
3:  xor %eax, %eax
    jmp wp_done
wc_check:
    /* SendMessageA(hcheck, BM_GETCHECK, 0, 0) */
    mov hcheck(%rip), %rcx
    mov $0xF0, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    add $'0', %al
    mov %al, chkmsg+12(%rip)
    lea chkmsg(%rip), %rdi
    mov $14, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_key:
    cmp $0x51, %r13d            /* 'Q' */
    je wp_quitkey
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wp_quitkey:
    mov %rbx, %rcx
    mov $0x0010, %edx           /* WM_CLOSE */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    xor %eax, %eax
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
    .ascii "PrismGui2Win"
    .byte 0
title:
    .ascii "GUI2 PE"
    .byte 0
cls_edit:
    .ascii "EDIT"
    .byte 0
cls_button:
    .ascii "BUTTON"
    .byte 0
cls_static:
    .ascii "STATIC"
    .byte 0
txt_set:
    .ascii "SET"
    .byte 0
txt_empty:
    .ascii "EMPTY"
    .byte 0
txt_chk:
    .ascii "CHK"
    .byte 0
mbtext:
    .ascii "Applied"
    .byte 0
mbcap:
    .ascii "GUI2"
    .byte 0
statprefix:
    .ascii "gui2: static="
newline:
    .ascii "\n"
    .byte 0
upmsg:
    .ascii "gui2: controls up\n"
    .set upmsg_len, . - upmsg
donemsg:
    .ascii "gui2: done\n"
    .set donemsg_len, . - donemsg
mbokmsg:
    .ascii "gui2: msgbox ok\n"
    .set mbokmsg_len, . - mbokmsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2060, 0, 0, 0x2560, 0x2180   /* KERNEL32.dll */
    .long 0x2080, 0, 0, 0x2580, 0x21A0   /* USER32.dll */
    .long 0x2120, 0, 0, 0x25A0, 0x2240   /* GDI32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll */
    .org 0x60
    .quad 0x2280, 0x22A0, 0x22C0, 0
    /* ILT USER32.dll */
    .org 0x80
    .quad 0x22E0, 0x2300, 0x2320, 0x2340, 0x2360, 0x2380
    .quad 0x23A0, 0x23C0, 0x23E0, 0x2400, 0x2420, 0x2440
    .quad 0x2460, 0x2480, 0x24A0, 0x24C0, 0x24E0, 0
    /* ILT GDI32.dll */
    .org 0x120
    .quad 0x2500, 0x2520, 0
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
    .globl __imp_SendMessageA
    .set __imp_SendMessageA, 0x1400021D8
    .quad 0x23C0
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x1400021E0
    .quad 0x23E0
    .globl __imp_BeginPaint
    .set __imp_BeginPaint, 0x1400021E8
    .quad 0x2400
    .globl __imp_EndPaint
    .set __imp_EndPaint, 0x1400021F0
    .quad 0x2420
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x1400021F8
    .quad 0x2440
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x140002200
    .quad 0x2460
    .globl __imp_FillRect
    .set __imp_FillRect, 0x140002208
    .quad 0x2480
    .globl __imp_SetWindowTextA
    .set __imp_SetWindowTextA, 0x140002210
    .quad 0x24A0
    .globl __imp_GetWindowTextA
    .set __imp_GetWindowTextA, 0x140002218
    .quad 0x24C0
    .globl __imp_MessageBoxA
    .set __imp_MessageBoxA, 0x140002220
    .quad 0x24E0
    .quad 0
    /* IAT GDI32.dll */
    .org 0x240
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002240
    .quad 0x2500
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002248
    .quad 0x2520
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
    .ascii "SendMessageA"
    .byte 0
    .org 0x3E0
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x400
    .short 0
    .ascii "BeginPaint"
    .byte 0
    .org 0x420
    .short 0
    .ascii "EndPaint"
    .byte 0
    .org 0x440
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x460
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x480
    .short 0
    .ascii "FillRect"
    .byte 0
    .org 0x4A0
    .short 0
    .ascii "SetWindowTextA"
    .byte 0
    .org 0x4C0
    .short 0
    .ascii "GetWindowTextA"
    .byte 0
    .org 0x4E0
    .short 0
    .ascii "MessageBoxA"
    .byte 0
    .org 0x500
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x520
    .short 0
    .ascii "DeleteObject"
    .byte 0
    /* DLL names */
    .org 0x560
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0x580
    .ascii "USER32.dll"
    .byte 0
    .org 0x5A0
    .ascii "GDI32.dll"
    .byte 0

    /* ---- データ (0x600 から) ---- */
    .org 0x600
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
    .globl textbuf
textbuf:
    .space 64
    .globl chkmsg
chkmsg:
    .ascii "gui2: check=0\n"
    .byte 0
    .space 8
    .globl hwnd
hwnd:
    .quad 0
    .globl hedit
hedit:
    .quad 0
    .globl hbtn
hbtn:
    .quad 0
    .globl hstatic
hstatic:
    .quad 0
    .globl hcheck
hcheck:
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

