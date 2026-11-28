/* PrismOS — 重なり窓・WM_KEYUP・カーソル・フォント・
 * ダブルクリック・深いサブメニューを使う PE ゲスト
 * (27H2 段階 6)。
 *
 * 本物の GUI アプリとして:
 *   トップレベル窓を 2 つ作る。A (40,30) 360x280 は紫、
 *   後から作る B (200,150) 360x280 は青緑で、重なり部分
 *   は B が勝つ。'X' キーで B を壊すと露出した A が
 *   WM_PAINT で塗り直され、重なり部分が A の色に戻る。
 *   WM_KEYDOWN 'A' で "gui4: keydown"、WM_KEYUP で
 *   "gui4: keyup" を報告する。'C' キーで LoadCursorA
 *   (IDC_IBEAM) + SetCursor を行い、不正な ID 32513 以外
 *   (9999) が 0 で返ることも確かめて報告する。
 *   A の WM_PAINT では CreateFontA で 28px 太字と 12px
 *   通常のフォントを作って SelectObject し、大きさの
 *   違う文字列を TextOutA で描く (AA 経路)。
 *   A には LISTBOX (ID 401、3 項目) があり、項目の
 *   ダブルクリックで LBN_DBLCLK を受けて報告する。
 *   A のメニューは Deep → Sub (サブメニュー) → Leaf
 *   (ID 501) の 2 段ポップアップで、Leaf の選択が
 *   WM_COMMAND で届く。
 *   'Q' キーで A を閉じて正常終了する。
 * 終了コード: 正常 0、クラス登録失敗 30、A 作成失敗
 * 31、B 作成失敗 32、メニュー作成 36、項目追加 37、
 * SetMenu 38、LISTBOX 作成 39、項目追加 41。
 * 配置は build-gui4pe-guest.py のリンカスクリプトと
 * 一致: .text = RVA 0x1000、.idata = RVA 0x2000、
 * イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $248, %rsp
    /* RegisterClassExA(&wc) */
    lea wc(%rip), %rcx
    call *__imp_RegisterClassExA(%rip)
    test %rax, %rax
    je fail30
    /* 窓 A: CreateWindowExA(0, class, title, style,
       40, 30, 360, 280, 0, 0, 0, 0) */
    xor %ecx, %ecx
    lea classname(%rip), %rdx
    lea title(%rip), %r8
    mov $0x10CF0000, %r9d       /* WS_OVERLAPPEDWINDOW | WS_VISIBLE */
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
    je fail31
    mov %rax, hwndA(%rip)
    /* 深いメニュー: Leaf (501) 入りのサブサブメニュー */
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail36
    mov %rax, hsub2(%rip)
    mov %rax, %rcx
    xor %edx, %edx              /* MF_STRING */
    mov $501, %r8
    lea mi_leaf(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    call *__imp_CreatePopupMenu(%rip)
    test %rax, %rax
    je fail36
    mov %rax, hsub1(%rip)
    mov %rax, %rcx
    mov $0x10, %edx             /* MF_POPUP */
    mov hsub2(%rip), %r8
    lea mi_sub(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    call *__imp_CreateMenu(%rip)
    test %rax, %rax
    je fail36
    mov %rax, hbar(%rip)
    mov %rax, %rcx
    mov $0x10, %edx             /* MF_POPUP */
    mov hsub1(%rip), %r8
    lea mi_deep(%rip), %r9
    call *__imp_AppendMenuA(%rip)
    test %rax, %rax
    je fail37
    mov hwndA(%rip), %rcx
    mov hbar(%rip), %rdx
    call *__imp_SetMenu(%rip)
    test %rax, %rax
    je fail38
    /* LISTBOX 子 (A のクライアント (20,40) 200x120、
       ID 401) */
    lea cls_listbox(%rip), %rax
    mov %rax, cc_class(%rip)
    movq $0, cc_name(%rip)
    movq $0x50000000, cc_style(%rip)
    movq $20, cc_x(%rip)
    movq $40, cc_y(%rip)
    movq $200, cc_w(%rip)
    movq $120, cc_h(%rip)
    movq $401, cc_id(%rip)
    call mkchild
    test %rax, %rax
    je fail39
    mov %rax, hlist(%rip)
    /* LB_ADDSTRING x3 */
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
    /* A を見せて塗る (フォント描画もここで走る) */
    mov hwndA(%rip), %rcx
    mov $1, %edx
    call *__imp_ShowWindow(%rip)
    mov hwndA(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    /* 窓 B: (200,150) 360x280 */
    xor %ecx, %ecx
    lea classname(%rip), %rdx
    lea titleB(%rip), %r8
    mov $0x10CF0000, %r9d
    movq $200, 32(%rsp)
    movq $150, 40(%rsp)
    movq $360, 48(%rsp)
    movq $280, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail32
    mov %rax, hwndB(%rip)
    mov hwndB(%rip), %rcx
    mov $1, %edx
    call *__imp_ShowWindow(%rip)
    mov hwndB(%rip), %rcx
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
    /* 'X' で立てた旗を見て B を壊す (WndProc の入れ子
     * ではなくメインの流れで壊す)。 */
    cmpl $0, xflag(%rip)
    je msgloop
    movl $0, xflag(%rip)
    mov hwndB(%rip), %rcx
    test %rcx, %rcx
    je msgloop
    movq $0, hwndB(%rip)
    call *__imp_DestroyWindow(%rip)
    lea bdownmsg(%rip), %rdi
    mov $bdownmsg_len, %rsi
    call print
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
fail41:
    mov $41, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

/* 子窓を作る (親は A 固定、cc_* から引数を取る)。 */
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
    mov hwndA(%rip), %rax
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
    cmp $0x0101, %r12d          /* WM_KEYUP */
    je wp_keyup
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
    /* B は青緑、A は紫で全面を塗る */
    cmp hwndB(%rip), %rbx
    je 1f
    mov $0x8E44AD, %ecx
    jmp 2f
1:  mov $0x16A085, %ecx
2:  call *__imp_CreateSolidBrush(%rip)
    mov %rax, 160(%rsp)
    mov %r15, %rcx
    lea clientrect(%rip), %rdx
    mov %rax, %r8
    call *__imp_FillRect(%rip)
    mov 160(%rsp), %rcx
    call *__imp_DeleteObject(%rip)
    cmp hwndB(%rip), %rbx
    je wp_paint_end
    /* A だけ: フォント 2 種で文字列を描く */
    mov %r15, %rcx
    mov $0xFFFFFF, %edx
    call *__imp_SetTextColor(%rip)
    /* CreateFontA(-28, 0,0,0, 700, 0,...) */
    mov $-28, %ecx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    movq $700, 32(%rsp)
    movq $0, 40(%rsp)
    movq $0, 48(%rsp)
    movq $0, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    movq $0, 96(%rsp)
    movq $0, 104(%rsp)
    call *__imp_CreateFontA(%rip)
    mov %rax, 168(%rsp)         /* big font */
    mov %r15, %rcx
    mov %rax, %rdx
    call *__imp_SelectObject(%rip)
    mov %rax, 184(%rsp)         /* 前のフォント */
    mov %r15, %rcx
    mov $240, %edx
    mov $30, %r8d
    lea bigtext(%rip), %r9
    movq $3, 32(%rsp)
    call *__imp_TextOutA(%rip)
    /* CreateFontA(-12, 0,0,0, 400, 0,...) */
    mov $-12, %ecx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    movq $400, 32(%rsp)
    movq $0, 40(%rsp)
    movq $0, 48(%rsp)
    movq $0, 56(%rsp)
    movq $0, 64(%rsp)
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    movq $0, 96(%rsp)
    movq $0, 104(%rsp)
    call *__imp_CreateFontA(%rip)
    mov %rax, 176(%rsp)         /* small font */
    mov %r15, %rcx
    mov %rax, %rdx
    call *__imp_SelectObject(%rip)
    mov %r15, %rcx
    mov $240, %edx
    mov $90, %r8d
    lea smalltext(%rip), %r9
    movq $5, 32(%rsp)
    call *__imp_TextOutA(%rip)
    /* 戻して消す */
    mov %r15, %rcx
    mov 184(%rsp), %rdx
    call *__imp_SelectObject(%rip)
    mov 168(%rsp), %rcx
    call *__imp_DeleteObject(%rip)
    mov 176(%rsp), %rcx
    call *__imp_DeleteObject(%rip)
    cmpl $0, textflag(%rip)
    jne wp_paint_end
    movl $1, textflag(%rip)
    lea textmsg(%rip), %rdi
    mov $textmsg_len, %rsi
    call print
wp_paint_end:
    mov %rbx, %rcx
    lea ps(%rip), %rdx
    call *__imp_EndPaint(%rip)
    xor %eax, %eax
    jmp wp_done
wp_command:
    mov %r13d, %eax
    shr $16, %eax
    cmp $2, %eax                /* LBN_DBLCLK */
    je wc_dblclk_check
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $501, %eax
    je wc_leaf
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wc_dblclk_check:
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $401, %eax              /* LISTBOX の ID */
    je wc_dblclk
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wc_dblclk:
    lea dblmsg(%rip), %rdi
    mov $dblmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wc_leaf:
    lea leafmsg(%rip), %rdi
    mov $leafmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_key:
    cmp $0x41, %r13d            /* 'A' */
    je wk_down
    cmp $0x43, %r13d            /* 'C' */
    je wk_cursor
    cmp $0x58, %r13d            /* 'X' */
    je wk_x
    cmp $0x51, %r13d            /* 'Q' */
    je wk_quit
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wk_down:
    lea downmsg(%rip), %rdi
    mov $downmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wk_cursor:
    /* LoadCursorA(0, 32513) → SetCursor。不正な ID
       9999 は 0 で返らなければならない。 */
    xor %ecx, %ecx
    mov $32513, %edx            /* IDC_IBEAM */
    call *__imp_LoadCursorA(%rip)
    test %rax, %rax
    je wk_cursor_fail
    mov %rax, %rcx
    call *__imp_SetCursor(%rip)
    xor %ecx, %ecx
    mov $9999, %edx
    call *__imp_LoadCursorA(%rip)
    test %rax, %rax
    jne wk_cursor_fail
    lea curmsg(%rip), %rdi
    mov $curmsg_len, %rsi
    call print
    lea curbadmsg(%rip), %rdi
    mov $curbadmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wk_cursor_fail:
    lea curfailmsg(%rip), %rdi
    mov $curfailmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wk_x:
    movl $1, xflag(%rip)
    xor %eax, %eax
    jmp wp_done
wk_quit:
    mov hwndA(%rip), %rcx
    mov $0x0010, %edx           /* WM_CLOSE */
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    xor %eax, %eax
    jmp wp_done
wp_keyup:
    lea upkeymsg(%rip), %rdi
    mov $upkeymsg_len, %rsi
    call print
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
    .ascii "PrismGui4Win"
    .byte 0
title:
    .ascii "GUI4 A"
    .byte 0
titleB:
    .ascii "GUI4 B"
    .byte 0
cls_listbox:
    .ascii "LISTBOX"
    .byte 0
mi_deep:
    .ascii "Deep"
    .byte 0
mi_sub:
    .ascii "Sub"
    .byte 0
mi_leaf:
    .ascii "Leaf"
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
bigtext:
    .ascii "BIG"
    .byte 0
smalltext:
    .ascii "small"
    .byte 0
newline:
    .ascii "\n"
    .byte 0
upmsg:
    .ascii "gui4: up\n"
    .set upmsg_len, . - upmsg
donemsg:
    .ascii "gui4: done\n"
    .set donemsg_len, . - donemsg
textmsg:
    .ascii "gui4: text-big\n"
    .set textmsg_len, . - textmsg
downmsg:
    .ascii "gui4: keydown\n"
    .set downmsg_len, . - downmsg
upkeymsg:
    .ascii "gui4: keyup\n"
    .set upkeymsg_len, . - upkeymsg
curmsg:
    .ascii "gui4: cursor=ibeam ok\n"
    .set curmsg_len, . - curmsg
curbadmsg:
    .ascii "gui4: cursor-bad rejected\n"
    .set curbadmsg_len, . - curbadmsg
curfailmsg:
    .ascii "gui4: cursor FAILED\n"
    .set curfailmsg_len, . - curfailmsg
bdownmsg:
    .ascii "gui4: b-down\n"
    .set bdownmsg_len, . - bdownmsg
dblmsg:
    .ascii "gui4: dblclk\n"
    .set dblmsg_len, . - dblmsg
leafmsg:
    .ascii "gui4: cmd=501\n"
    .set leafmsg_len, . - leafmsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2B00, 0x2300   /* KERNEL32.dll */
    .long 0x2140, 0, 0, 0x2B20, 0x2340   /* USER32.dll */
    .long 0x2200, 0, 0, 0x2B40, 0x2440   /* GDI32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll */
    .org 0x100
    .quad 0x2500, 0x2520, 0x2540, 0
    /* ILT USER32.dll (20 本) */
    .org 0x140
    .quad 0x2560, 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600
    .quad 0x2620, 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0
    .quad 0x26E0, 0x2700, 0x2720, 0x2740, 0x2760, 0x2780
    .quad 0x27A0, 0x27C0
    .quad 0
    /* ILT GDI32.dll (6 本) */
    .org 0x200
    .quad 0x2800, 0x2820, 0x2840, 0x2860, 0x2880, 0x28A0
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
    .globl __imp_CreateMenu
    .set __imp_CreateMenu, 0x1400023B0
    .quad 0x2760
    .globl __imp_CreatePopupMenu
    .set __imp_CreatePopupMenu, 0x1400023B8
    .quad 0x2780
    .globl __imp_AppendMenuA
    .set __imp_AppendMenuA, 0x1400023C0
    .quad 0x27A0
    .globl __imp_SetMenu
    .set __imp_SetMenu, 0x1400023C8
    .quad 0x27C0
    .globl __imp_LoadCursorA
    .set __imp_LoadCursorA, 0x1400023D0
    .quad 0x27A0
    .globl __imp_SetCursor
    .set __imp_SetCursor, 0x1400023D8
    .quad 0x27C0
    .quad 0
    /* IAT GDI32.dll */
    .org 0x440
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002440
    .quad 0x2800
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002448
    .quad 0x2820
    .globl __imp_CreateFontA
    .set __imp_CreateFontA, 0x140002450
    .quad 0x2840
    .globl __imp_SelectObject
    .set __imp_SelectObject, 0x140002458
    .quad 0x2860
    .globl __imp_TextOutA
    .set __imp_TextOutA, 0x140002460
    .quad 0x2880
    .globl __imp_SetTextColor
    .set __imp_SetTextColor, 0x140002468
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
    .ascii "FillRect"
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
    .ascii "LoadCursorA"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "SetCursor"
    .byte 0
    .org 0x800
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x820
    .short 0
    .ascii "DeleteObject"
    .byte 0
    .org 0x840
    .short 0
    .ascii "CreateFontA"
    .byte 0
    .org 0x860
    .short 0
    .ascii "SelectObject"
    .byte 0
    .org 0x880
    .short 0
    .ascii "TextOutA"
    .byte 0
    .org 0x8A0
    .short 0
    .ascii "SetTextColor"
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
    .long 0, 0, 360, 280
    .globl hwndA
hwndA:
    .quad 0
    .globl hwndB
hwndB:
    .quad 0
    .globl hbar
hbar:
    .quad 0
    .globl hsub1
hsub1:
    .quad 0
    .globl hsub2
hsub2:
    .quad 0
    .globl hlist
hlist:
    .quad 0
    .globl xflag
xflag:
    .long 0
    .globl textflag
textflag:
    .long 0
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
