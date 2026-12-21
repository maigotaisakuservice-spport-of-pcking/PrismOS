/* PrismOS - 監査レポート生成の純粋ロジック (第40弾 49/110)
 * 仕様は auditreportcore.h を参照。浮動小数点は使わない。 */
#include "auditreportcore.h"

/* ---- 小さな文字列道具 (libc に頼らない) ---- */

static size_t ar_len(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int ar_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static int ar_has_prefix(const char *s, const char *prefix) {
    size_t i = 0;
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) {
            return 0;
        }
        i++;
    }
    return 1;
}

static int ar_has_suffix(const char *s, const char *suffix) {
    size_t ls = ar_len(s);
    size_t lf = ar_len(suffix);
    if (ls < lf) {
        return 0;
    }
    return ar_eq(s + (ls - lf), suffix);
}

static void ar_copy(char *dst, size_t cap, const char *src,
                    size_t n) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (i < n && src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* ---- 日付 ---- */

static int is_leap(int year) {
    return (year % 4 == 0 && year % 100 != 0) ||
           year % 400 == 0;
}

static int days_in_month(int year, int month) {
    static const int dm[12] = {31, 28, 31, 30, 31, 30,
                               31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) {
        return 0;
    }
    if (month == 2 && is_leap(year)) {
        return 29;
    }
    return dm[month - 1];
}

int auditreport_day_from_ymd(int year, int month, int day,
                             int32_t *out_day) {
    if (year < 1970 || year > 2199 || month < 1 ||
        month > 12 || day < 1 ||
        day > days_in_month(year, month)) {
        return -1;
    }
    /* civil 日数変換 (Howard Hinnant の方式)。 */
    int y = year - (month <= 2 ? 1 : 0);
    int era = y / 400;
    int yoe = y - era * 400;
    int mp = month > 2 ? month - 3 : month + 9;
    int doy = (153 * mp + 2) / 5 + day - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    *out_day = (int32_t)(era * 146097 + doe - 719468);
    return 0;
}

static int digit_at(const char *s, int i) {
    if (s[i] < '0' || s[i] > '9') {
        return -1;
    }
    return s[i] - '0';
}

int auditreport_parse_day(const char *text, int32_t *out_day) {
    if (text == NULL || ar_len(text) != 10 ||
        text[4] != '-' || text[7] != '-') {
        return -1;
    }
    int v[8];
    static const int pos[8] = {0, 1, 2, 3, 5, 6, 8, 9};
    for (int i = 0; i < 8; i++) {
        v[i] = digit_at(text, pos[i]);
        if (v[i] < 0) {
            return -1;
        }
    }
    int year = v[0] * 1000 + v[1] * 100 + v[2] * 10 + v[3];
    int month = v[4] * 10 + v[5];
    int day = v[6] * 10 + v[7];
    return auditreport_day_from_ymd(year, month, day, out_day);
}

void auditreport_format_day(int32_t day, char *out) {
    /* 日数から年月日へ (civil 変換の逆)。 */
    int32_t z = day + 719468;
    int32_t era = z / 146097;
    int32_t doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 -
                   doe / 146096) /
                  365;
    int32_t y = yoe + era * 400;
    int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int32_t mp = (5 * doy + 2) / 153;
    int32_t d = doy - (153 * mp + 2) / 5 + 1;
    int32_t m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2 ? 1 : 0;
    out[0] = (char)('0' + (int)((y / 1000) % 10));
    out[1] = (char)('0' + (int)((y / 100) % 10));
    out[2] = (char)('0' + (int)((y / 10) % 10));
    out[3] = (char)('0' + (int)(y % 10));
    out[4] = '-';
    out[5] = (char)('0' + (int)((m / 10) % 10));
    out[6] = (char)('0' + (int)(m % 10));
    out[7] = '-';
    out[8] = (char)('0' + (int)((d / 10) % 10));
    out[9] = (char)('0' + (int)(d % 10));
    out[10] = '\0';
}

