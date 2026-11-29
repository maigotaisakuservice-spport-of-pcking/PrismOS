/* PrismOS — オーナードローのメニュー項目と
 * CF_DIB クリップボードを使う PE ゲスト
 * (27H2 段階 15)。
 *
 * 流れ:
 *   1. 窓 (40,30) 480x340 を作って "gui13: up"。
 *   2. CF_DIB の往復: 2x2 32bpp の DIB を
 *      SetClipboardData し、GetClipboardData の
 *      戻りとバイト一致を確かめ、
 *      IsClipboardFormatAvailable と
 *      EnumClipboardFormats の整合も見て
 *      "gui13: dib ok"。
 *   3. バーメニューに MF_OWNERDRAW のポップ
 *      アップ項目 (データ 0xD500) を付け、その
 *      下にオーナードロー項目 501 (チェック
 *      付き) / 502 を入れて SetMenu する。
 *      WM_MEASUREITEM (CtlType=1) が 3 件届いて
 *      "gui13: measure ok"、バー項目の
 *      WM_DRAWITEM で幅 120 を確かめて緑で塗り
 *      "gui13: bar draw ok"。
 *   4. "gui13: ready"。テストがバー項目を
 *      クリックするとポップアップが開き、項目
 *      501 / 502 の DRAWITEM がメニュー DC で
 *      届く (501 は ODS_CHECKED、行高 26 を
 *      検証) ので赤 / 緑に塗り分け
 *      "gui13: draw ok"。テストが 501 を
 *      クリックすると WM_COMMAND が来て
 *      "gui13: cmd ok"、続けて
 *      TrackPopupMenu (TPM_RETURNCMD) で
 *      項目 601 / 602 のポップアップを出し、
 *      描画を検証して "gui13: track draw ok"、
 *      テストが 601 をクリックすると戻り値
 *      601 を確かめて "gui13: track ok"。
 *   5. テストが本体をクリックして 'Q' で
 *      正常終了し "gui13: done"。
 * 終了コード: 正常 0、クラス 30、窓 31、
 * クリップボード 40-44、測定 50、バー矩形 51、
 * チェック状態 52、項目高 53、追跡戻り値 54、
 * メニュー作成 55。
 * 配置は build-gui13pe-guest.py と一致: .text =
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
    lea upmsg(%rip), %rdi
    call prints
    /* オーナードロー用のブラシ。色値は
     * フレームバッファの 0xRRGGBB 順。 */
    mov $0x00FF0000, %ecx       /* 赤 */
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, brushR(%rip)
    mov $0x0000FF00, %ecx       /* 緑 */
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, brushG(%rip)
    mov $0x000000FF, %ecx       /* 青 */
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, brushB(%rip)

    /* ---- 2. CF_DIB の往復 ---- */
    mov hwndA(%rip), %rcx
    call *__imp_OpenClipboard(%rip)
    test %rax, %rax
    je fail40
    call *__imp_EmptyClipboard(%rip)
    mov $8, %ecx                /* CF_DIB */
    lea dibbuf(%rip), %rdx
    call *__imp_SetClipboardData(%rip)
    test %rax, %rax
    je fail41
    call *__imp_CloseClipboard(%rip)
    mov hwndA(%rip), %rcx
    call *__imp_OpenClipboard(%rip)
    test %rax, %rax
    je fail40
    mov $8, %ecx
    call *__imp_GetClipboardData(%rip)
    test %rax, %rax
    je fail42
    /* 72 バイト (ヘッダ 40 + 画素 32) を比べる。 */
    mov %rax, %rsi
    lea dibbuf(%rip), %rdi
    xor %ecx, %ecx
