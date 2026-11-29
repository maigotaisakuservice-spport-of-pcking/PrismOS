/* PrismOS — OWNERDRAWVARIABLE、ドロップダウンの
 * オーナードロー、CF_BITMAP、WS_EX_TOPMOST を使う
 * PE ゲスト (27H2 段階 16)。
 *
 * 流れ:
 *   1. 窓 (40,30) 480x340 を作って "gui14: up"。
 *   2. CF_BITMAP の往復: 4x2 24bpp の BITMAP を
 *      SetClipboardData し、GetClipboardData の
 *      戻り (ヘッダ + ビット列) と、CF_DIB への
 *      変換、列挙順を確かめて "gui14: bmp ok"。
 *   3. 通常窓 B と WS_EX_TOPMOST 窓 T を作り、
 *      GetWindow の先頭が B → T と移り、通常窓の
 *      HWND_TOP では T を越えないことを確かめて
 *      "gui14: topmost ok"。
 *   4. OWNERDRAWVARIABLE の LISTBOX (701) に
 *      3 項目を足す。WM_MEASUREITEM で項目ごとに
 *      18 + 添字 x 7 の高さを返し、
 *      LB_GETITEMHEIGHT と WM_DRAWITEM の矩形で
 *      検証して "gui14: var ok" (描画の検証は
 *      WndProc 側で "gui14: var draw ok")。
 *      LB_SETCARETINDEX / GETCARETINDEX で
 *      キャレットが選択と独立なことも見る。
 *   5. DROPDOWNLIST のオーナードローコンボ
 *      (702) を作り 3 項目 + データを入れ、
 *      CB_SETCURSEL で表示部の WM_DRAWITEM
 *      (項目 1、矩形 181x23) を検証して
 *      "gui14: disp ok"、"gui14: ready"。
 *      テストがコンボをクリックするとドロップが
 *      開き、項目の DRAWITEM がドロップ DC で
 *      届くので検証して "gui14: drop ok"。
 *      テストが項目 2 へ移動すると ODA_SELECT が
 *      届いて "gui14: hot ok"。テストが Enter を
 *      押すと WM_COMMAND (CBN_SELCHANGE) が来て
 *      CB_GETCURSEL = 2 を確かめ "gui14: sel ok"。
 *   6. テストが本体をクリックして 'Q' で
 *      正常終了し "gui14: done"。
 * 終了コード: 正常 0、クラス 30、窓 31、
 * クリップボード 40-45、測定・描画 50、
 * 可変高 51、キャレット 52、コンボ 53、
 * 最前面 54、リストボックス 55。
 * 配置は build-gui14pe-guest.py と一致: .text =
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

    /* ---- 2. CF_BITMAP の往復 ---- */
    mov hwndA(%rip), %rcx
    call *__imp_OpenClipboard(%rip)
    test %rax, %rax
    je fail40
    call *__imp_EmptyClipboard(%rip)
    mov $2, %ecx                /* CF_BITMAP */
    lea bmpbuf(%rip), %rdx
    call *__imp_SetClipboardData(%rip)
    test %rax, %rax
    je fail41
    call *__imp_CloseClipboard(%rip)
    mov hwndA(%rip), %rcx
    call *__imp_OpenClipboard(%rip)
    test %rax, %rax
    je fail40
    mov $2, %ecx
    call *__imp_GetClipboardData(%rip)
    test %rax, %rax
    je fail42
    /* ヘッダ: 幅 4、高さ 2、行バイト 12、24bpp。 */
    cmpl $4, 4(%rax)
    jne fail42
    cmpl $2, 8(%rax)
    jne fail42
    cmpl $12, 12(%rax)
    jne fail42
    cmpw $24, 18(%rax)
    jne fail42
    /* bmBits の先の 24 バイトを比べる。 */
    mov 24(%rax), %rsi
    lea bmpbits(%rip), %rdi
    xor %ecx, %ecx
1:  mov (%rdi,%rcx), %al
    cmp %al, (%rsi,%rcx)
    jne fail42
    inc %rcx
    cmp $24, %rcx
    jb 1b
    /* CF_DIB への変換: 40 バイトヘッダ + 同じ
     * ビット列 (行ストライドが一致する寸法)。 */
    mov $8, %ecx
    call *__imp_GetClipboardData(%rip)
    test %rax, %rax
    je fail43
    cmpl $40, (%rax)
    jne fail43
    cmpl $4, 4(%rax)
    jne fail43
    cmpw $24, 14(%rax)
    jne fail43
    lea 40(%rax), %rsi
    lea bmpbits(%rip), %rdi
    xor %ecx, %ecx
