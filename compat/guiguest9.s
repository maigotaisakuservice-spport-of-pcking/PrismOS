/* PrismOS — 共通ファイルダイアログの複数選択と
 * 上書き確認、EDIT の仕上げを使う PE ゲスト
 * (27H2 段階 11)。
 *
 * 流れ:
 *   1. CreateFileA で g9/a.txt, g9/b.txt, g9/c.txt
 *      を作る。
 *   2. GetOpenFileNameA (OFN_ALLOWMULTISELECT |
 *      OFN_EXPLORER | OFN_FILEMUSTEXIST、初期
 *      フォルダ g9) を開く。テストが a.txt と
 *      b.txt に印を付けて Open を押すと、結果は
 *      「g9 NUL a.txt NUL b.txt NUL NUL」で返り、
 *      "gui9: multi=g9|a.txt|b.txt" と報告する。
 *   3. GetSaveFileNameA (初期名 g9/a.txt、
 *      OFN_OVERWRITEPROMPT) を開く。テストが
 *      Save → 上書き確認で No → Save → Yes と
 *      進めると TRUE が返り、"gui9: saved=g9/a.txt"
 *      と報告する。
 *   4. 窓 A (40,30) 480x340 と EDIT 601、ボタン
 *      602 を作り、SendMessageA で EM 系を検証
 *      する: WM_SETTEXT では変更フラグが立たず、
 *      EM_REPLACESEL で立ち、EM_UNDO で本文が
 *      戻り、EM_GETLINE が終端なしで写す。全て
 *      通れば "gui9: editmsg ok"。
 *   5. メッセージループ: EDIT への打鍵は
 *      EN_CHANGE を "gui9: edit=<本文>" と報告
 *      する (Shift+左で選択を広げて打鍵すると
 *      置き換わる)。ボタン 602 は
 *      EM_SETPASSWORDCHAR('*') を送って
 *      "gui9: pwset" と報告し、GetWindowTextA の
 *      実文字列を "gui9: pwtext=<本文>" と報告
 *      する。'Q' で正常終了し "gui9: done"。
 * 終了コード: 正常 0、クラス 30、窓 31、子 33、
 * ファイル作成 41、Open ダイアログ 42、Save
 * ダイアログ 43、変更フラグ (設定時) 51、
 * REPLACESEL 結果 52、変更フラグ (置換時) 53、
 * EM_UNDO 戻り値 54、EM_UNDO 結果 55、
 * EM_GETLINE 56。
 * 配置は build-gui9pe-guest.py と一致: .text =
 * RVA 0x1000、.idata = RVA 0x2000、ベース
 * 0x140000000。 */
    .text
    .globl _start
_start:
    sub $248, %rsp
    /* ---- 1. テスト用ファイルを作る ---- */
    lea fname_a(%rip), %rcx
    lea char_a(%rip), %rbx
    call make_file
    lea fname_b(%rip), %rcx
    lea char_b(%rip), %rbx
    call make_file
    lea fname_c(%rip), %rcx
    lea char_c(%rip), %rbx
    call make_file
    /* ---- 2. 複数選択の Open ダイアログ ---- */
    lea ofn1(%rip), %rcx
    call *__imp_GetOpenFileNameA(%rip)
    test %rax, %rax
    je fail42
    /* filebuf1 = "g9" 0 "a.txt" 0 "b.txt" 0 0 を
     * "gui9: multi=g9|a.txt|b.txt" として出す。 */
    lea multipre(%rip), %rdi
    call prints
    lea filebuf1(%rip), %rbx
    mov %rbx, %rdi
    call prints               /* ディレクトリ */
    lea bar(%rip), %rdi
    call prints
    lea filebuf1(%rip), %rbx
1:  inc %rbx
    cmpb $0, (%rbx)
    jne 1b
    inc %rbx                  /* 名前 1 の先頭 */
    mov %rbx, %rdi
    call prints
    lea bar(%rip), %rdi
    call prints
    mov %rbx, %rsi