1:  mov (%rdi,%rcx), %al
    cmp %al, (%rsi,%rcx)
    jne fail42
    inc %rcx
    cmp $72, %rcx
    jb 1b
    mov $8, %ecx
    call *__imp_IsClipboardFormatAvailable(%rip)
    test %rax, %rax
    je fail43
    /* 列挙順は TEXT、BITMAP、DIB、UNICODETEXT、DIBV5。
     * この DIB (32bpp) は BITMAP へ合成できるので
     * BITMAP が先に現れる (段階 16)。 */
    xor %ecx, %ecx
    call *__imp_EnumClipboardFormats(%rip)
    cmp $2, %rax
    jne fail44
    mov $2, %ecx
    call *__imp_EnumClipboardFormats(%rip)
    cmp $8, %rax
    jne fail44
    mov $8, %ecx
    call *__imp_EnumClipboardFormats(%rip)
    test %rax, %rax
    jne fail44
    call *__imp_CloseClipboard(%rip)
    lea dibokmsg(%rip), %rdi
    call prints

    /* ---- 3. オーナードローのメニュー ---- */
    call *__imp_CreateMenu(%rip)
    test %rax, %rax
    je fail55
    mov %rax, bar13(%rip)
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail55
    mov %rax, sub13(%rip)
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail55
    mov %rax, sub13b(%rip)
    /* sub: 501 = OWNERDRAW | CHECKED、
     * 502 = OWNERDRAW。r9 は項目データ。 */
    mov sub13(%rip), %rcx
    mov $0x108, %edx
    mov $501, %r8
    mov $0xD501, %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail55
    mov sub13(%rip), %rcx
    mov $0x100, %edx
    mov $502, %r8
    mov $0xD502, %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail55
    /* sub2: 601 = OWNERDRAW | CHECKED、
     * 602 = OWNERDRAW。 */
    mov sub13b(%rip), %rcx
    mov $0x108, %edx
    mov $601, %r8
    mov $0xD601, %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail55
    mov sub13b(%rip), %rcx
    mov $0x100, %edx
    mov $602, %r8
    mov $0xD602, %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail55
    /* bar: POPUP | OWNERDRAW、データ 0xD500。 */
    mov bar13(%rip), %rcx
    mov $0x110, %edx
    mov sub13(%rip), %r8
    mov $0xD500, %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail55
    mov hwndA(%rip), %rcx
    mov bar13(%rip), %rdx
    call *__imp_SetMenu(%rip)
    test %rax, %rax
    je fail55

    /* ---- 4. ループへ ---- */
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
fail40:
    mov $40, %ecx
    call *__imp_ExitProcess(%rip)
fail41:
    mov $41, %ecx
    call *__imp_ExitProcess(%rip)
fail42:
    mov $42, %ecx
    call *__imp_ExitProcess(%rip)
fail43:
    mov $43, %ecx
    call *__imp_ExitProcess(%rip)
fail44:
    mov $44, %ecx
    call *__imp_ExitProcess(%rip)
fail50:
    mov $50, %ecx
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

/* ---- WndProc ---- */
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
    cmp $0x002C, %r12d          /* WM_MEASUREITEM */
    je wp_measure
    cmp $0x002B, %r12d          /* WM_DRAWITEM */
    je wp_draw
    cmp $0x0111, %r12d          /* WM_COMMAND */
    je wp_cmd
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
wp_measure:
    /* MEASUREITEMSTRUCT: CtlType +0、
     * itemWidth +12、itemHeight +16、
     * itemData +24。CtlType は ODT_MENU=1。 */
    cmpl $1, (%r14)
    jne fail50
    mov 24(%r14), %rax          /* itemData */
    cmp $0xD500, %rax
    je 1f
    /* ポップアップ項目は 160x26。 */
    movl $160, 12(%r14)
    movl $26, 16(%r14)
    jmp 2f
1:  /* バー項目は 120x24。 */
    movl $120, 12(%r14)
    movl $24, 16(%r14)
2:  incl measurecnt(%rip)
    cmpl $3, measurecnt(%rip)
    jne 3f
    lea measuremsg(%rip), %rdi
    call prints
3:  mov $1, %eax
    jmp wp_done
wp_draw:
    /* DRAWITEMSTRUCT: CtlType +0、itemState
     * +16、hDC +32、rcItem +40、itemData +56。 */
    cmpl $1, (%r14)
    jne fail50
    mov 56(%r14), %rax          /* itemData */
    cmp $0xD500, %rax
    je wd_bar
    cmp $0xD501, %rax
    je wd_501
    cmp $0xD502, %rax
    je wd_502
    cmp $0xD601, %rax
    je wd_601
    cmp $0xD602, %rax
    je wd_602
    mov $1, %eax
    jmp wp_done
wd_bar:
    /* rcItem の幅は測定した 120。 */
    mov 48(%r14), %eax          /* right */
    sub 40(%r14), %eax          /* left */
    cmp $120, %eax
    jne fail51
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushG(%rip), %r8
    call *__imp_FillRect(%rip)
    cmpb $0, barprinted(%rip)
    jne 1f
    movb $1, barprinted(%rip)
    lea bardrawmsg(%rip), %rdi
    call prints
1:  mov $1, %eax
    jmp wp_done
