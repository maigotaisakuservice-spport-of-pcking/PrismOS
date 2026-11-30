/* PrismOS — ML-KEM 鍵交換プロトコル (shell/kex.h の実装)
 *
 * 検証済み ML-KEM-768 プリミティブの上に載せた手順。
 * セッション鍵と確認タグの導出には SHA3-256 (増分吸収)
 * を使う。失敗時は秘密情報をすべてゼロ消去して中断する。
 */
#include "kex.h"

#include <string.h>

#include "sha3.h"

#define KEX_TYPE_EK 1
#define KEX_TYPE_CT 2
#define KEX_TYPE_CONFIRM 3

static const char KEX_LABEL[] = "PrismOS KEX v1";
static const char KEX_CONFIRM_LABEL[] = "PrismOS KEX confirm v1";

void kex_wipe(void *p, size_t n) {
    volatile uint8_t *v = (volatile uint8_t *)p;
    for (size_t i = 0; i < n; i++) {
        v[i] = 0;
    }
}

void kex_session_clear(kex_session *s) {
    if (s == NULL) {
        return;
    }
    kex_wipe(s->key, sizeof(s->key));
    s->valid = 0;
}

/* ヘッダを書く。本体長は種別ごとに固定。 */
static void kex_write_header(uint8_t *msg, uint8_t type, size_t body_len) {
    msg[0] = 'P';
    msg[1] = 'K';
    msg[2] = 'E';
    msg[3] = 'X';
    msg[4] = KEX_VERSION;
    msg[5] = type;
    msg[6] = (uint8_t)((body_len >> 8) & 0xff);
    msg[7] = (uint8_t)(body_len & 0xff);
}

/* ヘッダを検証する。種別と本体長が期待どおりなら 0。 */
static int kex_check_header(const uint8_t *msg, size_t msg_len,
                            uint8_t type, size_t body_len) {
    if (msg_len != KEX_HDR_LEN + body_len) {
        return KEX_ERR_FORMAT;
    }
    if (msg[0] != 'P' || msg[1] != 'K' || msg[2] != 'E' ||
        msg[3] != 'X' || msg[4] != KEX_VERSION || msg[5] != type) {
        return KEX_ERR_FORMAT;
    }
    size_t got = ((size_t)msg[6] << 8) | (size_t)msg[7];
    if (got != body_len) {
        return KEX_ERR_FORMAT;
    }
    return KEX_OK;
}

/* セッション鍵: SHA3-256(label || ss || ek || ct)。 */
static void kex_derive(const uint8_t ss[MLKEM_SS_LEN],
                       const uint8_t *ek, const uint8_t *ct,
                       uint8_t key[KEX_SESSION_KEY_LEN]) {
    shake_ctx c;
    shake256_init(&c);
    shake_absorb(&c, (const uint8_t *)KEX_LABEL, sizeof(KEX_LABEL) - 1);
    shake_absorb(&c, ss, MLKEM_SS_LEN);
    shake_absorb(&c, ek, MLKEM768_EK_LEN);
    shake_absorb(&c, ct, MLKEM768_CT_LEN);
    shake_finalize(&c, 0x06);
    shake_squeeze(&c, key, KEX_SESSION_KEY_LEN);
}

/* 確認タグ: SHA3-256(label || key || ek || ct) の先頭 16 バイト。 */
static void kex_confirm_tag(const uint8_t key[KEX_SESSION_KEY_LEN],
                            const uint8_t *ek, const uint8_t *ct,
                            uint8_t tag[KEX_CONFIRM_LEN]) {
    uint8_t full[32];
    shake_ctx c;
    shake256_init(&c);
    shake_absorb(&c, (const uint8_t *)KEX_CONFIRM_LABEL,
                 sizeof(KEX_CONFIRM_LABEL) - 1);
    shake_absorb(&c, key, KEX_SESSION_KEY_LEN);
    shake_absorb(&c, ek, MLKEM768_EK_LEN);
    shake_absorb(&c, ct, MLKEM768_CT_LEN);
    shake_finalize(&c, 0x06);
    shake_squeeze(&c, full, sizeof(full));
    memcpy(tag, full, KEX_CONFIRM_LEN);
    kex_wipe(full, sizeof(full));
}

