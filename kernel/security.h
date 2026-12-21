/* PrismOS — セキュリティの純粋ロジック (フェーズ14)
 *
 * ハードウェアに触らないので、カーネルとホストテストで
 * 同じソースを使う。
 *
 *   * エントロピープール: キー・マウス・時刻などの出来事を
 *     混ぜ、SHA-256 で乱数バイト列を作る。同じ出来事の列
 *     からは同じ列が出る (ホストテストで確かめられる)。
 *     ハードウェア乱数 (RDRAND) は entropy_hw.c が別に
 *     扱い、あればここに混ぜる。
 *   * 監査ログ: 各エントリが前のエントリのハッシュを含む
 *     ハッシュチェーン。改ざんすると検証で見つかる。
 *   * 許可リスト: 起動してよいアプリの一覧。
 *   * リモート操作: サーバの指示ファイルの解析と、設定の
 *     読み書き。
 *   * 監査の書き込み先 (ファイル) はカーネル側が決める:
 *     audit_log_event() は登録された sink が無ければ何も
 *     しない。ホストテストでは sink を付け替えて確かめる。
 */
#ifndef PRISM_SECURITY_H
#define PRISM_SECURITY_H

#include <stddef.h>
#include <stdint.h>

/* ---- エントロピープール ---- */

/* プールを初期化する。 */
void entropy_init(void);

/* 出来事を 1 つ混ぜる (キー入力・マウス・時刻など)。 */
void entropy_add(uint32_t value);

/* プールから n バイトの乱数を作る。out は n バイト以上あること。
 * 同じ初期状態と同じ出来事の列からは、同じ列が出る。 */
void entropy_bytes(uint8_t *out, size_t n);
void entropy_reseed(void);

/* ---- 監査ログ ---- */

/* 監査ログに入るエントリは最大で約 80 件 (1 行約 200 バイト、
 * 容量はファイル上限いっぱいの 16384 バイト)。1 行の形:
 *   seq=<n> time=<YYYY-MM-DD HH:MM:SS> event=<名前>
 *   detail=<内容> prev=<64桁16進> hash=<64桁16進>
 * hash = SHA-256(prev || "|" || seq || "|" || time || "|"
 *                || event || "|" || detail) の 16 進 64 桁。
 * 古いエントリは先頭から捨てる (容量のため)。
 * 捨てた分だけ先頭の prev は検証できないが、それ以降の
 * 連鎖は検証できる。
 * 保存時は他の利用者ファイルと同じく AES-256-CTR で暗号化
 * する (persist 側)。RAM 上 (VFS) では平文で扱い、暗号文の
 * まま読み込まれた間は追記を保留する (shell.c の sink)。 */
#define AUDIT_MAX_ENTRIES 80
#define AUDIT_LOG_CAP 16384

/* log (NUL 終端のテキスト、cap バイト) に 1 件追加する。
 * 成功したら 0、入らなければ -1。time は 19 文字
 * "YYYY-MM-DD HH:MM:SS"。event は 24 文字まで、detail は
 * 48 文字まで (超えた分は切る)。 */
int audit_append(char *log, size_t cap, const char *time19,
                 const char *event, const char *detail);

/* 連鎖を検証する。*out_count に件数、*out_bad_seq に最初に
 * 壊れていたエントリの seq (無ければ 0) を入れる。
 * 戻り値: 0 = 全部正しい、-1 = 壊れている、-2 = 形式が壊れている。 */
int audit_verify(const char *log, size_t len, int *out_count,
                 int *out_bad_seq);

/* エントリの件数を数える。 */
int audit_count(const char *log, size_t len);

/* 監査イベントの書き込み先。カーネル側 (shell.c) が登録する。
 * 未登録なら audit_log_event() は何もしない。 */
typedef void (*audit_sink_fn)(const char *event, const char *detail);
void audit_set_sink(audit_sink_fn sink);

/* 1 件記録する (sink 経由。未登録なら何もしない)。 */
void audit_log_event(const char *event, const char *detail);

/* ---- アプリ許可リスト ---- */

/* デスクトップのアプリ 16 個 (desktop.c の並びと同じ)。 */
#define SEC_APP_COUNT 134

/* アプリ名から番号 (0〜15)、無ければ -1。 */
int sec_app_id(const char *name);

/* 番号からアプリ名。範囲外なら ""。 */
const char *sec_app_name(int id);