wd_501:
    /* ODS_CHECKED (0x8) が立っていること、
     * 行高は測定した 26。 */
    mov 16(%r14), %eax
    and $0x8, %eax
    je fail52
    mov 52(%r14), %eax          /* bottom */
    sub 44(%r14), %eax          /* top */
    cmp $26, %eax
    jne fail53
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushR(%rip), %r8
    call *__imp_FillRect(%rip)
    movb $1, drawn501(%rip)
    jmp wd_popdone
wd_502:
    mov 52(%r14), %eax
    sub 44(%r14), %eax
    cmp $26, %eax
    jne fail53
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushG(%rip), %r8
    call *__imp_FillRect(%rip)
    movb $1, drawn502(%rip)
    jmp wd_popdone
wd_popdone:
    cmpb $0, drawn501(%rip)
    je 1f
    cmpb $0, drawn502(%rip)
    je 1f
    cmpb $0, popprinted(%rip)
    jne 1f
    movb $1, popprinted(%rip)
    lea drawokmsg(%rip), %rdi
    call prints
1:  mov $1, %eax
    jmp wp_done
wd_601:
    mov 16(%r14), %eax
    and $0x8, %eax              /* ODS_CHECKED */
    je fail52
    mov 52(%r14), %eax
    sub 44(%r14), %eax
    cmp $26, %eax
    jne fail53
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushB(%rip), %r8
    call *__imp_FillRect(%rip)
    movb $1, drawn601(%rip)
    jmp wd_trkdone
wd_602:
    mov 52(%r14), %eax
    sub 44(%r14), %eax
    cmp $26, %eax
    jne fail53
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushR(%rip), %r8
    call *__imp_FillRect(%rip)
    movb $1, drawn602(%rip)
    jmp wd_trkdone
wd_trkdone:
    cmpb $0, drawn601(%rip)
    je 1f
    cmpb $0, drawn602(%rip)
    je 1f
    cmpb $0, trkprinted(%rip)
    jne 1f
    movb $1, trkprinted(%rip)
    lea trackdrawmsg(%rip), %rdi
    call prints
1:  mov $1, %eax
    jmp wp_done
wp_cmd:
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $501, %eax
    jne wp_done_x
    lea cmdokmsg(%rip), %rdi
    call prints
    /* TrackPopupMenu(sub2, TPM_RETURNCMD,
     * 100, 100, 0, hwnd, NULL) */
    mov sub13b(%rip), %rcx
    mov $0x100, %edx
    mov $100, %r8d
    mov $100, %r9d
    movq $0, 32(%rsp)
    mov %rbx, %rax
    mov %rax, 40(%rsp)
    movq $0, 48(%rsp)
    call *__imp_TrackPopupMenu(%rip)
    cmp $601, %rax
    jne fail54
    lea trackokmsg(%rip), %rdi
    call prints
    mov $1, %eax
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
    .ascii "PrismGui13Win"
    .byte 0
title:
    .ascii "GUI13 A"
    .byte 0
upmsg:
    .ascii "gui13: up\n"
    .byte 0
dibokmsg:
    .ascii "gui13: dib ok\n"
    .byte 0
measuremsg:
    .ascii "gui13: measure ok\n"
    .byte 0
bardrawmsg:
    .ascii "gui13: bar draw ok\n"
    .byte 0
drawokmsg:
    .ascii "gui13: draw ok\n"
    .byte 0
cmdokmsg:
    .ascii "gui13: cmd ok\n"
    .byte 0
trackdrawmsg:
    .ascii "gui13: track draw ok\n"
    .byte 0
trackokmsg:
    .ascii "gui13: track ok\n"
    .byte 0
readymsg:
    .ascii "gui13: ready\n"
    .byte 0