int kex_responder_start(kex_responder_state *st, kex_rng_fn rng,
                        void *rng_ctx, uint8_t *msg, size_t *msg_len) {
    if (st == NULL || rng == NULL || msg == NULL || msg_len == NULL) {
        return KEX_ERR_ARG;
    }
    uint8_t d[32];
    uint8_t z[32];
    rng(rng_ctx, d, sizeof(d));
    rng(rng_ctx, z, sizeof(z));
    int rc = mlkem768_keygen(d, z, st->ek, st->dk);
    kex_wipe(d, sizeof(d));
    kex_wipe(z, sizeof(z));
    if (rc != 0) {
        kex_wipe(st->dk, sizeof(st->dk));
        st->started = 0;
        return KEX_ERR_CRYPTO;
    }
    st->started = 1;
    kex_write_header(msg, KEX_TYPE_EK, MLKEM768_EK_LEN);
    memcpy(msg + KEX_HDR_LEN, st->ek, MLKEM768_EK_LEN);
    *msg_len = KEX_EK_MSG_LEN;
    return KEX_OK;
}

int kex_initiator_respond(kex_initiator_state *st, kex_rng_fn rng,
                          void *rng_ctx, const uint8_t *msg,
                          size_t msg_len, uint8_t *ct_msg,
                          size_t *ct_msg_len, uint8_t *confirm_msg,
                          size_t *confirm_msg_len, kex_session *s) {
    if (st == NULL || rng == NULL || msg == NULL || ct_msg == NULL ||
        ct_msg_len == NULL || confirm_msg == NULL ||
        confirm_msg_len == NULL || s == NULL) {
        return KEX_ERR_ARG;
    }
    kex_session_clear(s);
    if (kex_check_header(msg, msg_len, KEX_TYPE_EK,
                         MLKEM768_EK_LEN) != KEX_OK) {
        return KEX_ERR_FORMAT;
    }
    memcpy(st->ek, msg + KEX_HDR_LEN, MLKEM768_EK_LEN);
    uint8_t m[32];
    uint8_t ss[MLKEM_SS_LEN];
    rng(rng_ctx, m, sizeof(m));
    int rc = mlkem768_encaps(st->ek, m, st->ct, ss);
    kex_wipe(m, sizeof(m));
    if (rc != 0) {
        kex_wipe(ss, sizeof(ss));
        return KEX_ERR_CRYPTO;
    }
    kex_derive(ss, st->ek, st->ct, s->key);
    kex_wipe(ss, sizeof(ss));
    uint8_t tag[KEX_CONFIRM_LEN];
    kex_confirm_tag(s->key, st->ek, st->ct, tag);
    kex_write_header(ct_msg, KEX_TYPE_CT, MLKEM768_CT_LEN);
    memcpy(ct_msg + KEX_HDR_LEN, st->ct, MLKEM768_CT_LEN);
    *ct_msg_len = KEX_CT_MSG_LEN;
    kex_write_header(confirm_msg, KEX_TYPE_CONFIRM, KEX_CONFIRM_LEN);
    memcpy(confirm_msg + KEX_HDR_LEN, tag, KEX_CONFIRM_LEN);
    *confirm_msg_len = KEX_CONFIRM_MSG_LEN;
    kex_wipe(tag, sizeof(tag));
    s->valid = 1;
    return KEX_OK;
}

int kex_responder_finish(kex_responder_state *st, const uint8_t *ct_msg,
                         size_t ct_msg_len, const uint8_t *confirm_msg,
                         size_t confirm_msg_len, kex_session *s) {
    if (st == NULL || ct_msg == NULL || confirm_msg == NULL ||
        s == NULL) {
        return KEX_ERR_ARG;
    }
    kex_session_clear(s);
    int rc = KEX_OK;
    uint8_t ss[MLKEM_SS_LEN];
    memset(ss, 0, sizeof(ss));
    if (!st->started) {
        rc = KEX_ERR_ARG;
        goto out;
    }
    if (kex_check_header(ct_msg, ct_msg_len, KEX_TYPE_CT,
                         MLKEM768_CT_LEN) != KEX_OK ||
        kex_check_header(confirm_msg, confirm_msg_len,
                         KEX_TYPE_CONFIRM, KEX_CONFIRM_LEN) != KEX_OK) {
        rc = KEX_ERR_FORMAT;
        goto out;
    }
    memcpy(st->ct, ct_msg + KEX_HDR_LEN, MLKEM768_CT_LEN);
    if (mlkem768_decaps(st->dk, st->ct, ss) != 0) {
        rc = KEX_ERR_CRYPTO;
        goto out;
    }
    kex_derive(ss, st->ek, st->ct, s->key);
    {
        uint8_t want[KEX_CONFIRM_LEN];
        kex_confirm_tag(s->key, st->ek, st->ct, want);
        uint8_t diff = 0;
        for (int i = 0; i < KEX_CONFIRM_LEN; i++) {
            diff |= (uint8_t)(want[i] ^
                              confirm_msg[KEX_HDR_LEN + i]);
        }
        kex_wipe(want, sizeof(want));
        if (diff != 0) {
            rc = KEX_ERR_CONFIRM;
            goto out;
        }
    }
    s->valid = 1;
out:
    if (rc != KEX_OK) {
        kex_session_clear(s);
    }
    kex_wipe(ss, sizeof(ss));
    kex_wipe(st->dk, sizeof(st->dk));
    kex_wipe(st->ct, sizeof(st->ct));
    st->started = 0;
    return rc;
}

