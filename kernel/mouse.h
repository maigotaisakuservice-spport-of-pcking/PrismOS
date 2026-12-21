/* PrismOS — PS/2 マウスドライバ
 *
 * 割り込み駆動 (IRQ12)。パケットを組み立て、移動量と
 * ボタン状態をためる。デスクトップが mouse_poll() で取り出して
 * カーソルを動かす。パケットの解析と位置のクランプは純粋関数
 * なので、ホストテストで直接確かめられる。
 *
 * 標準の 3 バイトパケットに加え、初期化時のサンプルレート
 * 200/100/80 の合図で機器 ID 3 (または 4) を返すホイール
 * 付きマウスでは 4 バイトパケットを受け、4 バイト目の
 * ホイール量 (Z) もためる。ホイール量は「奥へ回す (上) が
 * 正」で統一する (USB HID のホイールも同じ向き)。
 * PS/2 の Y は上が正のため、画面座標では符号を反転させる
 * (desktop 側ではなく、ここで画面向きに直して渡す)。
 */
#ifndef PRISM_MOUSE_H
#define PRISM_MOUSE_H

#include <stdint.h>

/* PS/2 マウスを初期化する。キーボードの初期化の後に呼ぶこと
 * (設定バイトを読み直して IRQ12 を許可する)。割り込み許可
 * (sti) の前に呼ぶこと。見つからなければ何もしない。 */
void mouse_init(void);

/* マウスが見つかったかどうか。mouse_init() の後で有効。 */
int mouse_present(void);

/* IRQ12 のハンドラ (IDT 経由で呼ばれる)。0x60 を読んで
 * パケットを組み立て、移動量をためてから EOI を送る。 */
void mouse_irq_handler(void);

/* たまった移動量を取り出す。変化があれば 1 を返し、dx と dy に
 * 移動量 (画面向き: 右が +x、下が +y)、buttons に現在の
 * ボタン状態 (bit0 = 左、bit1 = 右、bit2 = 中) を入れる。
 * 変化が無ければ 0 を返す。 */
int mouse_poll(int *dx, int *dy, int *buttons);

/* USB HID など別の入力源から相対移動とボタン状態を
 * 合流させる (mouse_poll がまとめて返す)。 */
void mouse_inject(int dx, int dy, int buttons);

/* たまったホイール量を取り出して 0 に戻す。正 = 奥へ
 * (上へ) 回した量、負 = 手前へ (下へ) 回した量。
 * ホイールだけ動いた場合も mouse_poll は変化ありを返す。 */
int mouse_poll_wheel(void);

/* 別の入力源 (USB HID のホイール等) からホイール量を
 * 合流させる。向きは mouse_poll_wheel と同じ。 */
void mouse_inject_wheel(int dz);

/* ホイールが使えるかどうか (mouse_init の後で有効)。 */
int mouse_wheel_present(void);

/* 画面の大きさを教える (クランプ用)。デスクトップが呼ぶ。 */
void mouse_set_bounds(int width, int height);
/* カーソルの初期位置を置く。デスクトップが呼ぶ。 */
void mouse_set_position(int x, int y);

/* 現在のカーソル位置を読む。 */
void mouse_position(int *x, int *y);

/* カーソル速度 (%、25-400)。カーソル位置の移動と
 * mouse_poll が返す移動量の両方に適用される。
 * 既定は 100。 */
void mouse_set_speed(int percent);

/* ポインター加速度 (97/110)。1 で有効: 大きい動き
 * ほど倍率が上がる (ptrassistcore の曲線)。0 の
 * ときは従来と完全に同じ動き。既定は 0。 */
void mouse_set_accel(int on);

/* 3 バイトのパケットを解析する。成功したら 0 を返し、dx と dy
 * に移動量 (画面向き)、buttons にボタン状態を入れる。
 * 先頭バイトの bit3 が立っていなければ -1 (同期ずれ)。 */
int mouse_parse_packet(const uint8_t *pkt, int *dx, int *dy,
                       int *buttons);

/* ホイール付きの 4 バイトパケットを解析する。dz には
 * ホイール量 (奥へ回す = 正) を入れる。4 バイト目の
 * 下位 4 ビットが符号付きの Z で、上位ビット (機器 ID 4
 * の追加ボタン等) は無視する。 */
int mouse_parse_wheel_packet(const uint8_t *pkt, int *dx, int *dy,
                             int *buttons, int *dz);

/* 位置に移動量を足して画面内に収める。 */
void mouse_clamp_move(int *x, int *y, int dx, int dy, int width,
                      int height);

#endif /* PRISM_MOUSE_H */