int auditreport_period_range(int period, int32_t today,
                             int32_t custom_from,
                             int32_t custom_to,
                             int32_t *out_from,
                             int32_t *out_to) {
    switch (period) {
    case AUDITREPORT_TODAY:
        *out_from = today;
        *out_to = today;
        return 0;
    case AUDITREPORT_LAST7:
        *out_from = today - 6;
        *out_to = today;
        return 0;
    case AUDITREPORT_ALL:
        *out_from = -100000000;
        *out_to = 100000000;
        return 0;
    case AUDITREPORT_CUSTOM:
        if (custom_from > custom_to) {
            return -1;
        }
        *out_from = custom_from;
        *out_to = custom_to;
        return 0;
    default:
        return -1;
    }
}

/* ---- イベント分類 ---- */

static int is_login_ok(const char *e) {
    return ar_eq(e, "login-ok") || ar_eq(e, "login-2fa") ||
           ar_eq(e, "login-usbkey") || ar_eq(e, "unlock") ||
           ar_eq(e, "bio-ok");
}

static int is_login_fail(const char *e) {
    return ar_eq(e, "login-fail") ||
           ar_eq(e, "login-2fa-fail") ||
           ar_eq(e, "unlock-fail") || ar_eq(e, "bio-fail");
}

static int is_fw_change(const char *e) {
    return ar_eq(e, "fw-add") || ar_eq(e, "fw-delete") ||
           ar_eq(e, "fw-default") || ar_eq(e, "fw-clear");
}

static int is_key_change(const char *e) {
    return ar_has_prefix(e, "usbkey-") ||
           ar_eq(e, "totp-setup") || ar_eq(e, "totp-off") ||
           ar_eq(e, "totpapp-add") ||
           ar_eq(e, "totpapp-add-fail") ||
           ar_eq(e, "totpapp-delete") ||
           ar_eq(e, "totpapp-load-fail") ||
           ar_eq(e, "certmgr-pin-delete") ||
           ar_eq(e, "certmgr-mailpin-delete") ||
           ar_eq(e, "bio-enroll") || ar_eq(e, "bio-clear");
}

static int is_account_change(const char *e) {
    return ar_has_prefix(e, "user-") || ar_eq(e, "passwd") ||
           ar_eq(e, "account-migrate");
}

int auditreport_is_security_event(const char *event) {
    if (event == NULL || event[0] == '\0') {
        return 0;
    }
    if (ar_has_suffix(event, "-deny") || is_login_fail(event) ||
        is_fw_change(event) || is_key_change(event) ||
        is_account_change(event)) {
        return 1;
    }
    return ar_eq(event, "lockout") ||
           ar_eq(event, "driver-refused") ||
           ar_eq(event, "driver-install") ||
           ar_eq(event, "driver-failed") ||
           ar_eq(event, "security-fail") ||
           ar_eq(event, "security") ||
           ar_eq(event, "remote-fail") ||
           ar_eq(event, "remote-lock") ||
           ar_eq(event, "remote-wipe") ||
           ar_eq(event, "remote-unlock") ||
           ar_eq(event, "app-crash") ||
           ar_has_prefix(event, "vault-") ||
           ar_has_prefix(event, "fde-") ||
           ar_eq(event, "policy") ||
           ar_eq(event, "store-trust") ||
           ar_eq(event, "file-decrypt-fail") ||
           ar_eq(event, "update-interrupted");
}

/* ---- ログ解析と集計 ---- */

/* [from, eol) の中で needle の最後の出現を探す。
 * detail に空白や " prev=" 風の文字列が入っていても、
 * 末尾側の本物を拾うため。無ければ -1。 */
static long find_last(const char *log, size_t from, size_t eol,
                      const char *needle) {
    size_t n = ar_len(needle);
    if (n == 0 || eol < from + n) {
        return -1;
    }
    for (size_t i = eol - n + 1; i-- > from;) {
        size_t k = 0;
        while (k < n && log[i + k] == needle[k]) {
            k++;
        }
        if (k == n) {
            return (long)i;
        }
    }
    /* from 自体の位置も調べる。 */
    size_t k = 0;
    while (k < n && log[from + k] == needle[k]) {
        k++;
    }
    return k == n ? (long)from : -1;
}

