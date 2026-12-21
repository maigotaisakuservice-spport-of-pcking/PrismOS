/* PrismOS - セキュリティ系アプリの純粋ロジック (第38弾)。
 * 形式と方式は seccore.h を参照。 */
#include "seccore.h"
#include "crypto.h"

static void sec_memset(void *p, int v, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; i++) b[i] = (uint8_t)v;
}
static void sec_memcpy(void *d, const void *s, size_t n) {
    uint8_t *db = (uint8_t *)d;
    const uint8_t *sb = (const uint8_t *)s;
    for (size_t i = 0; i < n; i++) db[i] = sb[i];
}
static size_t sec_strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

void sec_hmac_sha256(const uint8_t *key, size_t key_len,
                     const uint8_t *msg, size_t msg_len,
                     uint8_t out[32]) {
    uint8_t kblock[64];
    sec_memset(kblock, 0, sizeof(kblock));
    if (key_len > 64) {
        crypto_sha256(key, key_len, kblock);
    } else if (key_len > 0) {
        sec_memcpy(kblock, key, key_len);
    }
    uint8_t pad[64];
    crypto_sha256_ctx ctx;
    uint8_t inner[32];
    for (int i = 0; i < 64; i++) pad[i] = (uint8_t)(kblock[i] ^ 0x36);
    crypto_sha256_init(&ctx);
    crypto_sha256_update(&ctx, pad, 64);
    if (msg_len > 0) crypto_sha256_update(&ctx, msg, msg_len);
    crypto_sha256_final(&ctx, inner);
    for (int i = 0; i < 64; i++) pad[i] = (uint8_t)(kblock[i] ^ 0x5c);
    crypto_sha256_init(&ctx);
    crypto_sha256_update(&ctx, pad, 64);
    crypto_sha256_update(&ctx, inner, 32);
    crypto_sha256_final(&ctx, out);
    sec_memset(kblock, 0, sizeof(kblock));
    sec_memset(pad, 0, sizeof(pad));
    sec_memset(inner, 0, sizeof(inner));
    sec_memset(&ctx, 0, sizeof(ctx));
}

