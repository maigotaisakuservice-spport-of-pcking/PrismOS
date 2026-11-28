/* PrismOS — スクロールバー・ダイアログ補助・
 * EnableWindow・小物 API を使う PE ゲスト
 * (27H2 段階 8)。
 *
 * 本物の GUI アプリとして:
 *   窓 A (40,30) 480x340 (紫) に、水平スクロールバー
 *   (ID 201)、垂直スクロールバー (ID 202)、EDIT
 *   (ID 203)、BUTTON (ID 204) を子として置く。
 *   起動直後にダイアログ補助とスクロール API を
 *   一通り通す: GetDlgItem でバーを引き、範囲を
 *   0..40 にして位置 30 へ動かし、EDIT へ
 *   SetDlgItemTextA で "12345" を入れて
 *   GetDlgItemInt で読み戻し、SetDlgItemInt で
 *   -77 を入れて GetDlgItemTextA で読み戻す。
 *   GetWindowTextLengthA、GetTickCount、GetParent、
 *   GetWindow(GW_CHILD)、IsWindowVisible も確かめ、
 *   それぞれ "gui6: ..." と報告する。
 *   テストはピクセルでつまみの位置を見てから、矢印
 *   と縦バーをクリックし、つまみをドラッグする。
 *   WndProc は WM_HSCROLL / WM_VSCROLL を受けて
 *   "gui6: hscroll=N" 等と報告し、本物のアプリと
 *   同じく SetScrollPos で応答する (コントロール
 *   自身は位置を動かさない)。ドラッグの
 *   SB_THUMBPOSITION で位置が 30 より進んでいたら
 *   "gui6: thumbpos ok"。
 *   次の段階では EnableWindow でボタンを無効化し
 *   "gui6: disabled"、テストがクリックしても
 *   BN_CLICKED が来ないことを確かめてから有効へ
 *   戻し "gui6: enabled"、クリックで
 *   "gui6: clicked" が出る。
 *   テストとは 'N' キーで段階を同期する。'Q' で
 *   閉じて正常終了する。
 * 終了コード: 正常 0、クラス 30、A 31、子 32〜35、
 * 無効中のクリック 60、GetDlgItem 61、範囲 62、
 * 位置 63、ダイアログ文字列 64〜67、長さ 68、
 * tick 69、関係 70〜72、有効化 73〜75。
 * 配置は build-gui6pe-guest.py と一致: .text = RVA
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
    /* 水平スクロールバー (10,10) 260x20、ID 201 */
    xor %ecx, %ecx
    lea cls_scroll(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000000, %r9d       /* CHILD | VISIBLE | SBS_HORZ */
    movq $10, 32(%rsp)
    movq $10, 40(%rsp)
    movq $260, 48(%rsp)
    movq $20, 56(%rsp)
    mov %rax, 64(%rsp)
    movq $201, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail32
    mov %rax, hsbH(%rip)
    /* 垂直スクロールバー (440,50) 20x200、ID 202 */
    xor %ecx, %ecx
    lea cls_scroll(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000001, %r9d       /* CHILD | VISIBLE | SBS_VERT */
    movq $440, 32(%rsp)
    movq $50, 40(%rsp)
    movq $20, 48(%rsp)
    movq $200, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $202, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hsbV(%rip)
    /* EDIT (10,50) 160x28、ID 203 */
    xor %ecx, %ecx
    lea cls_edit(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000000, %r9d
    movq $10, 32(%rsp)
    movq $50, 40(%rsp)
    movq $160, 48(%rsp)
    movq $28, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $203, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail34
    mov %rax, hedit(%rip)
    /* BUTTON "BTN" (10,90) 100x28、ID 204 */
    xor %ecx, %ecx
    lea cls_button(%rip), %rdx
    lea btntext(%rip), %r8
    mov $0x50000000, %r9d
    movq $10, 32(%rsp)
    movq $90, 40(%rsp)
    movq $100, 48(%rsp)
    movq $28, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $204, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail35
    mov %rax, hbtn(%rip)
    mov hwndA(%rip), %rcx
    mov $1, %edx
    call *__imp_ShowWindow(%rip)
    mov hwndA(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    lea upmsg(%rip), %rdi
    mov $upmsg_len, %rsi
    call print
    /* ---- 段階 A: API を直通しで確かめる ---- */
    /* GetDlgItem(A, 201) == hsbH */
    mov hwndA(%rip), %rcx
    mov $201, %edx
    call *__imp_GetDlgItem(%rip)
    cmp hsbH(%rip), %rax
    jne fail61
    /* SetScrollRange(hsbH, SB_CTL, 0, 40, TRUE) */
    mov hsbH(%rip), %rcx
    mov $2, %edx
    xor %r8d, %r8d
    mov $40, %r9d
    movq $1, 32(%rsp)
    call *__imp_SetScrollRange(%rip)
    cmp $1, %rax
    jne fail62
    mov hsbH(%rip), %rcx
    mov $2, %edx
    lea rngbuf(%rip), %r8
    lea rngbuf+4(%rip), %r9
    call *__imp_GetScrollRange(%rip)
    cmp $1, %rax
    jne fail62
    cmpl $0, rngbuf(%rip)
    jne fail62
    cmpl $40, rngbuf+4(%rip)
    jne fail62
    lea rangemsg(%rip), %rdi
    mov $rangemsg_len, %rsi
    call print
    /* SetScrollPos(hsbH, SB_CTL, 30, TRUE): 旧位置 0 */
    mov hsbH(%rip), %rcx
    mov $2, %edx
    mov $30, %r8d
    mov $1, %r9d
    call *__imp_SetScrollPos(%rip)
    test %rax, %rax
    jne fail63
    mov hsbH(%rip), %rcx
    mov $2, %edx
    call *__imp_GetScrollPos(%rip)
    cmp $30, %rax
    jne fail63
    lea posmsg(%rip), %rdi
    mov $posmsg_len, %rsi
    call print
    /* SetDlgItemTextA(A, 203, "12345") */
    mov hwndA(%rip), %rcx
    mov $203, %edx
    lea numtext(%rip), %r8
    call *__imp_SetDlgItemTextA(%rip)
    cmp $1, %rax
    jne fail64
    /* GetDlgItemInt(A, 203, &trans, TRUE) == 12345 */
    movl $0, trans(%rip)
    mov hwndA(%rip), %rcx
    mov $203, %edx
    lea trans(%rip), %r8
    mov $1, %r9d
    call *__imp_GetDlgItemInt(%rip)
    cmp $12345, %rax
    jne fail65
    cmpl $1, trans(%rip)
    jne fail65
    lea intmsg(%rip), %rdi
    mov $intmsg_len, %rsi
    call print
    /* SetDlgItemInt(A, 203, -77, TRUE) */
    mov hwndA(%rip), %rcx
    mov $203, %edx
    mov $-77, %r8d
    mov $1, %r9d
    call *__imp_SetDlgItemInt(%rip)
    cmp $1, %rax
    jne fail66
    /* GetDlgItemTextA(A, 203, buf, 32) == "-77" (3 文字) */
    mov hwndA(%rip), %rcx
    mov $203, %edx
    lea txtbuf(%rip), %r8
    mov $32, %r9d
    call *__imp_GetDlgItemTextA(%rip)
    cmp $3, %rax
    jne fail67
    lea txtbuf(%rip), %rsi
    lea negtext(%rip), %rdi
    call streq
    test %rax, %rax
    je fail67
    lea textmsg(%rip), %rdi
    mov $textmsg_len, %rsi
    call print
    /* GetWindowTextLengthA(hedit) == 3 */
    mov hedit(%rip), %rcx
    call *__imp_GetWindowTextLengthA(%rip)
    cmp $3, %rax
    jne fail68
    /* GetTickCount() != 0 */
    call *__imp_GetTickCount(%rip)
    test %rax, %rax
    je fail69
    lea tickmsg(%rip), %rdi
    mov $tickmsg_len, %rsi
    call print
    /* GetParent(hsbH) == A */
    mov hsbH(%rip), %rcx
    call *__imp_GetParent(%rip)
    cmp hwndA(%rip), %rax
    jne fail70
    /* GetWindow(A, GW_CHILD) != 0 */
    mov hwndA(%rip), %rcx
    mov $5, %edx
    call *__imp_GetWindow(%rip)
    test %rax, %rax
    je fail71
    /* IsWindowVisible(hsbH) == 1 */
    mov hsbH(%rip), %rcx
    call *__imp_IsWindowVisible(%rip)
    cmp $1, %rax
    jne fail72
    lea relmsg(%rip), %rdi
    mov $relmsg_len, %rsi
    call print
    /* ---- 段階 B: スクロール通知は WndProc が受ける。
     * テストの操作が済んだら 'N' で次へ ---- */
    call wait_n
    /* ---- 段階 C: ボタンを無効化する ---- */
    mov hbtn(%rip), %rcx
    xor %edx, %edx
    call *__imp_EnableWindow(%rip)
    test %rax, %rax
    jne fail73                  /* 以前は有効だったはず */
    mov hbtn(%rip), %rcx
    call *__imp_IsWindowEnabled(%rip)
    test %rax, %rax
    jne fail74
    lea dismsg(%rip), %rdi
    mov $dismsg_len, %rsi
    call print
    call wait_n
    /* 無効の間にクリックされていたら失敗。 */
    cmpl $0, clickflag(%rip)
    jne badclick
    mov hbtn(%rip), %rcx
    mov $1, %edx
    call *__imp_EnableWindow(%rip)
    cmp $1, %rax
    jne fail75                  /* 以前は無効だったはず */
    lea enmsg(%rip), %rdi
    mov $enmsg_len, %rsi
    call print
    /* クリックを受け、'Q' で終わる。 */
    call wait_n
    jmp msgloop
badclick:
    lea badmsg(%rip), %rdi
    mov $badmsg_len, %rsi
    call print
    mov $60, %ecx
    call *__imp_ExitProcess(%rip)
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
fail33:
    mov $33, %ecx
    call *__imp_ExitProcess(%rip)
fail34:
    mov $34, %ecx
    call *__imp_ExitProcess(%rip)
fail35:
    mov $35, %ecx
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
fail69:
    mov $69, %ecx
    call *__imp_ExitProcess(%rip)
fail70:
    mov $70, %ecx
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
    cmp $0x0114, %r12d          /* WM_HSCROLL */
    je wp_hscroll
    cmp $0x0115, %r12d          /* WM_VSCROLL */
    je wp_vscroll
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
    mov %rax, %r15
    mov $0x8E44AD, %ecx         /* A は紫 */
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
wp_hscroll:
    cmp hsbH(%rip), %r14
    jne wp_done_x
    mov %r13d, %eax
    and $0xFFFF, %eax           /* 通知コード */
    cmp $0, %eax                /* SB_LINELEFT */
    je wh_left
    cmp $1, %eax                /* SB_LINERIGHT */
    je wh_right
    cmp $5, %eax                /* SB_THUMBTRACK */
    je wh_track
    cmp $4, %eax                /* SB_THUMBPOSITION */
    je wh_thumbpos
    xor %eax, %eax
    jmp wp_done
wh_left:
    lea hs0msg(%rip), %rdi
    mov $hs0msg_len, %rsi
    call print
    mov hsbH(%rip), %rcx
    mov $2, %edx
    call *__imp_GetScrollPos(%rip)
    dec %rax
    mov %rax, %r8
    mov hsbH(%rip), %rcx
    mov $2, %edx
    mov $1, %r9d
    call *__imp_SetScrollPos(%rip)
    xor %eax, %eax
    jmp wp_done
wh_right:
    lea hs1msg(%rip), %rdi
    mov $hs1msg_len, %rsi
    call print
    mov hsbH(%rip), %rcx
    mov $2, %edx
    call *__imp_GetScrollPos(%rip)
    inc %rax
    mov %rax, %r8
    mov hsbH(%rip), %rcx
    mov $2, %edx
    mov $1, %r9d
    call *__imp_SetScrollPos(%rip)
    xor %eax, %eax
    jmp wp_done
wh_track:
    /* ドラッグ中はつまみに追随する (本物の作法)。 */
    mov %r13, %r8
    shr $16, %r8
    and $0xFFFF, %r8d
    mov hsbH(%rip), %rcx
    mov $2, %edx
    mov $1, %r9d
    call *__imp_SetScrollPos(%rip)
    xor %eax, %eax
    jmp wp_done
wh_thumbpos:
    mov %r13, %r8
    shr $16, %r8
    and $0xFFFF, %r8d
    mov %r8, 168(%rsp)
    mov hsbH(%rip), %rcx
    mov $2, %edx
    mov $1, %r9d
    call *__imp_SetScrollPos(%rip)
    cmpq $30, 168(%rsp)
    ja wh_ok
    lea badtpmsg(%rip), %rdi
    mov $badtpmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wh_ok:
    lea oktpmsg(%rip), %rdi
    mov $oktpmsg_len, %rsi
    call print
    xor %eax, %eax
    jmp wp_done
wp_vscroll:
    cmp hsbV(%rip), %r14
    jne wp_done_x
    mov %r13d, %eax
    and $0xFFFF, %eax
    cmp $1, %eax                /* SB_LINEDOWN */
    jne wp_done_x
    lea vs1msg(%rip), %rdi
    mov $vs1msg_len, %rsi
    call print
    mov hsbV(%rip), %rcx
    mov $2, %edx
    call *__imp_GetScrollPos(%rip)
    inc %rax
    mov %rax, %r8
    mov hsbV(%rip), %rcx
    mov $2, %edx
    mov $1, %r9d
    call *__imp_SetScrollPos(%rip)
    xor %eax, %eax
    jmp wp_done
wp_command:
    mov %r13d, %eax
    and $0xFFFF, %eax           /* コントロール ID */
    cmp $204, %eax
    jne wp_done_x
    cmp hbtn(%rip), %r14
    jne wp_done_x
    movl $1, clickflag(%rip)
    lea clickmsg(%rip), %rdi
    mov $clickmsg_len, %rsi
    call print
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
    .ascii "PrismGui6Win"
    .byte 0
title:
    .ascii "GUI6 A"
    .byte 0
cls_scroll:
    .ascii "SCROLLBAR"
    .byte 0
cls_edit:
    .ascii "EDIT"
    .byte 0
cls_button:
    .ascii "BUTTON"
    .byte 0
btntext:
    .ascii "BTN"
    .byte 0
numtext:
    .ascii "12345"
    .byte 0
negtext:
    .ascii "-77"
    .byte 0
upmsg:
    .ascii "gui6: up\n"
    .set upmsg_len, . - upmsg
rangemsg:
    .ascii "gui6: range=0-40\n"
    .set rangemsg_len, . - rangemsg
posmsg:
    .ascii "gui6: pos=30\n"
    .set posmsg_len, . - posmsg
intmsg:
    .ascii "gui6: int=12345\n"
    .set intmsg_len, . - intmsg
textmsg:
    .ascii "gui6: text=-77\n"
    .set textmsg_len, . - textmsg
tickmsg:
    .ascii "gui6: tick ok\n"
    .set tickmsg_len, . - tickmsg
relmsg:
    .ascii "gui6: rel ok\n"
    .set relmsg_len, . - relmsg
hs0msg:
    .ascii "gui6: hscroll=0\n"
    .set hs0msg_len, . - hs0msg
hs1msg:
    .ascii "gui6: hscroll=1\n"
    .set hs1msg_len, . - hs1msg
vs1msg:
    .ascii "gui6: vscroll=1\n"
    .set vs1msg_len, . - vs1msg
oktpmsg:
    .ascii "gui6: thumbpos ok\n"
    .set oktpmsg_len, . - oktpmsg
badtpmsg:
    .ascii "gui6: thumbpos bad\n"
    .set badtpmsg_len, . - badtpmsg
dismsg:
    .ascii "gui6: disabled\n"
    .set dismsg_len, . - dismsg
enmsg:
    .ascii "gui6: enabled\n"
    .set enmsg_len, . - enmsg
clickmsg:
    .ascii "gui6: clicked\n"
    .set clickmsg_len, . - clickmsg
badmsg:
    .ascii "gui6: bad-click\n"
    .set badmsg_len, . - badmsg
donemsg:
    .ascii "gui6: done\n"
    .set donemsg_len, . - donemsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2D00, 0x2300   /* KERNEL32.dll */
    .long 0x2140, 0, 0, 0x2D20, 0x2340   /* USER32.dll */
    .long 0x2240, 0, 0, 0x2D40, 0x2440   /* GDI32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll (4 本) */
    .org 0x100
    .quad 0x2500, 0x2520, 0x2540, 0x2560, 0
    /* ILT USER32.dll (29 本) */
    .org 0x140
    .quad 0x2580, 0x25A0, 0x25C0, 0x25E0, 0x2600, 0x2620
    .quad 0x2640, 0x2660, 0x2680, 0x26A0, 0x26C0, 0x26E0
    .quad 0x2700, 0x2720, 0x2740, 0x2760, 0x2780, 0x27A0
    .quad 0x27C0, 0x27E0, 0x2800, 0x2820, 0x2840, 0x2860
    .quad 0x2880, 0x28A0, 0x28C0, 0x28E0, 0x2900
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
    .globl __imp_GetTickCount
    .set __imp_GetTickCount, 0x140002318
    .quad 0x2560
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
    .globl __imp_SetScrollRange
    .set __imp_SetScrollRange, 0x1400023B0
    .quad 0x2740
    .globl __imp_GetScrollRange
    .set __imp_GetScrollRange, 0x1400023B8
    .quad 0x2760
    .globl __imp_SetScrollPos
    .set __imp_SetScrollPos, 0x1400023C0
    .quad 0x2780
    .globl __imp_GetScrollPos
    .set __imp_GetScrollPos, 0x1400023C8
    .quad 0x27A0
    .globl __imp_GetDlgItem
    .set __imp_GetDlgItem, 0x1400023D0
    .quad 0x27C0
    .globl __imp_SetDlgItemTextA
    .set __imp_SetDlgItemTextA, 0x1400023D8
    .quad 0x27E0
    .globl __imp_GetDlgItemTextA
    .set __imp_GetDlgItemTextA, 0x1400023E0
    .quad 0x2800
    .globl __imp_SetDlgItemInt
    .set __imp_SetDlgItemInt, 0x1400023E8
    .quad 0x2820
    .globl __imp_GetDlgItemInt
    .set __imp_GetDlgItemInt, 0x1400023F0
    .quad 0x2840
    .globl __imp_GetWindowTextLengthA
    .set __imp_GetWindowTextLengthA, 0x1400023F8
    .quad 0x2860
    .globl __imp_GetWindow
    .set __imp_GetWindow, 0x140002400
    .quad 0x2880
    .globl __imp_GetParent
    .set __imp_GetParent, 0x140002408
    .quad 0x28A0
    .globl __imp_IsWindowVisible
    .set __imp_IsWindowVisible, 0x140002410
    .quad 0x28C0
    .globl __imp_EnableWindow
    .set __imp_EnableWindow, 0x140002418
    .quad 0x28E0
    .globl __imp_IsWindowEnabled
    .set __imp_IsWindowEnabled, 0x140002420
    .quad 0x2900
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
    .org 0x560
    .short 0
    .ascii "GetTickCount"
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
    .ascii "SetScrollRange"
    .byte 0
    .org 0x760
    .short 0
    .ascii "GetScrollRange"
    .byte 0
    .org 0x780
    .short 0
    .ascii "SetScrollPos"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "GetScrollPos"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "GetDlgItem"
    .byte 0
    .org 0x7E0
    .short 0
    .ascii "SetDlgItemTextA"
    .byte 0
    .org 0x800
    .short 0
    .ascii "GetDlgItemTextA"
    .byte 0
    .org 0x820
    .short 0
    .ascii "SetDlgItemInt"
    .byte 0
    .org 0x840
    .short 0
    .ascii "GetDlgItemInt"
    .byte 0
    .org 0x860
    .short 0
    .ascii "GetWindowTextLengthA"
    .byte 0
    .org 0x880
    .short 0
    .ascii "GetWindow"
    .byte 0
    .org 0x8A0
    .short 0
    .ascii "GetParent"
    .byte 0
    .org 0x8C0
    .short 0
    .ascii "IsWindowVisible"
    .byte 0
    .org 0x8E0
    .short 0
    .ascii "EnableWindow"
    .byte 0
    .org 0x900
    .short 0
    .ascii "IsWindowEnabled"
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
    .long 0, 0, 480, 340
    .globl hwndA
hwndA:
    .quad 0
    .globl hsbH
hsbH:
    .quad 0
    .globl hsbV
hsbV:
    .quad 0
    .globl hedit
hedit:
    .quad 0
    .globl hbtn
hbtn:
    .quad 0
    .globl rngbuf
rngbuf:
    .space 8
    .globl trans
trans:
    .long 0
    .globl txtbuf
txtbuf:
    .space 64
    .globl clickflag
clickflag:
    .long 0
    .globl nflag
nflag:
    .long 0
    .globl written
written:
    .quad 0
