/* PrismOS — 深いサブメニューとメニューのニーモニック、
 * 小さな API (CB_GETDROPPEDCONTROLRECT /
 * CB_GETITEMHEIGHT / LB_GETITEMHEIGHT) を使う PE
 * ゲスト (27H2 段階 13)。
 *
 * 流れ:
 *   1. 窓 A (40,30) 480x340 と子コントロール
 *      (COMBOBOX 701、LISTBOX 702) を作り、
 *      メニューバー (&File / &Deep / A&&B / &Help) と
 *      9 段分のポップアップ連鎖を付けて "gui11: up"。
 *      Deep の連鎖は各段に "&Next" (次段へのサブ
 *      メニュー) と通常項目を持ち、最深の到達可能段
 *      (8 階層目) には "&Bottom" (420)、開けない
 *      9 段目には 421 が入っている。
 *   2. 小さな API をその場で検証し "gui11: api ok":
 *      CB_GETITEMHEIGHT(-1)=24、(0)=20、(3)=-1、
 *      LB_GETITEMHEIGHT=20、CB_GETDROPPEDCONTROLRECT
 *      がコンボ (絶対 (50,190) 200x120、項目 3) の
 *      実寸 (50,190)-(250,276) を返すこと。
 *   3. SetFocus(窓 A) して "gui11: ready"。WM_COMMAND
 *      は "gui11: cmd=<id>" と報告する。テストは
 *      Alt+F で File を開いて x で E&xit (412)、
 *      Alt+H で &Help (402)、Alt+D から Down/Enter で
 *      連鎖を辿り 9 階層目の失敗ののち &Bottom
 *      (420)、Esc の 1 階層戻しを検証し、本体を
 *      クリックして 'Q' で正常終了し "gui11: done"。
 * 終了コード: 正常 0、クラス 30、窓 31、メニュー
 * 作成 32、子 33、AppendMenu / SetMenu 34、
 * API 検証 71〜75。
 * 配置は build-gui11pe-guest.py と一致: .text =
 * RVA 0x1000、.idata = RVA 0x2000、ベース
 * 0x140000000。 */
    .text
    .globl _start
