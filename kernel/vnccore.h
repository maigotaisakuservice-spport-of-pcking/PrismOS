/* PrismOS - リモートデスクトップ (VNC / RFB) の純粋ロジック。
 *
 * RFB 3.8 のメッセージ組み立て・解析、VNC 認証
 * (DES チャレンジ応答)、キーシンボル変換、接続先
 * 文字列の解析だけを持つ。通信と描画はシェル側
 * (desktop.c) が行う。浮動小数点は使わない。
 *
 * 対応範囲 (画面にも明記する):
 * - セキュリティ種別: None (1) と VNC Authentication (2)
 * - ピクセル形式: 32bpp true-colour (depth 24、
 *   赤16/緑8/青0 シフト) を要求する
 * - エンコーディング: Raw (0) と CopyRect (1) のみ
 * - サーバーメッセージ: FramebufferUpdate (0)、
 *   Bell (2)、ServerCutText (3) を読み捨てる
 */
#ifndef PRISM_VNCCORE_H
#define PRISM_VNCCORE_H

#include <stddef.h>
#include <stdint.h>

/* 保存するフレームバッファの上限。これを超える
 * リモート画面は左上から切り取って表示する。 */
#define VNC_MAX_W 1024
#define VNC_MAX_H 768

/* 接続先 "host" / "host:port" / "host:display" を
 * 解析する。display は 0..99 のとき 5900+display、
 * それ以外はポート番号そのもの。ポート省略時は
 * 5900。成功 0、失敗 -1。host_out は NUL 終端。 */
int vnc_parse_target(const char *text, char *host_out,
                     size_t host_cap, uint16_t *port_out);

/* サーバーの "RFB 003.008\n" を解析して版を返す。
 * 成功 0。3.3/3.7/3.8 以外も major/minor を返すが、
 * 呼び出し側で使えるか判断する。 */
int vnc_parse_version(const uint8_t *buf, size_t len,
                      int *major, int *minor);

/* セキュリティ種別一覧から使えるものを選ぶ。
 * VNC 認証 (2) を優先し、無ければ None (1)。
 * どちらも無ければ -1。 */
int vnc_choose_security(const uint8_t *types, size_t count);

/* DES 1 ブロック暗号化 (標準の鍵そのまま)。 */
void vnc_des_encrypt(const uint8_t key[8],
                     const uint8_t in[8], uint8_t out[8]);

/* VNC 認証の応答: パスワード (最大 8 文字、不足は
 * 0 埋め) の各バイトをビット反転して DES 鍵にし、
 * 16 バイトのチャレンジを暗号化する。 */
void vnc_auth_response(const char *password,
                       const uint8_t challenge[16],
                       uint8_t response[16]);

/* ---- クライアントメッセージ組み立て ---- */
/* SetPixelFormat (32bpp)。戻り値は長さ (20)。 */
size_t vnc_build_set_pixel_format(uint8_t *out);
/* SetEncodings (Raw + CopyRect)。戻り値は長さ (12)。 */
size_t vnc_build_set_encodings(uint8_t *out);
/* FramebufferUpdateRequest。戻り値は長さ (10)。 */
size_t vnc_build_update_request(uint8_t *out, int incremental,
                                uint16_t x, uint16_t y,
                                uint16_t w, uint16_t h);
/* KeyEvent。戻り値は長さ (8)。 */
size_t vnc_build_key_event(uint8_t *out, int down,
                           uint32_t keysym);
/* PointerEvent。戻り値は長さ (6)。 */
size_t vnc_build_pointer_event(uint8_t *out, uint8_t mask,
                               uint16_t x, uint16_t y);

/* PrismOS のキーコード (keyboard.h の PRISM_KEY_* と
 * ASCII) を X11 キーシンボルへ変換する。対応が
 * 無ければ 0。 */
uint32_t vnc_keysym_for(int prism_key);

/* 表示領域 (dw x dh) 内の座標をリモート画面
 * (rw x rh) の座標へ写す。範囲外は端に寄せる。 */
void vnc_map_point(int dx, int dy, int dw, int dh,
                   int rw, int rh, int *rx, int *ry);

/* Raw 矩形のピクセル (B,G,R,x の 4 バイト) を
 * 0xRRGGBB へ変換する。 */
uint32_t vnc_pixel_rgb(const uint8_t px[4]);

#endif