donemsg:
    .ascii "gui13: done\n"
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
    /* ILT USER32.dll (26 本) */
    .org 0x140
    .quad 0x2560, 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0x26E0, 0x2700, 0x2720, 0x2740, 0x2760, 0x2780
    .quad 0x27A0, 0x27C0, 0x27E0, 0x2800, 0x2820, 0x2840
    .quad 0x2860, 0x2880
    .quad 0
    /* ILT GDI32.dll (2 本) */
    .org 0x280
    .quad 0x28A0, 0x28C0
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
    .globl __imp_CreateMenu
    .set __imp_CreateMenu, 0x140002390
    .quad 0x26A0
    .globl __imp_CreatePopupMenu
    .set __imp_CreatePopupMenu, 0x140002398
    .quad 0x26C0
    .globl __imp_AppendMenuA
    .set __imp_AppendMenuA, 0x1400023A0
    .quad 0x26E0
    .globl __imp_SetMenu
    .set __imp_SetMenu, 0x1400023A8
    .quad 0x2700
    .globl __imp_TrackPopupMenu
    .set __imp_TrackPopupMenu, 0x1400023B0
    .quad 0x2720
    .globl __imp_OpenClipboard
    .set __imp_OpenClipboard, 0x1400023B8
    .quad 0x2740
    .globl __imp_EmptyClipboard
    .set __imp_EmptyClipboard, 0x1400023C0
    .quad 0x2760
    .globl __imp_SetClipboardData
    .set __imp_SetClipboardData, 0x1400023C8
    .quad 0x2780
    .globl __imp_GetClipboardData
    .set __imp_GetClipboardData, 0x1400023D0
    .quad 0x27A0
    .globl __imp_CloseClipboard
    .set __imp_CloseClipboard, 0x1400023D8
    .quad 0x27C0
    .globl __imp_IsClipboardFormatAvailable
    .set __imp_IsClipboardFormatAvailable, 0x1400023E0
    .quad 0x27E0
    .globl __imp_EnumClipboardFormats
    .set __imp_EnumClipboardFormats, 0x1400023E8
    .quad 0x2800
    .globl __imp_FillRect
    .set __imp_FillRect, 0x1400023F0
    .quad 0x2820
    .globl __imp_SetFocus
    .set __imp_SetFocus, 0x1400023F8
    .quad 0x2840
    .globl __imp_BeginPaint
    .set __imp_BeginPaint, 0x140002400
    .quad 0x2860
    .globl __imp_EndPaint
    .set __imp_EndPaint, 0x140002408
    .quad 0x2880
    .quad 0
    /* IAT GDI32.dll */
    .org 0x480
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002480
    .quad 0x28A0
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002488
    .quad 0x28C0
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
    .ascii "CreateMenu"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "CreatePopupMenu"
    .byte 0
    .org 0x6E0
    .short 0
    .ascii "AppendMenuA"
    .byte 0
    .org 0x700
    .short 0
    .ascii "SetMenu"
    .byte 0
    .org 0x720
    .short 0
    .ascii "TrackPopupMenu"
    .byte 0
    .org 0x740
    .short 0
    .ascii "OpenClipboard"
    .byte 0
    .org 0x760
    .short 0
    .ascii "EmptyClipboard"
    .byte 0
    .org 0x780
    .short 0
    .ascii "SetClipboardData"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "GetClipboardData"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "CloseClipboard"
    .byte 0
    .org 0x7E0
    .short 0
    .ascii "IsClipboardFormatAvailable"
    .byte 0
    .org 0x800
    .short 0
    .ascii "EnumClipboardFormats"
    .byte 0
    .org 0x820
    .short 0
    .ascii "FillRect"
    .byte 0
    .org 0x840
    .short 0
    .ascii "SetFocus"
    .byte 0
    .org 0x860
    .short 0
    .ascii "BeginPaint"
    .byte 0
    .org 0x880
    .short 0
    .ascii "EndPaint"
    .byte 0
    .org 0x8A0
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x8C0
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
    .globl dibbuf
dibbuf:
    /* BITMAPINFOHEADER: 40 バイト、2x2、
     * 32bpp、非圧縮、画像 32 バイト。 */
    .long 40, 2, 2
    .short 1, 32
    .long 0, 32, 0, 0, 0, 0
    /* 画素 32 バイト (識別できる並び)。 */
    .long 0x11223344, 0x55667788, 0x99AABBCC, 0xDDEEFF00
    .long 0x0F1E2D3C, 0x4B5A6978, 0x8796A5B4, 0xC3D2E1F0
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
    .globl bar13
bar13:
    .quad 0
    .globl sub13
sub13:
    .quad 0
    .globl sub13b
sub13b:
    .quad 0
    .globl brushR
brushR:
    .quad 0
    .globl brushG
brushG:
    .quad 0
    .globl brushB
brushB:
    .quad 0
    .globl measurecnt
measurecnt:
    .long 0
    .globl barprinted
barprinted:
    .byte 0
    .globl drawn501
drawn501:
    .byte 0
    .globl drawn502
drawn502:
    .byte 0
    .globl popprinted
popprinted:
    .byte 0
    .globl drawn601
drawn601:
    .byte 0
    .globl drawn602
drawn602:
    .byte 0
    .globl trkprinted
trkprinted:
    .byte 0
    .globl written
written:
    .quad 0