/* --- 搬送層ラッパ --- */

static int kex_send_msg(const kex_transport *t, const uint8_t *msg,
                        size_t n) {
    if (t->send_all(t->ctx, msg, n) != 0) {
        return KEX_ERR_TRANSPORT;
    }
    return KEX_OK;
}

static int kex_recv_msg(const kex_transport *t, uint8_t *msg,
                        size_t cap, size_t *msg_len) {
    if (t->recv_exact(t->ctx, msg, KEX_HDR_LEN) != 0) {
        return KEX_ERR_TRANSPORT;
    }
    size_t body = ((size_t)msg[6] << 8) | (size_t)msg[7];
    if (body + KEX_HDR_LEN > cap) {
        return KEX_ERR_FORMAT;
    }
    if (t->recv_exact(t->ctx, msg + KEX_HDR_LEN, body) != 0) {
        return KEX_ERR_TRANSPORT;
    }
    *msg_len = KEX_HDR_LEN + body;
    return KEX_OK;
}

int kex_handshake_initiator(const kex_transport *t, kex_rng_fn rng,
                            void *rng_ctx, kex_session *s) {
    if (t == NULL || t->send_all == NULL || t->recv_exact == NULL ||
        rng == NULL || s == NULL) {
        return KEX_ERR_ARG;
    }
    kex_session_clear(s);
    static uint8_t ek_msg[KEX_EK_MSG_LEN];
    static uint8_t ct_msg[KEX_CT_MSG_LEN];
    static uint8_t confirm_msg[KEX_CONFIRM_MSG_LEN];
    static kex_initiator_state st;
    size_t n = 0;
    int rc = kex_recv_msg(t, ek_msg, sizeof(ek_msg), &n);
    if (rc != KEX_OK) {
        return rc;
    }
    size_t ct_len = 0;
    size_t confirm_len = 0;
    rc = kex_initiator_respond(&st, rng, rng_ctx, ek_msg, n, ct_msg,
                               &ct_len, confirm_msg, &confirm_len, s);
    kex_wipe(ek_msg, sizeof(ek_msg));
    if (rc != KEX_OK) {
        kex_session_clear(s);
        return rc;
    }
    rc = kex_send_msg(t, ct_msg, ct_len);
    if (rc == KEX_OK) {
        rc = kex_send_msg(t, confirm_msg, confirm_len);
    }
    kex_wipe(ct_msg, sizeof(ct_msg));
    kex_wipe(confirm_msg, sizeof(confirm_msg));
    if (rc != KEX_OK) {
        kex_session_clear(s);
    }
    return rc;
}

int kex_handshake_responder(const kex_transport *t, kex_rng_fn rng,
                            void *rng_ctx, kex_session *s) {
    if (t == NULL || t->send_all == NULL || t->recv_exact == NULL ||
        rng == NULL || s == NULL) {
        return KEX_ERR_ARG;
    }
    kex_session_clear(s);
    static uint8_t ek_msg[KEX_EK_MSG_LEN];
    static uint8_t ct_msg[KEX_CT_MSG_LEN];
    static uint8_t confirm_msg[KEX_CONFIRM_MSG_LEN];
    static kex_responder_state st;
    size_t ek_len = 0;
    int rc = kex_responder_start(&st, rng, rng_ctx, ek_msg, &ek_len);
    if (rc != KEX_OK) {
        return rc;
    }
    rc = kex_send_msg(t, ek_msg, ek_len);
    kex_wipe(ek_msg, sizeof(ek_msg));
    if (rc != KEX_OK) {
        kex_wipe(st.dk, sizeof(st.dk));
        st.started = 0;
        return rc;
    }
    size_t ct_len = 0;
    size_t confirm_len = 0;
    rc = kex_recv_msg(t, ct_msg, sizeof(ct_msg), &ct_len);
    if (rc == KEX_OK) {
        rc = kex_recv_msg(t, confirm_msg, sizeof(confirm_msg),
                          &confirm_len);
    }
    if (rc != KEX_OK) {
        kex_wipe(st.dk, sizeof(st.dk));
        st.started = 0;
        return rc;
    }
    rc = kex_responder_finish(&st, ct_msg, ct_len, confirm_msg,
                              confirm_len, s);
    kex_wipe(ct_msg, sizeof(ct_msg));
    kex_wipe(confirm_msg, sizeof(confirm_msg));
    return rc;
}