1:  inc %rsi
    cmpb $0, (%rsi)
    jne 1b
    inc %rsi                  /* 名前 2 の先頭 */
    mov %rsi, %rdi
    call prints
    lea nl(%rip), %rdi
    call prints
    /* ---- 3. 上書き確認つき Save ダイアログ ---- */
    lea ofn2(%rip), %rcx
    call *__imp_GetSaveFileNameA(%rip)
    test %rax, %rax
    je fail43
    lea savedpre(%rip), %rdi
    call prints
    lea filebuf2(%rip), %rdi
    call prints
    lea nl(%rip), %rdi
    call prints
    /* ---- 4. 窓とコントロール ---- */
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
    /* EDIT 601: (10,10) 200x24 */
    xor %ecx, %ecx
    lea cls_edit(%rip), %rdx
    xor %r8d, %r8d
    mov $0x50000000, %r9d       /* CHILD | VISIBLE */
    movq $10, 32(%rsp)
    movq $10, 40(%rsp)
    movq $200, 48(%rsp)
    movq $24, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $601, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hed(%rip)
    /* BUTTON 602 "Pw": (10,50) 80x26 */
    xor %ecx, %ecx
    lea cls_button(%rip), %rdx
    lea str_pw(%rip), %r8
    mov $0x50000000, %r9d
    movq $10, 32(%rsp)
    movq $50, 40(%rsp)
    movq $80, 48(%rsp)
    movq $26, 56(%rsp)
    mov hwndA(%rip), %rax
    mov %rax, 64(%rsp)
    movq $602, 72(%rsp)
    movq $0, 80(%rsp)
    movq $0, 88(%rsp)
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail33
    mov %rax, hbtn(%rip)
    lea upmsg(%rip), %rdi
    call prints
    /* ---- EDIT メッセージの検証 ---- */
    /* WM_SETTEXT "hello" */
    mov hed(%rip), %rcx
    mov $0x000C, %edx
    xor %r8d, %r8d
    lea str_hello(%rip), %r9
    call *__imp_SendMessageA(%rip)
    /* EM_GETMODIFY == 0 */
    mov hed(%rip), %rcx
    mov $0x00B8, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    test %rax, %rax
    jne fail51
    /* EM_SETSEL(1,3) + EM_REPLACESEL "X" */
    mov hed(%rip), %rcx
    mov $0x00B1, %edx
    mov $1, %r8d
    mov $3, %r9d
    call *__imp_SendMessageA(%rip)
    mov hed(%rip), %rcx
    mov $0x00C2, %edx
    xor %r8d, %r8d
    lea str_x(%rip), %r9
    call *__imp_SendMessageA(%rip)
    /* GetWindowTextA == "hXlo" */
    mov hed(%rip), %rcx
    lea txtbuf(%rip), %rdx
    mov $64, %r8d
    call *__imp_GetWindowTextA(%rip)
    cmp $4, %rax
    jne fail52
    lea txtbuf(%rip), %rax
    cmpb $'h', (%rax)
    jne fail52
    cmpb $'X', 1(%rax)
    jne fail52
    cmpb $'l', 2(%rax)
    jne fail52
    cmpb $'o', 3(%rax)
    jne fail52
    cmpb $0, 4(%rax)
    jne fail52
    /* EM_GETMODIFY == 1 */
    mov hed(%rip), %rcx
    mov $0x00B8, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail53
    /* EM_UNDO == 1 で "hello" へ戻る */
    mov hed(%rip), %rcx
    mov $0x00C7, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    cmp $1, %rax
    jne fail54
    mov hed(%rip), %rcx
    lea txtbuf(%rip), %rdx
    mov $64, %r8d
    call *__imp_GetWindowTextA(%rip)
    cmp $5, %rax
    jne fail55
    lea txtbuf(%rip), %rax
    cmpb $'h', (%rax)
    jne fail55
    cmpb $'e', 1(%rax)
    jne fail55
    cmpb $'l', 2(%rax)
    jne fail55
    cmpb $'l', 3(%rax)
    jne fail55
    cmpb $'o', 4(%rax)
    jne fail55
    /* EM_GETLINE: 先頭ワード = 64、戻り 5、
     * 終端なし (番兵 0xAA が残る)。 */
    lea linebuf(%rip), %rax
    movw $64, (%rax)
    movb $0xAA, 7(%rax)
    mov hed(%rip), %rcx
    mov $0x00C4, %edx
    xor %r8d, %r8d
    lea linebuf(%rip), %r9
    call *__imp_SendMessageA(%rip)
    cmp $5, %rax
    jne fail56
    lea linebuf(%rip), %rax
    cmpb $'h', 2(%rax)
    jne fail56
    cmpb $'o', 6(%rax)
    jne fail56
    cmpb $0xAA, 7(%rax)
    jne fail56
    lea editokmsg(%rip), %rdi
    call prints
    /* 打鍵用に空へ戻す。 */
    mov hed(%rip), %rcx
    mov $0x000C, %edx
    xor %r8d, %r8d
    lea str_empty(%rip), %r9
    call *__imp_SendMessageA(%rip)
    /* ---- 5. メッセージループ ---- */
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
fail41:
    mov $41, %ecx
    call *__imp_ExitProcess(%rip)