1:  mov (%rdi,%rcx), %al
    cmp %al, (%rsi,%rcx)
    jne fail43
    inc %rcx
    cmp $24, %rcx
    jb 1b
    mov $2, %ecx
    call *__imp_IsClipboardFormatAvailable(%rip)
    test %rax, %rax
    je fail44
    /* 列挙順: CF_BITMAP (2) → CF_DIB (8) → 終端。 */
    xor %ecx, %ecx
    call *__imp_EnumClipboardFormats(%rip)
    cmp $2, %rax
    jne fail45
    mov $2, %ecx
    call *__imp_EnumClipboardFormats(%rip)
    cmp $8, %rax
    jne fail45
    mov $8, %ecx
    call *__imp_EnumClipboardFormats(%rip)
    test %rax, %rax
    jne fail45
    call *__imp_CloseClipboard(%rip)
    lea bmpokmsg(%rip), %rdi
    call prints

    /* ---- 3. WS_EX_TOPMOST ---- */
    xor %ecx, %ecx
    lea classname(%rip), %rdx
    lea title(%rip), %r8
    mov $0x10CF0000, %r9d
    movq $300, 32(%rsp)
    movq $30, 40(%rsp)
    movq $200, 48(%rsp)
    movq $150, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail31
    mov %rax, hwndB(%rip)
    /* 先頭 (GW_HWNDFIRST = 0) は新しい方の B。 */
    mov hwndA(%rip), %rcx
    xor %edx, %edx
    call *__imp_GetWindow(%rip)
    cmp hwndB(%rip), %rax
    jne fail54
    /* T は exStyle = WS_EX_TOPMOST (0x8)。 */
    mov $8, %ecx
    lea classname(%rip), %rdx
    lea title(%rip), %r8
    mov $0x10CF0000, %r9d
    movq $400, 32(%rsp)
    movq $200, 40(%rsp)
    movq $200, 48(%rsp)
    movq $100, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail31
    mov %rax, hwndT(%rip)
    mov hwndA(%rip), %rcx
    xor %edx, %edx
    call *__imp_GetWindow(%rip)
    cmp hwndT(%rip), %rax
    jne fail54
    /* B を HWND_TOP へ動かしても T は越えない。 */
    mov hwndB(%rip), %rcx
    xor %edx, %edx              /* HWND_TOP */
    xor %r8d, %r8d
    xor %r9d, %r9d
    movq $0, 32(%rsp)
    movq $0, 40(%rsp)
    movq $3, 48(%rsp)           /* SWP_NOSIZE | SWP_NOMOVE */
    call *__imp_SetWindowPos(%rip)
    mov hwndA(%rip), %rcx
    xor %edx, %edx
    call *__imp_GetWindow(%rip)
    cmp hwndT(%rip), %rax
    jne fail54
    lea topokmsg(%rip), %rdi
    call prints

    /* ---- 4. OWNERDRAWVARIABLE の LISTBOX ---- */
    xor %ecx, %ecx
    lea lbclass(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000020, %r9d       /* 子 | 表示 | VARIABLE */
    movq $10, 32(%rsp)
    movq $10, 40(%rsp)
    movq $200, 48(%rsp)
    movq $150, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $701, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail55
    mov %rax, lb14(%rip)
    /* 3 項目を足す (測定と描画は呼び出しの中で
     * WndProc へ届く)。 */
    mov %rax, %rcx
    mov $0x180, %edx            /* LB_ADDSTRING */
    xor %r8d, %r8d
    lea itemaa(%rip), %r9
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail55
    mov lb14(%rip), %rcx
    mov $0x180, %edx
    xor %r8d, %r8d
    lea itembb(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail55
    mov lb14(%rip), %rcx
    mov $0x180, %edx
    xor %r8d, %r8d
    lea itemcc(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail55
    /* LB_GETITEMHEIGHT: 18 / 25 / 32。 */
    mov lb14(%rip), %rcx
    mov $0x1A1, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $18, %rax
    jne fail51
    mov lb14(%rip), %rcx
    mov $0x1A1, %edx
    mov $1, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $25, %rax
    jne fail51
    mov lb14(%rip), %rcx
    mov $0x1A1, %edx
    mov $2, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $32, %rax
    jne fail51
    /* キャレット: 選択なしで 2 へ置ける。 */
    mov lb14(%rip), %rcx
    mov $0x197, %edx            /* LB_SETCARETINDEX */
    mov $2, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail52
    mov lb14(%rip), %rcx
    mov $0x19F, %edx            /* LB_GETCARETINDEX */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail52
    mov lb14(%rip), %rcx
    mov $0x188, %edx            /* LB_GETCURSEL */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $-1, %rax
    jne fail52
    lea varokmsg(%rip), %rdi
    call prints

    /* ---- 5. DROPDOWNLIST のオーナードロー ---- */
    xor %ecx, %ecx
    lea cbclass(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000013, %r9d       /* 子 | 表示 | DROPDOWNLIST | FIXED */
    movq $10, 32(%rsp)
    movq $180, 40(%rsp)
    movq $200, 48(%rsp)
    movq $26, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $702, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail53
    mov %rax, cb14(%rip)
    mov %rax, %rcx
    mov $0x143, %edx            /* CB_ADDSTRING */
    xor %r8d, %r8d
    lea itemone(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov cb14(%rip), %rcx
    mov $0x143, %edx
    xor %r8d, %r8d
    lea itemtwo(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov cb14(%rip), %rcx
    mov $0x143, %edx
    xor %r8d, %r8d
    lea itemthree(%rip), %r9
    call *__imp_SendMessageA(%rip)
    /* CB_SETITEMDATA: 0xE0 / 0xE1 / 0xE2。 */
    mov cb14(%rip), %rcx
    mov $0x151, %edx
    xor %r8d, %r8d
    mov $0xE0, %r9d
    call *__imp_SendMessageA(%rip)
    mov cb14(%rip), %rcx
    mov $0x151, %edx
    mov $1, %r8d
    mov $0xE1, %r9d
    call *__imp_SendMessageA(%rip)
    mov cb14(%rip), %rcx
    mov $0x151, %edx
    mov $2, %r8d
    mov $0xE2, %r9d
    call *__imp_SendMessageA(%rip)
    /* CB_SETCURSEL = 1 (表示部の描画が届く)。 */
    mov cb14(%rip), %rcx
    mov $0x14E, %edx
    mov $1, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail53

    /* ---- 6. ループへ ---- */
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
fail45:
    mov $45, %ecx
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
fail56:
    mov $56, %ecx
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
    /* MEASUREITEMSTRUCT: CtlID +4、itemID +8、
     * itemHeight +16。 */
    cmpl $701, 4(%r14)
    je 1f
    cmpl $702, 4(%r14)
    je 2f
    jmp wp_done_x
1:  /* LISTBOX (可変高): 18 + 添字 x 7。 */
    mov 8(%r14), %eax
    test %eax, %eax
    js 3f
    imul $7, %eax
    add $18, %eax
    mov %eax, 16(%r14)
    mov $1, %eax
    jmp wp_done
3:  movl $20, 16(%r14)
    mov $1, %eax
    jmp wp_done
2:  /* COMBOBOX (固定高): 22。 */
    movl $22, 16(%r14)
    mov $1, %eax
    jmp wp_done
wp_draw:
    /* DRAWITEMSTRUCT: CtlID +4、itemID +8、
     * itemAction +12、itemState +16、hDC +32、
     * rcItem +40、itemData +56。 */
    cmpl $701, 4(%r14)
    je wd_lb
    cmpl $702, 4(%r14)
    je wd_cb
    jmp wp_done_x
wd_lb:
    /* itemID -1 は空の一覧全体の描画 (生成時に
     * 届く)。塗るだけで、高さの検査も印も付けない。 */
    cmpl $-1, 8(%r14)
    jne 5f
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushG(%rip), %r8
    call *__imp_FillRect(%rip)
    mov $1, %eax
    jmp wp_done
5:  /* 矩形の高さは 18 + 添字 x 7 のはず。 */
    mov 8(%r14), %eax           /* itemID */
    imul $7, %eax
    add $18, %eax
    mov 52(%r14), %edx          /* bottom */
    sub 44(%r14), %edx          /* top */
    cmp %eax, %edx
    jne fail56
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushG(%rip), %r8
    call *__imp_FillRect(%rip)
    /* 描いた項目に印を付け、3 項目そろったら
     * 一度だけ知らせる。 */
    mov 8(%r14), %ecx
    mov $1, %eax
    shl %cl, %eax
    or %eax, vardrawn(%rip)
    cmpl $7, vardrawn(%rip)
    jne 1f
    cmpb $0, varprinted(%rip)
    jne 1f
    movb $1, varprinted(%rip)
    lea vardrawmsg(%rip), %rdi
    call prints
1:  mov $1, %eax
    jmp wp_done
wd_cb:
    /* 右端で表示部 (181) とドロップ (199) を
     * 見分ける。 */
    cmpl $181, 48(%r14)
    je wd_disp
    cmpl $199, 48(%r14)
    je wd_drop
    jmp wp_done_x
wd_disp:
    /* 選択後の表示部: 項目 1、矩形 (1,1,181,23)、
     * データ 0xE1。未選択 (項目 -1) の間は塗る
     * だけ。 */
    cmpl $1, 8(%r14)
    jne 1f
    cmpl $1, 40(%r14)
    jne fail53
    cmpl $1, 44(%r14)
    jne fail53
    cmpl $23, 52(%r14)
    jne fail53
    cmpq $0xE1, 56(%r14)
    jne fail53
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushB(%rip), %r8
    call *__imp_FillRect(%rip)
    cmpb $0, dispprinted(%rip)
    jne 2f
    movb $1, dispprinted(%rip)
    lea dispokmsg(%rip), %rdi
    call prints
    jmp 2f
1:  mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushB(%rip), %r8
    call *__imp_FillRect(%rip)
2:  mov $1, %eax
    jmp wp_done
wd_drop:
    /* ドロップ項目: 高さ 22、データ 0xE0 + 添字。 */
    mov 52(%r14), %eax
    sub 44(%r14), %eax
    cmp $22, %eax
    jne fail53
    mov 8(%r14), %eax           /* itemID */
    add $0xE0, %eax
    cmp 56(%r14), %eax
    jne fail53
    /* 選択中は赤、それ以外は緑で塗る。 */
    mov 16(%r14), %eax
    and $1, %eax                /* ODS_SELECTED */
    jne 1f
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushG(%rip), %r8
    call *__imp_FillRect(%rip)
    jmp 2f
1:  mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushR(%rip), %r8
    call *__imp_FillRect(%rip)
2:  mov 8(%r14), %ecx
    mov $1, %eax
    shl %cl, %eax
    or %eax, dropdrawn(%rip)
    cmpl $7, dropdrawn(%rip)
    jne 3f
    cmpb $0, dropprinted(%rip)
    jne 3f
    movb $1, dropprinted(%rip)
    lea dropokmsg(%rip), %rdi
    call prints
3:  /* ODA_SELECT (2) で項目 2 が選択状態に
     * なったら強調の移動が届いた証拠。 */
    cmpl $2, 12(%r14)           /* itemAction */
    jne 4f
    cmpl $2, 8(%r14)            /* itemID */
    jne 4f
    mov 16(%r14), %eax
    and $1, %eax
    je 4f
    cmpb $0, hotprinted(%rip)
    jne 4f
    movb $1, hotprinted(%rip)
    lea hotokmsg(%rip), %rdi
    call prints
4:  mov $1, %eax
    jmp wp_done
wp_cmd:
    /* WM_COMMAND: id 702、通知 1
     * (CBN_SELCHANGE) で選択を確かめる。 */
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $702, %eax
    jne wp_done_x
    mov %r13d, %eax
    shr $16, %eax
    and $0xFFFF, %eax
    cmp $1, %eax
    jne wp_done_x
    mov cb14(%rip), %rcx
    mov $0x147, %edx            /* CB_GETCURSEL */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $2, %rax
    jne fail53
    lea selokmsg(%rip), %rdi
    call prints
    xor %eax, %eax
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
    .ascii "PrismGui14Win"
    .byte 0
title:
    .ascii "GUI14 A"
    .byte 0
lbclass:
    .ascii "LISTBOX"
    .byte 0
cbclass:
    .ascii "COMBOBOX"
    .byte 0
itemaa:
    .ascii "aa"
    .byte 0
itembb:
    .ascii "bb"
    .byte 0
itemcc:
    .ascii "cc"
    .byte 0
itemone:
    .ascii "one"
    .byte 0
itemtwo:
    .ascii "two"
    .byte 0
itemthree:
    .ascii "three"
    .byte 0
upmsg:
    .ascii "gui14: up\n"
    .byte 0
bmpokmsg:
    .ascii "gui14: bmp ok\n"
    .byte 0
topokmsg:
    .ascii "gui14: topmost ok\n"
    .byte 0
varokmsg:
    .ascii "gui14: var ok\n"
    .byte 0
vardrawmsg:
    .ascii "gui14: var draw ok\n"
    .byte 0
dispokmsg:
    .ascii "gui14: disp ok\n"
    .byte 0
dropokmsg:
    .ascii "gui14: drop ok\n"
    .byte 0
hotokmsg:
    .ascii "gui14: hot ok\n"
    .byte 0
selokmsg:
    .ascii "gui14: sel ok\n"
    .byte 0
readymsg:
    .ascii "gui14: ready\n"
    .byte 0
donemsg:
    .ascii "gui14: done\n"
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
    /* ILT USER32.dll (24 本) */
    .org 0x140
    .quad 0x2560, 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0x26E0, 0x2700, 0x2720, 0x2740, 0x2760, 0x2780
    .quad 0x27A0, 0x27C0, 0x27E0, 0x2800, 0x2820, 0x2840
    .quad 0
    /* ILT GDI32.dll (2 本) */
    .org 0x280
    .quad 0x2860, 0x2880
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
    .globl __imp_SendMessageA
    .set __imp_SendMessageA, 0x140002390
    .quad 0x26A0
    .globl __imp_FillRect
    .set __imp_FillRect, 0x140002398
    .quad 0x26C0
    .globl __imp_SetFocus
    .set __imp_SetFocus, 0x1400023A0
    .quad 0x26E0
    .globl __imp_BeginPaint
    .set __imp_BeginPaint, 0x1400023A8
    .quad 0x2700
    .globl __imp_EndPaint
    .set __imp_EndPaint, 0x1400023B0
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
    .globl __imp_GetWindow
    .set __imp_GetWindow, 0x1400023F0
    .quad 0x2820
    .globl __imp_SetWindowPos
    .set __imp_SetWindowPos, 0x1400023F8
    .quad 0x2840
    .quad 0
    /* IAT GDI32.dll */
    .org 0x480
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002480
    .quad 0x2860
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002488
    .quad 0x2880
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
    .ascii "SendMessageA"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "FillRect"
    .byte 0
    .org 0x6E0
    .short 0
    .ascii "SetFocus"
    .byte 0
    .org 0x700
    .short 0
    .ascii "BeginPaint"
    .byte 0
    .org 0x720
    .short 0
    .ascii "EndPaint"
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
    .ascii "GetWindow"
    .byte 0
    .org 0x840
    .short 0
    .ascii "SetWindowPos"
    .byte 0
    .org 0x860
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x880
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
    .globl bmpbuf
bmpbuf:
    /* この層の BITMAP 形式 (32 バイト):
     * bmType 0、bmWidth 4、bmHeight 2、
     * bmWidthBytes 12、bmPlanes 1、
     * bmBitsPixel 24、bmBits は bmpbits。 */
    .long 0, 4, 2, 12
    .short 1, 24
    .long 0
    .quad bmpbits
    .globl bmpbits
bmpbits:
    /* 画素 24 バイト (4 画素 x 2 行、識別できる並び)。 */
    .long 0x11223344, 0x55667788, 0x99AABBCC
    .long 0xDDEEFF00, 0x0F1E2D3C, 0x4B5A6978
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
    .globl hwndB
hwndB:
    .quad 0
    .globl hwndT
hwndT:
    .quad 0
    .globl lb14
lb14:
    .quad 0
    .globl cb14
cb14:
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
    .globl vardrawn
vardrawn:
    .long 0
    .globl dropdrawn
dropdrawn:
    .long 0
    .globl varprinted
varprinted:
    .byte 0
    .globl dispprinted
dispprinted:
    .byte 0
    .globl dropprinted
dropprinted:
    .byte 0
    .globl hotprinted
hotprinted:
    .byte 0
    .globl written
written:
    .quad 0
