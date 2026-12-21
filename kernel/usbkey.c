/* PrismOS - USB認証キー (usbkey.h) */
#include "usbkey.h"

#include "block.h"
#include "fat16.h"
#include "persist.h"
#include "rtc.h"
#include "security.h"
#include "serial.h"
#include "string.h"
#include "../shell/vfs.h"

int usbkey_load(usbkey_registry *reg) {
    size_t len = 0;
    const char *text = vfs_read_ptr(PRISM_USBKEYS_FILE, &len);
    if (text == NULL) {
        memset(reg, 0, sizeof(*reg));
        reg->mode = USBKEY_MODE_OFF;
        return 0;
    }
    return usbkey_parse(text, len, reg);
}

int usbkey_save(const usbkey_registry *reg) {
    static char buf[4096];
    int n = usbkey_serialize(reg, buf, sizeof(buf));
    if (n < 0) {
        return -1;
    }
    if (vfs_write(PRISM_USBKEYS_FILE, buf, (size_t)n) != 0) {
        return -1;
    }
    persist_maybe_sync();
    return 0;
}

/* ---- 媒体 (USB マスストレージ + FAT16) ---- */

int usbkey_medium_device(void) {
    static const int devs[3] = {1, 4, 5};
    for (int i = 0; i < 3; i++) {
        if (block_dev_sectors(devs[i]) > 0) {
            return devs[i];
        }
    }
    return -1;
}

typedef struct {
    int dev;
} usbkey_fat_ctx;

static int usbkey_fat_read(void *ctx, uint32_t lba,
                           uint8_t *buf) {
    usbkey_fat_ctx *c = (usbkey_fat_ctx *)ctx;
    return block_read_sector_dev(c->dev, lba, buf);
}

static int usbkey_fat_write(void *ctx, uint32_t lba,
                            const uint8_t *buf) {
    usbkey_fat_ctx *c = (usbkey_fat_ctx *)ctx;
    return block_write_sector_dev(c->dev, lba, buf);
}

/* 媒体を開く。0 = 成功、-1 = 無い、-2 = FAT16 でない。 */
static int usbkey_open_medium(fat16_fs *fs,
                              usbkey_fat_ctx *ctx) {
    int dev = usbkey_medium_device();
    if (dev < 0) {
        return -1;
    }
    ctx->dev = dev;
    fat16_dev fdev;
    fdev.ctx = ctx;
    fdev.read_sector = usbkey_fat_read;
    fdev.write_sector = usbkey_fat_write;
    uint64_t sectors = block_dev_sectors(dev);
    fdev.total_sectors =
        sectors > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)sectors;
    if (fat16_open(&fdev, fs) != 0) {
        return -2;
    }
    return 0;
}

int usbkey_medium_status(char id_out[USBKEY_ID_LEN + 1]) {
    static fat16_fs fs;
    usbkey_fat_ctx ctx;
    int rc = usbkey_open_medium(&fs, &ctx);
    if (rc != 0) {
        return rc;
    }
    static uint8_t buf[512];
    size_t len = 0;
    if (fat16_read_file(&fs, PRISM_USBKEY_MEDIUM_FILE, buf,
                        sizeof(buf) - 1, &len) != 0) {
        return -3;
    }
    buf[len] = '\0';
    uint8_t secret[USBKEY_SECRET_LEN];
    if (usbkey_medium_parse((const char *)buf, len, id_out,
                            secret) != 0) {
        memset(buf, 0, sizeof(buf));
        return -3;
    }
    memset(secret, 0, sizeof(secret));
    memset(buf, 0, sizeof(buf));
    return 0;
}

int usbkey_medium_check(const usbkey_registry *reg) {
    if (persist_media_blocked()) {
        return -2;
    }
    static fat16_fs fs;
    usbkey_fat_ctx ctx;
    if (usbkey_open_medium(&fs, &ctx) != 0) {
        return -2;
    }
    static uint8_t buf[512];
    size_t len = 0;
    if (fat16_read_file(&fs, PRISM_USBKEY_MEDIUM_FILE, buf,
                        sizeof(buf) - 1, &len) != 0) {
        return -2;
    }
    buf[len] = '\0';
    char id[USBKEY_ID_LEN + 1];
    uint8_t secret[USBKEY_SECRET_LEN];
    if (usbkey_medium_parse((const char *)buf, len, id,
                            secret) != 0) {
        memset(buf, 0, sizeof(buf));
        return -2;
    }
    memset(buf, 0, sizeof(buf));
    int idx = usbkey_check(reg, id, secret);
    memset(secret, 0, sizeof(secret));
    return idx;
}

