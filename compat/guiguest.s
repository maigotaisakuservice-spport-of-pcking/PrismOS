/* PrismOS — GUI な PE ゲストの実証プログラム (27H2 段階 3)。
 *
 * USER32/GDI32 の最小コアを使う本物の GUI アプリ:
 *   RegisterClassExA でクラスを登録し、CreateWindowExA で
 *   窓を作り、GetMessage / TranslateMessage /
 *   DispatchMessage のメッセージループを回す。
 * WndProc の動作:
 *   WM_PAINT: 背景をカウンタ依存の色で塗り (0 = 赤、
 *     それ以外 = 青)、"GUI PE OK" と "COUNT n" を TextOut、
 *     Rectangle と Ellipse と SetPixel を描く。
 *   WM_KEYDOWN: カウンタ +1 して再描画。'Q' / Esc は
 *     SendMessage(WM_CLOSE) で閉じる経路に入る。
 *   WM_LBUTTONDOWN: カウンタ +10 して再描画。
 *   WM_CLOSE: DestroyWindow。WM_DESTROY: PostQuitMessage。
 *   その他は DefWindowProcA。
 * 終了コード: 正常 0、クラス登録失敗 30、窓作成失敗 31。
 * 配置は build-guipe-guest.py のリンカスクリプトと一致:
 *   .text = RVA 0x1000、.idata = RVA 0x2000、
 *   イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $248, %rsp
    /* RegisterClassExA(&wc) */
    lea wc(%rip), %rcx
    call *__imp_RegisterClassExA(%rip)
    test %rax, %rax
    je fail30
    /* CreateWindowExA(0, class, title, style, 40, 30,
       400, 300, 0, 0, 0, 0) */
    xor %ecx, %ecx
    lea classname(%rip), %rdx
    lea title(%rip), %r8
    mov $0x10CF0000, %r9d       /* WS_OVERLAPPEDWINDOW | WS_VISIBLE */
    movq $40, 32(%rsp)          /* x */
    movq $30, 40(%rsp)          /* y */
    movq $400, 48(%rsp)         /* w */
    movq $300, 56(%rsp)         /* h */
    movq $0, 64(%rsp)           /* parent */
    movq $0, 72(%rsp)           /* menu */
    movq $0, 80(%rsp)           /* hInstance */
    movq $0, 88(%rsp)           /* param */
    call *__imp_CreateWindowExA(%rip)
    test %rax, %rax
    je fail31
    mov %rax, hwnd(%rip)
    /* ShowWindow(hwnd, 1) / UpdateWindow(hwnd) */
    mov %rax, %rcx
    mov $1, %edx
    call *__imp_ShowWindow(%rip)
    mov hwnd(%rip), %rcx
    call *__imp_UpdateWindow(%rip)
    /* 標準出力へ "gui-pe: window up" */
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rcx
    lea upmsg(%rip), %rdx
    mov $upmsg_len, %r8d
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
msgloop:
    lea msgbuf(%rip), %rcx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_GetMessageA(%rip)
    test %rax, %rax
    jle exitloop                /* 0 = WM_QUIT、負 = エラー */
    lea msgbuf(%rip), %rcx
    call *__imp_TranslateMessage(%rip)
    lea msgbuf(%rip), %rcx
    call *__imp_DispatchMessageA(%rip)
    jmp msgloop
exitloop:
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rcx
    lea donemsg(%rip), %rdx
    mov $donemsg_len, %r8d
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
    xor %ecx, %ecx
    call *__imp_ExitProcess(%rip)
fail30:
    mov $30, %ecx
    call *__imp_ExitProcess(%rip)
fail31:
    mov $31, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

/* ---- WndProc (rcx=hwnd, rdx=msg, r8=wp, r9=lp) ---- */
    .globl wndproc
