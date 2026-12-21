/* PrismOS — 正規表現エンジンの純粋ロジック
 * (110 本プログラム第 22 弾)
 *
 * 自前実装の正規表現エンジン。ハードウェアに触ら
 * ないので、ホスト単体テスト (tests/test_regex.c) と
 * 分離ゲスト (apps/app-regex.c) で同じソースを使う。
 * 浮動小数点は使わない。
 *
 * 実行方式は NFA シミュレーション (優先度付きスレッド
 * 列を 1 文字ずつ進める方式) で、指数的なバック
 * トラックが原理的に起きない。入力長 × プログラム長
 * に比例する時間で終わる。それでも安全弁として
 * ステップ上限を持ち、超過したら REGEX_ERR_STEPS を
 * 返して打ち切る (呼び出し側はその旨を表示すること。
 * 黙って「一致なし」にしない)。
 *
 * 対応する構文:
 *   リテラル (UTF-8 の 1 文字単位で照合)
 *   .            改行以外の任意の 1 文字
 *   [abc] [a-z] [^...]   文字クラス (範囲・否定)
 *   \d \w \s \D \W \S    種別クラス (クラス内でも可)
 *   \. \* \\ 等          メタ文字のエスケープ
 *   \n \r \t \f \v       制御文字
 *   \xHH \uHHHH \u{H...} コードポイント指定
 *   * + ? {n} {n,} {n,m} 量指定子 (貪欲と非貪欲 *? 等)
 *   ( ) キャプチャ、(?: ) 非キャプチャ
 *   | 選択
 *   ^ $ アンカー (複数行フラグで各行の行頭/行末)
 *   \A \z 文字列全体の先頭/末尾、\b \B 単語境界
 *   フラグ i (大文字小文字無視、ASCII のみ)
 *   フラグ m (複数行)
 *
 * 対応しないものは構文エラー (REGEX_ERR_UNSUPPORTED)
 * として位置付きで返す。黙って無視しない:
 *   後方参照 (\1、\k<名前>)、先読み/後読み ((?= 等)、
 *   名前付きグループ、原子グループ (?> )、所有量指定子
 *   (a++ 等)、インラインフラグ ((?i) 等)、
 *   Unicode プロパティ (\p{...})、POSIX クラス
 *   ([[:alpha:]] 等)。
 *
 * 文字の扱い:
 *   \d は ASCII の数字、\w は [A-Za-z0-9_] と
 *   U+0080 以上の文字 (日本語の文字も単語文字として
 *   扱う近似)、\s は空白類と全角空白 U+3000。
 *   大文字小文字無視は ASCII のみ。
 *   不正な UTF-8 バイトは 1 バイトを 1 文字として扱う。
 *
 * 空の繰り返し (例 (a?)* ) では、最後の空の繰り返し
 * でキャプチャが上書きされず、直前の空でない繰り返し
 * の値が残る場合がある (NFA シミュレーションの
 * 性質。一致位置そのものは通常どおり)。
 *
 * 上限 (超えたら構文エラー。黙って切り捨てない):
 *   キャプチャグループ 16 個まで、量指定子の回数
 *   255 まで、ネスト 48 段まで、コンパイル後の
 *   プログラム 512 命令まで。
 *
 * regex_t は大きい (スレッド列を持つため約 260KB)。
 * スタックには置かず、静的領域に置くこと。
 */
#ifndef PRISM_REGEX_H
#define PRISM_REGEX_H

#include <stddef.h>
#include <stdint.h>

#define REGEX_MAX_GROUPS 16
#define REGEX_MAX_PROG 512
#define REGEX_MAX_NODES 384
#define REGEX_MAX_CLASSES 64
#define REGEX_MAX_REPEAT 255
#define REGEX_DEFAULT_STEP_LIMIT 1000000u

/* フラグ。 */
#define REGEX_F_ICASE 1u     /* i: 大文字小文字無視 */
#define REGEX_F_MULTILINE 2u /* m: 複数行アンカー */

/* エラー番号 (0 = 成功)。 */
#define REGEX_OK 0
#define REGEX_ERR_SYNTAX (-1)      /* 構文が読めない */
#define REGEX_ERR_UNSUPPORTED (-2) /* 未対応の構文 */
#define REGEX_ERR_TOO_BIG (-3)     /* 上限超過 */
#define REGEX_ERR_STEPS (-4)       /* ステップ上限超過 */
#define REGEX_ERR_BAD_ARG (-5)     /* 引数が不正 */

/* エラーの詳細種別 (regex_error_detail)。 */
enum {
    REGEX_DET_NONE = 0,
    REGEX_DET_UNBALANCED_PAREN,  /* 閉じていない ( */
    REGEX_DET_UNBALANCED_CLASS,  /* 閉じていない [ */
    REGEX_DET_BAD_ESCAPE,        /* 読めないエスケープ */
    REGEX_DET_UNSUPPORTED,       /* 未対応の構文 */
    REGEX_DET_BAD_REPEAT,        /* 量指定子の誤用 */
    REGEX_DET_REPEAT_RANGE,      /* {n,m} で n > m 等 */
    REGEX_DET_TOO_MANY_GROUPS,   /* グループが多すぎる */
    REGEX_DET_TOO_BIG,           /* パターンが大きすぎる */
    REGEX_DET_BAD_CLASS_RANGE,   /* [z-a] 等 */
    REGEX_DET_TRAILING_ESCAPE,   /* 末尾の \ */
    REGEX_DET_UNEXPECTED,        /* 予期しない文字 */
    REGEX_DET_NESTING,           /* ネストが深すぎる */
};

