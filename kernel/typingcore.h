/* PrismOS — タイピング練習の純粋ロジック
 *
 * 課題文 (レベル別) と、入力判定・正打率・速度 (WPM) の
 * 整数演算。速度は正しく打てた文字数から
 * (文字数/5) / 分 で求める一般的な定義。
 */
#ifndef PRISM_TYPINGCORE_H
#define PRISM_TYPINGCORE_H

#include <stddef.h>
#include <stdint.h>

#define TYPING_LEVELS 3
#define TYPING_TEXTS_PER_LEVEL 3

const char *typing_text(int level, int index);
int typing_text_count(int level);

typedef struct {
    int pos;       /* 次に打つ位置 */
    int correct;   /* 正打数 */
    int incorrect; /* 誤打数 */
    int done;
} typing_state;

void typing_init(typing_state *st);
/* 1 文字入力。1=正打、0=誤打、-1=完了後/対象外。 */
int typing_feed(typing_state *st, const char *text, int c);
/* 正打率 (パーミル、0..1000)。入力が無ければ 1000。 */
int typing_accuracy_permille(const typing_state *st);
/* WPM (整数)。elapsed_sec が 0 以下なら 0。 */
int typing_wpm(const typing_state *st, int elapsed_sec);
/* 結果履歴 1 行 "level correct incorrect wpm" の整形と解析。 */
int typing_format_result(char *buf, size_t cap, int level,
                         const typing_state *st, int wpm);
int typing_parse_result(const char *line, int *level, int *correct,
                        int *incorrect, int *wpm);

#endif /* PRISM_TYPINGCORE_H */
