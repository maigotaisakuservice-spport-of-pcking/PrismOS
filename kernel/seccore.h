/* PrismOS - セキュリティ系アプリの純粋ロジック (第38弾)。
 *
 * パスワード保管庫とファイル暗号化で共用する、パスワード
 * ベースの認証付き暗号化コンテナと、パスワード生成の
 * 部品。ハードウェアに触らないので、カーネルとホスト
 * テストで同じソースを使う。乱数は呼び出し側 (シェル側)
 * が用意する。秘密情報はこの層でも呼び出し側のバッファ
 * にだけ置き、ここでは保持しない。
 *
 * コンテナ形式 (バイト列):
 *   magic(8) || salt(16) || iterations(u32 BE) || iv(16)
 *   || ct_len(u32 BE) || ciphertext || mac(32)
 * 鍵導出: master = crypto_kdf(password, salt, iterations)
 *   (SHA-256 の反復。既定 30000 回、上限 1000000 回。
 *    ヘッダは信頼できない入力なので上限で弾く)
 *   enc_key = SHA-256(master || 0x01)
 *   mac_key = SHA-256(master || 0x02)
 * 暗号化: AES-256-CTR (enc_key, iv)
 * 認証:   HMAC-SHA-256 (mac_key, magic から ciphertext
 *   までの全バイト) を末尾に付ける encrypt-then-MAC。
 *   パスワード違い・改ざんは MAC 不一致で開けない。
 *   MAC 比較は定数時間で行う。
 */
#ifndef PRISM_SECCORE_H
#define PRISM_SECCORE_H

#include <stddef.h>
#include <stdint.h>

#define SEC_SALT_LEN 16
#define SEC_IV_LEN 16
#define SEC_MAC_LEN 32
#define SEC_HEADER_LEN (8 + SEC_SALT_LEN + 4 + SEC_IV_LEN + 4)
#define SEC_OVERHEAD (SEC_HEADER_LEN + SEC_MAC_LEN)
#define SEC_DEFAULT_ITERATIONS 30000u
#define SEC_MAX_ITERATIONS 1000000u

/* 保管庫ファイルの magic。 */
#define SEC_MAGIC_VAULT "PRSMVLT1"
/* 暗号化ファイルの magic。 */
#define SEC_MAGIC_FILE "PRSMENC1"
/* 認証アプリ保管ファイルの magic。 */
#define SEC_MAGIC_TOTP "PRSMTOTP"
/* 秘密メモ保管ファイルの magic。 */
#define SEC_MAGIC_NOTES "PRSMNOTE"

/* HMAC-SHA-256。key は任意長。 */
void sec_hmac_sha256(const uint8_t *key, size_t key_len,
                     const uint8_t *msg, size_t msg_len,
                     uint8_t out[32]);

/* 定数時間比較。等しければ 1。 */
int sec_ct_equal(const uint8_t *a, const uint8_t *b, size_t n);

/* plain を password で封じて out へ書く。salt と iv は
 * 呼び出し側が安全な乱数で用意する (毎回変えること)。
 * 成功したら全体の長さ、失敗したら 0。 */
size_t sec_seal(const char *magic, const char *password,
                const uint8_t *salt, const uint8_t *iv,
                uint32_t iterations,
                const uint8_t *plain, size_t plain_len,
                uint8_t *out, size_t out_cap);

/* 封じたバイト列を開く。magic が違う・形式が壊れている・
 * パスワードが違う・改ざんされている場合は -1 を返し、
 * out には何も書かない (壊れた出力を残さない)。
 * 成功したら平文の長さ。 */
long sec_open(const char *magic, const char *password,
              const uint8_t *sealed, size_t sealed_len,
              uint8_t *out, size_t out_cap);

/* ---- 保管庫の中身 (平文側の直列化) ---- */
/* 1 行 1 項目: service \t id \t password \t memo \n
 * フィールドにタブと改行は入れられない (呼び出し側で
 * 弾く)。上限は呼び出し側のバッファで決まる。 */
#define SEC_VAULT_MAX_ENTRIES 64
#define SEC_FIELD_SERVICE 48
#define SEC_FIELD_ID 64
#define SEC_FIELD_PASSWORD 128
#define SEC_FIELD_MEMO 128

typedef struct {
    char service[SEC_FIELD_SERVICE];
    char id[SEC_FIELD_ID];
    char password[SEC_FIELD_PASSWORD];
    char memo[SEC_FIELD_MEMO];
} sec_vault_entry;

/* entries を平文テキストへ直列化する。書いた長さ、
 * 入り切らなければ 0。 */
size_t sec_vault_serialize(const sec_vault_entry *entries,
                           int count, char *out, size_t cap);

/* 平文テキストを entries へ読む。読めた件数。形式が
 * 壊れた行は飛ばす (全体は失敗にしない)。 */
int sec_vault_parse(const char *text, size_t len,
                    sec_vault_entry *entries, int cap);

/* フィールドとして使えるか (タブ・改行・制御文字なし)。
 * 空でもよい。使えれば 1。 */
int sec_field_ok(const char *s);

#endif /* PRISM_SECCORE_H */

/* ---- パスワード生成 (第38弾 42/110) ---- */
/* 文字種のビット。 */
#define SEC_PW_LOWER 1
#define SEC_PW_UPPER 2
#define SEC_PW_DIGIT 4
#define SEC_PW_SYMBOL 8

/* 文字種から文字集合を作る。戻り値は集合の大きさ
 * (0 = 文字種が空)。out は 96 バイト以上。 */
int sec_pw_charset(int classes, char *out, size_t cap);

/* 乱数バイト列から偏りなく文字を選んで生成する
 * (棄却サンプリング: 256 を集合サイズで割った余りの
 * 分を捨てる)。乱数は呼び出し側が安全な経路で用意
 * する。成功したら消費した乱数バイト数、足りなければ
 * -1 (out は未完成)。 */
long sec_pw_generate(const char *charset, int charset_len,
                     int length, const uint8_t *rand_bytes,
                     size_t rand_len, char *out, size_t cap);

/* 生成結果に選択した文字種が全部含まれているか。 */
int sec_pw_classes_present(const char *pw, int classes);

/* エントロピーの概算 (ビット)。根拠: 一様ランダムな
 * 文字列のエントロピー = 長さ x log2(集合サイズ)。
 * 整数演算のみで計算し、小数部は切り捨てる。 */
int sec_pw_entropy_bits(int charset_len, int length);