int usbkey_register(const char *label,
                    char id_out[USBKEY_ID_LEN + 1]) {
    if (persist_media_blocked()) {
        return -7;
    }
    if (!usbkey_label_ok(label)) {
        return -5;
    }
    usbkey_registry reg;
    if (usbkey_load(&reg) != 0) {
        return -6;
    }
    if (reg.count >= USBKEY_MAX_KEYS) {
        return -4;
    }
    static fat16_fs fs;
    usbkey_fat_ctx ctx;
    int rc = usbkey_open_medium(&fs, &ctx);
    if (rc != 0) {
        return rc; /* -1 / -2 */
    }
    uint32_t existing = 0;
    if (fat16_file_size(&fs, PRISM_USBKEY_MEDIUM_FILE,
                        &existing) == 0) {
        return -3; /* 既に鍵がある媒体は上書きしない */
    }
    /* id と秘密とソルトを作る。id は登録簿と重ならない
     * まで引き直す。 */
    uint8_t secret[USBKEY_SECRET_LEN];
    uint8_t salt[USBKEY_SALT_LEN];
    char id[USBKEY_ID_LEN + 1];
    static const char hexd[] = "0123456789abcdef";
    for (;;) {
        uint8_t raw[4];
        entropy_bytes(raw, sizeof(raw));
        for (int i = 0; i < 4; i++) {
            id[2 * i] = hexd[raw[i] >> 4];
            id[2 * i + 1] = hexd[raw[i] & 15];
        }
        id[USBKEY_ID_LEN] = '\0';
        int dup = 0;
        for (int i = 0; i < reg.count; i++) {
            if (strcmp(reg.keys[i].id, id) == 0) {
                dup = 1;
            }
        }
        if (!dup) {
            break;
        }
    }
    entropy_bytes(secret, sizeof(secret));
    entropy_bytes(salt, sizeof(salt));
    char text[256];
    int n = usbkey_medium_format(id, secret, text, sizeof(text));
    if (n < 0) {
        memset(secret, 0, sizeof(secret));
        return -6;
    }
    /* 先に媒体へ書き、読み戻して確かめてから登録簿へ
     * 入れる。途中で失敗したら登録簿は変えない。 */
    static fat16_writer w;
    int ok = fat16_write_begin(&fs, PRISM_USBKEY_MEDIUM_FILE,
                               &w) == 0 &&
             fat16_write_chunk(&w, (const uint8_t *)text,
                               (size_t)n) == 0 &&
             fat16_write_finish(&w) == 0;
    memset(text, 0, sizeof(text));
    if (!ok) {
        memset(secret, 0, sizeof(secret));
        return -6;
    }
    {
        static uint8_t back[512];
        size_t blen = 0;
        char bid[USBKEY_ID_LEN + 1];
        uint8_t bsecret[USBKEY_SECRET_LEN];
        if (fat16_read_file(&fs, PRISM_USBKEY_MEDIUM_FILE,
                            back, sizeof(back) - 1, &blen) != 0 ||
            usbkey_medium_parse((const char *)back, blen, bid,
                                bsecret) != 0 ||
            strcmp(bid, id) != 0 ||
            memcmp(bsecret, secret, USBKEY_SECRET_LEN) != 0) {
            memset(back, 0, sizeof(back));
            memset(bsecret, 0, sizeof(bsecret));
            memset(secret, 0, sizeof(secret));
            (void)fat16_delete(&fs, PRISM_USBKEY_MEDIUM_FILE);
            return -6;
        }
        memset(back, 0, sizeof(back));
        memset(bsecret, 0, sizeof(bsecret));
    }
    usbkey_entry *e = &reg.keys[reg.count];
    memset(e, 0, sizeof(*e));
    memcpy(e->id, id, sizeof(e->id));
    memcpy(e->label, label, strlen(label) + 1);
    memcpy(e->salt, salt, USBKEY_SALT_LEN);
    usbkey_verifier(salt, secret, e->verifier);
    prism_rtc_time t;
    e->created =
        rtc_read(&t) == 0 ? rtc_epoch_seconds(&t) : 0;
    reg.count++;
    memset(secret, 0, sizeof(secret));
    if (usbkey_save(&reg) != 0) {
        /* 登録簿へ入らなかった鍵ファイルを媒体に残すと
         * 「既に鍵あり」で再登録できなくなるため消す。 */
        (void)fat16_delete(&fs, PRISM_USBKEY_MEDIUM_FILE);
        return -6;
    }
    memcpy(id_out, id, USBKEY_ID_LEN + 1);
    serial_write("usbkey: registered ");
    serial_write_line(id);
    return 0;
}

