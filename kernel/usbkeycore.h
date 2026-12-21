/* PrismOS - USB認証キーの純粋ロジック (第40弾 48/110)
 *
 * 本体側の登録簿 (.usbkeys) と媒体側の鍵ファイル
 * (PRISMKEY.BIN) の形式、検証子の計算と照合、解錠の
 * 可否判定だけを持つ層。ブロックデバイスや VFS には
 * 触らないのでホストテストできる。
 *
 * 鍵の持ち方:
 *   * 媒体側にはランダムな秘密 (32 バイト) を置く。
 *     これは持参人証書で、コピーすれば複製できる。
 *   * 本体側にはソルトと検証子 SHA-256(ソルト||秘密)
 *     だけを置く。登録簿が漏れても秘密は復元できず、
 *     媒体が無ければ検証子だけでは通らない。
 *   * 締め出し回避の回復コードも同じく、コード自体は
 *     保存せずソルト付きハッシュだけを置く。
 */
#ifndef PRISM_USBKEYCORE_H
#define PRISM_USBKEYCORE_H

#include <stddef.h>
#include <stdint.h>

#define USBKEY_MAX_KEYS 8
#define USBKEY_ID_LEN 8        /* 16進8文字 */
#define USBKEY_LABEL_MAX 24
#define USBKEY_SECRET_LEN 32
#define USBKEY_SALT_LEN 16
#define USBKEY_RECOVERY_LEN 16 /* 16進16文字 (64ビット) */

/* 認証方式。 */
enum {
    USBKEY_MODE_OFF = 0,     /* 使わない */
    USBKEY_MODE_ALT = 1,     /* 画面ロック: PIN か鍵 */
    USBKEY_MODE_REQUIRE = 2  /* ログイン+画面ロック: PIN+鍵 */
};

typedef struct {
    char id[USBKEY_ID_LEN + 1];
    char label[USBKEY_LABEL_MAX + 1];
    uint8_t salt[USBKEY_SALT_LEN];
    uint8_t verifier[32];
    uint32_t created; /* epoch 秒 (0 = 不明) */
} usbkey_entry;

typedef struct {
    int mode; /* USBKEY_MODE_* */
    int count;
    usbkey_entry keys[USBKEY_MAX_KEYS];
    int has_recovery;
    uint8_t recovery_salt[USBKEY_SALT_LEN];
    uint8_t recovery_hash[32];
} usbkey_registry;

/* 登録簿テキストを解析する。0 = 成功、-1 = 壊れている。
 * 空テキストは「未登録・方式オフ」として成功する。 */
int usbkey_parse(const char *text, size_t len,
                 usbkey_registry *out);

/* 登録簿をテキストへ直列化する。書いた長さ、入らなければ
 * -1。 */
int usbkey_serialize(const usbkey_registry *reg, char *buf,
                     size_t cap);

/* 検証子 SHA-256(ソルト||秘密) を作る。 */
void usbkey_verifier(const uint8_t salt[USBKEY_SALT_LEN],
                     const uint8_t secret[USBKEY_SECRET_LEN],
                     uint8_t out[32]);

/* 媒体から読んだ id+秘密が登録簿のどれかに一致すれば
 * その番号、無ければ -1。比較は定数時間。 */
int usbkey_check(const usbkey_registry *reg, const char *id,
                 const uint8_t secret[USBKEY_SECRET_LEN]);

/* 回復コードのハッシュ SHA-256(ソルト||正規化コード)。
 * 正規化は usbkey_recovery_normalize を通した 16 文字。 */
void usbkey_recovery_hash(const uint8_t salt[USBKEY_SALT_LEN],
                          const char code[USBKEY_RECOVERY_LEN + 1],
                          uint8_t out[32]);

/* 入力された回復コード (区切りの '-' と空白、大文字を
 * 許す) を正規化する。0 = 成功。 */
int usbkey_recovery_normalize(const char *in,
                              char out[USBKEY_RECOVERY_LEN + 1]);

/* 回復コードが登録簿のハッシュに一致すれば 1。 */
int usbkey_recovery_check(const usbkey_registry *reg,
                          const char *in);

/* 媒体側鍵ファイルの整形と解析。 */
int usbkey_medium_format(const char *id,
                         const uint8_t secret[USBKEY_SECRET_LEN],
                         char *buf, size_t cap);
int usbkey_medium_parse(const char *text, size_t len,
                        char id_out[USBKEY_ID_LEN + 1],
                        uint8_t secret_out[USBKEY_SECRET_LEN]);

/* ラベルとして使えるか (英数字・空白・-・_、1..24文字、
 * 先頭と末尾は空白でない)。使えれば 1。 */
int usbkey_label_ok(const char *label);

/* 方式を有効化できるか。0 = 可、負 = 理由コード。
 *   -1: 鍵が 1 本も無いのに有効化しようとした
 *   -2: 外部メディア制限中
 *   -3: 方式の値が不正
 * オフへの変更は常に可 (締め出し回避)。 */
int usbkey_mode_can_set(int mode, int active_keys,
                        int media_blocked);

/* 解錠判定。戻り値 1 = 解錠可。
 *   mode: USBKEY_MODE_*
 *   pin_ok / key_ok / recovery_ok / bio_ok: 各要素の成否
 *   at_login: 1 = ログイン (鍵単独・生体単独では開けない。
 *             ディスク鍵は PIN から作るため)
 * 規則:
 *   OFF:     PIN か生体 (ログインは PIN のみ)
 *   ALT:     画面ロックは PIN か鍵か生体、ログインは PIN
 *   REQUIRE: PIN+鍵、または回復コード (画面ロックでは
 *            回復コード単独、ログインでは PIN+回復コード)。
 *            生体単独では開けない。 */
int usbkey_unlock_allowed(int mode, int pin_ok, int key_ok,
                          int recovery_ok, int bio_ok,
                          int at_login);

#endif /* PRISM_USBKEYCORE_H */
