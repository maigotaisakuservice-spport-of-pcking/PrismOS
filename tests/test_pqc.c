/* PrismOS — 耐量子暗号のホストテスト (SHA3/SHAKE、ML-KEM、ML-DSA)。
 * 期待値は公開の参照実装で確かめたもの: ML-KEM-768/1024 と
 * ML-DSA は Python の cryptography ライブラリ (FIPS 203/204)、
 * ML-KEM-512 は同ライブラリに無いため PQClean (pqcrypto) を
 * 参照実装にして双方向のベクトルで照合する
 * (scripts/pq-kat512.py が生成時に相互検証済み)。
 * メッセージは 16 進文字列で入っているため、復号してから使う。 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "sha3.h"
#include "mlkem.h"
#include "mldsa.h"
#include "kex.h"
#include "pq_vectors.h"
#include "pq_vectors_512.h"

#include <unistd.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>

/* -I shell があると <string.h> がカーネルのものになるため、
 * memcmp は使わず自前で比べる。 */
static int bytes_eq(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

static int hexval(int c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int hex_eq(const uint8_t *got, const char *want_hex, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int hi = hexval((unsigned char)want_hex[i * 2]);
        int lo = hexval((unsigned char)want_hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return 0;
        }
        if (got[i] != (uint8_t)(hi * 16 + lo)) {
            return 0;
        }
    }
    return 1;
}

static size_t unhex(const char *h, uint8_t *out) {
    size_t n = strlen(h) / 2;
    for (size_t i = 0; i < n; i++) {
        out[i] = (uint8_t)(hexval((unsigned char)h[i * 2]) * 16 +
                           hexval((unsigned char)h[i * 2 + 1]));
    }
    return n;
}

/* KEX テスト用の決定的乱数源 (xorshift32)。 */
static void test_rng(void *ctx, uint8_t *out, size_t n) {
    uint32_t *st = (uint32_t *)ctx;
    for (size_t i = 0; i < n; i++) {
        uint32_t x = *st;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        *st = x;
        out[i] = (uint8_t)(x & 0xff);
    }
}

/* KEX テスト用の搬送層 (ソケット fd への全量送受信)。 */
static int sock_send_all(void *ctx, const uint8_t *buf, size_t n) {
    int fd = *(int *)ctx;
    size_t sent = 0;
    while (sent < n) {
        ssize_t w = write(fd, buf + sent, n - sent);
        if (w <= 0) {
            return -1;
        }
        sent += (size_t)w;
    }
    return 0;
}

static int sock_recv_exact(void *ctx, uint8_t *buf, size_t n) {
    int fd = *(int *)ctx;
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, buf + got, n - got);
        if (r <= 0) {
            return -1;
        }
        got += (size_t)r;
    }
    return 0;
}

