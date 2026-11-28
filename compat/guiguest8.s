/* PrismOS — COMBOBOX とダイアログのキー処理を使う
 * PE ゲスト (27H2 段階 10)。
 *
 * 本物の GUI アプリとして:
 *   窓 A (40,30) 480x340 を作り、子として COMBOBOX
 *   401 (CBS_DROPDOWN)、EDIT 402 / 403、ボタン 404
 *   (BS_DEFPUSHBUTTON) を置く (402 以外は
 *   WS_TABSTOP 付き)。CB_ADDSTRING で alpha / beta /
 *   gamma を足して件数を確かめ "gui8: combo up" と
 *   報告する。テストがドロップボタンを押すと
 *   CBN_DROPDOWN を "gui8: dropped"、一覧の項目を
 *   押すと CBN_SELCHANGE を受けて選択を
 *   "gui8: sel=2:gamma" の形で報告し、編集部への
 *   打鍵は CBN_EDITCHANGE を "gui8: editchg" と
 *   報告する。EDIT 402 / 403 への打鍵は EN_CHANGE
 *   を "gui8: e402" / "gui8: e403" と報告し (Tab /
 *   Shift+Tab でフォーカスが移ることの確認)、
 *   ボタン 404 のクリックは "gui8: btn"。
 *   本体にフォーカスして 'D' を押すと、メッセージ
 *   ループがテンプレート (EDIT 501 / COMBOBOX 502
 *   DROPDOWNLIST / OK 1 既定 / Cancel 2) の
 *   モーダルダイアログを開く。DlgProc は
 *   WM_INITDIALOG でコンボへ one / two / three を
 *   足して "gui8: dlg init"、CBN_SELCHANGE を
 *   "gui8: dlgcb=0:one" の形で報告する。Enter の
 *   既定ボタンで IDOK が来たら "gui8: dlg ok" と
 *   報告して EndDialog(9)、呼び出し側は 9 を
 *   確かめて "gui8: dlg ret ok"。同じダイアログを
 *   もう一度開き、Esc の IDCANCEL で "gui8: dlg
 *   esc" と報告して EndDialog(2)、戻り値 2 を
 *   確かめて "gui8: dlg esc ok"、最後に
 *   "gui8: done" と報告して正常終了する。
 * 終了コード: 正常 0、クラス 30、A 31、コンボ 32、
 * 子 33、項目追加 34、ダイアログ項目 86、
 * ダイアログ戻り値 (9) 87、(2) 88。
 * 配置は build-gui8pe-guest.py と一致: .text = RVA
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
    /* COMBOBOX 401: (10,10) 200x120、CBS_DROPDOWN */
    xor %ecx, %ecx
    lea cls_combo(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50010002, %r9d       /* CHILD | VISIBLE | TABSTOP | DROPDOWN */
    movq $10, 32(%rsp)
    movq $10, 40(%rsp)
    movq $200, 48(%rsp)
    movq $120, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $401, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail32
    mov %rax, hcombo(%rip)
    /* EDIT 402: (10,150) 200x24 */
    xor %ecx, %ecx
    lea cls_edit(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50010000, %r9d       /* CHILD | VISIBLE | TABSTOP */
    movq $10, 32(%rsp)
    movq $150, 40(%rsp)
    movq $200, 48(%rsp)
    movq $24, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $402, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, he402(%rip)
    /* EDIT 403: (10,190) 200x24 */
    xor %ecx, %ecx
    lea cls_edit(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50010000, %r9d
    movq $10, 32(%rsp)
    movq $190, 40(%rsp)
    movq $200, 48(%rsp)
    movq $24, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $403, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, he403(%rip)
    /* BUTTON 404 "Go": (10,230) 80x26、既定ボタン */
    xor %ecx, %ecx
    lea cls_button(%rip), %rdx
    lea str_go(%rip), %r8
    mov $0x50010001, %r9d       /* TABSTOP | BS_DEFPUSHBUTTON */
    movq $10, 32(%rsp)
    movq $230, 40(%rsp)
    movq $80, 48(%rsp)
    movq $26, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $404, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hb404(%rip)
    /* CB_ADDSTRING x3 と CB_GETCOUNT の往復。 */
    mov hcombo(%rip), %rcx
    mov $0x143, %edx            /* CB_ADDSTRING */
    xor %r8d, %r8d
    lea str_alpha(%rip), %r9
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail34
    mov hcombo(%rip), %rcx
    mov $0x143, %edx
    xor %r8d, %r8d
    lea str_beta(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail34
    mov hcombo(%rip), %rcx
    mov $0x143, %edx
    xor %r8d, %r8d
    lea str_gamma(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail34
    mov hcombo(%rip), %rcx
    mov $0x146, %edx            /* CB_GETCOUNT */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $3, %rax
    jne fail34
    lea combomsg(%rip), %rdi
    mov $combomsg_len, %rsi
    call print
    /* メッセージループ ('D' でダイアログ列へ)。 */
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
    cmpq $0x44, 16(%rax)        /* 'D' */
    je run_dialogs
1:  lea msgbuf(%rip), %rcx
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
    /* ---- モーダルダイアログを 2 回開く ---- */
run_dialogs:
    /* DialogBoxParamA(0, tmpl8, A, dlgproc8, 0) */
    xor %ecx, %ecx
    lea tmpl8(%rip), %rdx
    mov hwndA(%rip), %r8
    lea dlgproc8(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_DialogBoxParamA(%rip)
    cmp $9, %rax
    jne fail87
    lea retokmsg(%rip), %rdi
    mov $retokmsg_len, %rsi
    call print
    xor %ecx, %ecx
    lea tmpl8(%rip), %rdx
    mov hwndA(%rip), %r8
    lea dlgproc8(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_DialogBoxParamA(%rip)
    cmp $2, %rax
    jne fail88
    lea escokmsg(%rip), %rdi
    mov $escokmsg_len, %rsi
    call print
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
fail87:
    mov $87, %ecx
    call *__imp_ExitProcess(%rip)
fail88:
    mov $88, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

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

/* 選択の報告を出す: 接頭辞 (rdi/rsi) の後に
 * "<sel>:<text>\n" を続ける。rcx = コンボの hwnd、
 * 接頭辞は呼び出し側で print 済みの前提でなく、
 * ここでは接頭辞も含めて全部出す (rdi = 接頭辞、
 * rsi = 接頭辞の長さ、rdx = コンボ hwnd)。 */
selreport:
    push %rbx
    push %r12
    push %r13
    sub $104, %rsp
    mov %rdx, %rbx              /* コンボ hwnd */
    mov %rsi, %r13              /* 接頭辞の長さ */
    /* 接頭辞 */
    call print                  /* rdi/rsi はそのまま */
    /* CB_GETCURSEL */
    mov %rbx, %rcx
    mov $0x147, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    mov %rax, %r12              /* sel */
    add $'0', %al
    lea digitbuf(%rip), %rdi
    mov %al, (%rdi)
    mov $1, %rsi
    call print
    lea colon(%rip), %rdi
    mov $1, %rsi
    call print
    /* CB_GETLBTEXT(sel, txtbuf) */
    mov %rbx, %rcx
    mov $0x148, %edx
    mov %r12, %r8
    lea txtbuf(%rip), %r9
    call *__imp_SendMessageA(%rip)
    lea txtbuf(%rip), %rdi
    mov %rax, %rsi
    call print
    lea nl(%rip), %rdi
    mov $1, %rsi
    call print
    add $104, %rsp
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
wp_cmd:
    mov %r13d, %eax
    and $0xFFFF, %eax           /* コントロール ID */
    mov %r13, %rcx
    shr $16, %rcx
    and $0xFFFF, %ecx           /* 通知コード */
    cmp $401, %eax
    je wp_cb
    cmp $402, %eax
    je wp_e402
    cmp $403, %eax
    je wp_e403
    cmp $404, %eax
    je wp_btn
    xor %eax, %eax
    jmp wp_done
wp_cb:
    cmp $7, %ecx                /* CBN_DROPDOWN */
    je wp_dropped
    cmp $1, %ecx                /* CBN_SELCHANGE */
    je wp_sel
    cmp $5, %ecx                /* CBN_EDITCHANGE */
    je wp_editchg
    xor %eax, %eax
    jmp wp_done
wp_dropped:
    lea droppedmsg(%rip), %rdi
    mov $droppedmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_sel:
    lea selpre(%rip), %rdi
    mov $selpre_len, %rsi
    mov hcombo(%rip), %rdx
    call selreport
    xor %eax, %eax
    jmp wp_done
wp_editchg:
    lea editchgmsg(%rip), %rdi
    mov $editchgmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_e402:
    cmp $0x300, %ecx            /* EN_CHANGE */
    jne wp_ret0
    lea e402msg(%rip), %rdi
    mov $e402msg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_e403:
    cmp $0x300, %ecx            /* EN_CHANGE */
    jne wp_ret0
    lea e403msg(%rip), %rdi
    mov $e403msg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_btn:
    lea btnmsg(%rip), %rdi
    mov $btnmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_ret0:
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

/* ---- DlgProc (段階 10 のダイアログ) ---- */
    .globl dlgproc8
dlgproc8:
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
    je dp8_init
    cmp $0x0111, %r12d          /* WM_COMMAND */
    je dp8_cmd
    xor %eax, %eax
    jmp dp8_done
dp8_init:
    /* GetDlgItem(hwnd, 502) へ one / two / three。 */
    mov %rbx, %rcx
    mov $502, %edx
    call *__imp_GetDlgItem(%rip)
    test %rax, %rax
    je fail86
    mov %rax, 160(%rsp)
    mov %rax, %rcx
    mov $0x143, %edx            /* CB_ADDSTRING */
    xor %r8d, %r8d
    lea str_one(%rip), %r9
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail86
    mov 160(%rsp), %rcx
    mov $0x143, %edx
    xor %r8d, %r8d
    lea str_two(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail86
    mov 160(%rsp), %rcx
    mov $0x143, %edx
    xor %r8d, %r8d
    lea str_three(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail86
    lea dlginitmsg(%rip), %rdi
    mov $dlginitmsg_len, %rsi
    call print
    mov $1, %eax
    jmp dp8_done
dp8_cmd:
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $502, %eax
    je dp8_cb
    cmp $1, %eax                /* IDOK */
    je dp8_ok
    cmp $2, %eax                /* IDCANCEL */
    je dp8_esc
    xor %eax, %eax
    jmp dp8_done
dp8_cb:
    mov %r13, %rax
    shr $16, %rax
    and $0xFFFF, %eax
    cmp $1, %eax                /* CBN_SELCHANGE */
    jne dp8_ret0
    mov %rbx, %rcx
    mov $502, %edx
    call *__imp_GetDlgItem(%rip)
    mov %rax, %rdx
    lea dlgcbpre(%rip), %rdi
    mov $dlgcbpre_len, %rsi
    call selreport
    mov $1, %eax
    jmp dp8_done
dp8_ok:
    lea dlgokmsg(%rip), %rdi
    mov $dlgokmsg_len, %rsi
    call print
    mov %rbx, %rcx
    mov $9, %edx
    call *__imp_EndDialog(%rip)
    mov $1, %eax
    jmp dp8_done
dp8_esc:
    lea dlgescmsg(%rip), %rdi
    mov $dlgescmsg_len, %rsi
    call print
    mov %rbx, %rcx
    mov $2, %edx
    call *__imp_EndDialog(%rip)
    mov $1, %eax
    jmp dp8_done
dp8_ret0:
    xor %eax, %eax
    jmp dp8_done
fail86:
    mov $86, %ecx
    call *__imp_ExitProcess(%rip)
dp8_done:
    add $248, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    ret

classname:
    .ascii "PrismGui8Win"
    .byte 0
title:
    .ascii "GUI8 A"
    .byte 0
cls_combo:
    .ascii "COMBOBOX"
    .byte 0
cls_edit:
    .ascii "EDIT"
    .byte 0
cls_button:
    .ascii "BUTTON"
    .byte 0
str_go:
    .ascii "Go"
    .byte 0
str_alpha:
    .ascii "alpha"
    .byte 0
str_beta:
    .ascii "beta"
    .byte 0
str_gamma:
    .ascii "gamma"
    .byte 0
str_one:
    .ascii "one"
    .byte 0
str_two:
    .ascii "two"
    .byte 0
str_three:
    .ascii "three"
    .byte 0
colon:
    .ascii ":"
nl:
    .ascii "\n"
upmsg:
    .ascii "gui8: up\n"
    .set upmsg_len, . - upmsg
combomsg:
    .ascii "gui8: combo up\n"
    .set combomsg_len, . - combomsg
droppedmsg:
    .ascii "gui8: dropped\n"
    .set droppedmsg_len, . - droppedmsg
selpre:
    .ascii "gui8: sel="
    .set selpre_len, . - selpre
editchgmsg:
    .ascii "gui8: editchg\n"
    .set editchgmsg_len, . - editchgmsg
e402msg:
    .ascii "gui8: e402\n"
    .set e402msg_len, . - e402msg
e403msg:
    .ascii "gui8: e403\n"
    .set e403msg_len, . - e403msg
btnmsg:
    .ascii "gui8: btn\n"
    .set btnmsg_len, . - btnmsg
dlginitmsg:
    .ascii "gui8: dlg init\n"
    .set dlginitmsg_len, . - dlginitmsg
dlgcbpre:
    .ascii "gui8: dlgcb="
    .set dlgcbpre_len, . - dlgcbpre
dlgokmsg:
    .ascii "gui8: dlg ok\n"
    .set dlgokmsg_len, . - dlgokmsg
dlgescmsg:
    .ascii "gui8: dlg esc\n"
    .set dlgescmsg_len, . - dlgescmsg
retokmsg:
    .ascii "gui8: dlg ret ok\n"
    .set retokmsg_len, . - retokmsg
escokmsg:
    .ascii "gui8: dlg esc ok\n"
    .set escokmsg_len, . - escokmsg
donemsg:
    .ascii "gui8: done\n"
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
    /* ILT USER32.dll (17 本) */
    .org 0x140
    .quad 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600, 0x2620
    .quad 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0, 0x26E0
    .quad 0x2700, 0x2720, 0x2740, 0x2760, 0x2780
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
    .globl __imp_EndDialog
    .set __imp_EndDialog, 0x1400023B8
    .quad 0x2760
    .globl __imp_GetDlgItem
    .set __imp_GetDlgItem, 0x1400023C0
    .quad 0x2780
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
    .ascii "EndDialog"
    .byte 0
    .org 0x780
    .short 0
    .ascii "GetDlgItem"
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
     * テンプレート (項目は .balign 4)。 ---- */
    .org 0xE00
    .globl tmpl8
tmpl8:
    .long 0x90000040            /* POPUP | VISIBLE | DS_SETFONT */
    .long 0
    .short 4                    /* cdit */
    .short 30, 20, 170, 110
    .short 0
    .short 0
    .short 'D', 'l', 'g', '8', 0
    .short 8
    .short 'T', 'e', 's', 't', 'F', 'a', 'c', 'e', 0
    /* 項目 1: EDIT ID 501、(10,10) 100x12、TABSTOP */
    .balign 4
    .long 0x50010000, 0
    .short 10, 10, 100, 12, 501
    .short 0xFFFF, 0x81
    .short 0
    .short 0
    /* 項目 2: COMBOBOX ID 502、(10,30) 100x40、
     * TABSTOP | CBS_DROPDOWNLIST */
    .balign 4
    .long 0x50010003, 0
    .short 10, 30, 100, 40, 502
    .short 0xFFFF, 0x85
    .short 0
    .short 0
    /* 項目 3: BUTTON ID 1 (IDOK)、(120,90) 40x12、
     * TABSTOP | BS_DEFPUSHBUTTON */
    .balign 4
    .long 0x50010001, 0
    .short 120, 90, 40, 12, 1
    .short 0xFFFF, 0x80
    .short 'O', 'K', 0
    .short 0
    /* 項目 4: BUTTON ID 2 (IDCANCEL)、(70,90) 40x12 */
    .balign 4
    .long 0x50010000, 0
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
    .globl hcombo
hcombo:
    .quad 0
    .globl he402
he402:
    .quad 0
    .globl he403
he403:
    .quad 0
    .globl hb404
hb404:
    .quad 0
    .globl txtbuf
txtbuf:
    .space 64
    .globl digitbuf
digitbuf:
    .space 8
    .globl written
written:
    .quad 0
