/* PrismOS — DLGTEMPLATEEX、フォント斜体 (合成
 * シアー)、オーナードロー LISTBOX を使う PE ゲスト
 * (27H2 段階 14)。
 *
 * 流れ:
 *   1. 窓 A (40,30) 480x340 を作って "gui12: up"。
 *   2. DialogBoxIndirectParamA で DLGTEMPLATEEX
 *      (DS_SHELLFONT) のモーダルダイアログを開く。
 *      項目はオーナードロー LISTBOX 601
 *      (LBS_OWNERDRAWFIXED) とボタン 1 (OK)。
 *      DlgProc は WM_MEASUREITEM で行高 28 を返し
 *      ("gui12: measure ok")、WM_INITDIALOG で
 *      項目 3 つと項目データ 0xBEEF を入れて
 *      LB_GETITEMHEIGHT=28 を確かめ
 *      ("gui12: dlg ok")、WM_DRAWITEM では
 *      rcItem・itemState・itemData を検証してから
 *      項目ごとに色を変えて塗る (3 項目そろって
 *      "gui12: draw ok")。テストが項目 2 を
 *      クリックすると LBN_SELCHANGE で
 *      "gui12: sel ok" を出し EndDialog(7) し、
 *      戻り値 7 を確かめて "gui12: dlg done"。
 *   3. 斜体の自己検証: 白地に 32px 斜体で "H" を
 *      描き、GetPixel で上の行と下の行のインク
 *      左端を比べ、上が右へずれていれば
 *      "gui12: italic ok" (通常フォントでは
 *      ずれないことも対照で確かめる)。
 *   4. "gui12: ready"。テストが本体をクリック
 *      して 'Q' で正常終了し "gui12: done"。
 * 終了コード: 正常 0、クラス 30、窓 31、
 * ダイアログ戻り値 32、行高 80、rcItem 81、
 * itemState 82、itemData 83、斜体 85/86。
 * 配置は build-gui12pe-guest.py と一致: .text =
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
    /* オーナードロー用のブラシ 3 色。この層の
     * 色値はフレームバッファの 0xRRGGBB 順で
     * そのまま使われる (既存ゲストと同じ慣習)。 */
    mov $0x00FF0000, %ecx       /* 赤 */
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, brushR(%rip)
    mov $0x0000FF00, %ecx       /* 緑 */
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, brushG(%rip)
    mov $0x000000FF, %ecx       /* 青 */
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, brushB(%rip)
    mov $0x00FFFFFF, %ecx       /* 白 (空一覧の地) */
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, brushW(%rip)

    /* ---- 2. DLGTEMPLATEEX のダイアログ ---- */
    xor %ecx, %ecx
    lea tmpl(%rip), %rdx
    mov hwndA(%rip), %r8
    lea dlgproc(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_DialogBoxIndirectParamA(%rip)
    cmp $7, %rax
    jne fail32
    lea dlgdonemsg(%rip), %rdi
    call prints

    /* ---- 3. 斜体の自己検証 ---- */
    mov hwndA(%rip), %rcx
    lea ps(%rip), %rdx
    call *__imp_BeginPaint(%rip)
    mov %rax, %r15              /* hdc */
    /* 白地 (10,180)-(210,235)。 */
    mov $0x00FFFFFF, %ecx
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, %r12
    mov %r15, %rcx
    lea italrect(%rip), %rdx
    mov %r12, %r8
    call *__imp_FillRect(%rip)
    mov %r12, %rcx
    call *__imp_DeleteObject(%rip)
    mov %r15, %rcx
    xor %edx, %edx              /* 黒文字 */
    call *__imp_SetTextColor(%rip)
    /* 斜体フォント 32px で "H" を (20,190) へ。 */
    movq $400, 32(%rsp)         /* weight */
    movq $1, 40(%rsp)           /* italic */
    movq $0, 48(%rsp)
    movq $0, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    movq $0, 96(%rsp)
    movq $0, 104(%rsp)
    mov $32, %ecx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_CreateFontA(%rip)
    mov %rax, %r12
    mov %r15, %rcx
    mov %r12, %rdx
    call *__imp_SelectObject(%rip)
    mov %r15, %rcx
    mov $20, %edx
    mov $190, %r8d
    lea str_hash(%rip), %r9
    movq $1, 32(%rsp)
    call *__imp_TextOutA(%rip)
    /* インクのある一番上の行の左端を探す
     * (グリフの上下位置は書体依存なので、行を
     * 固定せず y=190..222 を走査する)。 */
    mov $190, %r13d             /* y */
1:  cmp $222, %r13d
    ja fail85
    mov %r13d, %edx
    mov $20, %ecx
    mov %r15, %r8
    call scan_left              /* 引数: ecx=x0, edx=y, r8=hdc */
    cmp $0, %rax
    jge 2f
    inc %r13d
    jmp 1b
2:  mov %rax, %r14              /* topx */
    /* インクのある一番下の行の左端。 */
    mov $222, %r13d
3:  cmp $190, %r13d
    jb fail85
    mov %r13d, %edx
    mov $20, %ecx
    mov %r15, %r8
    call scan_left
    cmp $0, %rax
    jge 4f
    dec %r13d
    jmp 3b
4:  /* 上の行が下の行より 3 以上右なら斜行。 */
    sub %rax, %r14
    cmp $3, %r14
    jl fail85
    /* 対照: 通常フォントではずれない。 */
    movq $400, 32(%rsp)
    movq $0, 40(%rsp)           /* italic なし */
    movq $0, 48(%rsp)
    movq $0, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    movq $0, 96(%rsp)
    movq $0, 104(%rsp)
    mov $32, %ecx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_CreateFontA(%rip)
    mov %rax, %r12
    mov %r15, %rcx
    mov %r12, %rdx
    call *__imp_SelectObject(%rip)
    mov %r15, %rcx
    mov $80, %edx
    mov $190, %r8d
    lea str_hash(%rip), %r9
    movq $1, 32(%rsp)
    call *__imp_TextOutA(%rip)
    /* 対照も行を探索して比べる: 最上行と最下行の
     * 左端のずれが 1 以内なら斜行していない。 */
    mov $190, %r13d
5:  cmp $222, %r13d
    ja fail86
    mov %r13d, %edx
    mov $80, %ecx
    mov %r15, %r8
    call scan_left
    cmp $0, %rax
    jge 6f
    inc %r13d
    jmp 5b
6:  mov %rax, %r14              /* topx (通常) */
    mov $222, %r13d
7:  cmp $190, %r13d
    jb fail86
    mov %r13d, %edx
    mov $80, %ecx
    mov %r15, %r8
    call scan_left
    cmp $0, %rax
    jge 8f
    dec %r13d
    jmp 7b
8:  sub %rax, %r14
    cmp $2, %r14
    jg fail86
    cmp $-2, %r14
    jl fail86
    mov hwndA(%rip), %rcx
    lea ps(%rip), %rdx
    call *__imp_EndPaint(%rip)
    lea italicokmsg(%rip), %rdi
    call prints

    /* ---- 4. フォーカスを戻してループへ ---- */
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
fail80:
    mov $80, %ecx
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

/* GetPixel で (x0, y) から右へ 40px 走査し、最初に
 * 暗いピクセルの x を返す。無ければ -1。
 * 引数: ecx = x0、edx = y、r8 = hdc。 */
scan_left:
    push %r12
    push %r13
    push %r14
    push %r15
    sub $40, %rsp
    mov %ecx, %r12d             /* x */
    mov %edx, %r13d             /* y */
    mov %r8, %r14               /* hdc */
    mov %ecx, %r15d
    add $40, %r15d              /* 終端 x */
1:  mov %r14, %rcx
    mov %r12d, %edx
    mov %r13d, %r8d
    call *__imp_GetPixel(%rip)
    and $0xFF, %eax             /* 赤成分 */
    cmp $0x60, %eax
    jb 2f
    inc %r12d
    cmp %r15d, %r12d
    jb 1b
    mov $-1, %rax
    jmp 3f
2:  mov %r12, %rax
3:  add $40, %rsp
    pop %r15
    pop %r14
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

/* ---- DlgProc ---- */
    .globl dlgproc
dlgproc:
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    sub $104, %rsp
    mov %rcx, %rbx              /* hwnd */
    mov %rdx, %r12              /* msg */
    mov %r8, %r13               /* wParam */
    mov %r9, %r14               /* lParam */
    cmp $0x002C, %r12d          /* WM_MEASUREITEM */
    je dp_measure
    cmp $0x002B, %r12d          /* WM_DRAWITEM */
    je dp_draw
    cmp $0x0110, %r12d          /* WM_INITDIALOG */
    je dp_init
    cmp $0x0111, %r12d          /* WM_COMMAND */
    je dp_cmd
    xor %eax, %eax
    jmp dp_done
dp_measure:
    /* CtlType=2 (LISTBOX)、CtlID=601 を確かめ、
     * itemHeight (+16) に 28 を書く。 */
    cmpl $2, (%r14)
    jne dp_done_x
    cmpl $601, 4(%r14)
    jne dp_done_x
    movl $28, 16(%r14)
    lea measuremsg(%rip), %rdi
    call prints
    mov $1, %eax
    jmp dp_done
dp_init:
    mov %rbx, %rcx
    mov $601, %edx
    call *__imp_GetDlgItem(%rip)
    mov %rax, 40(%rsp)
    mov %rax, %rcx
    mov $0x0180, %edx           /* LB_ADDSTRING */
    xor %r8d, %r8d
    lea it_one(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov 40(%rsp), %rcx
    mov $0x0180, %edx
    xor %r8d, %r8d
    lea it_two(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov 40(%rsp), %rcx
    mov $0x0180, %edx
    xor %r8d, %r8d
    lea it_three(%rip), %r9
    call *__imp_SendMessageA(%rip)
    mov 40(%rsp), %rcx
    mov $0x019A, %edx           /* LB_SETITEMDATA */
    mov $2, %r8d
    mov $0xBEEF, %r9d
    call *__imp_SendMessageA(%rip)
    mov 40(%rsp), %rcx
    mov $0x0186, %edx           /* LB_SETCURSEL */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    mov 40(%rsp), %rcx
    mov $0x01A1, %edx           /* LB_GETITEMHEIGHT */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $28, %rax
    jne fail80
    lea dlgokmsg(%rip), %rdi
    call prints
    mov $1, %eax
    jmp dp_done
dp_draw:
    /* DRAWITEMSTRUCT: itemID +8、itemAction +12、
     * itemState +16、hDC +32、rcItem +40、
     * itemData +56。 */
    /* 空の一覧 (itemID = -1): 領域全体を地色で
     * 塗って TRUE を返す (実物と同じ扱い)。 */
    cmpl $-1, 8(%r14)
    jne 9f
    mov 32(%r14), %rcx
    lea 40(%r14), %rdx
    mov brushW(%rip), %r8
    call *__imp_FillRect(%rip)
    mov $1, %eax
    jmp dp_done
9:  mov 8(%r14), %r15d          /* itemID */
    cmp $2, %r15d
    ja fail81
    /* rcItem: left=1、top=1+id*28、right=239、
     * bottom=top+28。 */
    cmpl $1, 40(%r14)
    jne fail81
    mov %r15d, %eax
    imul $28, %eax
    add $1, %eax
    cmpl %eax, 44(%r14)
    jne fail81
    cmpl $239, 48(%r14)
    jne fail81
    add $28, %eax
    cmpl %eax, 52(%r14)
    jne fail81
    /* 項目 0 は全体描画 (DRAWENTIRE) では選択状態
     * で届く。選択が移った後の ODA_SELECT の描き
     * 直しでは非選択が正しいので、そこでは見ない。 */
    test %r15d, %r15d
    jne 1f
    cmpl $1, 12(%r14)           /* ODA_DRAWENTIRE */
    jne 1f
    mov 16(%r14), %eax
    and $1, %eax                /* ODS_SELECTED */
    je fail82
1:  /* 項目 2 の itemData は 0xBEEF。 */
    cmp $2, %r15d
    jne 2f
    cmpl $0xBEEF, 56(%r14)
    jne fail83
2:  /* 項目の色で rcItem を塗る。 */
    mov 32(%r14), %rcx          /* hDC */
    lea 40(%r14), %rdx          /* &rcItem */
    lea brushR(%rip), %rax
    mov (%rax,%r15,8), %r8
    call *__imp_FillRect(%rip)
    test %rax, %rax
    je fail84
    /* DRAWENTIRE で届いた項目を記録する。 */
    cmpl $1, 12(%r14)           /* ODA_DRAWENTIRE */
    jne 3f
    mov $1, %eax
    mov %r15d, %ecx
    shl %cl, %eax
    or %eax, drawn(%rip)
    cmpl $7, drawn(%rip)
    jne 3f
    cmpb $0, drawprinted(%rip)
    jne 3f
    movb $1, drawprinted(%rip)
    lea drawokmsg(%rip), %rdi
    call prints
3:  mov $1, %eax
    jmp dp_done
dp_cmd:
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $601, %eax
    je dp_cmd_lb
    cmp $1, %eax                /* OK ボタン */
    jne dp_done_x
    mov %rbx, %rcx
    mov $5, %edx
    call *__imp_EndDialog(%rip)
    mov $1, %eax
    jmp dp_done
dp_cmd_lb:
    mov %r13, %rax
    shr $16, %rax
    and $0xFFFF, %eax
    cmp $1, %eax                /* LBN_SELCHANGE */
    jne dp_done_x
    lea selokmsg(%rip), %rdi
    call prints
    mov %rbx, %rcx
    mov $7, %edx
    call *__imp_EndDialog(%rip)
    mov $1, %eax
    jmp dp_done
dp_done_x:
    xor %eax, %eax
    jmp dp_done
dp_done:
    add $104, %rsp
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
    .ascii "PrismGui12Win"
    .byte 0
title:
    .ascii "GUI12 A"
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
str_hash:
    .ascii "H"
    .byte 0
upmsg:
    .ascii "gui12: up\n"
    .byte 0
measuremsg:
    .ascii "gui12: measure ok\n"
    .byte 0
dlgokmsg:
    .ascii "gui12: dlg ok\n"
    .byte 0
drawokmsg:
    .ascii "gui12: draw ok\n"
    .byte 0
selokmsg:
    .ascii "gui12: sel ok\n"
    .byte 0
dlgdonemsg:
    .ascii "gui12: dlg done\n"
    .byte 0
italicokmsg:
    .ascii "gui12: italic ok\n"
    .byte 0
readymsg:
    .ascii "gui12: ready\n"
    .byte 0
donemsg:
    .ascii "gui12: done\n"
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
    /* ILT USER32.dll (18 本) */
    .org 0x140
    .quad 0x2560, 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0x26E0, 0x2700, 0x2720, 0x2740, 0x2760, 0x2780
    .quad 0
    /* ILT GDI32.dll (7 本) */
    .org 0x280
    .quad 0x27A0, 0x27C0, 0x27E0, 0x2800, 0x2820, 0x2840
    .quad 0x2860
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
    .globl __imp_DialogBoxIndirectParamA
    .set __imp_DialogBoxIndirectParamA, 0x140002390
    .quad 0x26A0
    .globl __imp_GetDlgItem
    .set __imp_GetDlgItem, 0x140002398
    .quad 0x26C0
    .globl __imp_SendMessageA
    .set __imp_SendMessageA, 0x1400023A0
    .quad 0x26E0
    .globl __imp_BeginPaint
    .set __imp_BeginPaint, 0x1400023A8
    .quad 0x2700
    .globl __imp_EndPaint
    .set __imp_EndPaint, 0x1400023B0
    .quad 0x2720
    .globl __imp_FillRect
    .set __imp_FillRect, 0x1400023B8
    .quad 0x2740
    .globl __imp_SetFocus
    .set __imp_SetFocus, 0x1400023C0
    .quad 0x2760
    .globl __imp_EndDialog
    .set __imp_EndDialog, 0x1400023C8
    .quad 0x2780
    .quad 0
    /* IAT GDI32.dll */
    .org 0x480
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002480
    .quad 0x27A0
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002488
    .quad 0x27C0
    .globl __imp_CreateFontA
    .set __imp_CreateFontA, 0x140002490
    .quad 0x27E0
    .globl __imp_SelectObject
    .set __imp_SelectObject, 0x140002498
    .quad 0x2800
    .globl __imp_SetTextColor
    .set __imp_SetTextColor, 0x1400024A0
    .quad 0x2820
    .globl __imp_TextOutA
    .set __imp_TextOutA, 0x1400024A8
    .quad 0x2840
    .globl __imp_GetPixel
    .set __imp_GetPixel, 0x1400024B0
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
    .ascii "DialogBoxIndirectParamA"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "GetDlgItem"
    .byte 0
    .org 0x6E0
    .short 0
    .ascii "SendMessageA"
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
    .ascii "FillRect"
    .byte 0
    .org 0x760
    .short 0
    .ascii "SetFocus"
    .byte 0
    .org 0x780
    .short 0
    .ascii "EndDialog"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "DeleteObject"
    .byte 0
    .org 0x7E0
    .short 0
    .ascii "CreateFontA"
    .byte 0
    .org 0x800
    .short 0
    .ascii "SelectObject"
    .byte 0
    .org 0x820
    .short 0
    .ascii "SetTextColor"
    .byte 0
    .org 0x840
    .short 0
    .ascii "TextOutA"
    .byte 0
    .org 0x860
    .short 0
    .ascii "GetPixel"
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

    /* ---- データ (0xE00 から)。先頭は
     * DLGTEMPLATEEX テンプレート。 ---- */
    .org 0xE00
    .globl tmpl
tmpl:
    .short 1, 0xFFFF            /* dlgVer, 署名 */
    .long 0                     /* helpID */
    .long 0                     /* exStyle */
    .long 0x90000048            /* POPUP | VISIBLE | DS_SHELLFONT */
    .short 2                    /* cdit */
    .short 20, 20, 200, 120
    .short 0                    /* menu なし */
    .short 0                    /* 既定クラス */
    .short 'G', '1', '2', 0     /* title */
    .short 8                    /* pointsize */
    .short 400                  /* weight */
    .byte 0                     /* italic */
    .byte 0                     /* charset */
    .short 'T', 'e', 's', 't', 'F', 'a', 'c', 'e', 0
    /* 項目 1: LISTBOX 601、(10,10) 120x60、
     * LBS_OWNERDRAWFIXED */
    .balign 4
    .long 0                     /* helpID */
    .long 0                     /* exStyle */
    .long 0x50000010            /* 子 | 表示 | OWNERDRAWFIXED */
    .short 10, 10, 120, 60
    .long 601                   /* id (DWORD) */
    .short 0xFFFF, 0x83         /* LISTBOX */
    .short 0                    /* title なし */
    .short 0                    /* extra なし */
    /* 項目 2: BUTTON 1 "OK"、(140,10) 40x12 */
    .balign 4
    .long 0
    .long 0
    .long 0x50000000            /* 子 | 表示 */
    .short 140, 10, 40, 12
    .long 1
    .short 0xFFFF, 0x80         /* BUTTON */
    .short 'O', 'K', 0
    .short 0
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
    .globl italrect
italrect:
    .long 10, 180, 210, 235
    .globl hwndA
hwndA:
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
    .globl brushW
brushW:
    .quad 0
    .globl drawn
drawn:
    .long 0
    .globl drawprinted
drawprinted:
    .byte 0
    .globl written
written:
    .quad 0