int usbkey_revoke(const char *id) {
    usbkey_registry reg;
    if (usbkey_load(&reg) != 0) {
        return -2;
    }
    int idx = -1;
    for (int i = 0; i < reg.count; i++) {
        if (strcmp(reg.keys[i].id, id) == 0) {
            idx = i;
        }
    }
    if (idx < 0) {
        return -1;
    }
    for (int i = idx; i + 1 < reg.count; i++) {
        reg.keys[i] = reg.keys[i + 1];
    }
    reg.count--;
    memset(&reg.keys[reg.count], 0, sizeof(usbkey_entry));
    if (reg.count == 0 && reg.mode != USBKEY_MODE_OFF) {
        /* 鍵が無くなったら方式も切る (締め出し回避)。 */
        reg.mode = USBKEY_MODE_OFF;
        reg.has_recovery = 0;
        memset(reg.recovery_salt, 0, sizeof(reg.recovery_salt));
        memset(reg.recovery_hash, 0, sizeof(reg.recovery_hash));
    }
    if (usbkey_save(&reg) != 0) {
        return -2;
    }
    serial_write("usbkey: revoked ");
    serial_write_line(id);
    return 0;
}

int usbkey_set_mode(int mode, char code_out[20]) {
    usbkey_registry reg;
    if (usbkey_load(&reg) != 0) {
        return -4;
    }
    int rc = usbkey_mode_can_set(mode, reg.count,
                                 persist_media_blocked());
    if (rc != 0) {
        return rc;
    }
    code_out[0] = '\0';
    if (mode == USBKEY_MODE_REQUIRE) {
        /* 回復コードを新規発行する (旧コードは無効)。 */
        uint8_t raw[8];
        entropy_bytes(raw, sizeof(raw));
        static const char hexd[] = "0123456789abcdef";
        char code[USBKEY_RECOVERY_LEN + 1];
        for (int i = 0; i < 8; i++) {
            code[2 * i] = hexd[raw[i] >> 4];
            code[2 * i + 1] = hexd[raw[i] & 15];
        }
        code[USBKEY_RECOVERY_LEN] = '\0';
        entropy_bytes(reg.recovery_salt, USBKEY_SALT_LEN);
        usbkey_recovery_hash(reg.recovery_salt, code,
                             reg.recovery_hash);
        reg.has_recovery = 1;
        /* 表示用に 4 文字ずつ区切る。 */
        int p = 0;
        for (int i = 0; i < USBKEY_RECOVERY_LEN; i++) {
            if (i > 0 && i % 4 == 0) {
                code_out[p++] = '-';
            }
            code_out[p++] = code[i];
        }
        code_out[p] = '\0';
        memset(code, 0, sizeof(code));
        memset(raw, 0, sizeof(raw));
    } else if (mode == USBKEY_MODE_OFF) {
        reg.has_recovery = 0;
        memset(reg.recovery_salt, 0, sizeof(reg.recovery_salt));
        memset(reg.recovery_hash, 0, sizeof(reg.recovery_hash));
    }
    reg.mode = mode;
    if (usbkey_save(&reg) != 0) {
        code_out[0] = '\0';
        return -4;
    }
    serial_write("usbkey: mode ");
    serial_write_line(mode == USBKEY_MODE_REQUIRE
                          ? "require"
                          : mode == USBKEY_MODE_ALT ? "alt"
                                                    : "off");
    return 0;
}

int usbkey_recovery_consume(void) {
    usbkey_registry reg;
    if (usbkey_load(&reg) != 0) {
        return -1;
    }
    reg.mode = USBKEY_MODE_OFF;
    reg.has_recovery = 0;
    memset(reg.recovery_salt, 0, sizeof(reg.recovery_salt));
    memset(reg.recovery_hash, 0, sizeof(reg.recovery_hash));
    if (usbkey_save(&reg) != 0) {
        return -1;
    }
    serial_write_line("usbkey: recovery used, mode off");
    return 0;
}
