/* PrismOS — PE ゲスト第 8 弾 (互換トラック段階 C4 の実証)。
 *
 * 協調スレッドと同期の実証:
 *   - ワーカー 2 本が開始イベントで一斉に動き、
 *     CriticalSection 越しに共有カウンタを 100 回ずつ
 *     加算する (合計 200 をメインが照合)。
 *   - TLS の値はスレッドごとに分かれる: メインは 0xA0、
 *     ワーカーは 0xB1 / 0xB2 を置き、各自が自分の値を
 *     読み戻して照合する (メインの値が無事なことも)。
 *   - ワーカー 1 はワーカー 2 が立てる完了イベントを
 *     本当に待ちで受け取る (ブロックと起床の往復)。
 *   - 終了コードは GetExitCodeThread で 101 / 102 と
 *     読み取れること、スレッド ID が 2 / 3 と書き
 *     戻されること。
 * 期待と違う結果が 1 つでもあれば 41 以降の固有
 * コードで終了する (ワーカー内の失敗は戻り値
 * 90 番台)。全て期待通りなら "thr: counter and TLS ok"
 * を出して ExitProcess(0)。
 * 配置は build-pe8-guest.py と一致:
 *   .text = RVA 0x1000、.idata = RVA 0x2000、
 *   イメージベース 0x140000000。 */
    .text
    .globl _start
_start:
    sub $56, %rsp
    mov $-11, %ecx
    call *__imp_GetStdHandle(%rip)
    mov %rax, %rbx
    mov %rax, stdout_h(%rip)

    lea msg_up(%rip), %rsi
    mov $msg_up_len, %ecx
    call print_msg

    /* TLS スロットを確保してメインの値を置く */
    call *__imp_TlsAlloc(%rip)
    cmp $-1, %eax
    je fail41
    mov %eax, tls_idx(%rip)
    mov %eax, %ecx
    mov $0xA0, %rdx
    call *__imp_TlsSetValue(%rip)
    cmp $1, %eax
    jne fail42

    lea cs(%rip), %rcx
    call *__imp_InitializeCriticalSection(%rip)

    /* 開始イベントと完了イベント (手動リセット) */
    xor %ecx, %ecx
    mov $1, %rdx
    xor %r8, %r8
    xor %r9, %r9
    call *__imp_CreateEventA(%rip)
    test %rax, %rax
    jz fail43
    mov %rax, ev_start(%rip)
    xor %ecx, %ecx
    mov $1, %rdx
    xor %r8, %r8
    xor %r9, %r9
    call *__imp_CreateEventA(%rip)
    test %rax, %rax
    jz fail43
    mov %rax, ev_done(%rip)

    /* ワーカー 2 本を作成 */
    xor %ecx, %ecx
    xor %rdx, %rdx
    lea worker(%rip), %r8
    mov $1, %r9
    movq $0, 32(%rsp)
    lea tid1(%rip), %rax
    mov %rax, 40(%rsp)
    call *__imp_CreateThread(%rip)
    test %rax, %rax
    jz fail43
    mov %rax, h1(%rip)
    cmpl $2, tid1(%rip)
    jne fail44
    xor %ecx, %ecx
    xor %rdx, %rdx
    lea worker(%rip), %r8
    mov $2, %r9
    movq $0, 32(%rsp)
    lea tid2(%rip), %rax
    mov %rax, 40(%rsp)
    call *__imp_CreateThread(%rip)
    test %rax, %rax
    jz fail43
    mov %rax, h2(%rip)
    cmpl $3, tid2(%rip)
    jne fail44

    /* 開始イベントを立ててから両ワーカーを待つ */
    mov ev_start(%rip), %rcx
    call *__imp_SetEvent(%rip)
    cmp $1, %eax
    jne fail43
    mov h1(%rip), %rax
    mov %rax, handles(%rip)
    mov h2(%rip), %rax
    mov %rax, handles+8(%rip)
    mov $2, %rcx
    lea handles(%rip), %rdx
    mov $1, %r8
    mov $-1, %r9
    call *__imp_WaitForMultipleObjects(%rip)
    test %eax, %eax
    jnz fail45

    cmpl $200, counter(%rip)
    jne fail46

    /* メインの TLS 値は無事か */
    mov tls_idx(%rip), %ecx
    call *__imp_TlsGetValue(%rip)
    cmp $0xA0, %rax
    jne fail47

    /* 終了コードの読み取り */
    mov h1(%rip), %rcx
    lea ec(%rip), %rdx
    call *__imp_GetExitCodeThread(%rip)
    cmp $1, %eax
    jne fail48
    cmpl $101, ec(%rip)
    jne fail48
    mov h2(%rip), %rcx
    lea ec(%rip), %rdx
    call *__imp_GetExitCodeThread(%rip)
    cmp $1, %eax
    jne fail49
    cmpl $102, ec(%rip)
    jne fail49

    lea msg_ok(%rip), %rsi
    mov $msg_ok_len, %ecx
    call print_msg

    xor %ecx, %ecx
    call *__imp_ExitProcess(%rip)