/* 許可リストのテキストを allowed[16] に読む。
 *   "all" / 空 / 無い → 全部 1。
 *   "terminal,files,music" → 書かれたものだけ 1。
 * 知らない名前は無視する。戻り値は読めた行数 (0 でもよい)。 */
int allowlist_parse(const char *text, size_t len, int *allowed);

/* allowed[16] をテキストにする。"all" かカンマ区切り。
 * buf には NUL 込みで入る。書いたバイト数 (NUL 除く) を返す。 */
size_t allowlist_serialize(const int *allowed, char *buf, size_t cap);

/* そのアプリを起動してよいか。Terminal / Files / Settings は
 * 常に 1 (これらを止めると管理自体ができなくなるため)。 */
int sec_app_allowed(const int *allowed, int app_id);

/* ---- ロックアウト (連続失敗の追跡) ---- */

/* PIN 照合の連続失敗を数え、許容回数に達したら一定時間
 * ロックする状態機械。ログイン (shell.c login_flow) とロック
 * 画面 (desktop.c) は従来どおり自前の実装を持つが、管理者
 * PIN ゲート (shell.c admin_check / admin_check_pin) は
 * この共有実装を使う (ペネトレーションテスト F5)。
 * 時刻は呼び出し側が epoch 秒で渡す (純粋ロジックに保ち、
 * ホストテスト可能にするため)。 */
typedef struct {
    int failures;          /* 連続失敗回数 */
    uint32_t locked_until; /* この時刻までロック。0 = ロック無し。
                            * UINT32_MAX = 期限なし (下記)。 */
} prism_lockout;

void lockout_init(prism_lockout *lo);

/* now 時点でロック中なら 1。期限が過ぎていれば失敗回数を
 * 数え直して 0 を返す (ロック画面と同じ振る舞い)。 */
int lockout_locked(prism_lockout *lo, uint32_t now);

/* 照合成功: 失敗回数とロックをリセットする。 */
void lockout_success(prism_lockout *lo);

/* 照合失敗を 1 回記録する。attempts は設定の許容回数
 * (1〜10 に丸める)。失敗が attempts に達したらロックして
 * 1 を返す (それ以外は 0)。
 * seconds > 0: now + seconds までロックし、失敗回数は
 * 数え直す。seconds == 0: 設定の取り決めは「回数を超えたら
 * 止まる」(ログインは停止、ロック画面は停止) — ゲートでは
 * 機械全体は止めず、再起動までロックし続ける。 */
int lockout_fail(prism_lockout *lo, uint32_t now, int attempts,
                 uint32_t seconds);

/* ---- PIN ポリシー ---- */

/* PIN が規則に合うか。min_len (4〜16) 以上で、require_digit が
 * 1 なら数字を 1 つ以上含む。表示可能文字のみ。 */
int sec_pin_policy_ok(const char *pin, int min_len, int require_digit);

/* ---- リモート操作 ---- */

/* サーバの指示ファイルの形:
 *   action=lock | wipe | none
 *   token=<64桁16進>
 * action_out と token_out に取り出す。戻り値: 0 = 読めた、
 * -1 = action が無い。token が無ければ token_out は ""。 */
int remote_parse(const char *text, size_t len, char *action_out,
                 size_t action_cap, char *token_out, size_t token_cap);

/* リモート設定 "remote.conf" の中身:
 *   host=<ホスト> path=<パス> token=<64桁16進> enabled=on|off */
typedef struct {
    char host[64];
    char path[128];
    char token[65];
    int enabled;
} sec_remote_config;

void remote_config_defaults(sec_remote_config *cfg);

/* 設定をテキストにする。書いたバイト数 (NUL 除く) を返す。 */
size_t remote_config_serialize(const sec_remote_config *cfg, char *buf,
                               size_t cap);

/* テキストから設定を読む。知らない行は無視する。
 * 1 つでも知っているキーが読めたら 1、無ければ 0。 */
int remote_config_parse(sec_remote_config *cfg, const char *text,
                        size_t len);

/* ---- Prism Security の検出ルール (110 本プログラム第 7 弾) ----
 *
 * 振る舞い・ルールベースの検出。機械学習は使わない。
 * ここは純粋ロジックだけを持つ: 監査イベントの分類、
 * 件数としきい値の判定、ポリシー姿勢の判定、完全性
 * 基準値 (ベースライン) の読み書き。ファイルの実測と
 * 表示はデスクトップ側 (desktop.c) が行う。 */

/* 検出の深刻度。警告は WARN 以上を指す。 */
#define SEC_SEV_INFO 0
#define SEC_SEV_WARN 1
#define SEC_SEV_HIGH 2