static long find_first(const char *log, size_t from, size_t eol,
                       const char *needle) {
    size_t n = ar_len(needle);
    if (n == 0 || eol < from + n) {
        return -1;
    }
    for (size_t i = from; i + n <= eol; i++) {
        size_t k = 0;
        while (k < n && log[i + k] == needle[k]) {
            k++;
        }
        if (k == n) {
            return (long)i;
        }
    }
    return -1;
}

/* 1 行を解析する。成功したら seq・日・時刻・種別・詳細を
 * 詰めて 0、形式が合わなければ -1。 */
static int parse_line(const char *log, size_t pos, size_t eol,
                      int *out_seq, int32_t *out_day,
                      char *time_out, char *event_out,
                      char *detail_out) {
    if (eol - pos < 4 || log[pos] != 's' || log[pos + 1] != 'e' ||
        log[pos + 2] != 'q' || log[pos + 3] != '=') {
        return -1;
    }
    long t = find_first(log, pos, eol, " time=");
    long ev = t >= 0 ? find_first(log, (size_t)t + 6, eol,
                                  " event=")
                     : -1;
    long de = ev >= 0 ? find_first(log, (size_t)ev + 7, eol,
                                   " detail=")
                      : -1;
    long hs = de >= 0 ? find_last(log, (size_t)de + 8, eol,
                                  " hash=")
                      : -1;
    long pv = hs >= 0 ? find_last(log, (size_t)de + 8,
                                  (size_t)hs, " prev=")
                      : -1;
    if (t < 0 || ev < 0 || de < 0 || pv < 0 || hs < 0) {
        return -1;
    }
    /* seq は数字だけ。 */
    int seq = 0;
    int digits = 0;
    for (size_t i = pos + 4; i < (size_t)t; i++) {
        if (log[i] < '0' || log[i] > '9') {
            return -1;
        }
        seq = seq * 10 + (log[i] - '0');
        digits++;
    }
    if (digits == 0) {
        return -1;
    }
    /* 時刻は 19 文字 "YYYY-MM-DD HH:MM:SS" 厳密に。 */
    size_t tstart = (size_t)t + 6;
    if ((size_t)ev - tstart != 19 || log[tstart + 4] != '-' ||
        log[tstart + 7] != '-' || log[tstart + 10] != ' ' ||
        log[tstart + 13] != ':' || log[tstart + 16] != ':') {
        return -1;
    }
    char day_text[11];
    ar_copy(day_text, sizeof(day_text), log + tstart, 10);
    int32_t day = 0;
    if (auditreport_parse_day(day_text, &day) != 0) {
        return -1;
    }
    static const int tpos[6] = {11, 12, 14, 15, 17, 18};
    int tv[6];
    for (int i = 0; i < 6; i++) {
        char c = log[tstart + (size_t)tpos[i]];
        if (c < '0' || c > '9') {
            return -1;
        }
        tv[i] = c - '0';
    }
    int hh = tv[0] * 10 + tv[1];
    int mm = tv[2] * 10 + tv[3];
    int ss = tv[4] * 10 + tv[5];
    if (hh > 23 || mm > 59 || ss > 60) {
        return -1;
    }
    /* 種別は [a-z0-9-] の 1〜24 文字。 */
    size_t estart = (size_t)ev + 7;
    size_t elen = (size_t)de - estart;
    if (elen == 0 || elen > 24) {
        return -1;
    }
    for (size_t i = 0; i < elen; i++) {
        char c = log[estart + i];
        if (!((c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-')) {
            return -1;
        }
    }
    *out_seq = seq;
    *out_day = day;
    ar_copy(time_out, 20, log + tstart, 19);
    ar_copy(event_out, 25, log + estart, elen);
    ar_copy(detail_out, 49, log + (size_t)de + 8,
            (size_t)pv - ((size_t)de + 8));
    return 0;
}

void auditreport_aggregate(const char *log, size_t len,
                           int32_t from_day, int32_t to_day,
                           auditreport *out) {
    for (size_t i = 0; i < sizeof(*out); i++) {
        ((char *)out)[i] = 0;
    }
    if (log == NULL) {
        return;
    }
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && log[eol] != '\n') {
            eol++;
        }
        if (eol > pos) {
            int seq = 0;
            int32_t day = 0;
            char time_text[20];
            char event[25];
            char detail[49];
            if (parse_line(log, pos, eol, &seq, &day,
                           time_text, event, detail) != 0) {
                out->malformed++;
            } else {
                out->total_all++;
                if (out->total_all == 1 ||
                    day < out->first_day) {
                    out->first_day = day;
                }
                if (out->total_all == 1 ||
                    day > out->last_day) {
                    out->last_day = day;
                }
                if (day >= from_day && day <= to_day) {
                    out->total++;
                    /* 種別表。 */
                    int found = -1;
                    for (int i = 0; i < out->distinct; i++) {
                        if (ar_eq(out->types[i].name, event)) {
                            found = i;
                            break;
                        }
                    }
                    if (found >= 0) {
                        out->types[found].count++;
                    } else if (out->distinct <
                               AUDITREPORT_MAX_TYPES) {
                        int i = out->distinct++;
                        ar_copy(out->types[i].name, 25, event,
                                ar_len(event));
                        out->types[i].count = 1;
                    } else {
                        out->types_overflow++;
                    }
                    /* 内訳。 */
                    if (is_login_ok(event)) {
                        out->login_ok++;
                    }
                    if (is_login_fail(event)) {
                        out->login_fail++;
                    }
                    if (ar_has_suffix(event, "-deny")) {
                        out->deny++;
                    }
                    if (ar_eq(event, "fw-deny")) {
                        out->fw_deny++;
                    }
                    if (ar_eq(event, "lockout")) {
                        out->lockout++;
                    }
                    if (ar_eq(event, "driver-refused")) {
                        out->driver_refused++;
                    }
                    if (ar_eq(event, "security-fail")) {
                        out->security_fail++;
                    }
                    if (ar_eq(event, "remote-fail")) {
                        out->remote_fail++;
                    }
                    if (ar_eq(event, "app-crash")) {
                        out->app_crash++;
                    }
                    if (is_fw_change(event)) {
                        out->fw_changes++;
                    }
                    if (is_key_change(event)) {
                        out->key_changes++;
                    }
                    if (ar_has_prefix(event, "vault-")) {
                        out->vault_events++;
                    }
                    if (is_account_change(event)) {
                        out->account_changes++;
                    }
                    if (auditreport_is_security_event(event)) {
                        out->security_total++;
                        if (out->highlights <
                            AUDITREPORT_MAX_HIGHLIGHTS) {
                            auditreport_highlight *h =
                                &out->hl[out->highlights++];
                            h->seq = seq;
                            ar_copy(h->time, sizeof(h->time),
                                    time_text,
                                    ar_len(time_text));
                            ar_copy(h->event, sizeof(h->event),
                                    event, ar_len(event));
                            ar_copy(h->detail,
                                    sizeof(h->detail), detail,
                                    ar_len(detail));
                        } else {
                            out->highlights_overflow++;
                        }
                    }
                }
            }
        }
        pos = eol + 1;
    }
    /* 種別表を件数の多い順 (同数は名前順) に並べる。 */
    for (int i = 0; i < out->distinct; i++) {
        for (int j = i + 1; j < out->distinct; j++) {
            int swap = 0;
            if (out->types[j].count > out->types[i].count) {
                swap = 1;
            } else if (out->types[j].count ==
                       out->types[i].count) {
                const char *a = out->types[i].name;
                const char *b = out->types[j].name;
                size_t k = 0;
                while (a[k] != '\0' && a[k] == b[k]) {
                    k++;
                }
                if ((unsigned char)b[k] <
                    (unsigned char)a[k]) {
                    swap = 1;
                }
            }
            if (swap) {
                auditreport_type tmp = out->types[i];
                out->types[i] = out->types[j];
                out->types[j] = tmp;
            }
        }
    }
}

