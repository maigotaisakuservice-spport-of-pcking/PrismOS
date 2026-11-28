/* PrismOS — LISTBOX / COMBOBOX の検索と項目データ、
 * CF_UNICODETEXT、下線フォントを使う PE ゲスト
 * (27H2 段階 12)。
 *
 * 流れ:
 *   1. 窓 A (40,30) 480x340 と子コントロール
 *      (LISTBOX 601、BUTTON 603、EDIT 604、
 *      COMBOBOX 602) を作り "gui10: up"。
 *   2. LISTBOX: 項目を 4 つ入れ、LB_FINDSTRING の
 *      前方一致と回り込み、LB_FINDSTRINGEXACT の
 *      完全一致、LB_SETITEMDATA / LB_GETITEMDATA、
 *      LB_SELECTSTRING の選択を検証し
 *      "gui10: find ok"。
 *   3. COMBOBOX: CB_FINDSTRING /
 *      CB_FINDSTRINGEXACT、CB_SETITEMDATA /
 *      CB_GETITEMDATA、CB_SELECTSTRING を検証し
 *      "gui10: cbfind ok"。
 *   4. クリップボード: CF_UNICODETEXT で
 *      "Hi" + U+3042 を入れ、IsClipboardFormatAvailable
 *      (CF_TEXT) と GetClipboardData(CF_TEXT) の
 *      UTF-8 変換、GetClipboardData(CF_UNICODETEXT)
 *      の往復を検証し、変換結果を
 *      "gui10: clip=Hi..." と報告する。
 *   5. フォント: 下線つき CreateFontA (32px) を
 *      選び TextOutA で "AB" を (10,290) へ描き
 *      "gui10: font ok"。
 *   6. SetFocus(窓 A) して "gui10: ready"。
 *      テストがボタン 603 をクリック (フォーカス
 *      矩形の確認)、Tab で EDIT 604 へ移動
 *      (フォーカス矩形の移動を確認)、本体を
 *      クリックして 'Q' で正常終了し
 *      "gui10: done"。
 * 終了コード: 正常 0、クラス 30、窓 31、子 33、
 * LB 検索 51〜54、LB 項目データ 55、LB 選択 56、
 * CB 検索 57・58、CB 項目データ 59、CB 選択 60、
 * クリップボード 61〜65、GetDC 66、フォント 67、
 * TextOut 68。
 * 配置は build-gui10pe-guest.py と一致: .text =
 * RVA 0x1000、.idata = RVA 0x2000、ベース
 * 0x140000000。 */
    .text
    .globl _start
