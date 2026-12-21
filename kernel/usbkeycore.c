/* PrismOS - USB認証キーの純粋ロジック (usbkeycore.h) */
#include "usbkeycore.h"

#include "crypto.h"
#include "string.h"

static const char HEXD[] = "0123456789abcdef";

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void hex_encode(const uint8_t *in, size_t n, char *out) {
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = HEXD[in[i] >> 4];
        out[2 * i + 1] = HEXD[in[i] & 15];
    }
    out[2 * n] = '\0';
}

static int hex_decode(const char *in, size_t hex_len,
                      uint8_t *out) {
    if (hex_len % 2 != 0) return -1;
    for (size_t i = 0; i < hex_len / 2; i++) {
        int hi = hex_val(in[2 * i]);
        int lo = hex_val(in[2 * i + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

static int ct_equal(const uint8_t *a, const uint8_t *b,
                    size_t n) {
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

void usbkey_verifier(const uint8_t salt[USBKEY_SALT_LEN],
                     const uint8_t secret[USBKEY_SECRET_LEN],
                     uint8_t out[32]) {
    crypto_sha256_ctx ctx;
    crypto_sha256_init(&ctx);
    crypto_sha256_update(&ctx, salt, USBKEY_SALT_LEN);
    crypto_sha256_update(&ctx, secret, USBKEY_SECRET_LEN);
    crypto_sha256_final(&ctx, out);
}

void usbkey_recovery_hash(const uint8_t salt[USBKEY_SALT_LEN],
                          const char code[USBKEY_RECOVERY_LEN + 1],
                          uint8_t out[32]) {
    crypto_sha256_ctx ctx;
    crypto_sha256_init(&ctx);
    crypto_sha256_update(&ctx, salt, USBKEY_SALT_LEN);
    crypto_sha256_update(&ctx, (const uint8_t *)code,
                         USBKEY_RECOVERY_LEN);
    crypto_sha256_final(&ctx, out);
}

int usbkey_recovery_normalize(const char *in,
                              char out[USBKEY_RECOVERY_LEN + 1]) {
    int n = 0;
    for (size_t i = 0; in[i] != '\0'; i++) {
        char c = in[i];
        if (c == '-' || c == ' ' || c == '\t') {
            continue;
        }
        int v = hex_val(c);
        if (v < 0 || n >= USBKEY_RECOVERY_LEN) {
            return -1;
        }
        out[n++] = HEXD[v];
    }
    if (n != USBKEY_RECOVERY_LEN) {
        return -1;
    }
    out[n] = '\0';
    return 0;
}

int usbkey_recovery_check(const usbkey_registry *reg,
                          const char *in) {
    if (!reg->has_recovery) {
        return 0;
    }
    char code[USBKEY_RECOVERY_LEN + 1];
    if (usbkey_recovery_normalize(in, code) != 0) {
        return 0;
    }
    uint8_t hash[32];
    usbkey_recovery_hash(reg->recovery_salt, code, hash);
    int ok = ct_equal(hash, reg->recovery_hash, 32);
    memset(hash, 0, sizeof(hash));
    memset(code, 0, sizeof(code));
    return ok;
}

int usbkey_check(const usbkey_registry *reg, const char *id,
                 const uint8_t secret[USBKEY_SECRET_LEN]) {
    int found = -1;
    for (int i = 0; i < reg->count; i++) {
        uint8_t v[32];
        usbkey_verifier(reg->keys[i].salt, secret, v);
        int same_id = strcmp(reg->keys[i].id, id) == 0;
        int same_v = ct_equal(v, reg->keys[i].verifier, 32);
        memset(v, 0, sizeof(v));
        if (same_id && same_v) {
            found = i;
        }
    }
    return found;
}

int usbkey_label_ok(const char *label) {
    size_t n = strlen(label);
    if (n == 0 || n > USBKEY_LABEL_MAX) {
        return 0;
    }
    if (label[0] == ' ' || label[n - 1] == ' ') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = label[i];
        int ok = (c >= 'a' && c <= 'z') ||
                 (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == ' ' ||
                 c == '-' || c == '_';
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

int usbkey_mode_can_set(int mode, int active_keys,
                        int media_blocked) {
    if (mode < USBKEY_MODE_OFF || mode > USBKEY_MODE_REQUIRE) {
        return -3;
    }
    if (mode == USBKEY_MODE_OFF) {
        return 0;
    }
    if (media_blocked) {
        return -2;
    }
    if (active_keys < 1) {
        return -1;
    }
    return 0;
}

int usbkey_unlock_allowed(int mode, int pin_ok, int key_ok,
                          int recovery_ok, int bio_ok,
                          int at_login) {
    switch (mode) {
        case USBKEY_MODE_REQUIRE:
            if (at_login) {
                return pin_ok && (key_ok || recovery_ok);
            }
            return (pin_ok && key_ok) || recovery_ok;
        case USBKEY_MODE_ALT:
            if (at_login) {
                return pin_ok;
            }
            return pin_ok || key_ok || bio_ok;
        case USBKEY_MODE_OFF:
        default:
            if (at_login) {
                return pin_ok;
            }
            return pin_ok || bio_ok;
    }
}

/* ---- テキスト形式 ---- */

/* 行を空白区切りの語に分ける。ラベルは空白を含みうるため、
 * key 行だけは専用に読む。戻り値は語数 (最大 max)。 */
static int split_words(char *line, char **words, int max) {
    int n = 0;
    char *p = line;
    while (*p != '\0' && n < max) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        words[n++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') p++;
        if (*p != '\0') {
            *p++ = '\0';
        }
    }
    return n;
}

static int id_ok(const char *id) {
    if (strlen(id) != USBKEY_ID_LEN) {
        return 0;
    }
    for (int i = 0; i < USBKEY_ID_LEN; i++) {
        if (hex_val(id[i]) < 0) {
            return 0;
        }
    }
    return 1;
}

int usbkey_parse(const char *text, size_t len,
                 usbkey_registry *out) {
    memset(out, 0, sizeof(*out));
    out->mode = USBKEY_MODE_OFF;
    if (len == 0) {
        return 0;
    }
    /* 作業用コピー (登録簿は最大でも数KB)。 */
    char buf[4096];
    if (len + 1 > sizeof(buf)) {
        return -1;
    }
    memcpy(buf, text, len);
    buf[len] = '\0';
    int seen_header = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && buf[eol] != '\n') eol++;
        buf[eol] = '\0';
        char *line = buf + pos;
        pos = eol + 1;
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        if (!seen_header) {
            if (strcmp(line, "prism-usbkeys 1") != 0) {
                return -1;
            }
            seen_header = 1;
            continue;
        }
        if (strncmp(line, "key ", 4) == 0) {
            /* key <id> <salt-hex> <verifier-hex> <created>
             *     <label...> (ラベルは末尾、空白可) */
            if (out->count >= USBKEY_MAX_KEYS) {
                return -1;
            }
            char *words[6];
            /* ラベルを切り離すため、まず 5 語目までを
             * 空白で割り、残りをラベルとする。 */
            char *p = line;
            int nw = 0;
            while (nw < 5) {
                while (*p == ' ') p++;
                if (*p == '\0') break;
                words[nw++] = p;
                while (*p != '\0' && *p != ' ') p++;
                if (*p == ' ') {
                    *p++ = '\0';
                }
            }
            while (*p == ' ') p++;
            if (nw != 5 || !id_ok(words[1]) ||
                strlen(words[2]) != USBKEY_SALT_LEN * 2 ||
                strlen(words[3]) != 64 ||
                !usbkey_label_ok(p)) {
                return -1;
            }
            usbkey_entry *e = &out->keys[out->count];
            memset(e, 0, sizeof(*e));
            memcpy(e->id, words[1], USBKEY_ID_LEN + 1);
            memcpy(e->label, p, strlen(p) + 1);
            if (hex_decode(words[2], USBKEY_SALT_LEN * 2,
                           e->salt) != 0 ||
                hex_decode(words[3], 64, e->verifier) != 0) {
                return -1;
            }
            uint32_t created = 0;
            for (const char *q = words[4]; *q != '\0'; q++) {
                if (*q < '0' || *q > '9') {
                    return -1;
                }
                created = created * 10 + (uint32_t)(*q - '0');
            }
            e->created = created;
            /* 同じ id の重複は壊れとして扱う。 */
            for (int i = 0; i < out->count; i++) {
                if (strcmp(out->keys[i].id, e->id) == 0) {
                    return -1;
                }
            }
            out->count++;
            continue;
        }
        char *words[4];
        int nw = split_words(line, words, 4);
        if (nw == 2 && strcmp(words[0], "mode") == 0) {
            if (strcmp(words[1], "off") == 0) {
                out->mode = USBKEY_MODE_OFF;
            } else if (strcmp(words[1], "alt") == 0) {
                out->mode = USBKEY_MODE_ALT;
            } else if (strcmp(words[1], "require") == 0) {
                out->mode = USBKEY_MODE_REQUIRE;
            } else {
                return -1;
            }
        } else if (nw == 3 &&
                   strcmp(words[0], "recovery") == 0) {
            if (strlen(words[1]) != USBKEY_SALT_LEN * 2 ||
                strlen(words[2]) != 64 ||
                hex_decode(words[1], USBKEY_SALT_LEN * 2,
                           out->recovery_salt) != 0 ||
                hex_decode(words[2], 64,
                           out->recovery_hash) != 0) {
                return -1;
            }
            out->has_recovery = 1;
        } else {
            return -1;
        }
    }
    if (!seen_header) {
        return -1;
    }
    /* 必須方式なのに鍵も回復コードも無い登録簿は、
     * 締め出しになるので壊れとして扱う (呼び出し側は
     * オフとして扱い、監査に残す)。 */
    if (out->mode == USBKEY_MODE_REQUIRE && out->count == 0 &&
        !out->has_recovery) {
        return -1;
    }
    return 0;
}

static int append_str(char *buf, size_t cap, size_t *pos,
                      const char *s) {
    size_t n = strlen(s);
    if (*pos + n + 1 > cap) {
        return -1;
    }
    memcpy(buf + *pos, s, n);
    *pos += n;
    buf[*pos] = '\0';
    return 0;
}

static int append_u32(char *buf, size_t cap, size_t *pos,
                      uint32_t v) {
    char rev[12];
    int n = 0;
    if (v == 0) {
        return append_str(buf, cap, pos, "0");
    }
    while (v > 0) {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    char tmp[12];
    int p = 0;
    while (n > 0) {
        tmp[p++] = rev[--n];
    }
    tmp[p] = '\0';
    return append_str(buf, cap, pos, tmp);
}

int usbkey_serialize(const usbkey_registry *reg, char *buf,
                     size_t cap) {
    size_t pos = 0;
    if (cap == 0) {
        return -1;
    }
    buf[0] = '\0';
    const char *mode = reg->mode == USBKEY_MODE_REQUIRE
                           ? "require"
                           : reg->mode == USBKEY_MODE_ALT
                                 ? "alt"
                                 : "off";
    if (append_str(buf, cap, &pos, "prism-usbkeys 1\nmode ") !=
            0 ||
        append_str(buf, cap, &pos, mode) != 0 ||
        append_str(buf, cap, &pos, "\n") != 0) {
        return -1;
    }
    if (reg->has_recovery) {
        char hex[65];
        if (append_str(buf, cap, &pos, "recovery ") != 0) {
            return -1;
        }
        hex_encode(reg->recovery_salt, USBKEY_SALT_LEN, hex);
        if (append_str(buf, cap, &pos, hex) != 0 ||
            append_str(buf, cap, &pos, " ") != 0) {
            return -1;
        }
        hex_encode(reg->recovery_hash, 32, hex);
        if (append_str(buf, cap, &pos, hex) != 0 ||
            append_str(buf, cap, &pos, "\n") != 0) {
            return -1;
        }
    }
    for (int i = 0; i < reg->count; i++) {
        const usbkey_entry *e = &reg->keys[i];
        char hex[65];
        if (append_str(buf, cap, &pos, "key ") != 0 ||
            append_str(buf, cap, &pos, e->id) != 0 ||
            append_str(buf, cap, &pos, " ") != 0) {
            return -1;
        }
        hex_encode(e->salt, USBKEY_SALT_LEN, hex);
        if (append_str(buf, cap, &pos, hex) != 0 ||
            append_str(buf, cap, &pos, " ") != 0) {
            return -1;
        }
        hex_encode(e->verifier, 32, hex);
        if (append_str(buf, cap, &pos, hex) != 0 ||
            append_str(buf, cap, &pos, " ") != 0 ||
            append_u32(buf, cap, &pos, e->created) != 0 ||
            append_str(buf, cap, &pos, " ") != 0 ||
            append_str(buf, cap, &pos, e->label) != 0 ||
            append_str(buf, cap, &pos, "\n") != 0) {
            return -1;
        }
    }
    return (int)pos;
}

int usbkey_medium_format(const char *id,
                         const uint8_t secret[USBKEY_SECRET_LEN],
                         char *buf, size_t cap) {
    size_t pos = 0;
    if (cap == 0 || !id_ok(id)) {
        return -1;
    }
    buf[0] = '\0';
    char hex[USBKEY_SECRET_LEN * 2 + 1];
    hex_encode(secret, USBKEY_SECRET_LEN, hex);
    if (append_str(buf, cap, &pos, "PRISM-USB-KEY 1\nid ") !=
            0 ||
        append_str(buf, cap, &pos, id) != 0 ||
        append_str(buf, cap, &pos, "\nsecret ") != 0 ||
        append_str(buf, cap, &pos, hex) != 0 ||
        append_str(buf, cap, &pos, "\n") != 0) {
        return -1;
    }
    return (int)pos;
}

int usbkey_medium_parse(const char *text, size_t len,
                        char id_out[USBKEY_ID_LEN + 1],
                        uint8_t secret_out[USBKEY_SECRET_LEN]) {
    char buf[512];
    if (len + 1 > sizeof(buf)) {
        return -1;
    }
    memcpy(buf, text, len);
    buf[len] = '\0';
    int stage = 0; /* 0=見出し 1=id 2=secret 3=完了 */
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && buf[eol] != '\n') eol++;
        if (eol > pos && buf[eol - 1] == '\r') {
            buf[eol - 1] = '\0';
        }
        buf[eol] = '\0';
        char *line = buf + pos;
        pos = eol + 1;
        if (line[0] == '\0') {
            continue;
        }
        if (stage == 0) {
            if (strcmp(line, "PRISM-USB-KEY 1") != 0) {
                return -1;
            }
            stage = 1;
        } else if (stage == 1) {
            if (strncmp(line, "id ", 3) != 0 ||
                !id_ok(line + 3)) {
                return -1;
            }
            memcpy(id_out, line + 3, USBKEY_ID_LEN + 1);
            stage = 2;
        } else if (stage == 2) {
            if (strncmp(line, "secret ", 7) != 0 ||
                strlen(line + 7) != USBKEY_SECRET_LEN * 2 ||
                hex_decode(line + 7, USBKEY_SECRET_LEN * 2,
                           secret_out) != 0) {
                return -1;
            }
            stage = 3;
        } else {
            return -1;
        }
    }
    return stage == 3 ? 0 : -1;
}
