/* PrismOS - 認証アプリ (TOTP表示) の純粋ロジック
 * (第39弾 44/110)。
 *
 * RFC 6238 のコード生成 (HMAC-SHA-1 は totp.c、
 * HMAC-SHA-256 は seccore の sec_hmac_sha256 を再利用)、
 * otpauth:// URI の解析、手入力シークレットの検証、
 * 保管庫へ封じる平文側の直列化。ハードウェアに触ら
 * ないのでカーネルとホストテストで同じソースを使う。
 *
 * ログイン用ユーザーTOTP (totp.c / shell.c) とは別物:
 * あちらはログインの第2要素、こちらは外部サービス用
 * コードの表示専用。秘密は呼び出し側 (シェル側) の
 * バッファにだけ置き、ここでは保持しない。
 * 浮動小数点なし、整数演算のみ。 */
#ifndef PRISM_TOTPCORE_H
#define PRISM_TOTPCORE_H

#include <stddef.h>
#include <stdint.h>

#define TOTPAPP_MAX_ENTRIES 64
#define TOTPAPP_ISSUER_CAP 48
#define TOTPAPP_ACCOUNT_CAP 64
#define TOTPAPP_SECRET_CAP 64
/* 登録を受け付けるシークレット長の下限 (80 ビット)。
 * これ未満は推測されやすいので理由付きで拒否する。 */
#define TOTPAPP_SECRET_MIN 10

enum {
    TOTPAPP_ALGO_SHA1 = 0,
    TOTPAPP_ALGO_SHA256 = 1
};

typedef struct {
    char issuer[TOTPAPP_ISSUER_CAP];
    char account[TOTPAPP_ACCOUNT_CAP];
    uint8_t secret[TOTPAPP_SECRET_CAP];
    uint8_t secret_len;
    uint8_t digits;  /* 6 または 8 */
    uint8_t algo;    /* TOTPAPP_ALGO_* */
    uint16_t period; /* 秒 (通常 30) */
} totpapp_entry;

/* 解析・検証の失敗理由。画面表示は呼び出し側で
 * この番号から文面を引く (理由なしの拒否にしない)。 */
enum {
    TOTPAPP_OK = 0,
    TOTPAPP_ERR_SCHEME,     /* otpauth:// で始まらない */
    TOTPAPP_ERR_TYPE,       /* totp 以外 (hotp 等) */
    TOTPAPP_ERR_NO_SECRET,  /* secret が無い */
    TOTPAPP_ERR_SECRET_B32, /* Base32 として不正 */
    TOTPAPP_ERR_SECRET_SHORT, /* シークレットが短すぎる */
    TOTPAPP_ERR_ALGO,       /* 未対応アルゴリズム */
    TOTPAPP_ERR_DIGITS,     /* 桁数が 6/8 以外 */
    TOTPAPP_ERR_PERIOD,     /* 周期が範囲外 */
    TOTPAPP_ERR_LABEL,      /* 発行者/アカウントが空 */
    TOTPAPP_ERR_ENCODING,   /* %エンコードが不正 */
    TOTPAPP_ERR_TOO_LONG,   /* 項目が長すぎる */
    TOTPAPP_ERR_FIELD       /* 制御文字・タブ・改行を含む */
};

/* 時刻 (Unix 秒) に対するコード。digits 桁。 */
uint32_t totpapp_code(const totpapp_entry *e, uint64_t unix_time);

/* 次のコードへ切り替わるまでの残り秒 (1..period)。 */
uint32_t totpapp_remaining(const totpapp_entry *e,
                           uint64_t unix_time);

/* Base32 テキストを検証して秘密バイト列へ。空白と
 * ハイフンは区切りとして許し、末尾の '=' パディングも
 * 許す。成功したらバイト数、失敗したら負の理由
 * (-TOTPAPP_ERR_*)。失敗時は out をゼロ化する。 */
int totpapp_secret_parse(const char *text, uint8_t *out,
                         size_t cap);

/* 手入力 (発行者・アカウント・Base32 シークレット) から
 * 項目を作る。既定は SHA-1 / 6 桁 / 30 秒。
 * 成功したら TOTPAPP_OK、失敗したら理由番号。 */
int totpapp_entry_manual(const char *issuer, const char *account,
                         const char *secret_b32,
                         totpapp_entry *out);

/* otpauth://totp/ラベル?secret=...&issuer=...&digits=...
 * &period=...&algorithm=... を解析する。%エンコード対応。
 * 成功したら TOTPAPP_OK、失敗したら理由番号
 * (out はゼロ化される)。 */
int totpapp_parse_uri(const char *uri, totpapp_entry *out);

/* ---- 保管庫の中身 (平文側の直列化) ---- */
/* 1 行 1 項目:
 * issuer \t account \t base32secret \t digits \t period
 * \t algo \n
 * この平文は seccore コンテナに封じた状態でのみ
 * ファイルへ書く。 */
size_t totpapp_serialize(const totpapp_entry *entries, int count,
                         char *out, size_t cap);

/* 平文テキストを entries へ読む。読めた件数。形式が
 * 壊れた行は飛ばす (全体は失敗にしない)。 */
int totpapp_parse(const char *text, size_t len,
                  totpapp_entry *entries, int cap);

#endif /* PRISM_TOTPCORE_H */