/* 監査イベントの分類。 */
enum {
    SEC_EV_OTHER = 0,
    SEC_EV_DENY,           /* *-deny (管理操作の拒否) */
    SEC_EV_LOGIN_FAIL,     /* login-fail / unlock-fail /
                              login-2fa-fail */
    SEC_EV_LOCKOUT,        /* lockout */
    SEC_EV_CRASH,          /* app-crash */
    SEC_EV_DRIVER_REFUSED, /* driver-refused */
    SEC_EV_SECURITY_FAIL,  /* security-fail */
    SEC_EV_REMOTE_FAIL     /* remote-fail */
};

/* イベント名を分類する。知らない名前は SEC_EV_OTHER。 */
int sec_event_category(const char *event);

/* 分類ごとの件数 (保持中の監査ログ全体で数える)。 */
typedef struct {
    int deny;
    int login_fail;
    int lockout;
    int crash;
    int driver_refused;
    int security_fail;
    int remote_fail;
} sec_event_counts;

/* 振る舞いルールの番号。表示文は呼び出し側が付ける。 */
enum {
    SEC_RULE_LOGIN_FAIL = 1,
    SEC_RULE_DENY,
    SEC_RULE_CRASH,
    SEC_RULE_LOCKOUT,
    SEC_RULE_DRIVER_REFUSED,
    SEC_RULE_SECURITY_FAIL,
    SEC_RULE_REMOTE_FAIL,
    SEC_RULE_PIN_SHORT,
    SEC_RULE_GUEST_LOGIN,
    SEC_RULE_USB_MEDIA,
    SEC_RULE_AUTO_SECURITY
};

/* ルール判定の結果 1 件。count は根拠になった実件数
 * (姿勢ルールでは 0)。 */
typedef struct {
    int rule;
    int severity;
    int count;
} sec_rule_hit;

/* 振る舞いルール。しきい値はここが正本:
 *   ログイン失敗 10 件以上 = 高、5 件以上 = 警告
 *   管理操作の拒否 3 件以上 = 警告
 *   ゲスト異常終了 3 件以上 = 警告
 *   ロックアウト 1 件以上 = 警告
 *   ドライバ署名拒否 1 件以上 = 警告
 *   管理者 PIN 拒否 (security-fail) 1 件以上 = 高
 *   リモート操作の失敗 3 件以上 = 警告
 * 通常操作ではどれも出ない。out に最大 cap 件書き、
 * 書いた件数を返す。 */
int sec_behavior_evaluate(const sec_event_counts *counts,
                          sec_rule_hit *out, int cap);

/* ポリシー姿勢の入力 (実測値をそのまま渡す)。 */
typedef struct {
    int pin_min_len;
    int guest_login;
    int usb_block;     /* 1 = 外部メディアを遮断中 */
    int auto_security; /* 1 = 自動セキュリティ更新オン */
} sec_posture;

/* 姿勢ルール (すべて情報レベル):
 *   PIN 最小長 6 未満 / ゲストログイン許可 /
 *   外部メディア許可 / 自動セキュリティ更新オフ。
 * 既定値では出るものがあるが、警告ではない。 */
int sec_posture_evaluate(const sec_posture *posture,
                         sec_rule_hit *out, int cap);

/* ---- 完全性ベースライン ----
 * 保護ファイルの基準値。1 行の形:
 *   <名前> <SHA-256 の 16 進 64 桁> <バイト数>
 * 名前に空白は無い前提 (保護ファイル名は固定集合)。
 * 保存先ファイル自体も保護対象にする (desktop.c)。 */
#define SEC_BASELINE_MAX 16

typedef struct {
    char name[32];
    char hash_hex[65];
    uint64_t size;
} sec_baseline_entry;

/* テキストを読む。形式の合わない行は無視する。
 * 読めた件数を返す (最大 cap)。 */
int sec_baseline_parse(const char *text, size_t len,
                       sec_baseline_entry *out, int cap);

/* テキストにする。書いたバイト数 (NUL 除く) を返す。
 * 入り切らなければ 0。 */
size_t sec_baseline_format(const sec_baseline_entry *entries,
                           int count, char *buf, size_t cap);

/* 名前で引く。無ければ NULL。 */
const sec_baseline_entry *sec_baseline_lookup(
    const sec_baseline_entry *entries, int count,
    const char *name);

#endif /* PRISM_SECURITY_H */