1:  hlt
    jmp 1b

/* ワーカー: rcx = 番号 (1 / 2)。戻り値が終了コード。 */
worker:
    sub $40, %rsp
    mov %rcx, %rbx
    mov ev_start(%rip), %rcx
    mov $-1, %rdx
    call *__imp_WaitForSingleObject(%rip)
    test %eax, %eax
    jnz wfail90
    mov tls_idx(%rip), %ecx
    mov %rbx, %rdx
    add $0xB0, %rdx
    call *__imp_TlsSetValue(%rip)
    cmp $1, %eax
    jne wfail91
    mov $100, %r12d
wloop:
    lea cs(%rip), %rcx
    call *__imp_EnterCriticalSection(%rip)
    incl counter(%rip)
    lea cs(%rip), %rcx
    call *__imp_LeaveCriticalSection(%rip)
    dec %r12d
    jnz wloop
    cmp $1, %rbx
    jne w_two
    /* ワーカー 1: ワーカー 2 の完了イベントを待つ */
    mov ev_done(%rip), %rcx
    mov $-1, %rdx
    call *__imp_WaitForSingleObject(%rip)
    test %eax, %eax
    jnz wfail92
    jmp w_check
w_two:
    mov ev_done(%rip), %rcx
    call *__imp_SetEvent(%rip)
    cmp $1, %eax
    jne wfail93
w_check:
    mov tls_idx(%rip), %ecx
    call *__imp_TlsGetValue(%rip)
    mov %rbx, %rdx
    add $0xB0, %rdx
    cmp %rdx, %rax
    jne wfail94
    mov %rbx, %rax
    add $100, %rax
    add $40, %rsp
    ret
wfail90:
    mov $90, %eax
    add $40, %rsp
    ret
wfail91:
    mov $91, %eax
    add $40, %rsp
    ret
wfail92:
    mov $92, %eax
    add $40, %rsp
    ret
wfail93:
    mov $93, %eax
    add $40, %rsp
    ret
wfail94:
    mov $94, %eax
    add $40, %rsp
    ret

print_msg:
    sub $56, %rsp
    mov %rcx, %r8
    mov %rsi, %rdx
    mov %rbx, %rcx
    lea written(%rip), %r9
    movq $0, 32(%rsp)
    call *__imp_WriteFile(%rip)
    add $56, %rsp
    ret

fail41:
    mov $41, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail42:
    mov $42, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail43:
    mov $43, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail44:
    mov $44, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail45:
    mov $45, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail46:
    mov $46, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail47:
    mov $47, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail48:
    mov $48, %ecx
    call *__imp_ExitProcess(%rip)
    hlt
fail49:
    mov $49, %ecx
    call *__imp_ExitProcess(%rip)
    hlt

msg_up:
    .ascii "thr: up\n"
    .set msg_up_len, . - msg_up
