/* PrismOS — タイマー・クリップボード・窓の移動と
 * z 順序・複数行 EDIT を使う PE ゲスト (27H2 段階 7)。
 *
 * 本物の GUI アプリとして:
 *   トップレベル窓を 2 つ作る。A (40,30) 360x280 は紫、
 *   後から作る B (200,150) 360x280 は青緑で、重なりは
 *   B が勝つ。A には複数行 EDIT (ID 105) があり、テスト
 *   がクリックして "ab" Enter "cd" と打つ。
 *   起動直後にクリップボードへ "gui5-clip" を書き、
 *   読み戻して一致を確かめ "gui5: clip=gui5-clip" と
 *   報告する。
 *   MoveWindow で B を (420,30) 200x150 へ逃がすと
 *   "gui5: moved"、元の位置へ戻すと "gui5: back"、
 *   SetWindowPos(HWND_BOTTOM) で B を奥へ送ると
 *   "gui5: lowered" と報告し、テストが重なり部分の
 *   ピクセルで確かめる。
 *   タイマーは 3 本: ID 1 は WM_TIMER で "gui5: timer"、
 *   ID 2 は TIMERPROC で "gui5: proc-timer"、ID 3 は
 *   20 秒後に EDIT の中身を読み、改行を R/N に置換
 *   して "gui5: edit=..." と報告する (テストの打ち
 *   込みが終わってから読むための余裕)。
 *   テストとは 'N' キーで段階を同期する (各段階の
 *   報告を出したあと、次の段階へ進む前に 'N' が来る
 *   までメッセージループで待つ。ピクセル確認の間に
 *   状態が進んでしまわないようにするため)。
 *   'Q' キーで A を閉じて正常終了する。
 * 終了コード: 正常 0、クラス登録 30、A 作成 31、
 * B 作成 32、EDIT 作成 39、クリップボード 43〜49、
 * タイマー 50/51/55、MoveWindow 52/54、
 * SetWindowPos 53。
 * 配置は build-gui5pe-guest.py と一致: .text = RVA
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
    /* 窓 A: (40,30) 360x280 */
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
    /* 複数行 EDIT 子 (A のクライアント (20,40) 220x68、
       ID 105) */
    xor %ecx, %ecx
    lea cls_edit(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000004, %r9d       /* CHILD | VISIBLE | ES_MULTILINE */
    movq $20, 32(%rsp)
    movq $40, 40(%rsp)
    movq $220, 48(%rsp)
    movq $68, 56(%rsp)
    mov %rax, 64(%rsp)
    movq $105, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail39
    mov %rax, hedit(%rip)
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
    mov %rax, %rcx
    mov $1, %edx
    call *__imp_ShowWindow(%rip)
    mov hwndB(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    lea upmsg(%rip), %rdi
    mov $upmsg_len, %rsi
    call print
    call wait_n
    /* ---- クリップボード: 書いて読み戻す ---- */
    mov $1, %ecx                /* CF_TEXT */
    call *__imp_IsClipboardFormatAvailable(%rip)
    test %rax, %rax
    jne fail43                  /* 最初は空のはず */
    mov hwndA(%rip), %rcx
    call *__imp_OpenClipboard(%rip)
    cmp $1, %rax
    jne fail44
    call *__imp_EmptyClipboard(%rip)
    cmp $1, %rax
    jne fail45
    mov $1, %ecx
    lea cliptext(%rip), %rdx
    call *__imp_SetClipboardData(%rip)
    test %rax, %rax
    je fail46
    call *__imp_CloseClipboard(%rip)
    cmp $1, %rax
    jne fail47
    mov $1, %ecx
    call *__imp_IsClipboardFormatAvailable(%rip)
    cmp $1, %rax
    jne fail48
    mov $1, %ecx
    call *__imp_GetClipboardData(%rip)
    test %rax, %rax
    je fail49
    mov %rax, %rsi
    lea cliptext(%rip), %rdi
    call streq
    test %rax, %rax
    je fail49
    lea clipmsg(%rip), %rdi
    mov $clipmsg_len, %rsi
    call print
    /* ---- MoveWindow: B を (420,30) 200x150 へ ---- */
    mov hwndB(%rip), %rcx
    mov $420, %edx
    mov $30, %r8d
    mov $200, %r9d
    movq $150, 32(%rsp)
    movq $1, 40(%rsp)
    call *__imp_MoveWindow(%rip)
    cmp $1, %rax
    jne fail52
    mov hwndA(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    mov hwndB(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    lea movedmsg(%rip), %rdi
    mov $movedmsg_len, %rsi
    call print
    call wait_n
    /* ---- MoveWindow: B を元の位置へ戻す ---- */
    mov hwndB(%rip), %rcx
    mov $200, %edx
    mov $150, %r8d
    mov $360, %r9d
    movq $280, 32(%rsp)
    movq $1, 40(%rsp)
    call *__imp_MoveWindow(%rip)
    cmp $1, %rax
    jne fail54
    mov hwndB(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    lea backmsg(%rip), %rdi
    mov $backmsg_len, %rsi
    call print
    call wait_n
    /* ---- SetWindowPos: B を一番奥へ ---- */
    mov hwndB(%rip), %rcx
    mov $1, %edx                /* HWND_BOTTOM */
    xor %r8d, %r8d
    xor %r9d, %r9d
    movq $0, 32(%rsp)
    movq $0, 40(%rsp)
    movq $3, 48(%rsp)           /* SWP_NOSIZE | SWP_NOMOVE */
    call *__imp_SetWindowPos(%rip)
    cmp $1, %rax
    jne fail53
    mov hwndA(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    lea lowmsg(%rip), %rdi
    mov $lowmsg_len, %rsi
    call print
    call wait_n
    /* ---- タイマー 3 本 ---- */
    mov hwndA(%rip), %rcx
    mov $1, %edx
    mov $1000, %r8d
    xor %r9d, %r9d
    call *__imp_SetTimer(%rip)
    cmp $1, %rax
    jne fail50
    mov hwndA(%rip), %rcx
    mov $2, %edx
    mov $1000, %r8d
    lea timerproc(%rip), %r9
    call *__imp_SetTimer(%rip)
    cmp $2, %rax
    jne fail51
    mov hwndA(%rip), %rcx
    mov $3, %edx
    mov $20000, %r8d
    xor %r9d, %r9d
    call *__imp_SetTimer(%rip)
    cmp $3, %rax
    jne fail55
    lea setmsg(%rip), %rdi
    mov $setmsg_len, %rsi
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
fail32:
    mov $32, %ecx
    call *__imp_ExitProcess(%rip)
fail39:
    mov $39, %ecx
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
fail46:
    mov $46, %ecx
    call *__imp_ExitProcess(%rip)
fail47:
    mov $47, %ecx
    call *__imp_ExitProcess(%rip)
fail48:
    mov $48, %ecx
    call *__imp_ExitProcess(%rip)
fail49:
    mov $49, %ecx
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

/* テストの確認を待つ: 'N' キーが押されるまで
 * メッセージループを回す。WM_QUIT が来たら終了へ。 */
wait_n:
    sub $88, %rsp
    movl $0, nflag(%rip)
1:  lea msgbuf(%rip), %rcx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_GetMessageA(%rip)
    test %rax, %rax
    jle 2f
    lea msgbuf(%rip), %rcx
    call *__imp_TranslateMessage(%rip)
    lea msgbuf(%rip), %rcx
    call *__imp_DispatchMessageA(%rip)
    cmpl $0, nflag(%rip)
    je 1b
    add $88, %rsp
    ret
2:  lea donemsg(%rip), %rdi
    mov $donemsg_len, %rsi
    call print
    xor %ecx, %ecx
    call *__imp_ExitProcess(%rip)

/* ---- TIMERPROC (rcx=hwnd, rdx=msg, r8=id, r9=tick) ---- */
    .globl timerproc
timerproc:
    sub $56, %rsp
    mov %rcx, 32(%rsp)
    lea procmsg(%rip), %rdi
    mov $procmsg_len, %rsi
    call print
    mov 32(%rsp), %rcx
    mov $2, %edx
    call *__imp_KillTimer(%rip)
    xor %eax, %eax
    add $56, %rsp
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
    cmp $0x0113, %r12d          /* WM_TIMER */
    je wp_timer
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
    cmp hwndB(%rip), %rbx
    je 1f
    mov $0x8E44AD, %ecx         /* A は紫 */
    jmp 2f
1:  mov $0x16A085, %ecx         /* B は青緑 */
2:  call *__imp_CreateSolidBrush(%rip)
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
wp_timer:
    cmp $1, %r13d
    je wt_one
    cmp $3, %r13d
    je wt_three
    xor %eax, %eax
    jmp wp_done
wt_one:
    lea timermsg(%rip), %rdi
    mov $timermsg_len, %rsi
    call print
    mov %rbx, %rcx
    mov $1, %edx
    call *__imp_KillTimer(%rip)
    xor %eax, %eax
    jmp wp_done
wt_three:
    /* EDIT の中身を読み、改行を R/N に置換して報告。 */
    mov hedit(%rip), %rcx
    mov $0x000D, %edx           /* WM_GETTEXT */
    mov $64, %r8
    lea editbuf(%rip), %r9
    call *__imp_SendMessageA(%rip)
    lea editbuf(%rip), %rsi
1:  movzbq (%rsi), %rax
    test %rax, %rax
    je 2f
    cmp $13, %rax
    je 3f
    cmp $10, %rax
    je 4f
    inc %rsi
    jmp 1b
3:  movb $'R', (%rsi)
    inc %rsi
    jmp 1b
4:  movb $'N', (%rsi)
    inc %rsi
    jmp 1b
2:  lea editpre(%rip), %rdi
    mov $editpre_len, %rsi
    call print
    lea editbuf(%rip), %rdi
    lea editbuf(%rip), %rsi
    xor %ecx, %ecx
5:  cmpb $0, (%rsi)
    je 6f
    inc %rsi
    inc %rcx
    jmp 5b
6:  mov %rcx, %rsi
    call print
    lea nl(%rip), %rdi
    mov $1, %rsi
    call print
    mov %rbx, %rcx
    mov $3, %edx
    call *__imp_KillTimer(%rip)
    xor %eax, %eax
    jmp wp_done
wp_key:
    cmp $0x4E, %r13d            /* 'N': 次の段階へ */
    je wk_next
    cmp $0x51, %r13d            /* 'Q' */
    je wk_quit
    mov %rbx, %rcx
    mov %r12, %rdx
    mov %r13, %r8
    mov %r14, %r9
    call *__imp_DefWindowProcA(%rip)
    jmp wp_done
wk_next:
    movl $1, nflag(%rip)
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
    .ascii "PrismGui5Win"
    .byte 0
title:
    .ascii "GUI5 A"
    .byte 0
titleB:
    .ascii "GUI5 B"
    .byte 0
cls_edit:
    .ascii "EDIT"
    .byte 0
cliptext:
    .ascii "gui5-clip"
    .byte 0
upmsg:
    .ascii "gui5: up\n"
    .set upmsg_len, . - upmsg
clipmsg:
    .ascii "gui5: clip=gui5-clip\n"
    .set clipmsg_len, . - clipmsg
movedmsg:
    .ascii "gui5: moved\n"
    .set movedmsg_len, . - movedmsg
backmsg:
    .ascii "gui5: back\n"
    .set backmsg_len, . - backmsg
lowmsg:
    .ascii "gui5: lowered\n"
    .set lowmsg_len, . - lowmsg
setmsg:
    .ascii "gui5: timers-set\n"
    .set setmsg_len, . - setmsg
timermsg:
    .ascii "gui5: timer\n"
    .set timermsg_len, . - timermsg
procmsg:
    .ascii "gui5: proc-timer\n"
    .set procmsg_len, . - procmsg
editpre:
    .ascii "gui5: edit="
    .set editpre_len, . - editpre
nl:
    .ascii "\n"
    .byte 0
donemsg:
    .ascii "gui5: done\n"
    .set donemsg_len, . - donemsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2D00, 0x2300   /* KERNEL32.dll */
    .long 0x2140, 0, 0, 0x2D20, 0x2340   /* USER32.dll */
    .long 0x22C0, 0, 0, 0x2D40, 0x24C0   /* GDI32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll */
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
    .org 0x2C0
    .quad 0x28A0, 0x28C0, 0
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
    .globl __imp_SetTimer
    .set __imp_SetTimer, 0x1400023B0
    .quad 0x2720
    .globl __imp_KillTimer
    .set __imp_KillTimer, 0x1400023B8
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
    .globl __imp_MoveWindow
    .set __imp_MoveWindow, 0x1400023F0
    .quad 0x2820
    .globl __imp_SetWindowPos
    .set __imp_SetWindowPos, 0x1400023F8
    .quad 0x2840
    .quad 0
    /* IAT GDI32.dll */
    .org 0x4C0
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x1400024C0
    .quad 0x28A0
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x1400024C8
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
    .ascii "SetTimer"
    .byte 0
    .org 0x740
    .short 0
    .ascii "KillTimer"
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
    .ascii "MoveWindow"
    .byte 0
    .org 0x840
    .short 0
    .ascii "SetWindowPos"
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
    .globl hedit
hedit:
    .quad 0
    .globl editbuf
editbuf:
    .space 64
    .globl nflag
nflag:
    .long 0
    .globl written
written:
    .quad 0