wndproc:
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    sub $192, %rsp
    mov %rcx, %rbx              /* hwnd */
    mov %rdx, %r12              /* msg */
    mov %r8, %r13               /* wParam */
    mov %r9, %r14               /* lParam */
    cmp $0x000F, %r12d          /* WM_PAINT */
    je wp_paint
    cmp $0x0100, %r12d          /* WM_KEYDOWN */
    je wp_key
    cmp $0x0201, %r12d          /* WM_LBUTTONDOWN */
    je wp_click
    cmp $0x0010, %r12d          /* WM_CLOSE */
    je wp_close
    cmp $0x0002, %r12d          /* WM_DESTROY */
    je wp_destroy
    /* 既定処理へ */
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
    mov %rax, %r15              /* hdc */
    /* 文字色は白 (既定の黒では背景の黒と重なって
     * 読めないので、実アプリと同じく明示する)。 */
    mov %r15, %rcx
    mov $0xFFFFFF, %edx
    call *__imp_SetTextColor(%rip)
    /* 背景色: カウンタ 0 = 赤、それ以外 = 青 */
    mov counter(%rip), %eax
    test %eax, %eax
    jne 1f
    mov $0xC0392B, %ecx
    jmp 2f
1:  mov $0x2471A3, %ecx
2:  call *__imp_CreateSolidBrush(%rip)
    mov %rax, 160(%rsp)         /* brush */
    mov %r15, %rcx
    lea clientrect(%rip), %rdx
    mov %rax, %r8
    call *__imp_FillRect(%rip)
    mov 160(%rsp), %rcx
    call *__imp_DeleteObject(%rip)
    /* "GUI PE OK" を (20, 20) へ */
    mov %r15, %rcx
    mov $20, %edx
    mov $20, %r8d
    lea oktext(%rip), %r9
    movq $9, 32(%rsp)
    call *__imp_TextOutA(%rip)
    /* "COUNT n" の数字を更新して (20, 60) へ */
    mov counter(%rip), %eax
    cmp $9, %eax
    jbe 3f
    mov $9, %eax                /* 表示は 1 桁に丸める */
3:  add $'0', %al
    mov %al, cntbuf+6(%rip)
    mov %r15, %rcx
    mov $20, %edx
    mov $60, %r8d
    lea cntbuf(%rip), %r9
    movq $7, 32(%rsp)
    call *__imp_TextOutA(%rip)
    /* 緑のブラシを選んで Rectangle (200,40)-(320,120) */
    mov $0x27AE60, %ecx
    call *__imp_CreateSolidBrush(%rip)
    mov %rax, 168(%rsp)
    mov %r15, %rcx
    mov %rax, %rdx
    call *__imp_SelectObject(%rip)
    mov %rax, 176(%rsp)         /* 前のブラシ */
    mov %r15, %rcx
    mov $200, %edx
    mov $40, %r8d
    mov $320, %r9d
    movq $120, 32(%rsp)
    call *__imp_Rectangle(%rip)
    mov %r15, %rcx
    mov 176(%rsp), %rdx
    call *__imp_SelectObject(%rip)
    mov 168(%rsp), %rcx
    call *__imp_DeleteObject(%rip)
    /* Ellipse (40,140)-(160,220): 選択中の (白) ブラシで */
    mov %r15, %rcx
    mov $40, %edx
    mov $140, %r8d
    mov $160, %r9d
    movq $220, 32(%rsp)
    call *__imp_Ellipse(%rip)
    /* SetPixel で白い点を 3 つ */
    mov %r15, %rcx
    mov $100, %edx
    mov $100, %r8d
    mov $0xFFFFFF, %r9d
    call *__imp_SetPixel(%rip)
    mov %r15, %rcx
    mov $101, %edx
    mov $100, %r8d
    mov $0xFFFFFF, %r9d
    call *__imp_SetPixel(%rip)
    mov %r15, %rcx
    mov $100, %edx
    mov $101, %r8d
    mov $0xFFFFFF, %r9d
    call *__imp_SetPixel(%rip)
    /* EndPaint */
    mov %rbx, %rcx
    lea ps(%rip), %rdx
    call *__imp_EndPaint(%rip)
    xor %eax, %eax
    jmp wp_done
wp_key:
    cmp $0x51, %r13d            /* 'Q' */
    je wp_quitkey
    cmp $0x1B, %r13d            /* Esc */
    je wp_quitkey
    incl counter(%rip)
    mov %rbx, %rcx
    xor %edx, %edx
    mov $1, %r8d
    call *__imp_InvalidateRect(%rip)
    xor %eax, %eax
    jmp wp_done
wp_quitkey:
    /* SendMessage(hwnd, WM_CLOSE, 0, 0) で閉じる経路へ */
    mov %rbx, %rcx
    mov $0x0010, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_SendMessageA(%rip)
    xor %eax, %eax
    jmp wp_done