/* 1 件の一致。caps[0..1] が全体、caps[2g..2g+1] が
 * グループ g (1 始まり)。参加しなかったグループは
 * 開始位置が -1。位置はバイト位置。 */
typedef struct {
    int start;
    int end;
    int group_count;
    int caps[2 * (REGEX_MAX_GROUPS + 1)];
} regex_match;

/* コンパイル済みパターンと作業領域。 */
typedef struct regex_s regex_t;

/* パターンをコンパイルする。成功したら REGEX_OK。
 * 失敗したらエラー番号を返し、*err_pos (NULL 可) に
 * パターン内のバイト位置、regex_error_detail() で
 * 詳細種別が取れる。 */
int regex_compile(regex_t *re, const char *pattern,
                  uint32_t flags, int *err_pos);

/* ステップ上限を設定する (0 = 既定値に戻す)。
 * コンパイルのたびに既定値へ戻る。 */
void regex_set_step_limit(regex_t *re, uint32_t limit);

/* 直近の検索/全件検索/置換で使ったステップ数。 */
uint32_t regex_steps_used(const regex_t *re);

/* text[start..len) から最初の一致を探す。
 * 戻り値: 1 = 一致あり (*out に入る)、0 = 一致なし、
 * 負 = エラー (REGEX_ERR_STEPS 等)。 */
int regex_search(regex_t *re, const char *text, size_t len,
                 size_t start, regex_match *out);

/* 全件検索。matches に最大 max_matches 件まで入れ、
 * 入れた件数を返す (負はエラー)。それ以上一致が
 * あった場合は *truncated (NULL 可) に 1 を入れて
 * 打ち切る。空の一致の次は 1 文字進めて続ける。
 * ステップ上限は全件を通して共有する。 */
int regex_find_all(regex_t *re, const char *text, size_t len,
                   regex_match *matches, int max_matches,
                   int *truncated);

/* 全置換のプレビューを作る。repl 内の $1..$9、
 * ${n}、$& (全体)、$$ (ドル記号そのもの) を展開する。
 * 参加しなかったグループは空文字になる。$ の後ろが
 * 上記以外なら $ を含めてそのまま出す。
 * out へ NUL 終端で書き、置換した件数を返す
 * (負はエラー)。入りきらない場合は入る分だけ書いて
 * *truncated (NULL 可) に 1 を入れる。 */
int regex_replace_all(regex_t *re, const char *text,
                      size_t len, const char *repl,
                      char *out, size_t out_cap,
                      int *truncated);

/* エラー詳細種別 (直近のコンパイルのもの)。 */
int regex_error_detail(const regex_t *re);

/* グループ数 (コンパイル成功後)。 */
int regex_group_count(const regex_t *re);

/* ---- 内部表現 (静的確保のため公開する) ---- */

#define REGEX_CLASS_RANGES 24
#define REGEX_CLASS_BUILTINS 8

typedef struct {
    uint8_t op;
    int32_t x;  /* 飛び先 / クラス番号 / 保存スロット */
    int32_t y;  /* SPLIT の第 2 飛び先 */
    uint32_t cp; /* CHAR のコードポイント */
} regex_inst;

typedef struct {
    int negated;
    int nranges;
    uint32_t ranges[REGEX_CLASS_RANGES][2];
    int nbuiltins;
    uint8_t builtins[REGEX_CLASS_BUILTINS]; /* 種別|否定<<4 */
} regex_class;

typedef struct {
    int type;
    uint32_t cp;
    int cls;
    int group; /* 0 = 非キャプチャ、1.. = 番号 */
    int child; /* 先頭の子ノード番号 (-1 = なし) */
    int next;  /* 兄弟ノード番号 (-1 = なし) */
    int min;
    int max; /* -1 = 上限なし */
    int greedy;
} regex_node;

typedef struct {
    int pc;
    int caps[2 * (REGEX_MAX_GROUPS + 1)];
} regex_thread;

struct regex_s {
    uint32_t flags;
    int group_count;
    int prog_len;
    int node_count;
    int class_count;
    int err_detail;
    uint32_t step_limit;
    uint32_t steps_used;
    int aborted;
    regex_inst prog[REGEX_MAX_PROG];
    regex_node nodes[REGEX_MAX_NODES];
    regex_class classes[REGEX_MAX_CLASSES];
    /* NFA シミュレーションの作業領域。 */
    regex_thread clist[REGEX_MAX_PROG];
    regex_thread nlist[REGEX_MAX_PROG];
    regex_thread closure[2 * REGEX_MAX_PROG + 2];
    int visited[REGEX_MAX_PROG];
    int visit_gen;
    int patch[REGEX_MAX_PROG];
};

#endif /* PRISM_REGEX_H */