fail42:
    mov $42, %ecx
    call *__imp_ExitProcess(%rip)
fail43:
    mov $43, %ecx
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

/* ファイルを 1 つ作る: rcx = 名前、rbx = 1 文字
 * の中身。失敗したら 41 で終わる。 */
make_file:
    push %r12
    push %r13
    sub $88, %rsp
    mov %rbx, %r13
    mov $0x40000000, %edx       /* GENERIC_WRITE */
    xor %r8d, %r8d
    xor %r9d, %r9d
    movq $2, 32(%rsp)           /* CREATE_ALWAYS */
    movq $0, 40(%rsp)
    movq $0, 48(%rsp)
    call *__imp_CreateFileA(%rip)
    cmp $-1, %rax
    je fail41
    mov %rax, %r12
    mov %r12, %rcx
    mov %r13, %rdx
    mov $1, %r8d
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
    mov %r12, %rcx
    call *__imp_CloseHandle(%rip)
    add $88, %rsp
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
    mov $0x3A6EA5, %ecx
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
    cmp $601, %eax
    je wp_edit
    cmp $602, %eax
    je wp_pw
    xor %eax, %eax
    jmp wp_done
wp_edit:
    cmp $0x0300, %ecx           /* EN_CHANGE */
    jne wp_ret0
    lea editpre(%rip), %rdi
    call prints
    mov hed(%rip), %rcx
    lea txtbuf(%rip), %rdx
    mov $64, %r8d
    call *__imp_GetWindowTextA(%rip)
    lea txtbuf(%rip), %rdi
    call prints
    lea nl(%rip), %rdi
    call prints
    xor %eax, %eax
    jmp wp_done
wp_pw:
    test %ecx, %ecx             /* BN_CLICKED */
    jne wp_ret0
    mov hed(%rip), %rcx
    mov $0x00CC, %edx           /* EM_SETPASSWORDCHAR */
    mov $'*', %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    lea pwsetmsg(%rip), %rdi
    call prints
    lea pwtextpre(%rip), %rdi
    call prints
    mov hed(%rip), %rcx
    lea txtbuf(%rip), %rdx
    mov $64, %r8d
    call *__imp_GetWindowTextA(%rip)
    lea txtbuf(%rip), %rdi
    call prints
    lea nl(%rip), %rdi
    call prints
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

classname:
    .ascii "PrismGui9Win"
    .byte 0
title:
    .ascii "GUI9 A"
    .byte 0
cls_edit:
    .ascii "EDIT"
    .byte 0
cls_button:
    .ascii "BUTTON"
    .byte 0
str_pw:
    .ascii "Pw"
    .byte 0
str_hello:
    .ascii "hello"
    .byte 0
str_x:
    .ascii "X"
    .byte 0
str_empty:
    .byte 0
bar:
    .ascii "|"
    .byte 0
nl:
    .ascii "\n"
    .byte 0
multipre:
    .ascii "gui9: multi="
    .byte 0
savedpre:
    .ascii "gui9: saved="
    .byte 0
upmsg:
    .ascii "gui9: up\n"
    .byte 0
editokmsg:
    .ascii "gui9: editmsg ok\n"
    .byte 0
editpre:
    .ascii "gui9: edit="
    .byte 0
pwsetmsg:
    .ascii "gui9: pwset\n"
    .byte 0
