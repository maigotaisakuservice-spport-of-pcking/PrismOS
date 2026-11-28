/* PrismOS — ダイアログテンプレートと EDIT メッセージを
 * 使う PE ゲスト (27H2 段階 9)。
 *
 * 本物の GUI アプリとして:
 *   窓 A (40,30) 480x340 を作り、DialogBoxParamA で
 *   テンプレート (EDIT 101 / STATIC 100 / LISTBOX 102 /
 *   OK 1 / Cancel 2) のモーダルダイアログを開く。
 *   DlgProc は WM_INITDIALOG で lParam (0x1234) を
 *   確かめ、SetDlgItemTextA で EDIT に "abc" を入れ、
 *   LISTBOX に "one" / "two" を足して "gui7: init" と
 *   報告する。テストがリストをクリックすると
 *   LBN_SELCHANGE が来て "gui7: lbsel"、EDIT を
 *   クリックして 'Z' を打つと EN_CHANGE が来る
 *   (報告はしない)。OK をクリックすると DlgProc が
 *   EDIT の中身を "gui7: edit=..." と報告して
 *   EndDialog(42) し、呼び出し側は戻り値 42 を確かめて
 *   "gui7: ret ok" と報告する。
 *   続いて複数行 EDIT (ID 301) を A の子に作り、
 *   "ab\r\ncd" を入れて EM_GETLINECOUNT /
 *   EM_SETSEL / EM_GETSEL / EM_REPLACESEL を通し、
 *   結果が "aXcd" になることを確かめて
 *   "gui7: em ok" と報告する。
 *   最後に CreateDialogParamA で同じテンプレートを
 *   モードレスで開く (DlgProc2 が "gui7: minit")。
 *   EndDialog はモードレスに効かない (戻り値 0) ことを
 *   確かめて "gui7: enddlg0"、テストが OK をクリック
 *   すると DlgProc2 が "gui7: modeless ok" と報告して
 *   DestroyWindow で閉じる。'Q' で A を閉じて
 *   "gui7: done"、正常終了する。
 * 終了コード: 正常 0、クラス 30、A 31、子 EDIT 32、
 * 初期化引数 80、ダイアログ戻り値 81、行数 82、
 * 選択取得 83、置換結果 84、モードレス作成 85、
 * モードレスへの EndDialog 86。
 * 配置は build-gui7pe-guest.py と一致: .text = RVA
 * 0x1000、.idata = RVA 0x2000、ベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $248, %rsp
    /* RegisterClassExA(&wc) */
    lea wc(%rip), %rcx
    call *__imp_RegisterClassExA(%rip)
    test %rax, %rax
    je fail30
    /* 窓 A: (40,30) 480x340 */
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
    lea upmsg(%rip), %rdi
    mov $upmsg_len, %rsi
    call print
    /* ---- モーダルダイアログ ---- */
    /* DialogBoxParamA(0, tmpl, A, dlgproc, 0x1234) */
    xor %ecx, %ecx
    lea tmpl(%rip), %rdx
    mov hwndA(%rip), %r8
    lea dlgproc(%rip), %r9
    movq $0x1234, 32(%rsp)
    call *__imp_DialogBoxParamA(%rip)
    cmp $42, %rax
    jne fail81
    lea retmsg(%rip), %rdi
    mov $retmsg_len, %rsi
    call print
    /* ---- EM_* メッセージ ---- */
    /* 複数行 EDIT (10,290) 200x40、ID 301 */
    xor %ecx, %ecx
    lea cls_edit(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000004, %r9d       /* CHILD | VISIBLE | ES_MULTILINE */
    movq $10, 32(%rsp)
    movq $290, 40(%rsp)
    movq $200, 48(%rsp)
    movq $40, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $301, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail32
    mov %rax, hedit(%rip)
    /* SetWindowTextA(hedit, "ab\r\ncd") */
    mov %rax, %rcx
    lea abcd(%rip), %rdx
    call *__imp_SetWindowTextA(%rip)
    /* EM_GETLINECOUNT == 2 */
    mov hedit(%rip), %rcx
    mov $0xBA, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail82
    /* EM_SETSEL(1, 4) */
    mov hedit(%rip), %rcx
    mov $0xB1, %edx
    mov $1, %r8d
    mov $4, %r9d
    call *__imp_SendMessageA(%rip)
    /* EM_GETSEL(&lo, &hi) == 0x00040001、lo=1、hi=4 */
    mov hedit(%rip), %rcx
    mov $0xB0, %edx
    lea selbuf(%rip), %r8
    lea selbuf+4(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $0x00040001, %rax
    jne fail83
    cmpl $1, selbuf(%rip)
    jne fail83
    cmpl $4, selbuf+4(%rip)
    jne fail83
    /* EM_REPLACESEL(0, "X") → "aXcd" */
    mov hedit(%rip), %rcx
    mov $0xC2, %edx
    xor %r8d, %r8d
    lea str_x(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov hedit(%rip), %rcx
    lea txtbuf(%rip), %rdx
    mov $64, %r8d
    call *__imp_GetWindowTextA(%rip)
    cmp $4, %rax
    jne fail84
    lea txtbuf(%rip), %rsi
    lea axcd(%rip), %rdi
    call streq
    test %rax, %rax
    je fail84
    lea emmsg(%rip), %rdi
    mov $emmsg_len, %rsi
    call print
    /* ---- モードレスダイアログ ---- */
    /* CreateDialogParamA(0, tmpl, A, dlgproc2, 0) */
    xor %ecx, %ecx
    lea tmpl(%rip), %rdx
    mov hwndA(%rip), %r8
    lea dlgproc2(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_CreateDialogParamA(%rip)
    test %rax, %rax
    je fail85
    mov %rax, hmdlg(%rip)
    lea mlmsg(%rip), %rdi
    mov $mlmsg_len, %rsi
    call print
    /* EndDialog(モードレス, 5) は失敗 (0) のはず。 */
    mov hmdlg(%rip), %rcx
    mov $5, %edx
    call *__imp_EndDialog(%rip)
    test %rax, %rax
    jne fail86
    lea ed0msg(%rip), %rdi
    mov $ed0msg_len, %rsi
    call print
    /* メッセージループ ('Q' で終了)。 */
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
fail32:
    mov $32, %ecx
    call *__imp_ExitProcess(%rip)
fail81:
    mov $81, %ecx
    call *__imp_ExitProcess(%rip)
fail82:
    mov $82, %ecx
    call *__imp_ExitProcess(%rip)
fail83:
    mov $83, %ecx
    call *__imp_ExitProcess(%rip)
fail84:
    mov $84, %ecx
    call *__imp_ExitProcess(%rip)
fail85:
    mov $85, %ecx
    call *__imp_ExitProcess(%rip)
fail86:
    mov $86, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

/* 文字列比較 (rsi と rdi、両方 NUL 終端)。
 * 一致すれば rax = 1。 */
streq:
1:  movzbq (%rsi), %rax
    movzbq (%rdi), %rcx
    cmp %rcx, %rax
    jne 2f
    test %rax, %rax
    je 3f
    inc %rsi
    inc %rdi
    jmp 1b
2:  xor %eax, %eax
    ret
3:  mov $1, %rax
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

/* ---- DlgProc (モーダル用) ---- */
    .globl dlgproc
dlgproc:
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
    cmp $0x0110, %r12d          /* WM_INITDIALOG */
    je dp_init
    cmp $0x0111, %r12d          /* WM_COMMAND */
    je dp_cmd
    xor %eax, %eax
    jmp dp_done
dp_init:
    cmp $0x1234, %r14
    jne fail80
    /* SetDlgItemTextA(hwnd, 101, "abc") */
    mov %rbx, %rcx
    mov $101, %edx
    lea abc(%rip), %r8
    call *__imp_SetDlgItemTextA(%rip)
    /* LISTBOX へ "one" / "two" を足す。 */
    mov %rbx, %rcx
    mov $102, %edx
    call *__imp_GetDlgItem(%rip)
    mov %rax, 160(%rsp)
    mov %rax, %rcx
    mov $0x180, %edx            /* LB_ADDSTRING */
    xor %r8d, %r8d
    lea str_one(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov 160(%rsp), %rcx
    mov $0x180, %edx
    xor %r8d, %r8d
    lea str_two(%rip), %r9
    call *__imp_SendMessageA(%rip)
    lea initmsg(%rip), %rdi
    mov $initmsg_len, %rsi
    call print
    mov $1, %eax
    jmp dp_done
dp_cmd:
    mov %r13d, %eax
    and $0xFFFF, %eax           /* コントロール ID */
    cmp $102, %eax
    je dp_lb
    cmp $1, %eax                /* IDOK */
    je dp_ok
    cmp $2, %eax                /* IDCANCEL */
    je dp_cancel
    xor %eax, %eax
    jmp dp_done
dp_lb:
    mov %r13, %rax
    shr $16, %rax
    and $0xFFFF, %eax
    cmp $1, %eax                /* LBN_SELCHANGE */
    jne dp_ret0
    lea lbmsg(%rip), %rdi
    mov $lbmsg_len, %rsi
    call print
    mov $1, %eax
    jmp dp_done
dp_ok:
    /* GetDlgItemTextA(hwnd, 101, txtbuf, 64) */
    mov %rbx, %rcx
    mov $101, %edx
    lea txtbuf(%rip), %r8
    mov $64, %r9d
    call *__imp_GetDlgItemTextA(%rip)
    mov %rax, 160(%rsp)
    lea editpre(%rip), %rdi
    mov $editpre_len, %rsi
    call print
    lea txtbuf(%rip), %rdi
    mov 160(%rsp), %rsi
    call print
    lea nl(%rip), %rdi
    mov $1, %rsi
    call print
    /* EndDialog(hwnd, 42) */
    mov %rbx, %rcx
    mov $42, %edx
    call *__imp_EndDialog(%rip)
    mov $1, %eax
    jmp dp_done
dp_cancel:
    mov %rbx, %rcx
    mov $7, %edx
    call *__imp_EndDialog(%rip)
    mov $1, %eax
    jmp dp_done
dp_ret0:
    xor %eax, %eax
    jmp dp_done
fail80:
    mov $80, %ecx
    call *__imp_ExitProcess(%rip)
dp_done:
    add $248, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    ret

/* ---- DlgProc2 (モードレス用) ---- */
    .globl dlgproc2
dlgproc2:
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
    cmp $0x0110, %r12d          /* WM_INITDIALOG */
    je dp2_init
    cmp $0x0111, %r12d          /* WM_COMMAND */
    je dp2_cmd
    xor %eax, %eax
    jmp dp2_done
dp2_init:
    mov %rbx, %rcx
    mov $101, %edx
    lea mltext(%rip), %r8
    call *__imp_SetDlgItemTextA(%rip)
    lea minitmsg(%rip), %rdi
    mov $minitmsg_len, %rsi
    call print
    mov $1, %eax
    jmp dp2_done
dp2_cmd:
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $1, %eax                /* IDOK */
    jne dp2_ret0
    lea mokmsg(%rip), %rdi
    mov $mokmsg_len, %rsi
    call print
    mov %rbx, %rcx
    call *__imp_DestroyWindow(%rip)
    mov $1, %eax
    jmp dp2_done
dp2_ret0:
    xor %eax, %eax
    jmp dp2_done
dp2_done:
    add $248, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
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
    mov $0x3A6EA5, %ecx         /* A は青 */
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
wp_key:
    cmp $0x51, %r13d            /* 'Q' */
    je wk_quit
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wk_quit:
    mov hwndA(%rip), %rcx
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
    .ascii "PrismGui7Win"
    .byte 0
title:
    .ascii "GUI7 A"
    .byte 0
cls_edit:
    .ascii "EDIT"
    .byte 0
abc:
    .ascii "abc"
    .byte 0
mltext:
    .ascii "ml"
    .byte 0
str_one:
    .ascii "one"
    .byte 0
str_two:
    .ascii "two"
    .byte 0
str_x:
    .ascii "X"
    .byte 0
abcd:
    .ascii "ab\r\ncd"
    .byte 0
axcd:
    .ascii "aXcd"
    .byte 0
nl:
    .ascii "\n"
upmsg:
    .ascii "gui7: up\n"
    .set upmsg_len, . - upmsg
initmsg:
    .ascii "gui7: init\n"
    .set initmsg_len, . - initmsg
lbmsg:
    .ascii "gui7: lbsel\n"
    .set lbmsg_len, . - lbmsg
editpre:
    .ascii "gui7: edit="
    .set editpre_len, . - editpre
retmsg:
    .ascii "gui7: ret ok\n"
    .set retmsg_len, . - retmsg
emmsg:
    .ascii "gui7: em ok\n"
    .set emmsg_len, . - emmsg
minitmsg:
    .ascii "gui7: minit\n"
    .set minitmsg_len, . - minitmsg
mlmsg:
    .ascii "gui7: modeless up\n"
    .set mlmsg_len, . - mlmsg
ed0msg:
    .ascii "gui7: enddlg0\n"
    .set ed0msg_len, . - ed0msg
mokmsg:
    .ascii "gui7: modeless ok\n"
    .set mokmsg_len, . - mokmsg
donemsg:
    .ascii "gui7: done\n"
    .set donemsg_len, . - donemsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2D00, 0x2300   /* KERNEL32.dll */
    .long 0x2140, 0, 0, 0x2D20, 0x2340   /* USER32.dll */
    .long 0x2240, 0, 0, 0x2D40, 0x2440   /* GDI32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll (3 本) */
    .org 0x100
    .quad 0x2500, 0x2520, 0x2540, 0
    /* ILT USER32.dll (22 本) */
    .org 0x140
    .quad 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600, 0x2620
    .quad 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0, 0x26E0
    .quad 0x2700, 0x2720, 0x2740, 0x2760, 0x2780, 0x27A0
    .quad 0x27C0, 0x27E0, 0x2800, 0x2820
    .quad 0
    /* ILT GDI32.dll (2 本) */
    .org 0x240
    .quad 0x2920, 0x2940, 0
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
    .quad 0x2580
    .globl __imp_CreateWindowExA
    .set __imp_CreateWindowExA, 0x140002348
    .quad 0x25A0
    .globl __imp_ShowWindow
    .set __imp_ShowWindow, 0x140002350
    .quad 0x25C0
    .globl __imp_UpdateWindow
    .set __imp_UpdateWindow, 0x140002358
    .quad 0x25E0
    .globl __imp_GetMessageA
    .set __imp_GetMessageA, 0x140002360
    .quad 0x2600
    .globl __imp_TranslateMessage
    .set __imp_TranslateMessage, 0x140002368
    .quad 0x2620
    .globl __imp_DispatchMessageA
    .set __imp_DispatchMessageA, 0x140002370
    .quad 0x2640
    .globl __imp_SendMessageA
    .set __imp_SendMessageA, 0x140002378
    .quad 0x2660
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x140002380
    .quad 0x2680
    .globl __imp_BeginPaint
    .set __imp_BeginPaint, 0x140002388
    .quad 0x26A0
    .globl __imp_EndPaint
    .set __imp_EndPaint, 0x140002390
    .quad 0x26C0
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002398
    .quad 0x26E0
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x1400023A0
    .quad 0x2700
    .globl __imp_FillRect
    .set __imp_FillRect, 0x1400023A8
    .quad 0x2720
    .globl __imp_DialogBoxParamA
    .set __imp_DialogBoxParamA, 0x1400023B0
    .quad 0x2740
    .globl __imp_CreateDialogParamA
    .set __imp_CreateDialogParamA, 0x1400023B8
    .quad 0x2760
    .globl __imp_EndDialog
    .set __imp_EndDialog, 0x1400023C0
    .quad 0x2780
    .globl __imp_GetDlgItem
    .set __imp_GetDlgItem, 0x1400023C8
    .quad 0x27A0
    .globl __imp_SetDlgItemTextA
    .set __imp_SetDlgItemTextA, 0x1400023D0
    .quad 0x27C0
    .globl __imp_GetDlgItemTextA
    .set __imp_GetDlgItemTextA, 0x1400023D8
    .quad 0x27E0
    .globl __imp_SetWindowTextA
    .set __imp_SetWindowTextA, 0x1400023E0
    .quad 0x2800
    .globl __imp_GetWindowTextA
    .set __imp_GetWindowTextA, 0x1400023E8
    .quad 0x2820
    .quad 0
    /* IAT GDI32.dll */
    .org 0x440
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002440
    .quad 0x2920
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002448
    .quad 0x2940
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
    .ascii "SendMessageA"
    .byte 0
    .org 0x680
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x6A0
    .short 0
    .ascii "BeginPaint"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "EndPaint"
    .byte 0
    .org 0x6E0
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x700
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x720
    .short 0
    .ascii "FillRect"
    .byte 0
    .org 0x740
    .short 0
    .ascii "DialogBoxParamA"
    .byte 0
    .org 0x760
    .short 0
    .ascii "CreateDialogParamA"
    .byte 0
    .org 0x780
    .short 0
    .ascii "EndDialog"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "GetDlgItem"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "SetDlgItemTextA"
    .byte 0
    .org 0x7E0
    .short 0
    .ascii "GetDlgItemTextA"
    .byte 0
    .org 0x800
    .short 0
    .ascii "SetWindowTextA"
    .byte 0
    .org 0x820
    .short 0
    .ascii "GetWindowTextA"
    .byte 0
    .org 0x920
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x940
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

    /* ---- データ (0xE00 から)。先頭はダイアログ
     * テンプレート (4 バイト境界に置き、項目も
     * .balign 4 でテンプレート相対にそろえる)。 ---- */
    .org 0xE00
    .globl tmpl
tmpl:
    .long 0x90000040            /* POPUP | VISIBLE | DS_SETFONT */
    .long 0                     /* exStyle */
    .short 5                    /* cdit */
    .short 30, 20, 170, 110     /* x, y, cx, cy (単位) */
    .short 0                    /* メニュー無し */
    .short 0                    /* クラス無し (標準) */
    .short 'D', 'l', 'g', '7', 0        /* タイトル */
    .short 8                    /* フォント 8 ポイント */
    .short 'T', 'e', 's', 't', 'F', 'a', 'c', 'e', 0
    /* 項目 1: EDIT ID 101、(10,10) 100x12 */
    .balign 4
    .long 0x50000000, 0
    .short 10, 10, 100, 12, 101
    .short 0xFFFF, 0x81
    .short 0                    /* タイトル (空) */
    .short 0                    /* 作成時データ */
    /* 項目 2: STATIC ID 100、(10,26) 60x8、"Name" */
    .balign 4
    .long 0x50000000, 0
    .short 10, 26, 60, 8, 100
    .short 0xFFFF, 0x82
    .short 'N', 'a', 'm', 'e', 0
    .short 0
    /* 項目 3: LISTBOX ID 102、(120,10) 45x30 */
    .balign 4
    .long 0x50000001, 0         /* LBS_NOTIFY */
    .short 120, 10, 45, 30, 102
    .short 0xFFFF, 0x83
    .short 0
    .short 0
    /* 項目 4: BUTTON ID 1 (IDOK)、(120,90) 40x12、"OK" */
    .balign 4
    .long 0x50000000, 0
    .short 120, 90, 40, 12, 1
    .short 0xFFFF, 0x80
    .short 'O', 'K', 0
    .short 0
    /* 項目 5: BUTTON ID 2 (IDCANCEL)、(70,90) 40x12 */
    .balign 4
    .long 0x50000000, 0
    .short 70, 90, 40, 12, 2
    .short 0xFFFF, 0x80
    .short 'C', 'a', 'n', 'c', 'e', 'l', 0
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
    .globl hmdlg
hmdlg:
    .quad 0
    .globl hedit
hedit:
    .quad 0
    .globl selbuf
selbuf:
    .space 8
    .globl txtbuf
txtbuf:
    .space 64
    .globl written
written:
    .quad 0