msg_ok:
    .ascii "thr: counter and TLS ok\n"
    .set msg_ok_len, . - msg_ok

    /* ---- インポート (RVA 0x2000 から) ---- */
    .section .idata,"aw"
    .org 0x00
    .long 0x2100                /* KERNEL32 ILT */
    .long 0
    .long 0
    .long 0x2600                /* KERNEL32 名 */
    .long 0x2180                /* KERNEL32 IAT */
    .org 0x14
    .long 0, 0, 0, 0, 0         /* 終端ディスクリプタ */
    /* KERNEL32 ILT (0x2100): 15 関数 + 終端 */
    .org 0x100
    .quad 0x2400
    .quad 0x2420
    .quad 0x2440
    .quad 0x2460
    .quad 0x2480
    .quad 0x24A0
    .quad 0x24C0
    .quad 0x24E0
    .quad 0x2500
    .quad 0x2520
    .quad 0x2540
    .quad 0x2560
    .quad 0x2580
    .quad 0x25A0
    .quad 0x25C0
    .quad 0
    /* KERNEL32 IAT (0x2180) */
    .org 0x180
    .globl __imp_GetStdHandle
    .set __imp_GetStdHandle, 0x140002180
    .quad 0x2400
    .globl __imp_WriteFile
    .set __imp_WriteFile, 0x140002188
    .quad 0x2420
    .globl __imp_ExitProcess
    .set __imp_ExitProcess, 0x140002190
    .quad 0x2440
    .globl __imp_CreateThread
    .set __imp_CreateThread, 0x140002198
    .quad 0x2460
    .globl __imp_WaitForSingleObject
    .set __imp_WaitForSingleObject, 0x1400021A0
    .quad 0x2480
    .globl __imp_WaitForMultipleObjects
    .set __imp_WaitForMultipleObjects, 0x1400021A8
    .quad 0x24A0
    .globl __imp_GetExitCodeThread
    .set __imp_GetExitCodeThread, 0x1400021B0
    .quad 0x24C0
    .globl __imp_CreateEventA
    .set __imp_CreateEventA, 0x1400021B8
    .quad 0x24E0
    .globl __imp_SetEvent
    .set __imp_SetEvent, 0x1400021C0
    .quad 0x2500
    .globl __imp_InitializeCriticalSection
    .set __imp_InitializeCriticalSection, 0x1400021C8
    .quad 0x2520
    .globl __imp_EnterCriticalSection
    .set __imp_EnterCriticalSection, 0x1400021D0
    .quad 0x2540
    .globl __imp_LeaveCriticalSection
    .set __imp_LeaveCriticalSection, 0x1400021D8
    .quad 0x2560
    .globl __imp_TlsAlloc
    .set __imp_TlsAlloc, 0x1400021E0
    .quad 0x2580
    .globl __imp_TlsSetValue
    .set __imp_TlsSetValue, 0x1400021E8
    .quad 0x25A0
    .globl __imp_TlsGetValue
    .set __imp_TlsGetValue, 0x1400021F0
    .quad 0x25C0
    .quad 0
    /* hint/name (0x2400 から 0x20 刻み) */
    .org 0x400
    .short 0
    .ascii "GetStdHandle"
    .byte 0
    .org 0x420
    .short 0
    .ascii "WriteFile"
    .byte 0
    .org 0x440
    .short 0
    .ascii "ExitProcess"
    .byte 0
    .org 0x460
    .short 0
    .ascii "CreateThread"
    .byte 0
    .org 0x480
    .short 0
    .ascii "WaitForSingleObject"
    .byte 0
    .org 0x4A0
    .short 0
    .ascii "WaitForMultipleObjects"
    .byte 0
    .org 0x4C0
    .short 0
    .ascii "GetExitCodeThread"
    .byte 0
    .org 0x4E0
    .short 0
    .ascii "CreateEventA"
    .byte 0
    .org 0x500
    .short 0
    .ascii "SetEvent"
    .byte 0
    .org 0x520
    .short 0
    .ascii "InitializeCriticalSection"
    .byte 0
    .org 0x540
    .short 0
    .ascii "EnterCriticalSection"
    .byte 0
    .org 0x560
    .short 0
    .ascii "LeaveCriticalSection"
    .byte 0
    .org 0x580
    .short 0
    .ascii "TlsAlloc"
    .byte 0
    .org 0x5A0
    .short 0
    .ascii "TlsSetValue"
    .byte 0
    .org 0x5C0
    .short 0
    .ascii "TlsGetValue"
    .byte 0
    /* DLL 名 */
    .org 0x600
    .ascii "KERNEL32.dll"
    .byte 0
    /* 作業領域 */
    .org 0x700
    .globl written
written:
    .quad 0
    .globl stdout_h
stdout_h:
    .quad 0
    .globl ev_start
ev_start:
    .quad 0
    .globl ev_done
ev_done:
    .quad 0
    .globl h1
h1:
    .quad 0
    .globl h2
h2:
    .quad 0
    .globl handles
handles:
    .quad 0, 0
    .globl tid1
tid1:
    .long 0
    .globl tid2
tid2:
    .long 0
    .globl ec
ec:
    .long 0
    .globl tls_idx
tls_idx:
    .long 0
    .globl counter
counter:
    .long 0
    .balign 8
    .globl cs
cs:
    .org 0x800
