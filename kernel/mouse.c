/* PrismOS — PS/2 マウスドライバ (IRQ12、ホイール対応) */
#include "mouse.h"
#include "ptrassistcore.h"

#include "io.h"
#include "pic.h"
#include "security.h"
#include "serial.h"

#include <stdint.h>

#define PS2_DATA 0x60
#define PS2_STATUS 0x64
#define PS2_CMD 0x64

static volatile int mouse_found;
static volatile int mouse_wheel_mode; /* 4 バイトパケットか */
static volatile int mouse_pkt_state; /* パケットの何バイト目か */
static volatile uint8_t mouse_pkt[4];
static volatile int mouse_accum_dx;
static volatile int mouse_accum_dy;
static volatile int mouse_accum_dz; /* ホイール (奥 = 正) */
static volatile int mouse_buttons;
static volatile int mouse_changed;
static volatile int mouse_pos_x;
static volatile int mouse_pos_y;
static volatile int mouse_bound_w;
static volatile int mouse_bound_h;
/* カーソル速度と加速度。移動量の換算は受け取った
 * 時点で行い、カーソル位置と mouse_poll の移動量の
 * 両方へ同じ換算結果を使う (速度 100%・加速度なし
 * では従来と完全に同じ)。端数は次回へ繰り越す。 */
static volatile int mouse_speed_pct = 100;
static volatile int mouse_accel_on;
static volatile int mouse_rem_x;
static volatile int mouse_rem_y;

static void ps2_wait_input_empty(void) {
    for (int i = 0; i < 100000; i++) {
        if ((prism_inb(PS2_STATUS) & 0x02) == 0) {
            return;
        }
    }
}

static int ps2_wait_output_full(void) {
    for (int i = 0; i < 100000; i++) {
        if ((prism_inb(PS2_STATUS) & 0x01) != 0) {
            return 1;
        }
    }
    return 0;
}

static void ps2_flush_output(void) {
    /* 出力バッファ満杯ビットが二度と落ちない相手でも
     * 無限に回らないよう、読み捨て回数に上限を置く。 */
    for (int i = 0; i < 100000; i++) {
        if ((prism_inb(PS2_STATUS) & 0x01) == 0) {
            break;
        }
        (void)prism_inb(PS2_DATA);
    }
}

/* マウスへ 1 バイト送る (コマンド 0xD4 経由)。ACK (0xFA) が
 * 返れば 1、来なければ 0 を返す。 */
static int mouse_send(uint8_t cmd) {
    ps2_flush_output();
    ps2_wait_input_empty();
    prism_outb(PS2_CMD, 0xD4);
    ps2_wait_input_empty();
    prism_outb(PS2_DATA, cmd);
    if (ps2_wait_output_full()) {
        uint8_t ack = prism_inb(PS2_DATA);
        return ack == 0xFA;
    }
    return 0;
}

/* コマンドを送り、ACK の後に続く 1 バイト (機器 ID 等) を
 * 読む。読めたら 1 を返して value に入れる。 */
static int mouse_send_read(uint8_t cmd, uint8_t *value) {
    if (!mouse_send(cmd)) {
        return 0;
    }
    if (!ps2_wait_output_full()) {
        return 0;
    }
    *value = prism_inb(PS2_DATA);
    return 1;
}

/* ホイール付きマウスの合図: サンプルレートを 200, 100, 80 の
 * 順に設定してから機器 ID を読むと、ホイール付きは ID 3
 * (追加ボタン付きは 4) を返し、以後 4 バイトパケットになる。
 * ホイール無しは ID 0 のまま 3 バイト。合図に失敗したら
 * 3 バイトのまま続ける (マウス自体は使える)。 */
static void mouse_probe_wheel(void) {
    mouse_wheel_mode = 0;
    const uint8_t rates[3] = {200, 100, 80};
    for (int i = 0; i < 3; i++) {
        if (!mouse_send(0xF3) || !mouse_send(rates[i])) {
            return;
        }
    }
    uint8_t id = 0;
    if (!mouse_send_read(0xF2, &id)) {
        return;
    }
    if (id == 3 || id == 4) {
        mouse_wheel_mode = 1;
    }
    /* 合図で下げたサンプルレートを既定の 100 に戻す
     * (ホイール有効状態はリセットまで保たれる)。 */
    (void)mouse_send(0xF3);
    (void)mouse_send(100);
}

/* マウスをリセットし、BAT (自己診断) の完了コード
 * 0xAA / 0x00 を読み捨てる。S3 復帰後はマウスが
 * コマンドを受け付けない状態で残ることがあり、
 * リセットを挟むと応答が戻る。ACK が無ければ何もしない
 * (呼び出し側の従来判定に任せる)。 */
static void mouse_reset_and_bat(void) {
    if (!mouse_send(0xFF)) {
        return;
    }
    int seen_aa = 0;
    for (int round = 0; round < 40 && !seen_aa; round++) {
        if (!ps2_wait_output_full()) {
            break;
        }
        if (prism_inb(PS2_DATA) == 0xAA) {
            seen_aa = 1;
        }
    }
    if (seen_aa && ps2_wait_output_full()) {
        (void)prism_inb(PS2_DATA); /* 機器 ID (通常 0x00) */
    }
}