int main(void) {
    uint8_t msg[64];
    uint8_t out32[32];
    uint8_t out64[64];
    size_t msglen;

    /* ---- SHA3/SHAKE (3 メッセージ) ---- */
    msglen = unhex(PQ_SHA_MSG0, msg);
    sha3_256(msg, msglen, out32);
    check(hex_eq(out32, PQ_SHA3_256_0, 32), "sha3-256 empty");
    sha3_512(msg, msglen, out64);
    check(hex_eq(out64, PQ_SHA3_512_0, 64), "sha3-512 empty");
    shake128_once(msg, msglen, out64, 64);
    check(hex_eq(out64, PQ_SHAKE128_0, 64), "shake128 empty");
    shake256_once(msg, msglen, out64, 64);
    check(hex_eq(out64, PQ_SHAKE256_0, 64), "shake256 empty");

    msglen = unhex(PQ_SHA_MSG1, msg);
    sha3_256(msg, msglen, out32);
    check(hex_eq(out32, PQ_SHA3_256_1, 32), "sha3-256 abc");
    sha3_512(msg, msglen, out64);
    check(hex_eq(out64, PQ_SHA3_512_1, 64), "sha3-512 abc");
    shake128_once(msg, msglen, out64, 64);
    check(hex_eq(out64, PQ_SHAKE128_1, 64), "shake128 abc");
    shake256_once(msg, msglen, out64, 64);
    check(hex_eq(out64, PQ_SHAKE256_1, 64), "shake256 abc");

    msglen = unhex(PQ_SHA_MSG2, msg);
    sha3_256(msg, msglen, out32);
    check(hex_eq(out32, PQ_SHA3_256_2, 32), "sha3-256 50 bytes");
    sha3_512(msg, msglen, out64);
    check(hex_eq(out64, PQ_SHA3_512_2, 64), "sha3-512 50 bytes");
    shake128_once(msg, msglen, out64, 64);
    check(hex_eq(out64, PQ_SHAKE128_2, 64), "shake128 50 bytes");
    shake256_once(msg, msglen, out64, 64);
    check(hex_eq(out64, PQ_SHAKE256_2, 64), "shake256 50 bytes");

    /* ---- ML-KEM-768 (公開ベクトルと一致) ---- */
    {
        uint8_t ek[MLKEM768_EK_LEN];
        uint8_t dk[MLKEM768_DK_LEN];
        uint8_t ss[MLKEM_SS_LEN];
        mlkem768_keygen(PQ_KEM768_SEED, PQ_KEM768_SEED + 32, ek, dk);
        check(bytes_eq(ek, PQ_KEM768_PK, MLKEM768_EK_LEN),
              "mlkem768 keygen ek");
        mlkem768_decaps(dk, PQ_KEM768_CT, ss);
        check(bytes_eq(ss, PQ_KEM768_SS, MLKEM_SS_LEN),
              "mlkem768 decaps known ct");
        /* 自分でカプセル化したものを復号すると同じ共有鍵になる。 */
        uint8_t ct[MLKEM768_CT_LEN];
        uint8_t ss2[MLKEM_SS_LEN];
        uint8_t m[32];
        memset(m, 0x37, 32);
        mlkem768_encaps(ek, m, ct, ss);
        mlkem768_decaps(dk, ct, ss2);
        check(bytes_eq(ss, ss2, MLKEM_SS_LEN),
              "mlkem768 encaps/decaps round-trip");
        /* 改ざんしたカプセル化は別の共有鍵になる (暗黙の拒否)。 */
        ct[0] ^= 1;
        mlkem768_decaps(dk, ct, ss2);
        check(!bytes_eq(ss, ss2, MLKEM_SS_LEN),
              "mlkem768 tampered ct changes ss");
    }

    /* ---- ML-KEM-1024 (公開ベクトルと一致) ---- */
    {
        uint8_t ek[MLKEM1024_EK_LEN];
        uint8_t dk[MLKEM1024_DK_LEN];
        uint8_t ss[MLKEM_SS_LEN];
        mlkem1024_keygen(PQ_KEM1024_SEED, PQ_KEM1024_SEED + 32, ek, dk);
        check(bytes_eq(ek, PQ_KEM1024_PK, MLKEM1024_EK_LEN),
              "mlkem1024 keygen ek");
        mlkem1024_decaps(dk, PQ_KEM1024_CT, ss);
        check(bytes_eq(ss, PQ_KEM1024_SS, MLKEM_SS_LEN),
              "mlkem1024 decaps known ct");
        uint8_t ct[MLKEM1024_CT_LEN];
        uint8_t ss2[MLKEM_SS_LEN];
        uint8_t m[32];
        memset(m, 0x5b, 32);
        mlkem1024_encaps(ek, m, ct, ss);
        mlkem1024_decaps(dk, ct, ss2);
        check(bytes_eq(ss, ss2, MLKEM_SS_LEN),
              "mlkem1024 encaps/decaps round-trip");
        ct[100] ^= 0x40;
        mlkem1024_decaps(dk, ct, ss2);
        check(!bytes_eq(ss, ss2, MLKEM_SS_LEN),
              "mlkem1024 tampered ct changes ss");
    }

    /* ---- ML-KEM-512 (PQClean 参照ベクトルで双方向照合) ---- */
    {
        uint8_t ss[MLKEM_SS_LEN];
        uint8_t ct[MLKEM512_CT_LEN];
        /* 参照実装の鍵対・暗号文で decaps が一致する。 */
        mlkem512_decaps(PQ_KEM512_SK, PQ_KEM512_CT_REF, ss);
        check(bytes_eq(ss, PQ_KEM512_SS_REF, MLKEM_SS_LEN),
              "mlkem512 decaps matches PQClean vector");
        /* 固定 m での encaps が、参照実装と相互検証済みの
         * 暗号文・共有鍵と一致する。 */
        mlkem512_encaps(PQ_KEM512_PK, PQ_KEM512_M, ct, ss);
        check(bytes_eq(ct, PQ_KEM512_CT_C, MLKEM512_CT_LEN),
              "mlkem512 encaps matches cross-checked vector");
        check(bytes_eq(ss, PQ_KEM512_SS_C, MLKEM_SS_LEN),
              "mlkem512 encaps ss matches");
    }

    /* ---- ML-KEM-512 (一貫性と改ざん検出) ---- */
    {
        uint8_t d[32];
        uint8_t z[32];
        uint8_t ek[MLKEM512_EK_LEN];
        uint8_t dk[MLKEM512_DK_LEN];
        uint8_t ct[MLKEM512_CT_LEN];
        uint8_t ss[MLKEM_SS_LEN];
        uint8_t ss2[MLKEM_SS_LEN];
        uint8_t m[32];
        memset(d, 0x11, 32);
        memset(z, 0x22, 32);
        memset(m, 0x33, 32);
        mlkem512_keygen(d, z, ek, dk);
        mlkem512_encaps(ek, m, ct, ss);
        mlkem512_decaps(dk, ct, ss2);
        check(bytes_eq(ss, ss2, MLKEM_SS_LEN),
              "mlkem512 encaps/decaps round-trip");
        ct[0] ^= 1;
        mlkem512_decaps(dk, ct, ss2);
        check(!bytes_eq(ss, ss2, MLKEM_SS_LEN),
              "mlkem512 tampered ct changes ss");
        /* 同じ種からは同じ鍵ができる (決定的)。 */
        uint8_t ek2[MLKEM512_EK_LEN];
        uint8_t dk2[MLKEM512_DK_LEN];
        mlkem512_keygen(d, z, ek2, dk2);
        check(bytes_eq(ek, ek2, MLKEM512_EK_LEN),
              "mlkem512 keygen deterministic");
    }

    /* ---- ML-DSA-44 (公開ベクトル 3 件) ---- */
    {
        const uint8_t *seeds[3] = {PQ_DSA0_SK, PQ_DSA1_SK, PQ_DSA2_SK};
        const uint8_t *pks[3] = {PQ_DSA0_PK, PQ_DSA1_PK, PQ_DSA2_PK};
        const uint8_t *sigs[3] = {PQ_DSA0_SIG, PQ_DSA1_SIG, PQ_DSA2_SIG};
        const char *msgs[3] = {PQ_DSA0_MSG, PQ_DSA1_MSG, PQ_DSA2_MSG};
        for (int v = 0; v < 3; v++) {
            uint8_t pk[MLDSA44_PK_LEN];
            uint8_t sk[MLDSA44_SK_LEN];
            uint8_t mbuf[64];
            size_t mlen = unhex(msgs[v], mbuf);
            mldsa44_keygen_from_seed(seeds[v], pk, sk);
            check(bytes_eq(pk, pks[v], MLDSA44_PK_LEN),
                  "mldsa44 keygen pk");
            check(mldsa44_verify(pks[v], mbuf, mlen, sigs[v]) == 0,
                  "mldsa44 verify library sig");
            uint8_t bad[MLDSA44_SIG_LEN];
            memcpy(bad, sigs[v], MLDSA44_SIG_LEN);
            bad[100] ^= 1;
            check(mldsa44_verify(pks[v], mbuf, mlen, bad) != 0,
                  "mldsa44 tampered sig rejected");
            if (mlen > 0) {
                uint8_t badm[64];
                memcpy(badm, mbuf, mlen);
                badm[0] ^= 1;
                check(mldsa44_verify(pks[v], badm, mlen, sigs[v]) != 0,
                      "mldsa44 tampered msg rejected");
            }
        }
    }

    /* ---- ML-DSA-44 (自分で署名して検証) ---- */
    {
        uint8_t seed[32];
        uint8_t pk[MLDSA44_PK_LEN];
        uint8_t sk[MLDSA44_SK_LEN];
        uint8_t sig[MLDSA44_SIG_LEN];
        memset(seed, 0x5a, 32);
        mldsa44_keygen_from_seed(seed, pk, sk);
        const char *m = "PrismOS update 0.3.0";
        size_t mlen = strlen(m);
        mldsa44_sign(sk, (const uint8_t *)m, mlen, sig);
        check(mldsa44_verify(pk, (const uint8_t *)m, mlen, sig) == 0,
              "mldsa44 self sign/verify");
        uint8_t bad[MLDSA44_SIG_LEN];
        memcpy(bad, sig, MLDSA44_SIG_LEN);
        bad[200] ^= 1;
        check(mldsa44_verify(pk, (const uint8_t *)m, mlen, bad) != 0,
              "mldsa44 self tampered sig rejected");
        /* 空メッセージも署名・検証できる。 */
        mldsa44_sign(sk, (const uint8_t *)"", 0, sig);
        check(mldsa44_verify(pk, (const uint8_t *)"", 0, sig) == 0,
              "mldsa44 empty msg sign/verify");
        /* 同じ種からは同じ署名になる (決定的)。 */
        uint8_t sig2[MLDSA44_SIG_LEN];
        mldsa44_sign(sk, (const uint8_t *)m, mlen, sig2);
        mldsa44_sign(sk, (const uint8_t *)m, mlen, sig);
        check(bytes_eq(sig, sig2, MLDSA44_SIG_LEN),
              "mldsa44 sign deterministic");
    }

    /* ---- KEX: ML-KEM 鍵交換プロトコル (shell/kex.c) ---- */
    {
        /* 決定的な乱数源 (テスト用)。 */
        /* 手順どおりにメッセージを運ぶ往復で、両端の
         * セッション鍵が一致すること。 */
        kex_responder_state rst;
        kex_initiator_state ist;
        kex_session rs, is;
        uint8_t ek_msg[KEX_EK_MSG_LEN];
        uint8_t ct_msg[KEX_CT_MSG_LEN];
        uint8_t cf_msg[KEX_CONFIRM_MSG_LEN];
        size_t ek_len = 0, ct_len = 0, cf_len = 0;
        uint32_t seed_r = 0x12345678u;
        uint32_t seed_i = 0x9abcdef0u;
        check(kex_responder_start(&rst, test_rng, &seed_r, ek_msg,
                                  &ek_len) == KEX_OK,
              "kex responder start");
        check(ek_len == KEX_EK_MSG_LEN, "kex ek msg len");
        check(kex_initiator_respond(&ist, test_rng, &seed_i, ek_msg,
                                    ek_len, ct_msg, &ct_len, cf_msg,
                                    &cf_len, &is) == KEX_OK,
              "kex initiator respond");
        check(is.valid, "kex initiator session valid");
        check(kex_responder_finish(&rst, ct_msg, ct_len, cf_msg,
                                   cf_len, &rs) == KEX_OK,
              "kex responder finish");
        check(rs.valid, "kex responder session valid");
        check(bytes_eq(rs.key, is.key, KEX_SESSION_KEY_LEN),
              "kex session keys match");

        /* 暗号文を 1 バイト変えると確認タグが一致せず、
         * 応答側は失敗し、鍵は残らない (ゼロ消去)。 */
        kex_responder_state rst2;
        kex_session rs2, is2;
        uint32_t seed_r2 = 0x0badf00du;
        uint32_t seed_i2 = 0x13572468u;
        check(kex_responder_start(&rst2, test_rng, &seed_r2, ek_msg,
                                  &ek_len) == KEX_OK,
              "kex responder start (tamper case)");
        check(kex_initiator_respond(&ist, test_rng, &seed_i2, ek_msg,
                                    ek_len, ct_msg, &ct_len, cf_msg,
                                    &cf_len, &is2) == KEX_OK,
              "kex initiator respond (tamper case)");
        ct_msg[KEX_HDR_LEN + 10] ^= 0x01;
        check(kex_responder_finish(&rst2, ct_msg, ct_len, cf_msg,
                                   cf_len, &rs2) == KEX_ERR_CONFIRM,
              "kex tampered ct rejected by confirm tag");
        check(!rs2.valid, "kex tampered session invalid");
        {
            int zero = 1;
            for (int i = 0; i < KEX_SESSION_KEY_LEN; i++) {
                if (rs2.key[i] != 0) {
                    zero = 0;
                }
            }
            check(zero, "kex tampered session key wiped");
        }

        /* ヘッダの壊れた EK は開始側が形式エラーで拒否し、
         * 鍵は残らない。 */
        kex_session is3;
        uint32_t seed_i3 = 0x5555aaaau;
        ek_msg[0] = 'X';
        check(kex_initiator_respond(&ist, test_rng, &seed_i3, ek_msg,
                                    ek_len, ct_msg, &ct_len, cf_msg,
                                    &cf_len, &is3) == KEX_ERR_FORMAT,
              "kex bad ek header rejected");
        check(!is3.valid, "kex bad header session invalid");

        /* 確認メッセージの長さが違うと応答側は形式エラー。 */
        kex_responder_state rst3;
        kex_session rs3, is4;
        uint32_t seed_r3 = 0x11112222u;
        uint32_t seed_i4 = 0x33334444u;
        check(kex_responder_start(&rst3, test_rng, &seed_r3, ek_msg,
                                  &ek_len) == KEX_OK,
              "kex responder start (length case)");
        check(kex_initiator_respond(&ist, test_rng, &seed_i4, ek_msg,
                                    ek_len, ct_msg, &ct_len, cf_msg,
                                    &cf_len, &is4) == KEX_OK,
              "kex initiator respond (length case)");
        check(kex_responder_finish(&rst3, ct_msg, ct_len, cf_msg,
                                   cf_len - 1, &rs3) ==
                  KEX_ERR_FORMAT,
              "kex short confirm rejected");
        check(!rs3.valid, "kex short confirm session invalid");
    }

    /* ---- KEX: 搬送層ラッパを実際のバイト列 (socketpair) で ---- */
    {
        int sv[2];
        check(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0,
              "kex socketpair created");
        int keypipe[2];
        check(pipe(keypipe) == 0, "kex key pipe created");
        pid_t pid = fork();
        if (pid == 0) {
            /* 子: 応答側。確立した鍵を pipe で親へ渡す。 */
            close(sv[0]);
            close(keypipe[0]);
            kex_transport t = {&sv[1], sock_send_all, sock_recv_exact};
            uint32_t seed = 0xabcdef01u;
            kex_session s;
            int rc = kex_handshake_responder(&t, test_rng, &seed, &s);
            if (rc == KEX_OK && s.valid) {
                const uint8_t *p = s.key;
                size_t left = KEX_SESSION_KEY_LEN;
                while (left > 0) {
                    ssize_t w = write(keypipe[1], p, left);
                    if (w <= 0) {
                        _exit(3);
                    }
                    p += w;
                    left -= (size_t)w;
                }
                _exit(0);
            }
            _exit(2);
        }
        /* 親: 開始側。 */
        close(sv[1]);
        close(keypipe[1]);
        kex_transport t = {&sv[0], sock_send_all, sock_recv_exact};
        uint32_t seed = 0x10293847u;
        kex_session mine;
        int rc = kex_handshake_initiator(&t, test_rng, &seed, &mine);
        check(rc == KEX_OK, "kex handshake over socketpair");
        check(mine.valid, "kex socketpair session valid");
        uint8_t other[KEX_SESSION_KEY_LEN];
        size_t got = 0;
        while (got < sizeof(other)) {
            ssize_t r = read(keypipe[0], other + got,
                             sizeof(other) - got);
            if (r <= 0) {
                break;
            }
            got += (size_t)r;
        }
        check(got == sizeof(other), "kex responder key received");
        check(bytes_eq(mine.key, other, KEX_SESSION_KEY_LEN),
              "kex socketpair keys match");
        int status = 0;
        check(waitpid(pid, &status, 0) == pid &&
                  WIFEXITED(status) && WEXITSTATUS(status) == 0,
              "kex responder process ok");
        close(sv[0]);
        close(keypipe[0]);

        /* 相手が即座に切断したら搬送エラーで中断し、
         * 鍵は残らない。 */
        int sv2[2];
        check(socketpair(AF_UNIX, SOCK_STREAM, 0, sv2) == 0,
              "kex socketpair2 created");
        close(sv2[1]);
        kex_transport t2 = {&sv2[0], sock_send_all, sock_recv_exact};
        uint32_t seed2 = 0x77777777u;
        kex_session dead;
        check(kex_handshake_initiator(&t2, test_rng, &seed2, &dead) ==
                  KEX_ERR_TRANSPORT,
              "kex closed peer aborts with transport error");
        check(!dead.valid, "kex closed peer session invalid");
        close(sv2[0]);
    }

    printf("pqc tests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
