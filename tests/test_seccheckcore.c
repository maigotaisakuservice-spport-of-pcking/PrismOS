/* セキュリティ診断の純粋ロジック (seccheckcore) の
 * 単体テスト (第40弾 47/110)。各項目のしきい値境界と
 * 確認できない場合の扱いを確かめる。 */
#include <stdio.h>
#include <string.h>
#include "seccheckcore.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) {
        failures++;
        printf("FAIL %s: %ld != %ld\n", what, got, want);
    }
}
/* 全項目 OK になる入力。 */
static seccheck_input good(void) {
    seccheck_input in;
    memset(&in, 0, sizeof(in));
    in.pin_min_len = 8;
    in.pin_require_digit = 1;
    in.lockout_attempts = 3;
    in.lockout_seconds = 300;
    in.admin_totp_on = 1;
    in.extra_admins = 1;
    in.extra_admins_totp = 1;
    in.account_version = 2;
    in.guest_login = 0;
    in.store_admin_only = 1;
    in.fde_present = 1;
    in.fde_unlocked = 1;
    in.update_auto = 1;
    in.update_beta = 0;
    in.update_host_set = 1;
    in.fw_default_in_deny = 1;
    in.allowlist_denied = 1;
    in.allowlist_total = 71;
    in.usb_blocked = 1;
    in.vault_exists = 1;
    in.browser_pins = 1;
    in.audit_known = 1;
    in.audit_rc = 0;
    in.audit_count = 5;
    in.remote_known = 1;
    in.remote_enabled = 0;
    in.autolock_known = 1;
    in.autolock_seconds = 300;
    return in;
}
int main(void) {
    seccheck_input in = good();
    int grades[SECCHECK_ITEM_COUNT];
    int counts[4];
    seccheck_run(&in, grades, counts);
    ck(counts[SECCHECK_OK], SECCHECK_ITEM_COUNT, "all ok");
    ck(counts[SECCHECK_WARN] + counts[SECCHECK_BAD] +
           counts[SECCHECK_UNKNOWN],
       0, "no other grades");
    /* PIN ポリシーの境界。 */
    in = good(); in.pin_min_len = 16;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PIN), SECCHECK_OK,
       "pin 16 ok");
    in.pin_require_digit = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PIN), SECCHECK_WARN,
       "pin 16 no digit warn");
    in = good(); in.pin_min_len = 7;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PIN), SECCHECK_WARN,
       "pin 7 warn");
    in.pin_require_digit = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PIN), SECCHECK_BAD,
       "pin 7 no digit bad");
    in = good(); in.pin_min_len = 6;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PIN), SECCHECK_WARN,
       "pin 6 warn");
    in = good(); in.pin_min_len = 5;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PIN), SECCHECK_BAD,
       "pin 5 bad");
    in = good(); in.pin_min_len = 4; in.pin_require_digit = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PIN), SECCHECK_BAD,
       "pin 4 bad");
    /* ロックアウトの境界。 */
    in = good(); in.lockout_seconds = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_LOCKOUT),
       SECCHECK_OK, "lockout stop ok");
    in = good(); in.lockout_seconds = 299;
    ck(seccheck_grade(&in, SECCHECK_ITEM_LOCKOUT),
       SECCHECK_WARN, "lockout 299 warn");
    in = good(); in.lockout_attempts = 5;
    in.lockout_seconds = 60;
    ck(seccheck_grade(&in, SECCHECK_ITEM_LOCKOUT),
       SECCHECK_WARN, "lockout 5/60 warn");
    in.lockout_seconds = 59;
    ck(seccheck_grade(&in, SECCHECK_ITEM_LOCKOUT),
       SECCHECK_BAD, "lockout 5/59 bad");
    in = good(); in.lockout_attempts = 10;
    ck(seccheck_grade(&in, SECCHECK_ITEM_LOCKOUT),
       SECCHECK_BAD, "lockout 10 bad");
    /* 管理者 TOTP。 */
    in = good(); in.admin_totp_on = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_TOTP), SECCHECK_BAD,
       "admin totp off bad");
    in = good(); in.extra_admins = 2; in.extra_admins_totp = 1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_TOTP), SECCHECK_WARN,
       "extra admin totp missing warn");
    in = good(); in.extra_admins = 0; in.extra_admins_totp = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_TOTP), SECCHECK_OK,
       "no extra admins ok");
    /* アカウント形式。 */
    in = good(); in.account_version = 1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_ACCOUNT),
       SECCHECK_BAD, "account v1 bad");
    in.account_version = -1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_ACCOUNT),
       SECCHECK_UNKNOWN, "account missing unknown");
    /* ゲスト / ストア。 */
    in = good(); in.guest_login = 1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_GUEST),
       SECCHECK_WARN, "guest on warn");
    in = good(); in.store_admin_only = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_STORE),
       SECCHECK_WARN, "store open warn");
    /* FDE。 */
    in = good(); in.fde_present = 0; in.fde_unlocked = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_FDE), SECCHECK_WARN,
       "fde absent warn");
    in = good(); in.fde_migration = 1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_FDE), SECCHECK_BAD,
       "fde migration bad");
    in = good(); in.fde_unlocked = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_FDE),
       SECCHECK_UNKNOWN, "fde locked unknown");
    /* 更新。 */
    in = good(); in.update_host_set = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_UPDATE),
       SECCHECK_WARN, "update no host warn");
    in = good(); in.update_auto = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_UPDATE),
       SECCHECK_BAD, "update manual bad");
    in = good(); in.update_beta = 1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_UPDATE),
       SECCHECK_WARN, "update beta warn");
    /* ファイアウォール。 */
    in = good(); in.fw_default_in_deny = 0;
    in.fw_enabled_deny = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_FIREWALL),
       SECCHECK_BAD, "fw open bad");
    in.fw_enabled_deny = 2;
    ck(seccheck_grade(&in, SECCHECK_ITEM_FIREWALL),
       SECCHECK_WARN, "fw deny rules warn");
    in = good(); in.fw_rules = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_FIREWALL),
       SECCHECK_OK, "fw default deny ok");
    /* 許可リスト。 */
    in = good(); in.allowlist_denied = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_ALLOWLIST),
       SECCHECK_WARN, "allowlist all warn");
    in.allowlist_total = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_ALLOWLIST),
       SECCHECK_UNKNOWN, "allowlist unknown");
    /* USB / 保管庫 / ピン。 */
    in = good(); in.usb_blocked = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_USB), SECCHECK_WARN,
       "usb allowed warn");
    in = good(); in.vault_exists = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_VAULT),
       SECCHECK_WARN, "vault missing warn");
    in = good(); in.browser_pins = 0; in.mail_pin = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PINS),
       SECCHECK_WARN, "no pins warn");
    in.mail_pin = 1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_PINS), SECCHECK_OK,
       "mail pin ok");
    /* 監査ログ。 */
    in = good(); in.audit_known = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_AUDIT),
       SECCHECK_UNKNOWN, "audit sealed unknown");
    in = good(); in.audit_count = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_AUDIT),
       SECCHECK_WARN, "audit empty warn");
    in = good(); in.audit_rc = -1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_AUDIT),
       SECCHECK_BAD, "audit broken bad");
    in.audit_rc = -2;
    ck(seccheck_grade(&in, SECCHECK_ITEM_AUDIT),
       SECCHECK_BAD, "audit format bad");
    /* リモート操作。 */
    in = good(); in.remote_known = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_REMOTE),
       SECCHECK_UNKNOWN, "remote unknown");
    in = good(); in.remote_enabled = 1;
    ck(seccheck_grade(&in, SECCHECK_ITEM_REMOTE),
       SECCHECK_WARN, "remote on warn");
    /* 自動ロック。 */
    in = good(); in.autolock_known = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_AUTOLOCK),
       SECCHECK_UNKNOWN, "autolock unknown");
    in = good(); in.autolock_seconds = 0;
    ck(seccheck_grade(&in, SECCHECK_ITEM_AUTOLOCK),
       SECCHECK_BAD, "autolock off bad");
    in.autolock_seconds = 900;
    ck(seccheck_grade(&in, SECCHECK_ITEM_AUTOLOCK),
       SECCHECK_OK, "autolock 900 ok");
    in.autolock_seconds = 901;
    ck(seccheck_grade(&in, SECCHECK_ITEM_AUTOLOCK),
       SECCHECK_WARN, "autolock 901 warn");
    /* 範囲外と NULL。 */
    in = good();
    ck(seccheck_grade(&in, -1), SECCHECK_UNKNOWN,
       "item -1 unknown");
    ck(seccheck_grade(&in, SECCHECK_ITEM_COUNT),
       SECCHECK_UNKNOWN, "item count unknown");
    ck(seccheck_grade(NULL, 0), SECCHECK_UNKNOWN,
       "null unknown");
    /* 全 0 入力でも落ちず、件数が合計と合う。 */
    memset(&in, 0, sizeof(in));
    seccheck_run(&in, grades, counts);
    ck(counts[0] + counts[1] + counts[2] + counts[3],
       SECCHECK_ITEM_COUNT, "zero input counts sum");
    ck(counts[SECCHECK_UNKNOWN] >= 3, 1,
       "zero input has unknowns");
    seccheck_run(&in, NULL, NULL);
    checks++;
    printf("test_seccheckcore: %d checks, %d failures\n",
           checks, failures);
    return failures ? 1 : 0;
}
