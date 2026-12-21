/* PrismOS - セキュリティ診断の純粋ロジック (第40弾 47/110)
 * 判定の目安は seccheckcore.h を参照。しきい値はここに
 * 集約し、ホストテストで境界を固定する。 */
#include "seccheckcore.h"

int seccheck_grade(const seccheck_input *in, int item) {
    if (in == NULL) {
        return SECCHECK_UNKNOWN;
    }
    switch (item) {
    case SECCHECK_ITEM_PIN:
        /* 最小長 8 以上で OK。6〜7 は注意、4〜5 は要対応。
         * 数字必須でなければ 1 段下げる (下限は要対応)。 */
        if (in->pin_min_len >= 8) {
            return in->pin_require_digit ? SECCHECK_OK
                                         : SECCHECK_WARN;
        }
        if (in->pin_min_len >= 6) {
            return in->pin_require_digit ? SECCHECK_WARN
                                         : SECCHECK_BAD;
        }
        return SECCHECK_BAD;
    case SECCHECK_ITEM_LOCKOUT:
        /* 許容回数が多いほど弱い。秒数 0 は「超えたら
         * 止まる」方式で、再起動まで入らないため強い。 */
        if (in->lockout_attempts <= 3 &&
            (in->lockout_seconds == 0 ||
             in->lockout_seconds >= 300)) {
            return SECCHECK_OK;
        }
        if (in->lockout_attempts <= 5 &&
            (in->lockout_seconds == 0 ||
             in->lockout_seconds >= 60)) {
            return SECCHECK_WARN;
        }
        return SECCHECK_BAD;
    case SECCHECK_ITEM_TOTP:
        if (!in->admin_totp_on) {
            return SECCHECK_BAD;
        }
        if (in->extra_admins_totp < in->extra_admins) {
            return SECCHECK_WARN;
        }
        return SECCHECK_OK;
    case SECCHECK_ITEM_ACCOUNT:
        if (in->account_version == 2) {
            return SECCHECK_OK;
        }
        if (in->account_version == 1) {
            return SECCHECK_BAD;
        }
        return SECCHECK_UNKNOWN;
    case SECCHECK_ITEM_GUEST:
        return in->guest_login ? SECCHECK_WARN : SECCHECK_OK;
    case SECCHECK_ITEM_STORE:
        return in->store_admin_only ? SECCHECK_OK
                                    : SECCHECK_WARN;
    case SECCHECK_ITEM_FDE:
        if (!in->fde_present) {
            return SECCHECK_WARN;
        }
        if (in->fde_migration) {
            return SECCHECK_BAD;
        }
        return in->fde_unlocked ? SECCHECK_OK
                                : SECCHECK_UNKNOWN;
    case SECCHECK_ITEM_UPDATE:
        if (!in->update_host_set) {
            return SECCHECK_WARN;
        }
        if (!in->update_auto) {
            return SECCHECK_BAD;
        }
        return in->update_beta ? SECCHECK_WARN : SECCHECK_OK;
    case SECCHECK_ITEM_FIREWALL:
        /* 受信の既定が遮断なら強い。許可でも遮断ルールが
         * あれば注意、無ければ要対応。送信の既定遮断は
         * 必須にしない (通常運用を妨げるため)。 */
        if (in->fw_default_in_deny) {
            return SECCHECK_OK;
        }
        return in->fw_enabled_deny > 0 ? SECCHECK_WARN
                                       : SECCHECK_BAD;
    case SECCHECK_ITEM_ALLOWLIST:
        if (in->allowlist_total <= 0) {
            return SECCHECK_UNKNOWN;
        }
        return in->allowlist_denied > 0 ? SECCHECK_OK
                                        : SECCHECK_WARN;
    case SECCHECK_ITEM_USB:
        return in->usb_blocked ? SECCHECK_OK : SECCHECK_WARN;
    case SECCHECK_ITEM_VAULT:
        return in->vault_exists ? SECCHECK_OK : SECCHECK_WARN;
    case SECCHECK_ITEM_PINS:
        /* ピンは接続時に記録される方式のため、0 件でも
         * 直ちに危険とは言えない。注意に留める。 */
        return (in->browser_pins > 0 || in->mail_pin)
                   ? SECCHECK_OK
                   : SECCHECK_WARN;
    case SECCHECK_ITEM_AUDIT:
        if (!in->audit_known) {
            return SECCHECK_UNKNOWN;
        }
        if (in->audit_rc == 0) {
            return in->audit_count > 0 ? SECCHECK_OK
                                       : SECCHECK_WARN;
        }
        return SECCHECK_BAD;
    case SECCHECK_ITEM_REMOTE:
        if (!in->remote_known) {
            return SECCHECK_UNKNOWN;
        }
        return in->remote_enabled ? SECCHECK_WARN
                                  : SECCHECK_OK;
    case SECCHECK_ITEM_AUTOLOCK:
        if (!in->autolock_known) {
            return SECCHECK_UNKNOWN;
        }
        if (in->autolock_seconds <= 0) {
            return SECCHECK_BAD;
        }
        return in->autolock_seconds <= 900 ? SECCHECK_OK
                                           : SECCHECK_WARN;
    default:
        return SECCHECK_UNKNOWN;
    }
}

void seccheck_run(const seccheck_input *in, int *grades,
                  int counts[4]) {
    if (counts != NULL) {
        counts[0] = counts[1] = counts[2] = counts[3] = 0;
    }
    for (int i = 0; i < SECCHECK_ITEM_COUNT; i++) {
        int g = seccheck_grade(in, i);
        if (grades != NULL) {
            grades[i] = g;
        }
        if (counts != NULL && g >= 0 && g < 4) {
            counts[g]++;
        }
    }
}