/* ---- 整形 ---- */

typedef struct {
    char *buf;
    size_t cap;
    size_t pos;
} writer;

static void w_put(writer *w, const char *s) {
    size_t i = 0;
    while (s[i] != '\0') {
        if (w->cap > 0 && w->pos + 1 < w->cap) {
            w->buf[w->pos] = s[i];
        }
        w->pos++;
        i++;
    }
    if (w->cap > 0) {
        size_t end = w->pos < w->cap ? w->pos : w->cap - 1;
        w->buf[end] = '\0';
    }
}

static void w_num(writer *w, int v) {
    char tmp[16];
    int n = 0;
    if (v < 0) {
        w_put(w, "-");
        v = -v;
    }
    if (v == 0) {
        w_put(w, "0");
        return;
    }
    while (v > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    char rev[16];
    int p = 0;
    while (n > 0) {
        rev[p++] = tmp[--n];
    }
    rev[p] = '\0';
    w_put(w, rev);
}

static size_t w_done(writer *w) {
    if (w->cap == 0) {
        return 0;
    }
    return w->pos < w->cap ? w->pos : w->cap - 1;
}

size_t auditreport_html_escape(const char *src, char *buf,
                               size_t cap) {
    writer w = {buf, cap, 0};
    if (cap > 0) {
        buf[0] = '\0';
    }
    if (src == NULL) {
        return 0;
    }
    for (size_t i = 0; src[i] != '\0'; i++) {
        switch (src[i]) {
        case '&': w_put(&w, "&amp;"); break;
        case '<': w_put(&w, "&lt;"); break;
        case '>': w_put(&w, "&gt;"); break;
        case '"': w_put(&w, "&quot;"); break;
        case '\'': w_put(&w, "&#39;"); break;
        default: {
            char one[2] = {src[i], '\0'};
            w_put(&w, one);
            break;
        }
        }
    }
    return w_done(&w);
}

static void w_esc(writer *w, const char *s) {
    char tmp[512];
    auditreport_html_escape(s, tmp, sizeof(tmp));
    w_put(w, tmp);
}

static const char *period_label(int period, int ja) {
    switch (period) {
    case AUDITREPORT_TODAY:
        return ja ? "今日" : "Today";
    case AUDITREPORT_LAST7:
        return ja ? "直近7日" : "Last 7 days";
    case AUDITREPORT_CUSTOM:
        return ja ? "指定期間" : "Custom range";
    default:
        return ja ? "全期間" : "All entries";
    }
}

/* 期間の表示 "2026-12-12 .. 2026-12-18" (全期間は
 * ログの実範囲か、無ければその旨)。 */
static void w_range(writer *w, const auditreport *rep,
                    const auditreport_meta *meta) {
    char from[11];
    char to[11];
    if (meta->period == AUDITREPORT_ALL) {
        if (rep->total_all == 0) {
            w_put(w, meta->ja ? "(記録なし)" : "(no entries)");
            return;
        }
        auditreport_format_day(rep->first_day, from);
        auditreport_format_day(rep->last_day, to);
    } else {
        auditreport_format_day(meta->from_day, from);
        auditreport_format_day(meta->to_day, to);
    }
    w_put(w, from);
    w_put(w, " .. ");
    w_put(w, to);
}

static void w_verify(writer *w, const auditreport_meta *meta) {
    if (meta->sealed) {
        w_put(w, meta->ja ? "封印中 (復号前) のため未検証"
                          : "not verified (log sealed)");
    } else if (meta->verify_rc == 0) {
        w_put(w, meta->ja ? "正常 (" : "OK (");
        w_num(w, meta->verify_count);
        w_put(w, meta->ja ? " 件)" : " entries)");
    } else if (meta->verify_rc == -1) {
        w_put(w, meta->ja ? "破損 (seq " : "BROKEN at seq ");
        w_num(w, meta->bad_seq);
        w_put(w, meta->ja ? ")" : "");
    } else {
        w_put(w, meta->ja ? "形式異常 (seq "
                          : "unreadable format (seq ");
        w_num(w, meta->bad_seq);
        w_put(w, ")");
    }
}

size_t auditreport_format_text(const auditreport *rep,
                               const auditreport_meta *meta,
                               char *buf, size_t cap) {
    writer w = {buf, cap, 0};
    if (cap > 0) {
        buf[0] = '\0';
    }
    int ja = meta->ja;
    w_put(&w, ja ? "監査レポート\n" : "Audit Report\n");
    w_put(&w, ja ? "生成: " : "Generated: ");
    w_put(&w, meta->generated != NULL ? meta->generated
                                      : (ja ? "不明" : "unknown"));
    w_put(&w, "\n");
    w_put(&w, ja ? "期間: " : "Period: ");
    w_put(&w, period_label(meta->period, ja));
    w_put(&w, " (");
    w_range(&w, rep, meta);
    w_put(&w, ")\n");
    if (meta->sealed) {
        w_put(&w,
              ja ? "監査ログは復号前 (封印中) のため、"
                   "内容を集計できませんでした。\n"
                 : "The audit log is sealed (not decrypted "
                   "yet), so nothing could be counted.\n");
        return w_done(&w);
    }
    w_put(&w, ja ? "ハッシュチェーン: " : "Hash chain: ");
    w_verify(&w, meta);
    w_put(&w, "\n");
    w_put(&w, ja ? "期間内の件数: " : "Entries in period: ");
    w_num(&w, rep->total);
    w_put(&w, ja ? " (全 " : " (of ");
    w_num(&w, rep->total_all);
    w_put(&w, ja ? " 件" : " total");
    if (rep->malformed > 0) {
        w_put(&w, ja ? "、形式異常 " : ", malformed ");
        w_num(&w, rep->malformed);
        w_put(&w, ja ? " 行" : " lines");
    }
    w_put(&w, ")\n");
    w_put(&w, ja ? "ログイン/解除 成功: "
                 : "Login/unlock success: ");
    w_num(&w, rep->login_ok);
    w_put(&w, ja ? " / 失敗: " : " / failure: ");
    w_num(&w, rep->login_fail);
    w_put(&w, "\n");
    w_put(&w, ja ? "拒否 (*-deny): " : "Denials (*-deny): ");
    w_num(&w, rep->deny);
    w_put(&w, ja ? " (うちファイアウォール " : " (firewall ");
    w_num(&w, rep->fw_deny);
    w_put(&w, ")\n");
    w_put(&w, ja ? "セキュリティ関連: "
                 : "Security events: ");
    w_num(&w, rep->security_total);
    w_put(&w, ja ? " (ロックアウト " : " (lockout ");
    w_num(&w, rep->lockout);
    w_put(&w, ja ? "、ドライバ拒否 " : ", driver refused ");
    w_num(&w, rep->driver_refused);
    w_put(&w, ja ? "、セキュリティ失敗 " : ", security fail ");
    w_num(&w, rep->security_fail);
    w_put(&w, ja ? "、リモート失敗 " : ", remote fail ");
    w_num(&w, rep->remote_fail);
    w_put(&w, ja ? "、異常終了 " : ", app crash ");
    w_num(&w, rep->app_crash);
    w_put(&w, ")\n");
    w_put(&w, ja ? "変更: ファイアウォール "
                 : "Changes: firewall ");
    w_num(&w, rep->fw_changes);
    w_put(&w, ja ? "、鍵・認証 " : ", keys/auth ");
    w_num(&w, rep->key_changes);
    w_put(&w, ja ? "、保管庫 " : ", vault ");
    w_num(&w, rep->vault_events);
    w_put(&w, ja ? "、アカウント " : ", accounts ");
    w_num(&w, rep->account_changes);
    w_put(&w, "\n\n");
    w_put(&w, ja ? "種別ごとの件数:\n" : "By event type:\n");
    if (rep->distinct == 0) {
        w_put(&w, ja ? "  (なし)\n" : "  (none)\n");
    }
    for (int i = 0; i < rep->distinct; i++) {
        w_put(&w, "  ");
        w_put(&w, rep->types[i].name);
        w_put(&w, ": ");
        w_num(&w, rep->types[i].count);
        w_put(&w, "\n");
    }
    if (rep->types_overflow > 0) {
        w_put(&w, ja ? "  (種別表の上限を超えた分: "
                     : "  (beyond the type table: ");
        w_num(&w, rep->types_overflow);
        w_put(&w, ja ? " 件)\n" : " entries)\n");
    }
    w_put(&w, ja ? "\nセキュリティ関連イベント:\n"
                 : "\nSecurity events:\n");
    if (rep->highlights == 0) {
        w_put(&w, ja ? "  (なし)\n" : "  (none)\n");
    }
    for (int i = 0; i < rep->highlights; i++) {
        w_put(&w, "  #");
        w_num(&w, rep->hl[i].seq);
        w_put(&w, " ");
        w_put(&w, rep->hl[i].time);
        w_put(&w, " ");
        w_put(&w, rep->hl[i].event);
        w_put(&w, " ");
        w_put(&w, rep->hl[i].detail);
        w_put(&w, "\n");
    }
    if (rep->highlights_overflow > 0) {
        w_put(&w, ja ? "  (ほか " : "  (and ");
        w_num(&w, rep->highlights_overflow);
        w_put(&w, ja ? " 件は省略)\n" : " more, omitted)\n");
    }
    return w_done(&w);
}

static void h_row(writer *w, const char *label, int value) {
    w_put(w, "<tr><th>");
    w_esc(w, label);
    w_put(w, "</th><td>");
    w_num(w, value);
    w_put(w, "</td></tr>\n");
}

size_t auditreport_format_html(const auditreport *rep,
                               const auditreport_meta *meta,
                               char *buf, size_t cap) {
    writer w = {buf, cap, 0};
    if (cap > 0) {
        buf[0] = '\0';
    }
    int ja = meta->ja;
    w_put(&w, "<!DOCTYPE html>\n<html lang=\"");
    w_put(&w, ja ? "ja" : "en");
    w_put(&w, "\">\n<head>\n<meta charset=\"utf-8\">\n<title>");
    w_put(&w, ja ? "監査レポート" : "Audit Report");
    w_put(&w, "</title>\n<style>\n"
              "body{font-family:sans-serif;margin:2em;}\n"
              "table{border-collapse:collapse;margin:1em 0;}\n"
              "th,td{border:1px solid #888;padding:0.3em 0.8em;"
              "text-align:left;}\n"
              "</style>\n</head>\n<body>\n<h1>");
    w_put(&w, ja ? "監査レポート" : "Audit Report");
    w_put(&w, "</h1>\n<p>");
    w_put(&w, ja ? "生成: " : "Generated: ");
    w_esc(&w, meta->generated != NULL
                  ? meta->generated
                  : (ja ? "不明" : "unknown"));
    w_put(&w, "<br>\n");
    w_put(&w, ja ? "期間: " : "Period: ");
    w_esc(&w, period_label(meta->period, ja));
    w_put(&w, " (");
    {
        char range[64];
        writer rw = {range, sizeof(range), 0};
        range[0] = '\0';
        w_range(&rw, rep, meta);
        w_esc(&w, range);
    }
    w_put(&w, ")</p>\n");
    if (meta->sealed) {
        w_put(&w, "<p>");
        w_put(&w,
              ja ? "監査ログは復号前 (封印中) のため、"
                   "内容を集計できませんでした。"
                 : "The audit log is sealed (not decrypted "
                   "yet), so nothing could be counted.");
        w_put(&w, "</p>\n</body>\n</html>\n");
        return w_done(&w);
    }
    w_put(&w, "<p>");
    w_put(&w, ja ? "ハッシュチェーン: " : "Hash chain: ");
    {
        char ver[128];
        writer vw = {ver, sizeof(ver), 0};
        ver[0] = '\0';
        w_verify(&vw, meta);
        w_esc(&w, ver);
    }
    w_put(&w, "</p>\n<table>\n");
    h_row(&w, ja ? "期間内の件数" : "Entries in period",
          rep->total);
    h_row(&w, ja ? "全件数" : "Entries total", rep->total_all);
    if (rep->malformed > 0) {
        h_row(&w, ja ? "形式異常の行" : "Malformed lines",
              rep->malformed);
    }
    h_row(&w, ja ? "ログイン/解除 成功"
                 : "Login/unlock success",
          rep->login_ok);
    h_row(&w, ja ? "ログイン/解除 失敗"
                 : "Login/unlock failure",
          rep->login_fail);
    h_row(&w, ja ? "拒否 (*-deny)" : "Denials (*-deny)",
          rep->deny);
    h_row(&w, ja ? "うちファイアウォール拒否"
                 : "of which firewall denials",
          rep->fw_deny);
    h_row(&w, ja ? "セキュリティ関連"
                 : "Security events",
          rep->security_total);
    h_row(&w, ja ? "ロックアウト" : "Lockouts", rep->lockout);
    h_row(&w, ja ? "ドライバ拒否" : "Driver refused",
          rep->driver_refused);
    h_row(&w, ja ? "セキュリティ失敗" : "Security failures",
          rep->security_fail);
    h_row(&w, ja ? "リモート失敗" : "Remote failures",
          rep->remote_fail);
    h_row(&w, ja ? "アプリ異常終了" : "App crashes",
          rep->app_crash);
    h_row(&w, ja ? "ファイアウォール変更"
                 : "Firewall changes",
          rep->fw_changes);
    h_row(&w, ja ? "鍵・認証の変更" : "Key/auth changes",
          rep->key_changes);
    h_row(&w, ja ? "保管庫イベント" : "Vault events",
          rep->vault_events);
    h_row(&w, ja ? "アカウント変更" : "Account changes",
          rep->account_changes);
    w_put(&w, "</table>\n<h2>");
    w_put(&w, ja ? "種別ごとの件数" : "By event type");
    w_put(&w, "</h2>\n<table>\n<tr><th>");
    w_put(&w, ja ? "種別" : "Event");
    w_put(&w, "</th><th>");
    w_put(&w, ja ? "件数" : "Count");
    w_put(&w, "</th></tr>\n");
    for (int i = 0; i < rep->distinct; i++) {
        w_put(&w, "<tr><td>");
        w_esc(&w, rep->types[i].name);
        w_put(&w, "</td><td>");
        w_num(&w, rep->types[i].count);
        w_put(&w, "</td></tr>\n");
    }
    w_put(&w, "</table>\n");
    if (rep->types_overflow > 0) {
        w_put(&w, "<p>");
        w_put(&w, ja ? "種別表の上限を超えた分: "
                     : "Beyond the type table: ");
        w_num(&w, rep->types_overflow);
        w_put(&w, ja ? " 件</p>\n" : " entries</p>\n");
    }
    w_put(&w, "<h2>");
    w_put(&w, ja ? "セキュリティ関連イベント"
                 : "Security events");
    w_put(&w, "</h2>\n<table>\n<tr><th>seq</th><th>");
    w_put(&w, ja ? "時刻" : "Time");
    w_put(&w, "</th><th>");
    w_put(&w, ja ? "種別" : "Event");
    w_put(&w, "</th><th>");
    w_put(&w, ja ? "詳細" : "Detail");
    w_put(&w, "</th></tr>\n");
    for (int i = 0; i < rep->highlights; i++) {
        w_put(&w, "<tr><td>");
        w_num(&w, rep->hl[i].seq);
        w_put(&w, "</td><td>");
        w_esc(&w, rep->hl[i].time);
        w_put(&w, "</td><td>");
        w_esc(&w, rep->hl[i].event);
        w_put(&w, "</td><td>");
        w_esc(&w, rep->hl[i].detail);
        w_put(&w, "</td></tr>\n");
    }
    w_put(&w, "</table>\n");
    if (rep->highlights_overflow > 0) {
        w_put(&w, "<p>");
        w_put(&w, ja ? "ほか " : "And ");
        w_num(&w, rep->highlights_overflow);
        w_put(&w, ja ? " 件は省略</p>\n"
                     : " more, omitted</p>\n");
    }
    w_put(&w, "</body>\n</html>\n");
    return w_done(&w);
}