int sec_ct_equal(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

static void put_u32be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
static uint32_t get_u32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* master から enc/mac の鍵を分ける。 */
static void derive_keys(const char *password, const uint8_t *salt,
                        uint32_t iterations, uint8_t enc[32],
                        uint8_t mac[32]) {
    uint8_t master[32];
    crypto_kdf(password, salt, SEC_SALT_LEN, iterations, master);
    uint8_t buf[33];
    sec_memcpy(buf, master, 32);
    buf[32] = 0x01;
    crypto_sha256(buf, 33, enc);
    buf[32] = 0x02;
    crypto_sha256(buf, 33, mac);
    sec_memset(master, 0, sizeof(master));
    sec_memset(buf, 0, sizeof(buf));
}

size_t sec_seal(const char *magic, const char *password,
                const uint8_t *salt, const uint8_t *iv,
                uint32_t iterations,
                const uint8_t *plain, size_t plain_len,
                uint8_t *out, size_t out_cap) {
    if (magic == NULL || password == NULL || salt == NULL ||
        iv == NULL || out == NULL) {
        return 0;
    }
    if (sec_strlen(magic) != 8) return 0;
    if (iterations == 0 || iterations > SEC_MAX_ITERATIONS) return 0;
    if (plain_len > 0x7fffffffu) return 0;
    size_t total = SEC_OVERHEAD + plain_len;
    if (total > out_cap) return 0;
    sec_memcpy(out, magic, 8);
    sec_memcpy(out + 8, salt, SEC_SALT_LEN);
    put_u32be(out + 8 + SEC_SALT_LEN, iterations);
    sec_memcpy(out + 8 + SEC_SALT_LEN + 4, iv, SEC_IV_LEN);
    put_u32be(out + SEC_HEADER_LEN - 4, (uint32_t)plain_len);
    uint8_t enc[32], mac[32];
    derive_keys(password, salt, iterations, enc, mac);
    if (plain_len > 0) {
        crypto_aes256_ctr(enc, iv, plain, out + SEC_HEADER_LEN,
                          plain_len);
    }
    sec_hmac_sha256(mac, 32, out, SEC_HEADER_LEN + plain_len,
                    out + SEC_HEADER_LEN + plain_len);
    sec_memset(enc, 0, sizeof(enc));
    sec_memset(mac, 0, sizeof(mac));
    return total;
}

long sec_open(const char *magic, const char *password,
              const uint8_t *sealed, size_t sealed_len,
              uint8_t *out, size_t out_cap) {
    if (magic == NULL || password == NULL || sealed == NULL ||
        out == NULL) {
        return -1;
    }
    if (sealed_len < SEC_OVERHEAD) return -1;
    for (int i = 0; i < 8; i++) {
        if (sealed[i] != (uint8_t)magic[i]) return -1;
    }
    const uint8_t *salt = sealed + 8;
    uint32_t iterations = get_u32be(sealed + 8 + SEC_SALT_LEN);
    if (iterations == 0 || iterations > SEC_MAX_ITERATIONS) {
        return -1;
    }
    const uint8_t *iv = sealed + 8 + SEC_SALT_LEN + 4;
    uint32_t ct_len = get_u32be(sealed + SEC_HEADER_LEN - 4);
    if ((size_t)ct_len + SEC_OVERHEAD != sealed_len) return -1;
    if ((size_t)ct_len > out_cap) return -1;
    uint8_t enc[32], mac[32], want[32];
    derive_keys(password, salt, iterations, enc, mac);
    sec_hmac_sha256(mac, 32, sealed, SEC_HEADER_LEN + ct_len, want);
    int ok = sec_ct_equal(want, sealed + SEC_HEADER_LEN + ct_len,
                          SEC_MAC_LEN);
    sec_memset(mac, 0, sizeof(mac));
    sec_memset(want, 0, sizeof(want));
    if (!ok) {
        sec_memset(enc, 0, sizeof(enc));
        return -1; /* out には書かない */
    }
    if (ct_len > 0) {
        crypto_aes256_ctr(enc, iv, sealed + SEC_HEADER_LEN, out,
                          ct_len);
    }
    sec_memset(enc, 0, sizeof(enc));
    return (long)ct_len;
}

int sec_field_ok(const char *s) {
    if (s == NULL) return 0;
    for (size_t i = 0; s[i]; i++) {
        uint8_t c = (uint8_t)s[i];
        if (c == '\t' || c == '\n' || c == '\r') return 0;
        if (c < 0x20 && c != 0) return 0;
    }
    return 1;
}

size_t sec_vault_serialize(const sec_vault_entry *entries,
                           int count, char *out, size_t cap) {
    size_t p = 0;
    for (int i = 0; i < count; i++) {
        const char *fields[4] = {entries[i].service, entries[i].id,
                                 entries[i].password,
                                 entries[i].memo};
        for (int f = 0; f < 4; f++) {
            if (!sec_field_ok(fields[f])) return 0;
            size_t n = sec_strlen(fields[f]);
            if (p + n + 1 > cap) return 0;
            sec_memcpy(out + p, fields[f], n);
            p += n;
            out[p++] = (f < 3) ? '\t' : '\n';
        }
    }
    if (p < cap) out[p] = '\0';
    return p;
}

static void copy_field(char *dst, size_t cap, const char *src,
                       size_t n) {
    if (n >= cap) n = cap - 1;
    sec_memcpy(dst, src, n);
    dst[n] = '\0';
}

int sec_vault_parse(const char *text, size_t len,
                    sec_vault_entry *entries, int cap) {
    int count = 0;
    size_t pos = 0;
    while (pos < len && count < cap) {
        size_t line_end = pos;
        while (line_end < len && text[line_end] != '\n') line_end++;
        /* タブで4分割できる行だけ読む */
        const char *starts[4];
        size_t lens[4];
        int fields = 0;
        size_t fstart = pos;
        for (size_t i = pos; i <= line_end && fields < 4; i++) {
            if (i == line_end || text[i] == '\t') {
                starts[fields] = text + fstart;
                lens[fields] = i - fstart;
                fields++;
                fstart = i + 1;
            }
        }
        if (fields == 4 && lens[0] > 0) {
            sec_vault_entry *e = &entries[count];
            sec_memset(e, 0, sizeof(*e));
            copy_field(e->service, sizeof(e->service), starts[0],
                       lens[0]);
            copy_field(e->id, sizeof(e->id), starts[1], lens[1]);
            copy_field(e->password, sizeof(e->password), starts[2],
                       lens[2]);
            copy_field(e->memo, sizeof(e->memo), starts[3], lens[3]);
            count++;
        }
        pos = line_end + 1;
    }
    return count;
}

/* ---- パスワード生成 ---- */
static const char sec_pw_lower[] = "abcdefghijklmnopqrstuvwxyz";
static const char sec_pw_upper[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char sec_pw_digit[] = "0123456789";
static const char sec_pw_symbol[] = "!@#$%^&*()-_=+[]{};:,.<>?";

int sec_pw_charset(int classes, char *out, size_t cap) {
    const char *parts[4] = {sec_pw_lower, sec_pw_upper,
                            sec_pw_digit, sec_pw_symbol};
    int bits[4] = {SEC_PW_LOWER, SEC_PW_UPPER, SEC_PW_DIGIT,
                   SEC_PW_SYMBOL};
    size_t p = 0;
    for (int i = 0; i < 4; i++) {
        if (!(classes & bits[i])) continue;
        for (size_t k = 0; parts[i][k]; k++) {
            if (p + 1 >= cap) return 0;
            out[p++] = parts[i][k];
        }
    }
    if (p < cap) out[p] = '\0';
    return (int)p;
}

long sec_pw_generate(const char *charset, int charset_len,
                     int length, const uint8_t *rand_bytes,
                     size_t rand_len, char *out, size_t cap) {
    if (charset_len <= 0 || charset_len > 256 || length <= 0 ||
        (size_t)length + 1 > cap) {
        return -1;
    }
    /* 棄却の上限: これ以上のバイトは偏るので捨てる */
    int limit = 256 - (256 % charset_len);
    size_t used = 0;
    int made = 0;
    while (made < length) {
        if (used >= rand_len) return -1;
        uint8_t b = rand_bytes[used++];
        if (b >= limit) continue;
        out[made++] = charset[b % charset_len];
    }
    out[made] = '\0';
    return (long)used;
}

int sec_pw_classes_present(const char *pw, int classes) {
    int found = 0;
    for (size_t i = 0; pw[i]; i++) {
        char c = pw[i];
        if (c >= 'a' && c <= 'z') found |= SEC_PW_LOWER;
        else if (c >= 'A' && c <= 'Z') found |= SEC_PW_UPPER;
        else if (c >= '0' && c <= '9') found |= SEC_PW_DIGIT;
        else found |= SEC_PW_SYMBOL;
    }
    return (found & classes) == classes;
}

int sec_pw_entropy_bits(int charset_len, int length) {
    if (charset_len <= 1 || length <= 0) return 0;
    /* log2(n) を 16.16 固定小数点で求める (整数のみ) */
    uint32_t x = (uint32_t)charset_len << 16;
    int int_part = 0;
    while (x >= (2u << 16)) {
        x >>= 1;
        int_part++;
    }
    uint32_t frac = 0;
    for (int i = 0; i < 16; i++) {
        x = (uint32_t)(((uint64_t)x * x) >> 16);
        frac <<= 1;
        if (x >= (2u << 16)) {
            x >>= 1;
            frac |= 1;
        }
    }
    uint32_t log2_fixed = ((uint32_t)int_part << 16) | frac;
    return (int)(((uint64_t)log2_fixed * (uint32_t)length) >> 16);
}