pwtextpre:
    .ascii "gui9: pwtext="
    .byte 0
donemsg:
    .ascii "gui9: done\n"
    .byte 0


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2100, 0, 0, 0x2D00, 0x2300   /* KERNEL32.dll */
    .long 0x2140, 0, 0, 0x2D20, 0x2340   /* USER32.dll */
    .long 0x2240, 0, 0, 0x2D40, 0x2440   /* COMDLG32.dll */
    .long 0x2280, 0, 0, 0x2D60, 0x2480   /* GDI32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll (5 本) */
    .org 0x100
    .quad 0x2500, 0x2520, 0x2540, 0x2560, 0x2580, 0
    /* ILT USER32.dll (15 本) */
    .org 0x140
    .quad 0x25A0, 0x25C0, 0x25E0, 0x2600, 0x2620, 0x2640
    .quad 0x2660, 0x2680, 0x26A0, 0x26C0, 0x26E0, 0x2700
    .quad 0x2720, 0x2740, 0x2760
    .quad 0
    /* ILT COMDLG32.dll (3 本) */
    .org 0x240
    .quad 0x2780, 0x27A0, 0x27C0, 0
    /* ILT GDI32.dll (2 本) */
    .org 0x280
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
    .globl __imp_CreateFileA
    .set __imp_CreateFileA, 0x140002318
    .quad 0x2560
    .globl __imp_CloseHandle
    .set __imp_CloseHandle, 0x140002320
    .quad 0x2580
    .quad 0
    /* IAT USER32.dll */
    .org 0x340
    .globl __imp_RegisterClassExA
    .set __imp_RegisterClassExA, 0x140002340
    .quad 0x25A0
    .globl __imp_CreateWindowExA
    .set __imp_CreateWindowExA, 0x140002348
    .quad 0x25C0
    .globl __imp_ShowWindow
    .set __imp_ShowWindow, 0x140002350
    .quad 0x25E0
    .globl __imp_UpdateWindow
    .set __imp_UpdateWindow, 0x140002358
    .quad 0x2600
    .globl __imp_GetMessageA
    .set __imp_GetMessageA, 0x140002360
    .quad 0x2620
    .globl __imp_TranslateMessage
    .set __imp_TranslateMessage, 0x140002368
    .quad 0x2640
    .globl __imp_DispatchMessageA
    .set __imp_DispatchMessageA, 0x140002370
    .quad 0x2660
    .globl __imp_SendMessageA
    .set __imp_SendMessageA, 0x140002378
    .quad 0x2680
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x140002380
    .quad 0x26A0
    .globl __imp_BeginPaint
    .set __imp_BeginPaint, 0x140002388
    .quad 0x26C0
    .globl __imp_EndPaint
    .set __imp_EndPaint, 0x140002390
    .quad 0x26E0
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002398
    .quad 0x2700
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x1400023A0
    .quad 0x2720
    .globl __imp_FillRect
    .set __imp_FillRect, 0x1400023A8
    .quad 0x2740
    .globl __imp_GetWindowTextA
    .set __imp_GetWindowTextA, 0x1400023B0
    .quad 0x2760
    .quad 0
    /* IAT COMDLG32.dll */
    .org 0x440
    .globl __imp_GetOpenFileNameA
    .set __imp_GetOpenFileNameA, 0x140002440
    .quad 0x2780
    .globl __imp_GetSaveFileNameA
    .set __imp_GetSaveFileNameA, 0x140002448
    .quad 0x27A0
    .globl __imp_CommDlgExtendedError
    .set __imp_CommDlgExtendedError, 0x140002450
    .quad 0x27C0
    .quad 0
    /* IAT GDI32.dll */
    .org 0x480
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002480
    .quad 0x2920
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002488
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
    .ascii "CreateFileA"
    .byte 0
    .org 0x580
    .short 0
    .ascii "CloseHandle"
    .byte 0
    .org 0x5A0
    .short 0
    .ascii "RegisterClassExA"
    .byte 0
    .org 0x5C0
    .short 0
    .ascii "CreateWindowExA"
    .byte 0
    .org 0x5E0
    .short 0
    .ascii "ShowWindow"
    .byte 0
    .org 0x600
    .short 0
    .ascii "UpdateWindow"
    .byte 0
    .org 0x620
    .short 0
    .ascii "GetMessageA"
    .byte 0
    .org 0x640
    .short 0
    .ascii "TranslateMessage"
    .byte 0
    .org 0x660
    .short 0
    .ascii "DispatchMessageA"
    .byte 0
    .org 0x680
    .short 0
    .ascii "SendMessageA"
    .byte 0
    .org 0x6A0
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x6C0
    .short 0
    .ascii "BeginPaint"
    .byte 0
    .org 0x6E0
    .short 0
    .ascii "EndPaint"
    .byte 0
    .org 0x700
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x720
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x740
    .short 0
    .ascii "FillRect"
    .byte 0
    .org 0x760
    .short 0
    .ascii "GetWindowTextA"
    .byte 0
    .org 0x780
    .short 0
    .ascii "GetOpenFileNameA"
    .byte 0
    .org 0x7A0
    .short 0
    .ascii "GetSaveFileNameA"
    .byte 0
    .org 0x7C0
    .short 0
    .ascii "CommDlgExtendedError"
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
    .ascii "COMDLG32.dll"
    .byte 0
    .org 0xD60
    .ascii "GDI32.dll"
    .byte 0

    /* ---- データ (0xE00 から) ---- */
    .org 0xE00
    .globl fname_a