_start:
    sub $248, %rsp
    /* ---- 1. 窓とコントロール ---- */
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
    /* LISTBOX 601: (10,10) 200x100 */
    xor %ecx, %ecx
    lea cls_listbox(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000000, %r9d       /* CHILD | VISIBLE */
    movq $10, 32(%rsp)
    movq $10, 40(%rsp)
    movq $200, 48(%rsp)
    movq $100, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $601, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hlb(%rip)
    /* BUTTON 603 "Focus": (10,250) 80x26、TABSTOP */
    xor %ecx, %ecx
    lea cls_button(%rip), %rdx
    lea str_focus(%rip), %r8
    mov $0x50010000, %r9d
    movq $10, 32(%rsp)
    movq $250, 40(%rsp)
    movq $80, 48(%rsp)
    movq $26, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $603, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hbtn(%rip)
    /* EDIT 604: (100,250) 200x24、TABSTOP */
    xor %ecx, %ecx
    lea cls_edit(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50010000, %r9d
    movq $100, 32(%rsp)
    movq $250, 40(%rsp)
    movq $200, 48(%rsp)
    movq $24, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $604, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hed(%rip)
    /* COMBOBOX 602 (DROPDOWN): (10,120) 200x120 */
    xor %ecx, %ecx
    lea cls_combo(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000002, %r9d
    movq $10, 32(%rsp)
    movq $120, 40(%rsp)
    movq $200, 48(%rsp)
    movq $120, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $602, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hcb(%rip)
    lea upmsg(%rip), %rdi
    call prints

    /* ---- 2. LISTBOX の検索と項目データ ---- */
    mov hlb(%rip), %rcx
    mov $0x0180, %edx           /* LB_ADDSTRING */
    xor %r8d, %r8d
    lea it_alpha(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov hlb(%rip), %rcx
    mov $0x0180, %edx
    xor %r8d, %r8d
    lea it_beta(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov hlb(%rip), %rcx
    mov $0x0180, %edx
    xor %r8d, %r8d
    lea it_gamma(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov hlb(%rip), %rcx
    mov $0x0180, %edx
    xor %r8d, %r8d
    lea it_alphabet(%rip), %r9
    call *__imp_SendMessageA(%rip)
    /* LB_FINDSTRING(-1, "ALP") == 0 */
    mov hlb(%rip), %rcx
    mov $0x018F, %edx
    mov $-1, %r8
    lea pat_alp_u(%rip), %r9
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail51
    /* LB_FINDSTRING(3, "alp") == 0 (回り込み) */
    mov hlb(%rip), %rcx
    mov $0x018F, %edx
    mov $3, %r8d
    lea pat_alp(%rip), %r9
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail52
    /* LB_FINDSTRINGEXACT(-1, "ALPHA") == 0 */
    mov hlb(%rip), %rcx
    mov $0x01A2, %edx
    mov $-1, %r8
    lea pat_alpha_u(%rip), %r9
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail53
    /* LB_FINDSTRINGEXACT(-1, "alph") == -1 */
    mov hlb(%rip), %rcx
    mov $0x01A2, %edx
    mov $-1, %r8
    lea pat_alph(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $-1, %rax
    jne fail54
    /* LB_SETITEMDATA(1, 0x1234) == 1、
     * LB_GETITEMDATA(1) == 0x1234 */
    mov hlb(%rip), %rcx
    mov $0x019A, %edx
    mov $1, %r8d
    mov $0x1234, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail55
    mov hlb(%rip), %rcx
    mov $0x0199, %edx
    mov $1, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $0x1234, %rax
    jne fail55
    /* LB_SELECTSTRING(-1, "gam") == 2、
     * LB_GETCURSEL == 2 */
    mov hlb(%rip), %rcx
    mov $0x018C, %edx
    mov $-1, %r8
    lea pat_gam(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail56
    mov hlb(%rip), %rcx
    mov $0x0188, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail56
    lea findokmsg(%rip), %rdi
    call prints

    /* ---- 3. COMBOBOX の検索と項目データ ---- */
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
    /* CB_FINDSTRING(-1, "tw") == 1 */
    mov hcb(%rip), %rcx
    mov $0x014C, %edx
    mov $-1, %r8
    lea pat_tw(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail57
    /* CB_FINDSTRINGEXACT(-1, "TWO") == 1 */
    mov hcb(%rip), %rcx
    mov $0x0158, %edx
    mov $-1, %r8
    lea pat_two_u(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail58
    /* CB_SETITEMDATA(2, 77) == 1、
     * CB_GETITEMDATA(2) == 77 */
    mov hcb(%rip), %rcx
    mov $0x0151, %edx
    mov $2, %r8d
    mov $77, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail59
    mov hcb(%rip), %rcx
    mov $0x0150, %edx
    mov $2, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $77, %rax
    jne fail59
    /* CB_SELECTSTRING(-1, "three") == 2、
     * CB_GETCURSEL == 2 */
    mov hcb(%rip), %rcx
    mov $0x014D, %edx
    mov $-1, %r8
    lea it_three(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail60
    mov hcb(%rip), %rcx
    mov $0x0147, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail60
    lea cbfindokmsg(%rip), %rdi
    call prints

    /* ---- 4. クリップボード CF_UNICODETEXT ---- */
    mov hwndA(%rip), %rcx
    call *__imp_OpenClipboard(%rip)
    cmp $1, %rax
    jne fail61
    call *__imp_EmptyClipboard(%rip)
    cmp $1, %rax
    jne fail61
    mov $13, %ecx               /* CF_UNICODETEXT */
    lea u16buf(%rip), %rdx
    call *__imp_SetClipboardData(%rip)
    test %rax, %rax
    je fail62
    mov $1, %ecx                /* CF_TEXT */
    call *__imp_IsClipboardFormatAvailable(%rip)
    cmp $1, %rax
    jne fail63
    mov $1, %ecx
    call *__imp_GetClipboardData(%rip)
    test %rax, %rax
    je fail64
    /* "Hi" + E3 81 82 + NUL の 6 バイトを照合。 */
    mov %rax, %rbx
    cmpb $'H', (%rbx)
    jne fail64
    cmpb $'i', 1(%rbx)
    jne fail64
    cmpb $0xE3, 2(%rbx)
    jne fail64
    cmpb $0x81, 3(%rbx)
    jne fail64
    cmpb $0x82, 4(%rbx)
    jne fail64
    cmpb $0, 5(%rbx)
    jne fail64
    mov %rbx, cliptext(%rip)
    /* CF_UNICODETEXT で往復が一致するか。 */
    mov $13, %ecx
    call *__imp_GetClipboardData(%rip)
    test %rax, %rax
    je fail65
    mov %rax, %rbx
    cmpw $0x48, (%rbx)
    jne fail65
    cmpw $0x69, 2(%rbx)
    jne fail65
    cmpw $0x3042, 4(%rbx)
    jne fail65
    cmpw $0, 6(%rbx)
    jne fail65
    call *__imp_CloseClipboard(%rip)
    lea clippre(%rip), %rdi
    call prints
    mov cliptext(%rip), %rdi
    call prints
    lea nl(%rip), %rdi
    call prints

    /* ---- 5. 下線フォントで TextOutA ---- */
    mov hwndA(%rip), %rcx
    call *__imp_GetDC(%rip)
    test %rax, %rax
    je fail66
    mov %rax, hdc(%rip)
    mov $-32, %ecx              /* lfHeight */
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    movq $400, 32(%rsp)         /* weight */
    movq $0, 40(%rsp)           /* italic */
    movq $1, 48(%rsp)           /* underline */
    movq $0, 56(%rsp)           /* strikeOut */
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    movq $0, 96(%rsp)
    movq $0, 104(%rsp)
    call *__imp_CreateFontA(%rip)
    test %rax, %rax
    je fail67
    mov %rax, hfont(%rip)
    mov hdc(%rip), %rcx
    mov %rax, %rdx
    call *__imp_SelectObject(%rip)
    test %rax, %rax
    je fail67
    mov hdc(%rip), %rcx
    mov $10, %edx
    mov $290, %r8d
    lea str_ab(%rip), %r9
    movq $2, 32(%rsp)
    call *__imp_TextOutA(%rip)
    cmp $1, %rax
    jne fail68
    mov hwndA(%rip), %rcx
    mov hdc(%rip), %rdx
    call *__imp_ReleaseDC(%rip)
    lea fontokmsg(%rip), %rdi
    call prints

    /* ---- 6. フォーカスを窓へ戻してループへ ---- */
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
fail33:
    mov $33, %ecx
    call *__imp_ExitProcess(%rip)
fail51:
    mov $51, %ecx
    call *__imp_ExitProcess(%rip)
fail52:
    mov $52, %ecx
    call *__imp_ExitProcess(%rip)
fail53:
    mov $53, %ecx
    call *__imp_ExitProcess(%rip)
fail54:
    mov $54, %ecx
    call *__imp_ExitProcess(%rip)
fail55:
    mov $55, %ecx
    call *__imp_ExitProcess(%rip)
fail56:
    mov $56, %ecx
    call *__imp_ExitProcess(%rip)
fail57:
    mov $57, %ecx
    call *__imp_ExitProcess(%rip)
fail58:
    mov $58, %ecx
    call *__imp_ExitProcess(%rip)
fail59:
    mov $59, %ecx
    call *__imp_ExitProcess(%rip)
fail60:
    mov $60, %ecx
    call *__imp_ExitProcess(%rip)
fail61:
    mov $61, %ecx
    call *__imp_ExitProcess(%rip)
fail62:
    mov $62, %ecx
    call *__imp_ExitProcess(%rip)
fail63:
    mov $63, %ecx
    call *__imp_ExitProcess(%rip)
fail64:
    mov $64, %ecx
    call *__imp_ExitProcess(%rip)
fail65:
    mov $65, %ecx
    call *__imp_ExitProcess(%rip)
fail66:
    mov $66, %ecx
    call *__imp_ExitProcess(%rip)
fail67:
    mov $67, %ecx
    call *__imp_ExitProcess(%rip)
fail68:
    mov $68, %ecx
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
    .ascii "PrismGui10Win"
    .byte 0
title:
    .ascii "GUI10 A"
    .byte 0
cls_listbox:
    .ascii "LISTBOX"
    .byte 0
cls_button:
    .ascii "BUTTON"
    .byte 0
cls_edit:
    .ascii "EDIT"
    .byte 0
cls_combo:
    .ascii "COMBOBOX"
    .byte 0
str_focus:
    .ascii "Focus"
    .byte 0
it_alpha:
    .ascii "alpha"
    .byte 0
it_beta:
    .ascii "beta"
    .byte 0
it_gamma:
    .ascii "gamma"
    .byte 0
it_alphabet:
    .ascii "alphabet"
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
pat_alp_u:
    .ascii "ALP"
    .byte 0
pat_alp:
    .ascii "alp"
    .byte 0
pat_alpha_u:
    .ascii "ALPHA"
    .byte 0
pat_alph:
    .ascii "alph"
    .byte 0
pat_gam:
    .ascii "gam"
    .byte 0
pat_tw:
    .ascii "tw"
    .byte 0
pat_two_u:
    .ascii "TWO"
    .byte 0
str_ab:
    .ascii "AB"
    .byte 0
nl:
    .ascii "\n"
    .byte 0
upmsg:
    .ascii "gui10: up\n"
    .byte 0
findokmsg:
    .ascii "gui10: find ok\n"
    .byte 0
cbfindokmsg:
    .ascii "gui10: cbfind ok\n"
    .byte 0
clippre:
    .ascii "gui10: clip="
    .byte 0
fontokmsg:
    .ascii "gui10: font ok\n"
    .byte 0
readymsg:
    .ascii "gui10: ready\n"
    .byte 0
donemsg:
    .ascii "gui10: done\n"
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
    /* ILT USER32.dll (23 本) */
    .org 0x140
    .quad 0x2560, 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0x26E0, 0x2700, 0x2720, 0x2740, 0x2760, 0x2780
    .quad 0x27A0, 0x27C0, 0x27E0, 0x2800, 0x28C0
    .quad 0
    /* ILT GDI32.dll (5 本) */
    .org 0x280
    .quad 0x2820, 0x2840, 0x2860, 0x2880, 0x28A0, 0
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
    .globl __imp_GetDC
    .set __imp_GetDC, 0x1400023B0
    .quad 0x2720
    .globl __imp_ReleaseDC
    .set __imp_ReleaseDC, 0x1400023B8
    .quad 0x2740
    .globl __imp_OpenClipboard
    .set __imp_OpenClipboard, 0x1400023C0
    .quad 0x2760
    .globl __imp_CloseClipboard
    .set __imp_CloseClipboard, 0x1400023C8
    .quad 0x2780
    .globl __imp_EmptyClipboard
    .set __imp_EmptyClipboard, 0x1400023D0
    .quad 0x27A0
    .globl __imp_SetClipboardData
    .set __imp_SetClipboardData, 0x1400023D8
    .quad 0x27C0
    .globl __imp_GetClipboardData
    .set __imp_GetClipboardData, 0x1400023E0
    .quad 0x27E0
    .globl __imp_IsClipboardFormatAvailable
    .set __imp_IsClipboardFormatAvailable, 0x1400023E8
    .quad 0x2800
    .globl __imp_FillRect
    .set __imp_FillRect, 0x1400023F0
    .quad 0x28C0
    .quad 0
    /* IAT GDI32.dll */
    .org 0x480
    .globl __imp_CreateFontA
    .set __imp_CreateFontA, 0x140002480
    .quad 0x2820
    .globl __imp_SelectObject
    .set __imp_SelectObject, 0x140002488
    .quad 0x2840
    .globl __imp_TextOutA
    .set __imp_TextOutA, 0x140002490
    .quad 0x2860
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002498
    .quad 0x2880
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x1400024A0
    .quad 0x28A0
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
    .ascii "GetDC"
    .byte 0
    .org 0x740
    .short 0
    .ascii "ReleaseDC"
    .byte 0
    .org 0x760
    .short 0
    .ascii "OpenClipboard"
    .byte 0
    .org 0x780
    .short 0
    .ascii "CloseClipboard"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "EmptyClipboard"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "SetClipboardData"
    .byte 0
    .org 0x7E0
    .short 0
    .ascii "GetClipboardData"
    .byte 0
    .org 0x800
    .short 0
    .ascii "IsClipboardFormatAvailable"
    .byte 0
    .org 0x820
    .short 0
    .ascii "CreateFontA"
    .byte 0
    .org 0x840
    .short 0
    .ascii "SelectObject"
    .byte 0
    .org 0x860
    .short 0
    .ascii "TextOutA"
    .byte 0
    .org 0x880
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x8A0
    .short 0
    .ascii "DeleteObject"
    .byte 0
    .org 0x8C0
    .short 0
    .ascii "FillRect"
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
    .globl u16buf
u16buf:
    .short 0x48, 0x69, 0x3042, 0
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
    .globl hlb
hlb:
    .quad 0
    .globl hbtn
hbtn:
    .quad 0
    .globl hed
hed:
    .quad 0
    .globl hcb
hcb:
    .quad 0
    .globl hdc
hdc:
    .quad 0
    .globl hfont
hfont:
    .quad 0
    .globl cliptext
cliptext:
    .quad 0
    .globl written
written:
    .quad 0
