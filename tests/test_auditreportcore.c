/* 監査レポート生成の純粋ロジック (auditreportcore) の
 * 単体テスト (第40弾 49/110)。合成ログで期間境界・
 * 種別集計・壊れた行・チェーン破損の表示・HTML
 * エスケープ・秘密が含まれないことを確かめる。
 * ログ生成と連鎖検証は security.c の実物を使う。 */
#include <stdio.h>
#include <string.h>
#include "auditreportcore.h"
#include "security.h"
static int checks, failures;
static void ck(long got, long want, const char *what) {
    checks++;
    if (got != want) {
        failures++;
        printf("FAIL %s: %ld != %ld\n", what, got, want);
    }
}
static void cks(int cond, const char *what) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL %s\n", what);
    }
}
static void append_str(char *dst, const char *src) {
    strcpy(dst + strlen(dst), src);
}
static int type_count(const auditreport *r, const char *name) {
    for (int i = 0; i < r->distinct; i++) {
        if (strcmp(r->types[i].name, name) == 0) {
            return r->types[i].count;
        }
    }
    return -1;
}

int main(void) {
    /* 日付変換と検証。 */
    int32_t d = -1;
    ck(auditreport_parse_day("1970-01-01", &d), 0, "epoch ok");
    ck(d, 0, "epoch is day 0");
    ck(auditreport_parse_day("2026-12-18", &d), 0, "date ok");
    char day_text[11];
    auditreport_format_day(d, day_text);
    cks(strcmp(day_text, "2026-12-18") == 0, "day round-trip");
    ck(auditreport_parse_day("2024-02-29", &d), 0, "leap day");
    ck(auditreport_parse_day("2026-02-29", &d), -1,
       "non-leap Feb 29 refused");
    ck(auditreport_parse_day("2026-13-01", &d), -1,
       "month 13 refused");
    ck(auditreport_parse_day("2026-12-32", &d), -1,
       "day 32 refused");
    ck(auditreport_parse_day("2026/12/18", &d), -1,
       "slash refused");
    ck(auditreport_parse_day("2026-12-8", &d), -1,
       "short refused");
    ck(auditreport_parse_day("abcd-12-18", &d), -1,
       "letters refused");
    ck(auditreport_parse_day(NULL, &d), -1, "NULL refused");
    /* 年またぎの往復。 */
    ck(auditreport_parse_day("2026-12-31", &d), 0, "nye ok");
    auditreport_format_day(d + 1, day_text);
    cks(strcmp(day_text, "2027-01-01") == 0, "year rollover");

    /* 期間の範囲。 */
    int32_t today = 0, from = 0, to = 0;
    auditreport_parse_day("2026-12-18", &today);
    ck(auditreport_period_range(AUDITREPORT_TODAY, today, 0, 0,
                                &from, &to),
       0, "today range ok");
    ck(from, today, "today from");
    ck(to, today, "today to");
    ck(auditreport_period_range(AUDITREPORT_LAST7, today, 0, 0,
                                &from, &to),
       0, "last7 range ok");
    ck(to - from, 6, "last7 spans 7 days");
    ck(auditreport_period_range(AUDITREPORT_ALL, today, 0, 0,
                                &from, &to),
       0, "all range ok");
    cks(from < today && to > today, "all covers today");
    ck(auditreport_period_range(AUDITREPORT_CUSTOM, today,
                                today - 2, today - 1, &from,
                                &to),
       0, "custom range ok");
    ck(from, today - 2, "custom from");
    ck(auditreport_period_range(AUDITREPORT_CUSTOM, today,
                                today, today - 1, &from, &to),
       -1, "reversed custom refused");
    ck(auditreport_period_range(99, today, 0, 0, &from, &to),
       -1, "bad period refused");

    /* 分類。 */
    ck(auditreport_is_security_event("app-deny"), 1,
       "app-deny is security");
    ck(auditreport_is_security_event("lockout"), 1,
       "lockout is security");
    ck(auditreport_is_security_event("driver-refused"), 1,
       "driver-refused is security");
    ck(auditreport_is_security_event("fw-add"), 1,
       "fw-add is security");
    ck(auditreport_is_security_event("usbkey-register"), 1,
       "usbkey-register is security");
    ck(auditreport_is_security_event("vault-unlock-fail"), 1,
       "vault fail is security");
    ck(auditreport_is_security_event("login-ok"), 0,
       "login-ok is not a highlight");
    ck(auditreport_is_security_event("rm"), 0,
       "rm is not a highlight");
    ck(auditreport_is_security_event(""), 0, "empty not security");
    ck(auditreport_is_security_event(NULL), 0,
       "NULL not security");

    /* 合成ログ (実物の audit_append で連鎖を作る)。
     * 2026-12-11 は直近7日の外、12-12 は境界 (含む)、
     * 12-18 は今日。詳細に HTML 注入風の文字列と、
     * 秘密に見える文字列は入れない (記録側の前提) が、
     * レポートに PIN らしき値が出ないことは別途見る。 */
    static char log[AUDIT_LOG_CAP];
    log[0] = '\0';
    ck(audit_append(log, sizeof(log), "2026-12-11 09:00:00",
                    "login-ok", "PIN accepted"), 0, "append 1");
    ck(audit_append(log, sizeof(log), "2026-12-12 09:00:00",
                    "login-fail", "bad PIN"), 0, "append 2");
    ck(audit_append(log, sizeof(log), "2026-12-12 09:01:00",
                    "lockout", "too many failures"), 0,
       "append 3");
    ck(audit_append(log, sizeof(log), "2026-12-15 10:00:00",
                    "app-deny", "guest tried vault"), 0,
       "append 4");
    ck(audit_append(log, sizeof(log), "2026-12-15 10:05:00",
                    "fw-deny", "in tcp 10.0.2.2"), 0,
       "append 5");
    ck(audit_append(log, sizeof(log), "2026-12-15 10:06:00",
                    "fw-add", "deny in tcp any 8080"), 0,
       "append 6");
    ck(audit_append(log, sizeof(log), "2026-12-16 11:00:00",
                    "usbkey-register", "key1"), 0, "append 7");
    ck(audit_append(log, sizeof(log), "2026-12-16 11:01:00",
                    "vault-unlock", "vault opened"), 0,
       "append 8");
    ck(audit_append(log, sizeof(log), "2026-12-17 12:00:00",
                    "driver-refused", "unsigned driver"), 0,
       "append 9");
    ck(audit_append(log, sizeof(log), "2026-12-17 12:01:00",
                    "security-fail", "admin PIN refused"), 0,
       "append 10");
    ck(audit_append(log, sizeof(log), "2026-12-18 08:00:00",
                    "login-ok", "PIN accepted"), 0, "append 11");
    ck(audit_append(log, sizeof(log), "2026-12-18 08:01:00",
                    "login-ok", "PIN accepted"), 0, "append 12");
    ck(audit_append(log, sizeof(log), "2026-12-18 08:02:00",
                    "user-add", "bob"), 0, "append 13");
    /* 注入風の詳細 (監査詳細は 48 文字まで)。 */
    ck(audit_append(log, sizeof(log), "2026-12-18 08:03:00",
                    "remote-fail",
                    "<script>alert(1)</script> & \"x\""), 0,
       "append 14");
    size_t log_len = strlen(log);

    int vcount = 0, vbad = 0;
    ck(audit_verify(log, log_len, &vcount, &vbad), 0,
       "synthetic chain verifies");
    ck(vcount, 14, "verify count 14");

    /* 全期間の集計。 */
    auditreport rep;
    auditreport_period_range(AUDITREPORT_ALL, today, 0, 0,
                             &from, &to);
    auditreport_aggregate(log, log_len, from, to, &rep);
    ck(rep.total_all, 14, "all total_all");
    ck(rep.total, 14, "all total");
    ck(rep.malformed, 0, "all malformed 0");
    ck(rep.login_ok, 3, "all login_ok");
    ck(rep.login_fail, 1, "all login_fail");
    ck(rep.deny, 2, "all deny (app+fw)");
    ck(rep.fw_deny, 1, "all fw_deny");
    ck(rep.lockout, 1, "all lockout");
    ck(rep.driver_refused, 1, "all driver_refused");
    ck(rep.security_fail, 1, "all security_fail");
    ck(rep.remote_fail, 1, "all remote_fail");
    ck(rep.fw_changes, 1, "all fw_changes");
    ck(rep.key_changes, 1, "all key_changes");
    ck(rep.vault_events, 1, "all vault_events");
    ck(rep.account_changes, 1, "all account_changes");
    ck(type_count(&rep, "login-ok"), 3, "type login-ok 3");
    ck(type_count(&rep, "lockout"), 1, "type lockout 1");
    ck(type_count(&rep, "no-such"), -1, "unknown type absent");
    /* 種別表は件数の多い順 (先頭は login-ok)。 */
    cks(strcmp(rep.types[0].name, "login-ok") == 0,
        "types sorted by count");
    /* 抜粋: login-ok 以外のセキュリティ関連だけ。 */
    ck(rep.security_total, 11, "all security_total");
    ck(rep.highlights, 11, "all highlights");
    ck(rep.highlights_overflow, 0, "no highlight overflow");
    cks(strcmp(rep.hl[0].event, "login-fail") == 0,
        "first highlight is login-fail");
    /* 実範囲。 */
    auditreport_format_day(rep.first_day, day_text);
    cks(strcmp(day_text, "2026-12-11") == 0, "first day");
    auditreport_format_day(rep.last_day, day_text);
    cks(strcmp(day_text, "2026-12-18") == 0, "last day");

    /* 今日だけ。 */
    auditreport_period_range(AUDITREPORT_TODAY, today, 0, 0,
                             &from, &to);
    auditreport_aggregate(log, log_len, from, to, &rep);
    ck(rep.total, 4, "today total");
    ck(rep.total_all, 14, "today total_all still 14");
    ck(rep.login_ok, 2, "today login_ok");
    ck(rep.login_fail, 0, "today login_fail 0");
    ck(rep.security_total, 2, "today security (user+remote)");

    /* 直近7日: 12-12 を含み 12-11 を含まない境界。 */
    auditreport_period_range(AUDITREPORT_LAST7, today, 0, 0,
                             &from, &to);
    auditreport_aggregate(log, log_len, from, to, &rep);
    ck(rep.total, 13, "last7 total excludes 12-11");
    ck(rep.login_ok, 2, "last7 login_ok excludes old");
    ck(rep.lockout, 1, "last7 includes boundary lockout");

    /* 指定期間: 12-15 の 1 日だけ。 */
    int32_t cfrom = 0, cto = 0;
    auditreport_parse_day("2026-12-15", &cfrom);
    auditreport_parse_day("2026-12-15", &cto);
    auditreport_aggregate(log, log_len, cfrom, cto, &rep);
    ck(rep.total, 3, "custom one day total");
    ck(rep.deny, 2, "custom deny");
    ck(rep.fw_changes, 1, "custom fw change");

    /* 空ログと NULL。 */
    auditreport_aggregate("", 0, from, to, &rep);
    ck(rep.total, 0, "empty total");
    ck(rep.malformed, 0, "empty malformed");
    auditreport_aggregate(NULL, 0, from, to, &rep);
    ck(rep.total_all, 0, "NULL log total_all");

    /* 壊れた行: 形式異常を数えて飛ばし、正常行は集計。 */
    static char broken[AUDIT_LOG_CAP];
    strcpy(broken, log);
    append_str(broken, "this is not an audit line\n");
    append_str(broken,
           "seq=99 time=2026-13-40 25:61:61 event=login-ok "
           "detail=x prev=00 hash=00\n");
    append_str(broken,
           "seq=100 time=2026-12-18 09:00:00 event=BAD_EVENT "
           "detail=x prev=00 hash=00\n");
    append_str(broken, "\n");
    auditreport_period_range(AUDITREPORT_ALL, today, 0, 0,
                             &from, &to);
    auditreport_aggregate(broken, strlen(broken), from, to,
                          &rep);
    ck(rep.malformed, 3, "broken lines counted");
    ck(rep.total, 14, "broken lines skipped, good counted");
    /* 検証側も形式異常として見つける。 */
    ck(audit_verify(broken, strlen(broken), &vcount, &vbad),
       -2, "verify reports bad format");

    /* チェーン破損: 詳細を改ざんすると audit_verify が
     * seq を指し、レポートにもその seq が載る。 */
    static char tampered[AUDIT_LOG_CAP];
    strcpy(tampered, log);
    char *hit = strstr(tampered, "unsigned driver");
    cks(hit != NULL, "tamper target found");
    if (hit != NULL) {
        hit[0] = 'U';
    }
    ck(audit_verify(tampered, strlen(tampered), &vcount,
                    &vbad),
       -1, "tampered chain broken");
    ck(vbad, 9, "broken at seq 9");
    auditreport_aggregate(tampered, strlen(tampered), from, to,
                          &rep);
    ck(rep.total, 14, "tampered still aggregates");

    /* テキスト整形 (全期間・正常チェーン)。 */
    auditreport_aggregate(log, log_len, from, to, &rep);
    auditreport_meta meta;
    memset(&meta, 0, sizeof(meta));
    meta.period = AUDITREPORT_ALL;
    meta.from_day = from;
    meta.to_day = to;
    meta.generated = "2026-12-18 15:00:00";
    meta.verify_rc = 0;
    meta.verify_count = 14;
    static char text[16384];
    size_t n = auditreport_format_text(&rep, &meta, text,
                                       sizeof(text));
    ck((long)n, (long)strlen(text), "text length matches");
    cks(strstr(text, "Audit Report") != NULL, "text header");
    cks(strstr(text, "2026-12-11 .. 2026-12-18") != NULL,
        "text range is the real log range");
    cks(strstr(text, "Hash chain: OK (14 entries)") != NULL,
        "text chain ok");
    cks(strstr(text, "login-ok: 3") != NULL, "text type count");
    cks(strstr(text, "Denials (*-deny): 2") != NULL,
        "text denials");
    /* テキストでは詳細そのまま (注入は HTML 側で防ぐ)。 */
    cks(strstr(text, "<script>alert(1)</script>") != NULL,
        "text keeps detail verbatim");
    /* 秘密が含まれない: 合成ログの PIN 値らしきものや
     * ハッシュ・prev がレポートに出ない。 */
    cks(strstr(text, "prev=") == NULL, "no prev in report");
    cks(strstr(text, "hash=") == NULL, "no hash in report");

    /* 破損チェーンの表示。 */
    meta.verify_rc = -1;
    meta.bad_seq = 9;
    auditreport_format_text(&rep, &meta, text, sizeof(text));
    cks(strstr(text, "Hash chain: BROKEN at seq 9") != NULL,
        "text chain broken with seq");
    meta.verify_rc = -2;
    auditreport_format_text(&rep, &meta, text, sizeof(text));
    cks(strstr(text, "unreadable format (seq 9)") != NULL,
        "text chain unreadable with seq");

    /* 封印中: 中身を集計した旨を出さない。 */
    meta.sealed = 1;
    meta.verify_rc = -2;
    auditreport_format_text(&rep, &meta, text, sizeof(text));
    cks(strstr(text, "sealed") != NULL, "text sealed note");
    cks(strstr(text, "login-ok") == NULL,
        "sealed text has no log content");
    meta.sealed = 0;
    meta.verify_rc = 0;
    meta.bad_seq = 0;

    /* HTML 整形とエスケープ。 */
    static char html[32768];
    n = auditreport_format_html(&rep, &meta, html, sizeof(html));
    ck((long)n, (long)strlen(html), "html length matches");
    cks(strstr(html, "<!DOCTYPE html>") != NULL, "html doctype");
    cks(strstr(html, "<script>") == NULL,
        "html has no raw script tag from the log");
    cks(strstr(html, "&lt;script&gt;alert(1)&lt;/script&gt;") !=
            NULL,
        "html escapes the detail");
    cks(strstr(html, "&amp; &quot;x&quot;") != NULL,
        "html escapes amp and quote");
    cks(strstr(html, "login-ok") != NULL, "html type present");
    cks(strstr(html, "prev=") == NULL, "no prev in html");

    /* エスケープ単体。 */
    char esc[128];
    auditreport_html_escape("<a href=\"x\">&'</a>", esc,
                            sizeof(esc));
    cks(strcmp(esc,
               "&lt;a href=&quot;x&quot;&gt;&amp;&#39;"
               "&lt;/a&gt;") == 0,
        "escape all five characters");
    ck((long)auditreport_html_escape(NULL, esc, sizeof(esc)), 0,
       "escape NULL is empty");
    /* 小さいバッファでも溢れない。 */
    char tiny[8];
    size_t tn = auditreport_format_text(&rep, &meta, tiny,
                                        sizeof(tiny));
    ck((long)tn, 7, "tiny buffer truncates safely");
    cks(tiny[7] == '\0', "tiny buffer NUL terminated");

    /* 日本語ラベル。 */
    meta.ja = 1;
    auditreport_format_text(&rep, &meta, text, sizeof(text));
    cks(strstr(text, "監査レポート") != NULL, "ja header");
    cks(strstr(text, "ハッシュチェーン: 正常") != NULL,
        "ja chain ok");
    meta.ja = 0;

    printf("test_auditreportcore: %d checks, %d failures\n",
           checks, failures);
    return failures != 0;
}
