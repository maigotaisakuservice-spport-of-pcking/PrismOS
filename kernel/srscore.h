/* PrismOS — 間隔反復学習の純粋ロジック
 * (110 本プログラム第 50 弾、83/110)。
 *
 * SM-2 系のスケジューリングを整数演算のみで行う。
 * 易しさ係数 (ease) は 100 倍した整数で持ち
 * (初期 250、下限 130、上限 280)、間隔は日単位、
 * 期日は 1970-01-01 からの日数で表す。
 *
 * 保存形式 (1 行 1 枚、タブ区切り):
 *   表<TAB>裏<TAB>連続正解<TAB>忘却回数<TAB>ease<TAB>
 *   間隔日数<TAB>期日(日数)
 */
#ifndef PRISM_SRSCORE_H
#define PRISM_SRSCORE_H

#include <stddef.h>
#include <stdint.h>

#define SRS_MAX_CARDS 128
#define SRS_TEXT_MAX 96
#define SRS_EASE_INIT 250
#define SRS_EASE_MIN 130
#define SRS_EASE_MAX 280
#define SRS_INTERVAL_MAX 3650

/* 評価。 */
enum {
    SRS_AGAIN = 0,
    SRS_HARD = 1,
    SRS_GOOD = 2,
    SRS_EASY = 3
};

typedef struct {
    char front[SRS_TEXT_MAX];
    char back[SRS_TEXT_MAX];
    int reps;     /* 連続して思い出せた回数 */
    int lapses;   /* Again の回数 */
    int ease;     /* 100 倍 */
    int interval; /* 日 */
    int due;      /* 期日 (日数) */
} srs_card;

/* 年月日から 1970-01-01 からの日数へ。 */
int srs_days_from_ymd(int year, int month, int day);

/* 新規カードの初期値で埋める (期日は today)。 */
void srs_card_init(srs_card *c, int today);

/* 評価を適用し、間隔と期日を更新する。
 * 戻り値は新しい間隔 (日)。 */
int srs_grade(srs_card *c, int grade, int today);

/* today までに期日が来ている枚数。 */
int srs_due_count(const srs_card *cards, int n, int today);

/* 次に出題すべきカードの番号。期日の来たものが
 * 無ければ -1。期日が最も早いものを選ぶ。 */
int srs_next_due(const srs_card *cards, int n, int today);

/* 最も早い期日。カードが無ければ -1。 */
int srs_earliest_due(const srs_card *cards, int n);

/* テキストをデッキへ解析する。戻り値は読めた枚数、
 * 壊れた行は読み飛ばす。 */
int srs_parse(const char *text, size_t len, srs_card *cards,
              int cap);

/* デッキをテキストへ書き出す。書いたバイト数、
 * 容量不足は -1。 */
int srs_write(const srs_card *cards, int n, char *buf,
              size_t cap);

#endif /* PRISM_SRSCORE_H */
