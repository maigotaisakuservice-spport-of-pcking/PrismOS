/* PrismOS — セキュリティのホストテスト (KDF、監査ログ、
 * 許可リスト、PIN ポリシー、リモート操作、エントロピー)。
 * `make test` で走る。 */
#include <stdio.h>
#include <stdint.h>

#include "account.h"
#include "crypto.h"
#include "security.h"
#include "settings.h"
#include "string.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                               \
    } while (0)

static int bytes_eq(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static int str_eq(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static void hex64_of_u64(uint64_t v, char *buf) {
    static const char D[] = "0123456789abcdef";
    for (int i = 15; i >= 0; i--) {
        buf[i] = D[v & 0xF];
        v >>= 4;
    }
    buf[16] = '\0';
}

/* sink のテスト用: 最後に受け取ったイベントを覚える。 */
static char sink_event[32];
static char sink_detail[64];
static int sink_calls;

static void test_sink(const char *event, const char *detail) {
    size_t i = 0;
    while (event[i] != '\0' && i + 1 < sizeof(sink_event)) {
        sink_event[i] = event[i];
        i++;
    }
    sink_event[i] = '\0';
    i = 0;
    while (detail[i] != '\0' && i + 1 < sizeof(sink_detail)) {
        sink_detail[i] = detail[i];
        i++;
    }
    sink_detail[i] = '\0';
    sink_calls++;
}

int main(void) {
    uint8_t salt16[16] = {1, 2, 3, 4, 5, 6, 7, 8,
                          9, 10, 11, 12, 13, 14, 15, 16};
    uint8_t salt16b[16] = {16, 15, 14, 13, 12, 11, 10, 9,
                           8, 7, 6, 5, 4, 3, 2, 1};
    uint8_t k1[32];
    uint8_t k2[32];
    uint8_t k3[32];

    /* ---- KDF: 反復ハッシュ ---- */
    crypto_kdf("1234", salt16, 16, 10000, k1);
    crypto_kdf("1234", salt16, 16, 10000, k2);
    CHECK(bytes_eq(k1, k2, 32)); /* 決定的 */
    crypto_kdf("1235", salt16, 16, 10000, k2);
    CHECK(!bytes_eq(k1, k2, 32)); /* PIN が違うと違う */
    crypto_kdf("1234", salt16b, 16, 10000, k2);
    CHECK(!bytes_eq(k1, k2, 32)); /* ソルトが違うと違う */
    crypto_kdf("1234", salt16, 16, 1, k2);
    CHECK(!bytes_eq(k1, k2, 32)); /* 回数が違うと違う */
    crypto_kdf("1234", salt16, 16, 9999, k3);
    CHECK(!bytes_eq(k1, k3, 32));
    /* 1 回は SHA-256(salt || PIN) と同じ。 */
    {
        uint8_t buf[20];
        for (int i = 0; i < 16; i++) {
            buf[i] = salt16[i];
        }
        buf[16] = '1';
        buf[17] = '2';
        buf[18] = '3';
        buf[19] = '4';
        uint8_t want[32];
        crypto_sha256(buf, 20, want);
        CHECK(bytes_eq(k2, want, 32));
    }
    /* 0 回は 1 回として扱う。 */
    crypto_kdf("1234", salt16, 16, 0, k3);
    CHECK(bytes_eq(k2, k3, 32));

    /* ---- エントロピープール ---- */
    {
        uint8_t a[32];
        uint8_t b[32];
        uint8_t c[64];
        entropy_init();
        entropy_add(0x12345678u);
        entropy_add(0x9ABCDEF0u);
        entropy_bytes(a, 32);
        entropy_init();
        entropy_add(0x12345678u);
        entropy_add(0x9ABCDEF0u);
        entropy_bytes(b, 32);
        CHECK(bytes_eq(a, b, 32)); /* 同じ出来事なら同じ列 */
        entropy_init();
        entropy_add(0x12345678u);
        entropy_add(0x11111111u);
        entropy_bytes(b, 32);
        CHECK(!bytes_eq(a, b, 32)); /* 出来事が違うと違う */
        entropy_init();
        entropy_bytes(b, 32);
        CHECK(!bytes_eq(a, b, 32)); /* 出来事が無いと違う */
        entropy_init();
        entropy_add(42u);
        entropy_bytes(c, 64);
        CHECK(!bytes_eq(c, c + 32, 32)); /* 64 バイトは続く */
    }

    /* ---- アカウント v2 ---- */
    {
        char text[PRISM_ACCOUNT_TEXT_MAX];
        CHECK(account_make_text(salt16, 10000, "1234", text,
                                sizeof(text)) == 0);
        CHECK(account_version(text, strlen(text)) == 2);
        CHECK(account_verify("1234", text, strlen(text)) == 1);
        CHECK(account_verify("9999", text, strlen(text)) == 0);
        uint8_t got_salt[16];
        uint32_t got_iter = 0;
        CHECK(account_get_salt(text, strlen(text), got_salt,
                               &got_iter) == 0);
        CHECK(bytes_eq(got_salt, salt16, 16));
        CHECK(got_iter == 10000);
        CHECK(account_make_text(salt16, 10000, "abc", text,
                                sizeof(text)) == -1);
        CHECK(account_make_text(salt16, 0, "1234", text,
                                sizeof(text)) == -1);
        CHECK(account_verify("1234", "garbage", 7) == -1);
        CHECK(account_version("garbage", 7) == -1);
        /* v1 のファイルも読める (移行用)。 */
        uint8_t salt8[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        uint64_t h = account_hash(salt8, "1234");
        char salt_hex[17];
        char hash_hex[17];
        static const char D[] = "0123456789abcdef";
        for (int i = 0; i < 8; i++) {
            salt_hex[i * 2] = D[(salt8[i] >> 4) & 0xF];
            salt_hex[i * 2 + 1] = D[salt8[i] & 0xF];
        }
        salt_hex[16] = '\0';
        hex64_of_u64(h, hash_hex);
        char v1[64];
        size_t p = 0;
        const char *parts[4] = {"v1\nsalt=", salt_hex, "\nhash=",
                                hash_hex};
        for (int k = 0; k < 4; k++) {
            const char *s = parts[k];
            while (*s != '\0') {
                v1[p++] = *s++;
            }
        }
        v1[p++] = '\n';
        v1[p] = '\0';
        CHECK(account_version(v1, p) == 1);
        CHECK(account_verify("1234", v1, p) == 1);
        CHECK(account_verify("9999", v1, p) == 0);
        uint8_t got8[16];
        uint32_t iter8 = 99;
        CHECK(account_get_salt(v1, p, got8, &iter8) == 0);
        CHECK(bytes_eq(got8, salt8, 8));
        CHECK(iter8 == 0);
        CHECK(account_verify("1234", "v1\nsalt=zz\nhash=00\n", 18) ==
              -1);
    }

    /* ---- PIN ポリシー ---- */
    CHECK(account_pin_ok_policy("1234", 4, 0) == 1);
    CHECK(account_pin_ok_policy("123", 4, 0) == 0);
    CHECK(account_pin_ok_policy("123456", 6, 0) == 1);
    CHECK(account_pin_ok_policy("12345", 6, 0) == 0);
    CHECK(account_pin_ok_policy("abcd", 4, 1) == 0);
    CHECK(account_pin_ok_policy("abc1", 4, 1) == 1);
    CHECK(account_pin_ok_policy("12 4", 4, 0) == 0);
    CHECK(account_pin_ok_policy("12345678901234567", 4, 0) == 0);
    CHECK(sec_pin_policy_ok("1234", 4, 0) == 1);
    CHECK(sec_pin_policy_ok("abcd", 4, 1) == 0);

    /* ---- 監査ログ ---- */
    {
        char log[AUDIT_LOG_CAP];
        log[0] = '\0';
        CHECK(audit_append(log, sizeof(log), "2026-11-21 13:00:00",
                           "login-ok", "PIN accepted") == 0);
        CHECK(audit_append(log, sizeof(log), "2026-11-21 13:01:00",
                           "rm", "secret.txt") == 0);
        CHECK(audit_append(log, sizeof(log), "2026-11-21 13:02:00",
                           "security", "usb=block") == 0);
        CHECK(audit_count(log, strlen(log)) == 3);
        int count = 0;
        int bad = 0;
        CHECK(audit_verify(log, strlen(log), &count, &bad) == 0);
        CHECK(count == 3);
        CHECK(bad == 0);
        /* detail を改ざんすると見つかる。 */
        char tampered[AUDIT_LOG_CAP];
        size_t n = 0;
        while (log[n] != '\0') {
            tampered[n] = log[n];
            n++;
        }
        tampered[n] = '\0';
        /* 2 件目の detail "secret.txt" を "secret.txy" にする。 */
        char *hit = NULL;
        for (size_t i = 0; i + 10 < n; i++) {
            if (tampered[i] == 's' && tampered[i + 1] == 'e' &&
                tampered[i + 2] == 'c' && tampered[i + 3] == 'r' &&
                tampered[i + 4] == 'e' && tampered[i + 5] == 't' &&
                tampered[i + 6] == '.' && tampered[i + 7] == 't') {
                hit = tampered + i;
                break;
            }
        }
        CHECK(hit != NULL);
        if (hit != NULL) {
            hit[8] = 'y'; /* "secret.txt" -> "secret.tyt" */
        }
        CHECK(audit_verify(tampered, strlen(tampered), &count, &bad) ==
              -1);
        CHECK(bad == 2);
        /* 時刻が 19 文字でないと追加できない。 */
        CHECK(audit_append(log, sizeof(log), "2026-11-21", "login-ok",
                           "x") == -1);
        /* たくさん追加しても連鎖は保たれる (古いものから捨てる)。 */
        for (int i = 0; i < 25; i++) {
            CHECK(audit_append(log, sizeof(log),
                               "2026-11-21 13:10:00", "login-ok",
                               "PIN accepted") == 0);
        }
        CHECK(audit_count(log, strlen(log)) <= AUDIT_MAX_ENTRIES);
        CHECK(audit_verify(log, strlen(log), &count, &bad) == 0);
        CHECK(count == audit_count(log, strlen(log)));
        /* 壊れた形式は -2。 */
        CHECK(audit_verify("not an audit line\n", 18, &count, &bad) ==
              -2);
    }

    /* ---- 監査 sink ---- */
    {
        sink_calls = 0;
        audit_set_sink(test_sink);
        audit_log_event("login-ok", "PIN accepted");
        CHECK(sink_calls == 1);
        CHECK(str_eq(sink_event, "login-ok"));
        CHECK(str_eq(sink_detail, "PIN accepted"));
        audit_set_sink(NULL);
        audit_log_event("login-ok", "PIN accepted");
        CHECK(sink_calls == 1); /* 未登録なら何もしない */
    }

    /* ---- 許可リスト ---- */
    {
        int allowed[SEC_APP_COUNT];
        CHECK(sec_app_id("music") == 7);
        CHECK(sec_app_id("docs") == 14);
        CHECK(sec_app_id("prismsecurity") == 30);
        CHECK(str_eq(sec_app_name(30), "prismsecurity"));
        CHECK(sec_app_id("nope") == -1);
        CHECK(str_eq(sec_app_name(7), "music"));
        CHECK(str_eq(sec_app_name(134), ""));
        CHECK(allowlist_parse("all\n", 4, allowed) == 1);
        for (int i = 0; i < SEC_APP_COUNT; i++) {
            CHECK(allowed[i] == 1);
        }
        CHECK(allowlist_parse("", 0, allowed) == 0);
        for (int i = 0; i < SEC_APP_COUNT; i++) {
            CHECK(allowed[i] == 1);
        }
        CHECK(allowlist_parse("terminal,files,music\n", 21, allowed) ==
              3);
        CHECK(allowed[7] == 1);
        CHECK(allowed[0] == 1);
        CHECK(allowed[3] == 0);
        CHECK(sec_app_allowed(allowed, 7) == 1);
        CHECK(sec_app_allowed(allowed, 3) == 0);
        /* Terminal / Files / Settings は止められない。 */
        allowed[0] = 0;
        allowed[1] = 0;
        allowed[2] = 0;
        CHECK(sec_app_allowed(allowed, 0) == 1);
        CHECK(sec_app_allowed(allowed, 1) == 1);
        CHECK(sec_app_allowed(allowed, 2) == 1);
        CHECK(sec_app_allowed(NULL, 5) == 1);
        CHECK(sec_app_allowed(allowed, 99) == 0);
        /* 往復。 */
        char buf[2048] /* 全アプリ名が入る大きさ (103アプリで約900バイト) */;
        size_t m = allowlist_serialize(allowed, buf, sizeof(buf));
        CHECK(m > 0);
        int back[SEC_APP_COUNT];
        allowlist_parse(buf, m, back);
        for (int i = 3; i < SEC_APP_COUNT; i++) {
            CHECK(back[i] == allowed[i]);
        }
        int all[SEC_APP_COUNT];
        for (int i = 0; i < SEC_APP_COUNT; i++) {
            all[i] = 1;
        }
        m = allowlist_serialize(all, buf, sizeof(buf));
        CHECK(str_eq(buf, "all\n"));
    }

    /* ---- リモート操作 ---- */
    {
        char action[16];
        char token[65];
        const char *body = "action=lock\ntoken=abcdef\n";
        CHECK(remote_parse(body, strlen(body), action, sizeof(action),
                           token, sizeof(token)) == 0);
        CHECK(str_eq(action, "lock"));
        CHECK(str_eq(token, "abcdef"));
        CHECK(remote_parse("token=xx\n", 9, action, sizeof(action),
                           token, sizeof(token)) == -1);
        const char *body2 = "action=wipe\n";
        CHECK(remote_parse(body2, strlen(body2), action, sizeof(action),
                           token, sizeof(token)) == 0);
        CHECK(str_eq(action, "wipe"));
        CHECK(str_eq(token, ""));
        /* 設定の往復。 */
        sec_remote_config cfg;
        remote_config_defaults(&cfg);
        CHECK(cfg.enabled == 0);
        CHECK(str_eq(cfg.path, "/prism-remote.txt"));
        size_t h = 0;
        const char *host = "10.0.2.2";
        while (host[h] != '\0') {
            cfg.host[h] = host[h];
            h++;
        }
        cfg.host[h] = '\0';
        const char *tok =
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        h = 0;
        while (tok[h] != '\0') {
            cfg.token[h] = tok[h];
            h++;
        }
        cfg.token[h] = '\0';
        cfg.enabled = 1;
        char buf[512];
        size_t m = remote_config_serialize(&cfg, buf, sizeof(buf));
        CHECK(m > 0);
        sec_remote_config back;
        remote_config_defaults(&back);
        CHECK(remote_config_parse(&back, buf, m) == 1);
        CHECK(str_eq(back.host, "10.0.2.2"));
        CHECK(str_eq(back.path, "/prism-remote.txt"));
        CHECK(str_eq(back.token, tok));
        CHECK(back.enabled == 1);
        CHECK(remote_config_parse(&back, "nonsense\n", 9) == 0);
    }

    /* ---- 設定の新キー ---- */
    {
        prism_settings s;
        settings_defaults(&s);
        CHECK(s.usb_media == 0);
        CHECK(s.pin_min_len == 4);
        CHECK(s.pin_require_digit == 0);
        CHECK(s.lockout_attempts == 3);
        CHECK(s.lockout_seconds == 300);
        char buf[1024];
        size_t n = settings_serialize(&s, buf, sizeof(buf));
        CHECK(n > 0);
        prism_settings s2;
        settings_defaults(&s2);
        s2.usb_media = 1;
        s2.pin_min_len = 6;
        s2.pin_require_digit = 1;
        s2.lockout_attempts = 5;
        s2.lockout_seconds = 60;
        n = settings_serialize(&s2, buf, sizeof(buf));
        prism_settings s3;
        settings_defaults(&s3);
        CHECK(settings_parse(&s3, buf, n) == 1);
        CHECK(s3.usb_media == 1);
        CHECK(s3.pin_min_len == 6);
        CHECK(s3.pin_require_digit == 1);
        CHECK(s3.lockout_attempts == 5);
        CHECK(s3.lockout_seconds == 60);
        /* 範囲外は無視される。 */
        CHECK(settings_parse(&s3, "pin_min_len=99\n", 15) == 0);
        CHECK(s3.pin_min_len == 6);
        CHECK(settings_parse(&s3, "lockout_seconds=99999\n", 22) == 0);
        CHECK(s3.lockout_seconds == 60);
    }

    /* ---- ロックアウト状態機械 (F5: 管理者 PIN ゲート) ---- */
    {
        prism_lockout lo;
        lockout_init(&lo);
        const uint32_t now = 1700000000u;
        CHECK(lockout_locked(&lo, now) == 0);
        /* 許容回数 (3) 未満の失敗ではロックしない。 */
        CHECK(lockout_fail(&lo, now, 3, 300) == 0);
        CHECK(lockout_fail(&lo, now, 3, 300) == 0);
        CHECK(lockout_locked(&lo, now) == 0);
        /* 成功で数え直し。 */
        lockout_success(&lo);
        CHECK(lo.failures == 0);
        CHECK(lockout_fail(&lo, now, 3, 300) == 0);
        CHECK(lockout_fail(&lo, now, 3, 300) == 0);
        CHECK(lockout_locked(&lo, now) == 0);
        /* 3 回目でロックし、期限内はロック中。 */
        CHECK(lockout_fail(&lo, now, 3, 300) == 1);
        CHECK(lockout_locked(&lo, now) == 1);
        CHECK(lockout_locked(&lo, now + 299) == 1);
        /* 期限が過ぎたら数え直して受け付ける。 */
        CHECK(lockout_locked(&lo, now + 300) == 0);
        CHECK(lo.failures == 0);
        CHECK(lockout_fail(&lo, now + 300, 3, 300) == 0);
        /* seconds == 0 は「止まる」取り決め: 期限なしロック。 */
        lockout_init(&lo);
        CHECK(lockout_fail(&lo, now, 2, 0) == 0);
        CHECK(lockout_fail(&lo, now, 2, 0) == 1);
        CHECK(lockout_locked(&lo, now + 100000) == 1);
        /* attempts の丸め: 0 → 1 (最初の失敗でロック)、
         * 99 → 10。 */
        lockout_init(&lo);
        CHECK(lockout_fail(&lo, now, 0, 300) == 1);
        lockout_init(&lo);
        for (int i = 0; i < 9; i++) {
            CHECK(lockout_fail(&lo, now, 99, 300) == 0);
        }
        CHECK(lockout_fail(&lo, now, 99, 300) == 1);
    }

    /* ---- Prism Security の検出ルール ---- */
    {
        /* イベント分類。 */
        CHECK(sec_event_category("login-fail") ==
              SEC_EV_LOGIN_FAIL);
        CHECK(sec_event_category("unlock-fail") ==
              SEC_EV_LOGIN_FAIL);
        CHECK(sec_event_category("login-2fa-fail") ==
              SEC_EV_LOGIN_FAIL);
        CHECK(sec_event_category("policy-deny") == SEC_EV_DENY);
        CHECK(sec_event_category("prismsec-deny") ==
              SEC_EV_DENY);
        CHECK(sec_event_category("app-deny") == SEC_EV_DENY);
        CHECK(sec_event_category("lockout") == SEC_EV_LOCKOUT);
        CHECK(sec_event_category("app-crash") == SEC_EV_CRASH);
        CHECK(sec_event_category("driver-refused") ==
              SEC_EV_DRIVER_REFUSED);
        CHECK(sec_event_category("security-fail") ==
              SEC_EV_SECURITY_FAIL);
        CHECK(sec_event_category("remote-fail") ==
              SEC_EV_REMOTE_FAIL);
        CHECK(sec_event_category("login-ok") == SEC_EV_OTHER);
        CHECK(sec_event_category("security") == SEC_EV_OTHER);
        CHECK(sec_event_category(NULL) == SEC_EV_OTHER);

        /* 通常状態では警告ゼロ。 */
        sec_event_counts counts = {0, 0, 0, 0, 0, 0, 0};
        sec_rule_hit hits[8];
        CHECK(sec_behavior_evaluate(&counts, hits, 8) == 0);
        /* しきい値未満でも出ない。 */
        counts.login_fail = 4;
        counts.deny = 2;
        counts.crash = 2;
        counts.remote_fail = 2;
        CHECK(sec_behavior_evaluate(&counts, hits, 8) == 0);
        /* ログイン失敗 5 件で警告、10 件で高。 */
        counts.login_fail = 5;
        CHECK(sec_behavior_evaluate(&counts, hits, 8) == 1);
        CHECK(hits[0].rule == SEC_RULE_LOGIN_FAIL);
        CHECK(hits[0].severity == SEC_SEV_WARN);
        CHECK(hits[0].count == 5);
        counts.login_fail = 10;
        CHECK(sec_behavior_evaluate(&counts, hits, 8) == 1);
        CHECK(hits[0].severity == SEC_SEV_HIGH);
        /* 拒否・異常終了・ロックアウト・署名拒否・
         * PIN 拒否・リモート失敗。 */
        counts.login_fail = 0;
        counts.deny = 3;
        counts.crash = 3;
        counts.lockout = 1;
        counts.driver_refused = 1;
        counts.security_fail = 1;
        counts.remote_fail = 3;
        int n = sec_behavior_evaluate(&counts, hits, 8);
        CHECK(n == 6);
        int high = 0;
        for (int i = 0; i < n; i++) {
            if (hits[i].severity == SEC_SEV_HIGH) {
                high++;
                CHECK(hits[i].rule == SEC_RULE_SECURITY_FAIL);
            } else {
                CHECK(hits[i].severity == SEC_SEV_WARN);
            }
        }
        CHECK(high == 1);
        /* cap で切り詰める。 */
        CHECK(sec_behavior_evaluate(&counts, hits, 2) == 2);

        /* 姿勢: 既定値は情報のみ、締めればゼロ。 */
        sec_posture posture = {4, 1, 0, 0};
        n = sec_posture_evaluate(&posture, hits, 8);
        CHECK(n == 4);
        for (int i = 0; i < n; i++) {
            CHECK(hits[i].severity == SEC_SEV_INFO);
        }
        sec_posture tight = {8, 0, 1, 1};
        CHECK(sec_posture_evaluate(&tight, hits, 8) == 0);
    }

    /* ---- 完全性ベースライン ---- */
    {
        sec_baseline_entry entries[SEC_BASELINE_MAX];
        const char *text =
            "settings.txt "
            "0123456789abcdef0123456789abcdef"
            "0123456789abcdef0123456789abcdef 1234\n"
            ".account "
            "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
            "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa 0\n"
            "bad line here\n"
            "short abc 12\n";
        size_t len = 0;
        while (text[len] != '\0') {
            len++;
        }
        int n = sec_baseline_parse(text, len, entries,
                                   SEC_BASELINE_MAX);
        CHECK(n == 2);
        const sec_baseline_entry *e =
            sec_baseline_lookup(entries, n, "settings.txt");
        CHECK(e != NULL);
        CHECK(e != NULL && e->size == 1234);
        CHECK(e != NULL &&
              str_eq(e->hash_hex,
                     "0123456789abcdef0123456789abcdef"
                     "0123456789abcdef0123456789abcdef"));
        CHECK(sec_baseline_lookup(entries, n, "nope") == NULL);
        /* 往復。 */
        char buf[512];
        size_t m = sec_baseline_format(entries, n, buf,
                                       sizeof(buf));
        CHECK(m > 0);
        sec_baseline_entry back[SEC_BASELINE_MAX];
        CHECK(sec_baseline_parse(buf, m, back,
                                 SEC_BASELINE_MAX) == 2);
        CHECK(str_eq(back[0].name, "settings.txt"));
        CHECK(back[0].size == 1234);
        CHECK(str_eq(back[1].name, ".account"));
        /* 入り切らなければ 0。 */
        CHECK(sec_baseline_format(entries, n, buf, 16) == 0);
        /* 空テキストは 0 件。 */
        CHECK(sec_baseline_parse("", 0, entries,
                                 SEC_BASELINE_MAX) == 0);
    }

    printf("security tests: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
