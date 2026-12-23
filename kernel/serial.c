/* PrismOS — シリアルポート (COM1) ドライバ */
#include "serial.h"
#include "io.h"
#include "string.h"

#define COM1 0x3F8

/* 受信リングバッファ。IRQ4 ハンドラが UART の FIFO (16 バイト)
 * をここへ吸い出すので、画面再描画のような重い処理の最中に
 * 長い行を貼り付けても、FIFO のオーバーランで文字が黙って
 * 落ちない (以前はポーリングのみで、再描画中は誰も FIFO を
 * 読まなかった)。割り込みがまだ有効でない起動初期や、復帰で
 * UART が初期状態に戻った場合でも、読み出し側が FIFO を
 * 直接吸い出すため従来どおり動く。 */
#define RX_CAP 1024
static volatile uint8_t rx_buf[RX_CAP];
static volatile uint16_t rx_head; /* 次に書く位置 */
static volatile uint16_t rx_tail; /* 次に読む位置 */

static int serial_received(void) {
    return prism_inb(COM1 + 5) & 0x01;
}

static int serial_transmit_empty(void) {
    return prism_inb(COM1 + 5) & 0x20;
}

/* FIFO にある分を全部リングへ移す。呼び出し側で割り込みを
 * 止めているか、割り込みハンドラの中であること。 */
static void serial_drain_fifo(void) {
    while (serial_received()) {
        uint8_t c = prism_inb(COM1);
        uint16_t next = (uint16_t)((rx_head + 1) % RX_CAP);
        if (next != rx_tail) {
            rx_buf[rx_head] = c;
            rx_head = next;
        }
        /* リングが満杯なら捨てる (上書きしない) */
    }
}

void serial_irq_handler(void) {
    serial_drain_fifo();
    prism_outb(0x20, 0x20); /* PIC へ EOI (IRQ4 はマスタ側) */
}

void serial_init(void) {
    prism_outb(COM1 + 1, 0x00); /* 割り込み無効 */
    prism_outb(COM1 + 3, 0x80); /* DLAB を立てる */
    prism_outb(COM1 + 0, 0x01); /* 除数 1 = 115200 baud */
    prism_outb(COM1 + 1, 0x00);
    prism_outb(COM1 + 3, 0x03); /* 8 ビット・パリティ無し・ストップ 1 */
    prism_outb(COM1 + 2, 0xC7); /* FIFO 有効・14 バイトで割り込み */
    prism_outb(COM1 + 4, 0x0B); /* RTS/DTR/OUT2 を立てる */
    /* 受信割り込み (IRQ4) を有効にする。PIC のマスク解除と
     * sti は起動側が行う。それまでは読み出し側のポーリング
     * 吸い出しで受信できる。 */
    prism_outb(COM1 + 1, 0x01);
}

void serial_write_char(char c) {
    while (!serial_transmit_empty()) {
        /* 送信可能になるまで待つ */
    }
    prism_outb(COM1, (uint8_t)c);
    if (c == '\n') {
        /* 端末表示のために LF の前に CR を補う */
        while (!serial_transmit_empty()) {
        }
        prism_outb(COM1, (uint8_t)'\r');
    }
}

void serial_write(const char *s) {
    while (*s != '\0') {
        serial_write_char(*s++);
    }
}

void serial_write_line(const char *s) {
    serial_write(s);
    serial_write_char('\n');
}

int serial_try_read_char(void) {
    int c = -1;
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags));
    serial_drain_fifo();
    if (rx_tail != rx_head) {
        c = rx_buf[rx_tail];
        rx_tail = (uint16_t)((rx_tail + 1) % RX_CAP);
    }
    __asm__ volatile("pushq %0; popfq" ::"r"(flags) : "cc", "memory");
    return c;
}

char serial_read_char(void) {
    for (;;) {
        int c = serial_try_read_char();
        if (c >= 0) {
            return (char)c;
        }
        __asm__ volatile("pause");
    }
}

int serial_has_data(void) {
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags));
    serial_drain_fifo();
    int has = rx_tail != rx_head;
    __asm__ volatile("pushq %0; popfq" ::"r"(flags) : "cc", "memory");
    return has;
}

size_t serial_read_line(char *buf, size_t cap) {
    size_t len = 0;
    for (;;) {
        char c = serial_read_char();
        if (c == '\r' || c == '\n') {
            serial_write_char('\n');
            break;
        }
        if (c == '\b' || c == 0x7F) {
            if (len > 0) {
                len--;
                serial_write_char('\b');
                serial_write_char(' ');
                serial_write_char('\b');
            }
            continue;
        }
        if (len + 1 < cap) {
            buf[len++] = c;
            serial_write_char(c); /* エコー */
        }
    }
    buf[len] = '\0';
    return len;
}