void mouse_init(void) {
    mouse_found = 0;
    mouse_wheel_mode = 0;
    mouse_pkt_state = 0;
    mouse_accum_dx = 0;
    mouse_accum_dy = 0;
    mouse_accum_dz = 0;
    mouse_buttons = 0;
    mouse_changed = 0;
    mouse_pos_x = 0;
    mouse_pos_y = 0;
    mouse_rem_x = 0;
    mouse_rem_y = 0;
    mouse_bound_w = 1280;
    mouse_bound_h = 800;

    ps2_flush_output();

    /* 補助ポート (マウス) を有効化する (コマンド 0xA8) */
    ps2_wait_input_empty();
    prism_outb(PS2_CMD, 0xA8);

    /* 設定バイトを読み直し、IRQ12 (bit1) を許可して補助ポートの
     * クロック無効 (bit5) を落とす。キーボードの設定は残す。 */
    ps2_wait_input_empty();
    prism_outb(PS2_CMD, 0x20);
    uint8_t config = 0;
    if (ps2_wait_output_full()) {
        config = prism_inb(PS2_DATA);
    }
    config |= 0x02;
    config &= (uint8_t)~0x20;
    ps2_wait_input_empty();
    prism_outb(PS2_CMD, 0x60);
    ps2_wait_input_empty();
    prism_outb(PS2_DATA, config);

    /* 既定値に戻してから、データ送信を有効化する。
     * 応答が無ければリセット + BAT を挟んで再試行する
     * (S3 復帰後の無応答対策)。 */
    if (!mouse_send(0xF6)) {
        mouse_reset_and_bat();
        if (!mouse_send(0xF6)) {
            serial_write_line("[boot] mouse: (no PS/2 mouse found)");
            return;
        }
    }
    /* データ送信を有効化する前にホイールの有無を確かめる
     * (有効化後だとパケットが割り込んで合図が崩れる)。 */
    mouse_probe_wheel();
    if (!mouse_send(0xF4)) {
        serial_write_line("[boot] mouse: (no PS/2 mouse found)");
        return;
    }
    mouse_found = 1;
    serial_write_line("[boot] mouse: PS/2 ready (IRQ12).");
    if (mouse_wheel_mode) {
        serial_write_line("[boot] mouse: wheel enabled.");
    }
}

int mouse_present(void) {
    return mouse_found;
}

void mouse_set_bounds(int width, int height) {
    if (width > 0) {
        mouse_bound_w = width;
    }
    if (height > 0) {
        mouse_bound_h = height;
    }
}

void mouse_set_position(int x, int y) {
    mouse_pos_x = x;
    mouse_pos_y = y;
    mouse_accum_dx = 0;
    mouse_accum_dy = 0;
    mouse_accum_dz = 0;
    mouse_changed = 1;
}

void mouse_position(int *x, int *y) {
    if (x != NULL) {
        *x = mouse_pos_x;
    }
    if (y != NULL) {
        *y = mouse_pos_y;
    }
}

int mouse_parse_packet(const uint8_t *pkt, int *dx, int *dy,
                       int *buttons) {
    if (pkt == NULL) {
        return -1;
    }
    /* bit3 は常に 1。立っていなければ同期ずれ。 */
    if ((pkt[0] & 0x08) == 0) {
        return -1;
    }
    int x = (int)(int8_t)pkt[1];
    int y = (int)(int8_t)pkt[2];
    /* PS/2 の Y は上が正。画面は下が正なので反転する。 */
    if (dx != NULL) {
        *dx = x;
    }
    if (dy != NULL) {
        *dy = -y;
    }
    if (buttons != NULL) {
        *buttons = pkt[0] & 0x07;
    }
    return 0;
}

int mouse_parse_wheel_packet(const uint8_t *pkt, int *dx, int *dy,
                             int *buttons, int *dz) {
    if (mouse_parse_packet(pkt, dx, dy, buttons) != 0) {
        return -1;
    }
    /* 4 バイト目の下位 4 ビットが符号付き Z (奥 = 正)。
     * 上位ビットは追加ボタン等なので無視する。 */
    int z = pkt[3] & 0x0F;
    if (z & 0x08) {
        z -= 16;
    }
    if (dz != NULL) {
        *dz = z;
    }
    return 0;
}

/* ホイール量をためる。読み手が止まっている間 (回復画面等)
 * に際限なく積もって後で跳ねないよう上限を置く。 */
static void mouse_accum_wheel(int dz) {
    mouse_accum_dz += dz;
    if (mouse_accum_dz > 30) {
        mouse_accum_dz = 30;
    }
    if (mouse_accum_dz < -30) {
        mouse_accum_dz = -30;
    }
}