fname_a:
    .ascii "g9/a.txt"
    .byte 0
    .globl fname_b
fname_b:
    .ascii "g9/b.txt"
    .byte 0
    .globl fname_c
fname_c:
    .ascii "g9/c.txt"
    .byte 0
    .globl char_a
char_a:
    .ascii "A"
    .globl char_b
char_b:
    .ascii "B"
    .globl char_c
char_c:
    .ascii "C"
    .globl idir_g9
idir_g9:
    .ascii "g9"
    .byte 0
    .globl filter1
filter1:
    .ascii "Text"
    .byte 0
    .ascii "*.txt"
    .byte 0
    .byte 0
    /* OPENFILENAMEA (この層のレイアウト)。 */
    .balign 8
    .globl ofn1
ofn1:
    .long 160                   /* lStructSize */
    .long 0
    .quad 0                     /* hwndOwner */
    .quad 0                     /* hInstance */
    .quad filter1               /* lpstrFilter (+24) */
    .quad 0                     /* lpstrCustomFilter */
    .long 0                     /* nMaxCustFilter */
    .long 1                     /* nFilterIndex (+44) */
    .quad filebuf1              /* lpstrFile (+48) */
    .long 512                   /* nMaxFile (+56) */
    .long 0
    .quad 0                     /* lpstrFileTitle */
    .long 0
    .long 0
    .quad idir_g9               /* lpstrInitialDir (+80) */
    .quad 0                     /* lpstrTitle (+88) */
    .long 0x00081200            /* Flags (+96):
                                 * EXPLORER | MULTISELECT |
                                 * FILEMUSTEXIST */
    .long 0
    .short 0                    /* nFileOffset (+104) */
    .short 0                    /* nFileExtension */
    .long 0
    .quad 0                     /* lpstrDefExt (+112) */
    .quad 0                     /* lCustData */
    .quad 0                     /* lpfnHook (+128) */
    .space 64
    .globl ofn2
ofn2:
    .long 160
    .long 0
    .quad 0
    .quad 0
    .quad filter1
    .quad 0
    .long 0
    .long 1
    .quad filebuf2
    .long 512
    .long 0
    .quad 0
    .long 0
    .long 0
    .quad 0                     /* InitialDir 無し */
    .quad 0
    .long 0x00000002            /* OFN_OVERWRITEPROMPT */
    .long 0
    .short 0
    .short 0
    .long 0
    .quad 0
    .quad 0
    .quad 0
    .space 64
    .globl filebuf1
filebuf1:
    .space 512
    .globl filebuf2
filebuf2:
    .ascii "g9/a.txt"
    .byte 0
    .space 503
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
    .globl hed
hed:
    .quad 0
    .globl hbtn
hbtn:
    .quad 0
    .globl txtbuf
txtbuf:
    .space 64
    .globl linebuf
linebuf:
    .space 80
    .globl written
written:
    .quad 0
