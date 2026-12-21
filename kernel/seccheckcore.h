/* PrismOS - セキュリティ診断の純粋ロジック (第40弾 47/110)
 *
 * シェル側で実測した設定値を入力として受け取り、項目
 * ごとに合否を判定するだけの層。ファイルや設定には
 * 触らないのでホストテストできる。秘密情報 (PIN・鍵・
 * トークン) は入力に含めない: 有無と件数だけを受け取る。
 *
 * 判定の目安:
 *   OK      そのままでよい
 *   WARN    注意 (弱いが直ちに危険ではない)
 *   BAD     要対応 (放置すると危険)
 *   UNKNOWN 確認できない (測れない・設定項目が無い)。
 *           捏造せずこの判定にする。
 */
#ifndef PRISM_SECCHECKCORE_H
#define PRISM_SECCHECKCORE_H

#include <stddef.h>
#include <stdint.h>

enum {
    SECCHECK_OK = 0,
    SECCHECK_WARN = 1,
    SECCHECK_BAD = 2,
    SECCHECK_UNKNOWN = 3
};

/* 診断項目 (表示順)。 */
enum {
    SECCHECK_ITEM_PIN = 0,     /* PIN ポリシー */
    SECCHECK_ITEM_LOCKOUT,     /* ロックアウト */
    SECCHECK_ITEM_TOTP,        /* 管理者の二要素認証 */
    SECCHECK_ITEM_ACCOUNT,     /* アカウント保存形式 */
    SECCHECK_ITEM_GUEST,       /* ゲストログイン */
    SECCHECK_ITEM_STORE,       /* ストアの導入権限 */
    SECCHECK_ITEM_FDE,         /* 全ディスク暗号化 */
    SECCHECK_ITEM_UPDATE,      /* 更新設定 */
    SECCHECK_ITEM_FIREWALL,    /* ファイアウォール */
    SECCHECK_ITEM_ALLOWLIST,   /* アプリ許可リスト */
    SECCHECK_ITEM_USB,         /* 外部メディア制限 */
    SECCHECK_ITEM_VAULT,       /* パスワード保管庫 */
    SECCHECK_ITEM_PINS,        /* 証明書ピン */
    SECCHECK_ITEM_AUDIT,       /* 監査ログの連鎖 */
    SECCHECK_ITEM_REMOTE,      /* リモート操作 */
    SECCHECK_ITEM_AUTOLOCK,    /* 画面の自動ロック */
    SECCHECK_ITEM_COUNT
};

/* 実測値。known 系が 0 の項目は UNKNOWN になる。 */
typedef struct {
    int pin_min_len;        /* 4..16 */
    int pin_require_digit;  /* 1 = 数字必須 */
    int lockout_attempts;   /* 1..10 */
    int lockout_seconds;    /* 0..3600 (0 = 止まる) */
    int admin_totp_on;      /* 主管理者の TOTP 有無 */
    int extra_admins;       /* 追加の管理者数 */
    int extra_admins_totp;  /* うち TOTP 有効な数 */
    int account_version;    /* 1 = 旧形式, 2 = 現行, -1 = 無い/壊れ */
    int guest_login;        /* 1 = 許可 */
    int store_admin_only;   /* 1 = 管理者のみ導入可 */
    int fde_present;
    int fde_unlocked;
    int fde_migration;      /* 1 = 移行が未完了 */
    int update_auto;        /* 1 = セキュリティ更新を自動適用 */
    int update_beta;        /* 1 = ベータチャンネル */
    int update_host_set;    /* 1 = 更新サーバ設定あり */
    int fw_default_in_deny;
    int fw_default_out_deny;
    int fw_rules;           /* ルール総数 */
    int fw_enabled_deny;    /* 有効な遮断ルール数 */
    int fw_enabled_allow;   /* 有効な許可ルール数 */
    int allowlist_denied;   /* 拒否されているアプリ数 */
    int allowlist_total;    /* アプリ総数 */
    int usb_blocked;        /* 1 = 外部メディア禁止 */
    int vault_exists;       /* 保管庫ファイルの有無 */
    int browser_pins;       /* ブラウザのピン件数 */
    int mail_pin;           /* メールのピン有無 */
    int audit_known;        /* 1 = 検証できた */
    int audit_rc;           /* 0 = 正常, -1 = 連鎖破損, -2 = 形式破損 */
    int audit_count;        /* 監査エントリ数 */
    int remote_known;       /* 1 = 設定を読めた */
    int remote_enabled;     /* 1 = リモート操作有効 */
    int autolock_known;     /* 画面自動ロックの設定項目があるか */
    int autolock_seconds;   /* ある場合の秒数 (0 = 無効) */
} seccheck_input;

/* 1 項目の判定。item が範囲外なら UNKNOWN。 */
int seccheck_grade(const seccheck_input *in, int item);

/* 全項目を判定し、grades[SECCHECK_ITEM_COUNT] に入れる。
 * counts は OK/WARN/BAD/UNKNOWN の件数 (NULL 可)。 */
void seccheck_run(const seccheck_input *in, int *grades,
                  int counts[4]);

#endif /* PRISM_SECCHECKCORE_H */