void mouse_clamp_move(int *x, int *y, int dx, int dy, int width,
                      int height) {
    if (x == NULL || y == NULL) {
        return;
    }
    int nx = *x + dx;
    int ny = *y + dy;
    if (nx < 0) {
        nx = 0;
    }
    if (width > 0 && nx > width - 1) {
        nx = width - 1;
    }
    if (ny < 0) {
        ny = 0;
    }
    if (height > 0 && ny > height - 1) {
        ny = height - 1;
    }
    *x = nx;
    *y = ny;
}

/* 生の移動量へ加速度と速度を適用し、カーソル位置を
 * 動かして mouse_poll 用にためる。PS/2 割り込みと
 * USB 注入の両方がここを通る。 */
static void mouse_apply_move(int dx, int dy) {
    int ax = 0;
    int ay = 0;
    ptr_accel_apply(dx, dy, mouse_accel_on, &ax, &ay);
    int total_x = ax * mouse_speed_pct + mouse_rem_x;
    int sx = total_x / 100;
    mouse_rem_x = total_x - sx * 100;
    int total_y = ay * mouse_speed_pct + mouse_rem_y;
    int sy = total_y / 100;
    mouse_rem_y = total_y - sy * 100;
    mouse_accum_dx += sx;
    mouse_accum_dy += sy;
    int nx = mouse_pos_x;
    int ny = mouse_pos_y;
    mouse_clamp_move(&nx, &ny, sx, sy, mouse_bound_w,
                     mouse_bound_h);
    mouse_pos_x = nx;
    mouse_pos_y = ny;
}

void mouse_irq_handler(void) {
    uint8_t status = prism_inb(PS2_STATUS);
    if ((status & 0x01) == 0) {
        pic_send_eoi(12);
        return;
    }
    if ((status & 0x20) == 0) {
        /* キーボード側のデータ。ここでは読まず、IRQ1 に任せる。 */
        pic_send_eoi(12);
        return;
    }
    uint8_t b = prism_inb(PS2_DATA);
    /* マウスの動きもエントロピーに混ぜる。 */
    entropy_add(((uint32_t)b << 16) ^ 0x5A5AA5A5u);
    if (mouse_pkt_state == 0 && (b & 0x08) == 0) {
        /* 同期ずれ: このバイトを捨てる。 */
        pic_send_eoi(12);
        return;
    }
    mouse_pkt[mouse_pkt_state] = b;
    mouse_pkt_state++;
    if (mouse_pkt_state < (mouse_wheel_mode ? 4 : 3)) {
        pic_send_eoi(12);
        return;
    }
    mouse_pkt_state = 0;
    int dx = 0;
    int dy = 0;
    int dz = 0;
    int buttons = 0;
    uint8_t pkt[4];
    pkt[0] = mouse_pkt[0];
    pkt[1] = mouse_pkt[1];
    pkt[2] = mouse_pkt[2];
    pkt[3] = mouse_pkt[3];
    int parsed = mouse_wheel_mode
                     ? mouse_parse_wheel_packet(pkt, &dx, &dy,
                                                &buttons, &dz)
                     : mouse_parse_packet(pkt, &dx, &dy, &buttons);
    if (parsed == 0) {
        mouse_apply_move(dx, dy);
        mouse_accum_wheel(dz);
        if (buttons != mouse_buttons) {
            mouse_buttons = buttons;
        }
        mouse_changed = 1;
    }
    pic_send_eoi(12);
}

/* Feed a relative movement + button state from another
 * source (the USB HID mouse driver) into the same
 * accumulation mouse_poll() drains, so the desktop sees
 * one merged pointer. */
void mouse_inject(int dx, int dy, int buttons) {
    mouse_apply_move(dx, dy);
    mouse_buttons = buttons;
    mouse_changed = 1;
}

void mouse_inject_wheel(int dz) {
    if (dz == 0) {
        return;
    }
    mouse_accum_wheel(dz);
    mouse_changed = 1;
}

int mouse_poll_wheel(void) {
    int dz = mouse_accum_dz;
    mouse_accum_dz = 0;
    return dz;
}

int mouse_wheel_present(void) {
    return mouse_wheel_mode;
}

void mouse_set_speed(int percent) {
    if (percent < 25) {
        percent = 25;
    }
    if (percent > 400) {
        percent = 400;
    }
    mouse_speed_pct = percent;
    mouse_rem_x = 0;
    mouse_rem_y = 0;
}

void mouse_set_accel(int on) {
    mouse_accel_on = on ? 1 : 0;
    mouse_rem_x = 0;
    mouse_rem_y = 0;
}

int mouse_poll(int *dx, int *dy, int *buttons) {
    if (!mouse_changed) {
        return 0;
    }
    mouse_changed = 0;
    /* 移動量は受け取った時点で加速度・速度換算済み
     * (mouse_apply_move)。ここではそのまま返す。 */
    if (dx != NULL) {
        *dx = mouse_accum_dx;
    }
    if (dy != NULL) {
        *dy = mouse_accum_dy;
    }
    if (buttons != NULL) {
        *buttons = mouse_buttons;
    }
    mouse_accum_dx = 0;
    mouse_accum_dy = 0;
    return 1;
}

