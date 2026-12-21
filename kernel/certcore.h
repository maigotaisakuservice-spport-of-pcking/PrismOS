/* PrismOS - 証明書マネージャーの純粋ロジック
 * (第39弾 45/110)。
 *
 * X.509 証明書 (DER / PEM) の解析表示と、TLS 証明書
 * ピン一覧ファイル (browser_pins.txt: "host 指紋" の
 * 行形式) の解析・削除、設定ファイルからのキー行
 * 削除 (mail.conf の cert_pin) を扱う。ハードウェアに
 * 触らないのでカーネルとホストテストで同じソースを
 * 使う。浮動小数点なし、整数演算のみ。
 *
 * 悪意ある入力への対策:
 *  - 入力長に上限 (CERTCORE_MAX_INPUT)。
 *  - DER の長さは不定長を拒否し、長さの長さは 4
 *    バイトまで。要素が親の範囲を超えたら拒否。
 *    長さ計算はオーバーフローしない形で照合する。
 *  - 汎用 TLV 走査で入れ子の深さと要素数に上限を
 *    かけ、深いネストや要素爆発を理由付きで拒否。
 *  - OID のアークは 32 ビットに収まらないものを
 *    拒否。文字列は上限で切り、制御文字は除く。
 *  - 秘密鍵 PEM は中身を一切解析・出力せず、種別
 *    だけを返す (CERTCORE_PRIVATE_KEY)。 */
#ifndef PRISM_CERTCORE_H
#define PRISM_CERTCORE_H

#include <stddef.h>
#include <stdint.h>

/* 解析を受け付ける入力の上限 (DER / PEM 共通)。 */
#define CERTCORE_MAX_INPUT 65536
/* DER 入れ子の深さ上限 (証明書の実構造は 8 程度)。 */
#define CERTCORE_MAX_DEPTH 16
/* DER 要素数の上限。 */
#define CERTCORE_MAX_ELEMENTS 4096

#define CERTCORE_DN_CAP 192
#define CERTCORE_SERIAL_CAP 64   /* 16進文字列 */
#define CERTCORE_TIME_CAP 24     /* "YYYY-MM-DD HH:MM:SS" */
#define CERTCORE_ALG_CAP 48
#define CERTCORE_OID_CAP 64
#define CERTCORE_SAN_CAP 256
#define CERTCORE_FP_CAP 65       /* SHA-256 16進 + NUL */

/* 解析の失敗理由。画面表示は呼び出し側でこの番号
 * から文面を引く (理由なしの拒否にしない)。 */
enum {
    CERTCORE_OK = 0,
    CERTCORE_PRIVATE_KEY,  /* 秘密鍵 (中身は出さない) */
    CERTCORE_ERR_TOO_LARGE,/* 入力が上限超え */
    CERTCORE_ERR_TRUNCATED,/* 切り詰め・長さ不整合 */
    CERTCORE_ERR_STRUCTURE,/* 証明書の構造でない */
    CERTCORE_ERR_DEPTH,    /* 入れ子が深すぎる */
    CERTCORE_ERR_ELEMENTS, /* 要素が多すぎる */
    CERTCORE_ERR_PEM,      /* PEM として不正 */
    CERTCORE_ERR_PEM_LABEL,/* 未対応の PEM ラベル */
    CERTCORE_ERR_TIME,     /* 有効期間の形式が不正 */
    CERTCORE_ERR_OID       /* OID が不正 */
};

typedef struct {
    int version; /* 1..3 */
    char serial[CERTCORE_SERIAL_CAP]; /* 16進 (大文字) */
    char subject[CERTCORE_DN_CAP];
    char issuer[CERTCORE_DN_CAP];
    char not_before[CERTCORE_TIME_CAP];
    char not_after[CERTCORE_TIME_CAP];
    char sig_alg[CERTCORE_ALG_CAP];
    char sig_alg_oid[CERTCORE_OID_CAP];
    char key_alg[CERTCORE_ALG_CAP];
    char key_alg_oid[CERTCORE_OID_CAP];
    uint32_t key_bits; /* 0 = 不明・該当なし */
    char san[CERTCORE_SAN_CAP]; /* 空 = SAN なし */
    int is_ca; /* -1 = basicConstraints なし */
    char fingerprint[CERTCORE_FP_CAP]; /* DER の SHA-256 */
    uint32_t der_len;
} certcore_info;

/* DER 証明書を解析する。成功で CERTCORE_OK。 */
int certcore_parse_der(const uint8_t *der, size_t len,
                       certcore_info *out);

/* PEM テキストを解析する。CERTIFICATE だけを証明書
 * として解析し、秘密鍵ラベルは CERTCORE_PRIVATE_KEY
 * を返す (中身には触れない)。der_buf には解析に
 * 使った DER が入る (呼び出し側の作業領域)。 */
int certcore_parse_pem(const char *text, size_t len,
                       uint8_t *der_buf, size_t der_cap,
                       certcore_info *out);

/* ファイル名が証明書候補か (.pem/.der/.crt)。 */
int certcore_name_is_cert(const char *name);

/* ---- ピン一覧 (browser_pins.txt) ----
 * 形式は 1 行 "host <64桁16進指紋>"。ブラウザと
 * APIクライアントが共有する trust-on-first-use の
 * ピンストア。登録日時や有効期限は記録されていない
 * (無いものは無いとして扱う)。 */

/* 有効なピン行の件数。 */
int certcore_pin_count(const char *text, size_t len);

/* index 番目のピンを取り出す。成功で 0。 */
int certcore_pin_get(const char *text, size_t len, int index,
                     char *host, size_t host_cap,
                     char *fp, size_t fp_cap);

/* host のピン行を取り除いた本文を out へ書く。他の
 * 行はそのまま残す。取り除けたら 0、無ければ -1、
 * out が足りなければ -2。 */
int certcore_pin_remove(const char *text, size_t len,
                        const char *host, char *out,
                        size_t out_cap, size_t *out_len);

/* "key=value" 形式の設定本文から key の行を取り除く
 * (mail.conf の cert_pin 削除用。他の行はそのまま)。
 * 取り除けたら 0、無ければ -1、out 不足は -2。 */
int certcore_config_remove_key(const char *text, size_t len,
                               const char *key, char *out,
                               size_t out_cap, size_t *out_len);

#endif