wp_click:
    addl $10, counter(%rip)
    mov %rbx, %rcx
    xor %edx, %edx
    mov $1, %r8d
    call *__imp_InvalidateRect(%rip)
    xor %eax, %eax
    jmp wp_done
wp_close:
    mov %rbx, %rcx
    call *__imp_DestroyWindow(%rip)
    xor %eax, %eax
    jmp wp_done
wp_destroy:
    xor %ecx, %ecx
    call *__imp_PostQuitMessage(%rip)
    xor %eax, %eax
    jmp wp_done
wp_done:
    add $192, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    ret

classname:
    .ascii "PrismGuiWin"
    .byte 0
title:
    .ascii "GUI PE"
    .byte 0
oktext:
    .ascii "GUI PE OK"
upmsg:
    .ascii "gui-pe: window up\n"
    .set upmsg_len, . - upmsg
donemsg:
    .ascii "gui-pe: done\n"
    .set donemsg_len, . - donemsg


    /* ---- インポートとデータ (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    /* descriptors */
    .org 0x00
    .long 0x2060, 0, 0, 0x25C0, 0x2180   /* KERNEL32.dll */
    .long 0x2080, 0, 0, 0x25E0, 0x21A0   /* USER32.dll */
    .long 0x2100, 0, 0, 0x2600, 0x2230   /* GDI32.dll */
    .long 0, 0, 0, 0, 0
    /* ILT KERNEL32.dll */
    .org 0x60
    .quad 0x2280, 0x22A0, 0x22C0, 0
    /* ILT USER32.dll */
    .org 0x80
    .quad 0x22E0, 0x2300, 0x2320, 0x2340, 0x2360, 0x2380
    .quad 0x23A0, 0x23C0, 0x23E0, 0x2400, 0x2420, 0x2440
    .quad 0x2460, 0x2480, 0x24A0, 0
    /* ILT GDI32.dll */
    .org 0x100
    .quad 0x24C0, 0x24E0, 0x2500, 0x2520, 0x2540, 0x2560
    .quad 0x2580, 0x25A0, 0
    /* IAT KERNEL32.dll */
    .org 0x180
    .globl __imp_GetStdHandle
    .set __imp_GetStdHandle, 0x140002180
    .quad 0x2280
    .globl __imp_WriteFile
    .set __imp_WriteFile, 0x140002188
    .quad 0x22A0
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002190
    .quad 0x22C0
    .quad 0
    /* IAT USER32.dll */
    .org 0x1A0
    .globl __imp_RegisterClassExA
    .set __imp_RegisterClassExA, 0x1400021A0
    .quad 0x22E0
    .globl __imp_CreateWindowExA
    .set __imp_CreateWindowExA, 0x1400021A8
    .quad 0x2300
    .globl __imp_ShowWindow
    .set __imp_ShowWindow, 0x1400021B0
    .quad 0x2320
    .globl __imp_UpdateWindow
    .set __imp_UpdateWindow, 0x1400021B8
    .quad 0x2340
    .globl __imp_GetMessageA
    .set __imp_GetMessageA, 0x1400021C0
    .quad 0x2360
    .globl __imp_TranslateMessage
    .set __imp_TranslateMessage, 0x1400021C8
    .quad 0x2380
    .globl __imp_DispatchMessageA
    .set __imp_DispatchMessageA, 0x1400021D0
    .quad 0x23A0
    .globl __imp_SendMessageA
    .set __imp_SendMessageA, 0x1400021D8
    .quad 0x23C0
    .globl __imp_PostQuitMessage
    .set __imp_PostQuitMessage, 0x1400021E0
    .quad 0x23E0
    .globl __imp_InvalidateRect
    .set __imp_InvalidateRect, 0x1400021E8
    .quad 0x2400
    .globl __imp_BeginPaint
    .set __imp_BeginPaint, 0x1400021F0
    .quad 0x2420
    .globl __imp_EndPaint
    .set __imp_EndPaint, 0x1400021F8
    .quad 0x2440
    .globl __imp_DefWindowProcA
    .set __imp_DefWindowProcA, 0x140002200
    .quad 0x2460
    .globl __imp_DestroyWindow
    .set __imp_DestroyWindow, 0x140002208
    .quad 0x2480
    .globl __imp_FillRect
    .set __imp_FillRect, 0x140002210
    .quad 0x24A0
    .quad 0
    /* IAT GDI32.dll */
    .org 0x230
    .globl __imp_CreateSolidBrush
    .set __imp_CreateSolidBrush, 0x140002230
    .quad 0x24C0
    .globl __imp_SelectObject
    .set __imp_SelectObject, 0x140002238
    .quad 0x24E0
    .globl __imp_TextOutA
    .set __imp_TextOutA, 0x140002240
    .quad 0x2500
    .globl __imp_Rectangle
    .set __imp_Rectangle, 0x140002248
    .quad 0x2520
    .globl __imp_Ellipse
    .set __imp_Ellipse, 0x140002250
    .quad 0x2540
    .globl __imp_SetPixel
    .set __imp_SetPixel, 0x140002258
    .quad 0x2560
    .globl __imp_DeleteObject
    .set __imp_DeleteObject, 0x140002260
    .quad 0x2580
    .globl __imp_SetTextColor
    .set __imp_SetTextColor, 0x140002268
    .quad 0x25A0
    .quad 0
    /* hint/name */
    .org 0x280
    .short 0
    .ascii "GetStdHandle"
    .byte 0
    .org 0x2A0
    .short 0
    .ascii "WriteFile"
    .byte 0
    .org 0x2C0
    .short 0
    .ascii "ExitProcess"
    .byte 0
    .org 0x2E0
    .short 0
    .ascii "RegisterClassExA"
    .byte 0
    .org 0x300
    .short 0
    .ascii "CreateWindowExA"
    .byte 0
    .org 0x320
    .short 0
    .ascii "ShowWindow"
    .byte 0
    .org 0x340
    .short 0
    .ascii "UpdateWindow"
    .byte 0
    .org 0x360
    .short 0
    .ascii "GetMessageA"
    .byte 0
    .org 0x380
    .short 0
    .ascii "TranslateMessage"
    .byte 0
    .org 0x3A0
    .short 0
    .ascii "DispatchMessageA"
    .byte 0
    .org 0x3C0
    .short 0
    .ascii "SendMessageA"
    .byte 0
    .org 0x3E0
    .short 0
    .ascii "PostQuitMessage"
    .byte 0
    .org 0x400
    .short 0
    .ascii "InvalidateRect"
    .byte 0
    .org 0x420
    .short 0
    .ascii "BeginPaint"
    .byte 0
    .org 0x440
    .short 0
    .ascii "EndPaint"
    .byte 0
    .org 0x460
    .short 0
    .ascii "DefWindowProcA"
    .byte 0
    .org 0x480
    .short 0
    .ascii "DestroyWindow"
    .byte 0
    .org 0x4A0
    .short 0
    .ascii "FillRect"
    .byte 0
    .org 0x4C0
    .short 0
    .ascii "CreateSolidBrush"
    .byte 0
    .org 0x4E0
    .short 0
    .ascii "SelectObject"
    .byte 0
    .org 0x500
    .short 0
    .ascii "TextOutA"
    .byte 0
    .org 0x520
    .short 0
    .ascii "Rectangle"
    .byte 0
    .org 0x540
    .short 0
    .ascii "Ellipse"
    .byte 0
    .org 0x560
    .short 0
    .ascii "SetPixel"
    .byte 0
    .org 0x580
    .short 0
    .ascii "DeleteObject"
    .byte 0
    .org 0x5A0
    .short 0
    .ascii "SetTextColor"
    .byte 0
    /* DLL names */
    .org 0x5C0
    .ascii "KERNEL32.dll"
    .byte 0
    .org 0x5E0
    .ascii "USER32.dll"
    .byte 0
    .org 0x600
    .ascii "GDI32.dll"
    .byte 0
    /* data at 0x640 */

    /* ---- データ (0x640 から) ---- */
    .org 0x640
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
    .quad 0                     /* hbrBackground (NULL -> white) */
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
    .long 0, 0, 400, 300
    .globl cntbuf
cntbuf:
    .ascii "COUNT 0"
    .byte 0
    .space 8
    .globl counter
counter:
    .quad 0
    .globl hwnd
hwnd:
    .quad 0
    .globl written
written:
    .quad 0
