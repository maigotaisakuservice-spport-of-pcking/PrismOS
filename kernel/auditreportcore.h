/* PrismOS - 監査レポート生成の純粋ロジック (第40弾 49/110)
 *
 * 監査ログのテキストを期間で集計し、テキスト/HTML の
 * レポートに整形するだけの層。ファイルや権限には触ら
 * ないのでホストテストできる。ログの形式は security.h
 * の通り:
 *   seq=<n> time=<YYYY-MM-DD HH:MM:SS> event=<名前>
 *   detail=<内容> prev=<64桁16進> hash=<64桁16進>
 *
 * 集計は件数と、セキュリティ関連イベントの抜粋 (時刻・
 * 種別・詳細) だけを返す。詳細は監査ログに記録された
 * 文字列そのもので、PIN・パスワード・鍵は監査ログ自体
 * に記録されない前提 (記録側の規律)。HTML 整形では
 * 詳細などの文字列を必ずエスケープするので、ログ内容
 * で HTML が壊れたり注入されたりしない。
 *
 * ハッシュチェーンの検証自体は security.c の
 * audit_verify が正本で、ここは結果を受け取って載せる
 * だけ。 */
#ifndef PRISM_AUDITREPORTCORE_H
#define PRISM_AUDITREPORTCORE_H

#include <stddef.h>
#include <stdint.h>

/* 期間の選び方。 */
enum {
    AUDITREPORT_TODAY = 0,  /* 今日 */
    AUDITREPORT_LAST7 = 1,  /* 直近 7 日 (今日を含む) */
    AUDITREPORT_ALL = 2,    /* 全期間 */
    AUDITREPORT_CUSTOM = 3  /* 日付範囲の指定 */
};

/* 種別表と抜粋の上限。監査ログ自体が最大約 80 件
 * (AUDIT_MAX_ENTRIES) なので通常は収まる。超えた分は
 * overflow 件数として正直に出す。 */
#define AUDITREPORT_MAX_TYPES 64
#define AUDITREPORT_MAX_HIGHLIGHTS 40

typedef struct {
    char name[25]; /* イベント名 (24 文字まで) */
    int count;
} auditreport_type;

/* セキュリティ関連イベントの抜粋 1 件。 */
typedef struct {
    int seq;
    char time[20];   /* "YYYY-MM-DD HH:MM:SS" */
    char event[25];
    char detail[49]; /* 監査ログの詳細 (48 文字まで) */
} auditreport_highlight;

typedef struct {
    int total_all; /* 形式の合う全件数 */
    int total;     /* 期間内の件数 */
    int malformed; /* 形式の合わない行の数 */
    int distinct;  /* 期間内の種別数 (types の有効件数) */
    int types_overflow; /* 種別表に入らなかった件数 */
    int32_t first_day;  /* 全件中の最古の日 (無ければ 0) */
    int32_t last_day;   /* 全件中の最新の日 (無ければ 0) */
    /* 期間内の内訳。 */
    int login_ok;    /* login-ok / login-2fa / login-usbkey /
                        unlock / bio-ok */
    int login_fail;  /* login-fail / login-2fa-fail /
                        unlock-fail / bio-fail */
    int deny;        /* *-deny 全般 (app-deny 等) */
    int fw_deny;     /* うち fw-deny */
    int security_total; /* セキュリティ関連イベント総数 */
    int lockout;
    int driver_refused;
    int security_fail; /* 管理者 PIN 拒否 */
    int remote_fail;
    int app_crash;
    int fw_changes;     /* fw-add/delete/default/clear */
    int key_changes;    /* usbkey/totp/証明書ピンの変更 */
    int vault_events;   /* vault-* */
    int account_changes; /* user 系/passwd/account-migrate */
    auditreport_type types[AUDITREPORT_MAX_TYPES];
    int highlights; /* hl の有効件数 */
    int highlights_overflow;
    auditreport_highlight hl[AUDITREPORT_MAX_HIGHLIGHTS];
} auditreport;

/* 年月日を日数 (1970-01-01 = 0) にする。実在しない
 * 日付や範囲外は -1。 */
int auditreport_day_from_ymd(int year, int month, int day,
                             int32_t *out_day);

/* "YYYY-MM-DD" を厳密に読む。成功 0、失敗 -1。 */
int auditreport_parse_day(const char *text, int32_t *out_day);

/* 日数を "YYYY-MM-DD" にする。out は 11 バイト以上。 */
void auditreport_format_day(int32_t day, char *out);

/* 期間から [from, to] (両端含む) を決める。ALL は
 * 十分広い範囲を返す。CUSTOM は custom_from/to を
 * そのまま使う (from > to なら -1)。period が不正でも
 * -1。today は今日の日数。 */
int auditreport_period_range(int period, int32_t today,
                             int32_t custom_from,
                             int32_t custom_to,
                             int32_t *out_from, int32_t *out_to);

/* セキュリティ関連イベントか (抜粋と総数の対象)。
 * 拒否・認証失敗・ロックアウト・ドライバ拒否・
 * セキュリティ失敗・リモート失敗・異常終了・
 * ファイアウォール/鍵/保管庫/アカウント/ポリシーの
 * 変更など。 */
int auditreport_is_security_event(const char *event);

/* ログを集計する。from/to は両端含む日数。形式の
 * 合わない行は malformed に数えて飛ばす。types は
 * 件数の多い順 (同数は名前順) に並べる。 */
void auditreport_aggregate(const char *log, size_t len,
                           int32_t from_day, int32_t to_day,
                           auditreport *out);

/* HTML エスケープ (& < > " ')。書いたバイト数
 * (NUL 除く) を返す。入り切らない分は切る。 */
size_t auditreport_html_escape(const char *src, char *buf,
                               size_t cap);

/* レポート整形の入力 (集計結果以外)。 */
typedef struct {
    int period;          /* AUDITREPORT_* */
    int32_t from_day;
    int32_t to_day;
    const char *generated; /* 生成時刻 19 文字か NULL */
    int sealed;          /* 1 = 復号前で中身を読めない */
    int verify_rc;       /* audit_verify の戻り値 */
    int verify_count;    /* audit_verify の件数 */
    int bad_seq;         /* 壊れていた seq (無ければ 0) */
    int ja;              /* 1 = 日本語ラベル */
} auditreport_meta;

/* テキストレポートを作る。書いたバイト数 (NUL 除く)。
 * cap が足りなければ切れた分だけ書く。 */
size_t auditreport_format_text(const auditreport *rep,
                               const auditreport_meta *meta,
                               char *buf, size_t cap);

/* HTML レポートを作る。ログ由来の文字列はすべて
 * エスケープする。 */
size_t auditreport_format_html(const auditreport *rep,
                               const auditreport_meta *meta,
                               char *buf, size_t cap);

#endif /* PRISM_AUDITREPORTCORE_H */
