/* PrismOS — ML-KEM 鍵交換プロトコル (本番通信用)
 *
 * 検証済みの ML-KEM-768 プリミティブ (shell/mlkem.c) の上に
 * 載せた、2 者間の鍵交換の手順。プリミティブ自体は置き換え
 * ない。浮動小数点も動的確保も使わない。カーネルとホスト
 * テストで同じソースを使う。
 *
 * 手順 (3 メッセージ):
 *   1. 応答側 -> 開始側: EK メッセージ (カプセル化鍵 1184 バイト)
 *   2. 開始側 -> 応答側: CT メッセージ (暗号文 1088 バイト)
 *   3. 開始側 -> 応答側: CONFIRM メッセージ (確認タグ 16 バイト)
 * セッション鍵は両端で
 *   SHA3-256("PrismOS KEX v1" || ss || ek || ct)
 * として導出する (転送内容に結び付ける)。確認タグは
 *   SHA3-256("PrismOS KEX confirm v1" || 鍵 || ek || ct)
 * の先頭 16 バイトで、応答側が定数時間で照合する。一致
 * しなければ鍵交換は失敗として中断する。
 *
 * ワイヤ形式: 8 バイトヘッダ + 本体。
 *   'P' 'K' 'E' 'X' | 版 (1) | 種別 | 本体長 (BE 2 バイト)
 *   種別: 1 = EK, 2 = CT, 3 = CONFIRM。本体長は種別ごとに
 *   固定で、それ以外は形式エラーとして拒否する。
 *
 * 失敗時の扱い (重要): 形式エラー・搬送エラー・確認タグ
 * 不一致・暗号処理の失敗はすべてエラーとして中断し、
 * 共有秘密・秘密鍵・導出済みセッション鍵はすべてゼロ消去
 * する。失敗した交換の鍵が残ることはない (kex_session の
 * valid は 0 で key はゼロ)。改ざんされた暗号文に対しては
 * ML-KEM の暗黙の拒否により相手と違う共有秘密になり、
 * 確認タグが一致しないため検出できる。
 *
 * 乱数は呼び出し側が kex_rng_fn で渡す (カーネルは
 * entropy_bytes、テストは決定的な生成器)。状態は呼び出し
 * 側が保持する構造体に置き、大きな鍵素材はそちらに持つ。
 * 同時実行は想定しない (片方の交換が終わるまで次を始め
 * ないこと)。
 */
#ifndef PRISM_KEX_H
#define PRISM_KEX_H

#include <stddef.h>
#include <stdint.h>

#include "mlkem.h"

#define KEX_VERSION 1
#define KEX_HDR_LEN 8
#define KEX_EK_MSG_LEN (KEX_HDR_LEN + MLKEM768_EK_LEN)
#define KEX_CT_MSG_LEN (KEX_HDR_LEN + MLKEM768_CT_LEN)
#define KEX_CONFIRM_LEN 16
#define KEX_CONFIRM_MSG_LEN (KEX_HDR_LEN + KEX_CONFIRM_LEN)
#define KEX_SESSION_KEY_LEN 32

#define KEX_OK 0
#define KEX_ERR_ARG (-1)       /* 引数が不正 */
#define KEX_ERR_TRANSPORT (-2) /* 搬送層の送受信に失敗 */
#define KEX_ERR_FORMAT (-3)    /* ヘッダ・長さ・種別が不正 */
#define KEX_ERR_CONFIRM (-4)   /* 確認タグが一致しない */
#define KEX_ERR_CRYPTO (-5)    /* ML-KEM 処理が失敗 */

/* 乱数源。out に n バイト書く。 */
typedef void (*kex_rng_fn)(void *ctx, uint8_t *out, size_t n);

/* 確立したセッション。valid != 0 のときだけ key を使う。 */
typedef struct {
    uint8_t key[KEX_SESSION_KEY_LEN];
    int valid;
} kex_session;

/* 応答側の状態。start から finish まで保持する。
 * dk は秘密情報: finish (成功・失敗とも) でゼロ消去する。 */
typedef struct {
    uint8_t dk[MLKEM768_DK_LEN];
    uint8_t ek[MLKEM768_EK_LEN];
    uint8_t ct[MLKEM768_CT_LEN];
    int started;
} kex_responder_state;

/* 開始側の状態。respond の間だけ使う。 */
typedef struct {
    uint8_t ek[MLKEM768_EK_LEN];
    uint8_t ct[MLKEM768_CT_LEN];
} kex_initiator_state;

/* 秘密情報をゼロ消去する (最適化で消えないようにする)。 */
void kex_wipe(void *p, size_t n);

/* セッションを無効化し、鍵をゼロ消去する。 */
void kex_session_clear(kex_session *s);

/* --- メッセージ単位の手順 (搬送に依存しない中核) --- */

/* 応答側: 鍵対を作り、EK メッセージを msg に書く。
 * msg は KEX_EK_MSG_LEN バイトの領域。 */
int kex_responder_start(kex_responder_state *st, kex_rng_fn rng,
                        void *rng_ctx, uint8_t *msg, size_t *msg_len);

/* 開始側: EK メッセージを受け、カプセル化して CT メッセージと
 * CONFIRM メッセージを作り、セッション鍵を s に確立する。
 * 失敗したら s は無効化され鍵は残らない。 */
int kex_initiator_respond(kex_initiator_state *st, kex_rng_fn rng,
                          void *rng_ctx, const uint8_t *msg,
                          size_t msg_len, uint8_t *ct_msg,
                          size_t *ct_msg_len, uint8_t *confirm_msg,
                          size_t *confirm_msg_len, kex_session *s);

/* 応答側: CT メッセージと CONFIRM メッセージを受け、確認タグが
 * 一致すればセッション鍵を s に確立する。不一致・形式エラー
 * なら s は無効のままで、秘密情報はゼロ消去する。 */
int kex_responder_finish(kex_responder_state *st, const uint8_t *ct_msg,
                         size_t ct_msg_len, const uint8_t *confirm_msg,
                         size_t confirm_msg_len, kex_session *s);

/* --- 搬送層ラッパ (本番通信のバイト列の上で blocking に行う) --- */

/* 搬送層: send_all は全バイト送れたら 0、recv_exact は
 * 全バイト受け取れたら 0 を返す。 */
typedef struct {
    void *ctx;
    int (*send_all)(void *ctx, const uint8_t *buf, size_t n);
    int (*recv_exact)(void *ctx, uint8_t *buf, size_t n);
} kex_transport;

/* 開始側として鍵交換を行う。成功したら s が有効になる。 */
int kex_handshake_initiator(const kex_transport *t, kex_rng_fn rng,
                            void *rng_ctx, kex_session *s);

/* 応答側として鍵交換を行う。成功したら s が有効になる。 */
int kex_handshake_responder(const kex_transport *t, kex_rng_fn rng,
                            void *rng_ctx, kex_session *s);

#endif /* PRISM_KEX_H */