_start:
    sub $248, %rsp
    /* ---- 1. 窓 ---- */
    lea wc(%rip), %rcx
    call *__imp_RegisterClassExA(%rip)
    test %rax, %rax
    je fail30
    xor %ecx, %ecx
    lea classname(%rip), %rdx
    lea title(%rip), %r8
    mov $0x10CF0000, %r9d       /* WS_OVERLAPPEDWINDOW | WS_VISIBLE */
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
    je fail31
    mov %rax, hwndA(%rip)
    mov %rax, %rcx
    mov $1, %edx
    call *__imp_ShowWindow(%rip)
    mov hwndA(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    /* ---- メニュー ---- */
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail32
    mov %rax, hfile(%rip)
    mov %rax, %rcx
    xor %edx, %edx
    mov $411, %r8d
    lea str_open(%rip), %r9
    call append
    mov hfile(%rip), %rcx
    xor %edx, %edx
    mov $412, %r8d
    lea str_exit(%rip), %r9
    call append
    mov hfile(%rip), %rcx
    xor %edx, %edx
    mov $413, %r8d
    lea str_ab(%rip), %r9
    call append
    /* ポップアップ連鎖 9 段 (deep[0] が 1 段目)。 */
    lea deep(%rip), %r12
    mov $9, %r13d
1:  call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail32
    mov %rax, (%r12)
    add $8, %r12
    dec %r13d
    jne 1b
    /* 各段に "&Next" で次段を付ける (8 段目まで)。 */
    lea deep(%rip), %r12
    mov $8, %r13d
1:  mov (%r12), %rcx
    mov $0x10, %edx             /* MF_POPUP */
    mov 8(%r12), %r8
    lea str_next(%rip), %r9
    call append
    add $8, %r12
    dec %r13d
    jne 1b
    /* 1〜7 段目に通常項目 "&Pad" (431〜437)。 */
    lea deep(%rip), %r12
    mov $431, %r13d
1:  mov (%r12), %rcx
    xor %edx, %edx
    mov %r13, %r8
    lea str_pad(%rip), %r9
    call append
    add $8, %r12
    inc %r13d
    cmp $438, %r13d
    jne 1b
    /* 8 段目に "&Bottom" (420)、9 段目にも 421。 */
    mov deep+56(%rip), %rcx
    xor %edx, %edx
    mov $420, %r8d
    lea str_bottom(%rip), %r9
    call append
    mov deep+64(%rip), %rcx
    xor %edx, %edx
    mov $421, %r8d
    lea str_bottom(%rip), %r9
    call append
    /* バー: &File / &Deep / A&&B / &Help。 */
    call *__imp_CreateMenu(%rip)
    test %rax, %rax
    je fail32
    mov %rax, hbar(%rip)
    mov %rax, %rcx
    mov $0x10, %edx
    mov hfile(%rip), %r8
    lea str_file(%rip), %r9
    call append
    mov hbar(%rip), %rcx
    mov $0x10, %edx
    mov deep(%rip), %r8
    lea str_deep(%rip), %r9
    call append
    mov hbar(%rip), %rcx
    xor %edx, %edx
    mov $401, %r8d
    lea str_ab(%rip), %r9
    call append
    mov hbar(%rip), %rcx
    xor %edx, %edx
    mov $402, %r8d
    lea str_help(%rip), %r9
    call append
    mov hwndA(%rip), %rcx
    mov hbar(%rip), %rdx
    call *__imp_SetMenu(%rip)
    cmp $1, %rax
    jne fail34
    /* ---- 子コントロール ---- */
    /* COMBOBOX 701 (DROPDOWN): (10,160) 200x120 */
    xor %ecx, %ecx
    lea cls_combo(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000002, %r9d
    movq $10, 32(%rsp)
    movq $160, 40(%rsp)
    movq $200, 48(%rsp)
    movq $120, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $701, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hcb(%rip)
    /* LISTBOX 702: (10,40) 200x100 */
    xor %ecx, %ecx
    lea cls_listbox(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000000, %r9d
    movq $10, 32(%rsp)
    movq $40, 40(%rsp)
    movq $200, 48(%rsp)
    movq $100, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $702, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hlb(%rip)
    lea upmsg(%rip), %rdi
    call prints

    /* ---- 2. 小さな API の検証 ---- */
    mov hcb(%rip), %rcx
    mov $0x0143, %edx           /* CB_ADDSTRING */
    xor %r8d, %r8d
    lea it_one(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov hcb(%rip), %rcx
    mov $0x0143, %edx
    xor %r8d, %r8d
    lea it_two(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov hcb(%rip), %rcx
    mov $0x0143, %edx
    xor %r8d, %r8d
    lea it_three(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov hlb(%rip), %rcx
    mov $0x0180, %edx           /* LB_ADDSTRING */
    xor %r8d, %r8d
    lea it_one(%rip), %r9
    call *__imp_SendMessageA(%rip)
    /* CB_GETITEMHEIGHT(-1) == 24 (編集部の高さ) */
    mov hcb(%rip), %rcx
    mov $0x0154, %edx
    mov $-1, %r8
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $24, %rax
    jne fail71
    /* CB_GETITEMHEIGHT(0) == 20 (行高) */
    mov hcb(%rip), %rcx
    mov $0x0154, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $20, %rax
    jne fail72
    /* CB_GETITEMHEIGHT(3) == -1 (範囲外) */
    mov hcb(%rip), %rcx
    mov $0x0154, %edx
    mov $3, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $-1, %rax
    jne fail73
    /* LB_GETITEMHEIGHT == 20 */
    mov hlb(%rip), %rcx
    mov $0x01A1, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $20, %rax
    jne fail74
    /* CB_GETDROPPEDCONTROLRECT == (50,190)-(250,276) */
    mov hcb(%rip), %rcx
    mov $0x015E, %edx
    xor %r8d, %r8d
    lea rectbuf(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail75
    cmpl $50, rectbuf(%rip)
    jne fail75
    cmpl $190, rectbuf+4(%rip)
    jne fail75
    cmpl $250, rectbuf+8(%rip)
    jne fail75
    cmpl $276, rectbuf+12(%rip)
    jne fail75
    lea apiokmsg(%rip), %rdi
    call prints

    /* ---- 3. フォーカスを窓へ戻してループへ ---- */
    mov hwndA(%rip), %rcx
    call *__imp_SetFocus(%rip)
    lea readymsg(%rip), %rdi
    call prints
msgloop:
    lea msgbuf(%rip), %rcx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_GetMessageA(%rip)
    test %rax, %rax
    jle exitloop
    lea msgbuf(%rip), %rax
    cmpl $0x0100, 8(%rax)       /* WM_KEYDOWN */
    jne 1f
    cmpq $0x51, 16(%rax)        /* 'Q' */
    jne 1f
    mov hwndA(%rip), %rcx
    call *__imp_DestroyWindow(%rip)
    jmp msgloop
1:  lea msgbuf(%rip), %rcx
    call *__imp_TranslateMessage(%rip)
    lea msgbuf(%rip), %rcx
    call *__imp_DispatchMessageA(%rip)
    jmp msgloop
exitloop:
    lea donemsg(%rip), %rdi
    call prints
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
fail71:
    mov $71, %ecx
    call *__imp_ExitProcess(%rip)
fail72:
    mov $72, %ecx
    call *__imp_ExitProcess(%rip)
fail73:
    mov $73, %ecx
    call *__imp_ExitProcess(%rip)
fail74:
    mov $74, %ecx
    call *__imp_ExitProcess(%rip)
fail75:
    mov $75, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

/* AppendMenuA の定型 (失敗は 34)。 */
append:
    sub $40, %rsp
    call *__imp_AppendMenuA(%rip)
    cmp $1, %rax
    jne fail34
    add $40, %rsp
    ret

/* "gui11: cmd=<id>" を出す (edi = id)。 */
report_cmd:
    push %r12
    push %r13
    sub $40, %rsp
    mov %edi, %r12d
    lea cmdpre(%rip), %rdi
    call prints
    lea numbuf+16(%rip), %r13
    mov %r12d, %eax
1:  xor %edx, %edx
    mov $10, %r8d
    div %r8d
    add $'0', %dl
    dec %r13
    mov %dl, (%r13)
    test %rax, %rax
    jne 1b
    mov %r13, %rdi
    lea numbuf+16(%rip), %rsi
    sub %r13, %rsi
    call print
    lea nl(%rip), %rdi
    call prints
    add $40, %rsp
    pop %r13
    pop %r12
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

/* NUL 終端文字列を出す (rdi = 文字列)。 */
prints:
    push %r12
    mov %rdi, %r12
    xor %esi, %esi
1:  cmpb $0, (%r12,%rsi)
    je 2f
    inc %rsi
    jmp 1b
2:  mov %r12, %rdi
    call print
    pop %r12
    ret

/* ---- WndProc (窓 A) ---- */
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
    je wp_cmd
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
    mov $0x2E86C1, %ecx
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
wp_cmd:
    mov %r13, %rdi
    and $0xFFFF, %edi           /* LOWORD(wParam) = id */
    call report_cmd
    xor %eax, %eax
    jmp wp_done
wp_close:
    mov %rbx, %rcx
    call *__imp_DestroyWindow(%rip)
    xor %eax, %eax
    jmp wp_done
wp_destroy:
    cmp hwndA(%rip), %rbx
    jne wp_done_x
    xor %ecx, %ecx
    call *__imp_PostQuitMessage(%rip)
wp_done_x:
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
    .ascii "PrismGui11Win"
    .byte 0
title:
    .ascii "GUI11 A"
    .byte 0
cls_listbox:
    .ascii "LISTBOX"
    .byte 0
cls_combo:
    .ascii "COMBOBOX"
    .byte 0
str_file:
    .ascii "&File"
    .byte 0
str_deep:
    .ascii "&Deep"
    .byte 0
str_open:
    .ascii "&Open"
    .byte 0
str_exit:
    .ascii "E&xit"
    .byte 0
str_ab:
    .ascii "A&&B"
    .byte 0
str_help:
    .ascii "&Help"
    .byte 0
str_next:
    .ascii "&Next"
    .byte 0
str_pad:
    .ascii "&Pad"
    .byte 0
str_bottom:
    .ascii "&Bottom"
    .byte 0
it_one:
    .ascii "one"
    .byte 0
it_two:
    .ascii "two"
    .byte 0
it_three:
    .ascii "three"
    .byte 0
cmdpre:
    .ascii "gui11: cmd="
    .byte 0
nl:
    .ascii "\n"
    .byte 0
upmsg:
    .ascii "gui11: up\n"
    .byte 0
apiokmsg:
    .ascii "gui11: api ok\n"
    .byte 0
readymsg:
    .ascii "gui11: ready\n"
    .byte 0
donemsg:
    .ascii "gui11: done\n"
    .byte 0


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2D00, 0x2300   /* KERNEL32.dll */
    .long 0x2140, 0, 0, 0x2D20, 0x2340   /* USER32.dll */
    .long 0x2280, 0, 0, 0x2D40, 0x2480   /* GDI32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll (3 本) */
    .org 0x100
    .quad 0x2500, 0x2520, 0x2540, 0
    /* ILT USER32.dll (19 本) */
    .org 0x140
    .quad 0x2560, 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0x26E0, 0x2700, 0x2720, 0x2740, 0x2760, 0x2780
    .quad 0x27A0
    .quad 0
    /* ILT GDI32.dll (2 本) */
    .org 0x280
    .quad 0x27C0, 0x27E0, 0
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
    .globl __imp_SetFocus
    .set __imp_SetFocus, 0x1400023A8
    .quad 0x2700
    .globl __imp_CreateMenu
    .set __imp_CreateMenu, 0x1400023B0
    .quad 0x2720
    .globl __imp_CreatePopupMenu
    .set __imp_CreatePopupMenu, 0x1400023B8
    .quad 0x2740
    .globl __imp_AppendMenuA
    .set __imp_AppendMenuA, 0x1400023C0
    .quad 0x2760
    .globl __imp_SetMenu
    .set __imp_SetMenu, 0x1400023C8
    .quad 0x2780
    .globl __imp_FillRect
    .set __imp_FillRect, 0x1400023D0
    .quad 0x27A0
    .quad 0
    /* IAT GDI32.dll */
    .org 0x480
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002480
    .quad 0x27C0
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002488
    .quad 0x27E0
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
    .ascii "SetFocus"
    .byte 0
    .org 0x720
    .short 0
    .ascii "CreateMenu"
    .byte 0
    .org 0x740
    .short 0
    .ascii "CreatePopupMenu"
    .byte 0
    .org 0x760
    .short 0
    .ascii "AppendMenuA"
    .byte 0
    .org 0x780
    .short 0
    .ascii "SetMenu"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "FillRect"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x7E0
    .short 0
    .ascii "DeleteObject"
    .byte 0
    /* DLL names */
    .org 0xD00
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0xD20
    .ascii "USER32.dll"
    .byte 0
    .org 0xD40
    .ascii "GDI32.dll"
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
    .globl ps
ps:
    .space 72
    .globl msgbuf
msgbuf:
    .space 48
    .globl clientrect
clientrect:
    .long 0, 0, 480, 340
    .globl hwndA
hwndA:
    .quad 0
    .globl hbar
hbar:
    .quad 0
    .globl hfile
hfile:
    .quad 0
    .globl hcb
hcb:
    .quad 0
    .globl hlb
hlb:
    .quad 0
    .globl deep
deep:
    .space 72
    .globl rectbuf
rectbuf:
    .space 16
    .globl numbuf
numbuf:
    .space 16
    .globl written
written:
    .quad 0
