/* PrismOS — データベースファイル解析の純粋ロジック
 * (110 本プログラム第 28 弾)
 *
 * SQLite ファイル形式 (データベースファイル形式の
 * 公開仕様) を自前で読む読み取り専用パーサ。
 * ハードウェアに触らないので、ホスト単体テスト
 * (tests/test_dbcore.c) と分離ゲスト
 * (apps/app-dbbrowser.c) で同じソースを使う。
 * 浮動小数点は使わない (実数はビット列から整数
 * 演算だけで十進文字列へ変換する)。
 *
 * 読めるもの:
 *   - 100 バイトのファイルヘッダ (ページサイズ、
 *     文字コード UTF-8 / UTF-16le / UTF-16be、
 *     WAL モードかどうか、スキーマクッキー等)
 *   - スキーマ表 (ルートページ 1) の table / index /
 *     view / trigger 一覧と CREATE 文
 *   - CREATE TABLE 文からの列名・型名・主キー・
 *     NOT NULL・生成列・WITHOUT ROWID の判定
 *   - 表 B-tree (内部・葉) と索引 B-tree
 *     (WITHOUT ROWID 表) の走査、オーバーフロー
 *     ページの連結によるレコード復元
 *   - レコードの値 (NULL / 整数 / 実数 / テキスト /
 *     ブロブ) の表示、値同士の比較 (型順序は
 *     NULL < 数値 < テキスト < ブロブ)、リテラル
 *     との簡易比較 (WHERE 相当)
 *
 * 読めない・やらないもの (画面にも出す):
 *   - 書き込み (INSERT / UPDATE / DELETE)。B-tree の
 *     分割・併合、索引の維持、空きページ管理、
 *     ジャーナルまで揃わないとファイルを壊すため、
 *     本アプリは読み取り専用に徹する。
 *   - WAL ファイル (-wal) の併合。WAL モードの本体
 *     ファイルだけでは最新でない場合がある。
 *   - 式の評価 (生成列・ビュー・既定値・CHECK)。
 *     生成列 (VIRTUAL) は値を持たないのでその旨を
 *     表示する。照合順序は BINARY のみ。
 *   - 暗号化されたデータベース。
 *
 * 悪意ある入力への備え: ページ番号・セル位置・
 * 長さはすべて範囲検査し、ページの再訪 (循環) と
 * 再帰の深さ、レコード長の上限で止める。壊れた
 * 入力はエラー番号で返し、決して範囲外を読まない。
 */
#ifndef PRISM_DBCORE_H
#define PRISM_DBCORE_H

#include <stddef.h>
#include <stdint.h>

/* エラー番号 (0 = 成功)。 */
#define DB_OK 0
#define DB_ERR_FORMAT (-1)  /* 形式として不正・破損 */
#define DB_ERR_LIMIT (-2)   /* 上限超過 */
#define DB_ERR_ARG (-3)     /* 引数が不正 */

/* 上限。ファイル自体の上限はゲスト側が決めるが、
 * ページ数とレコード長はここでも止める。 */
#define DB_MAX_PAGES 8192u
#define DB_MAX_PAYLOAD 1048576u
#define DB_MAX_OBJECTS 48
#define DB_MAX_COLS 24

typedef struct {
    uint32_t page_size;
    uint32_t page_count;   /* ファイル内のページ数 */
    uint32_t header_pages; /* ヘッダ申告のページ数 */
    uint32_t reserved;     /* ページ末尾の予約バイト */
    uint32_t encoding;     /* 1=UTF-8 2=UTF-16le 3=UTF-16be */
    uint32_t write_version; /* 1=通常 2=WAL */
    uint32_t read_version;
    uint32_t schema_cookie;
    uint32_t user_version;
    uint32_t freelist_pages;
    uint32_t table_count;
    uint32_t index_count;
    uint32_t view_count;
    uint32_t trigger_count;
    int objects_truncated; /* DB_MAX_OBJECTS 超過 */
} db_info;

/* スキーマ表の 1 件 (table / index / view / trigger)。 */
typedef struct {
    char type[16];
    char name[96];
    char tbl_name[96];
    uint32_t rootpage;
    char sql[768];
    int sql_truncated;
} db_object;

typedef struct {
    char name[64];
    char decl[40];    /* 型名 (無ければ空) */
    int pk;           /* 0=主キーでない、1..=主キー内の順 */
    int notnull;
    int rowid_alias;  /* INTEGER PRIMARY KEY (rowid の別名) */
    int generated;    /* 1=VIRTUAL 生成列、2=STORED 生成列 */
    int pk_desc;      /* PRIMARY KEY DESC (別名にならない) */
} db_column;

/* 値の型。 */
enum {
    DB_VAL_NULL = 0,
    DB_VAL_INT,
    DB_VAL_REAL,
    DB_VAL_TEXT,
    DB_VAL_BLOB,
    DB_VAL_MISSING /* レコードに列が無い (後から追加された列) */
};

/* WHERE 相当の演算子。 */
enum {
    DB_OP_EQ = 0,
    DB_OP_NE,
    DB_OP_LT,
    DB_OP_LE,
    DB_OP_GT,
    DB_OP_GE,
    DB_OP_CONTAINS,
    DB_OP_IS_NULL,
    DB_OP_NOT_NULL
};

/* ヘッダを検証し、スキーマ表を読んで objects へ入れる。
 * max_objects は呼び出し側の配列長 (DB_MAX_OBJECTS 以下
 * を想定)。件数は *out_count、超過分は
 * info->objects_truncated に立つ。 */
int db_parse(const uint8_t *buf, size_t len, db_info *info,
             db_object *objects, int max_objects,
             int *out_count);

/* CREATE TABLE 文から列を取り出す。without_rowid /
 * virtual_table は NULL 可。列数が max_cols を超えたら
 * *cols_truncated (NULL 可) に立てて先頭だけ返す。 */
int db_parse_columns(const char *sql, db_column *cols,
                     int max_cols, int *out_count,
                     int *without_rowid, int *virtual_table,
                     int *cols_truncated);

/* レコード内の列 index を求める。col は db_parse_columns
 * の並びでの位置。戻り値 -1 はレコードに値が無い
 * (VIRTUAL 生成列)。WITHOUT ROWID では主キー列が
 * 先に並ぶ形式へ写す。 */
int db_record_index(const db_column *cols, int col_count,
                    int col, int without_rowid);

/* 行コールバック。0 を返すと走査を止める (正常終了)。
 * payload は scratch 内を指し、コールバックの間だけ有効。 */
typedef int (*db_row_fn)(void *ctx, int64_t rowid,
                         int has_rowid,
                         const uint8_t *payload,
                         size_t payload_len);

/* 表 (without_rowid=0) または WITHOUT ROWID 表
 * (索引 B-tree) の全行を rowid / 主キー順に走査する。
 * scratch は payload 復元用 (DB_MAX_PAYLOAD まで使う
 * ことがある)。*out_rows に届けた行数。 */
int db_scan(const uint8_t *buf, size_t len,
            const db_info *info, uint32_t rootpage,
            int without_rowid, uint8_t *scratch,
            size_t scratch_cap, db_row_fn fn, void *ctx,
            uint32_t *out_rows);

/* レコードの値の型だけを見る (idx はレコード内の位置、
 * -1 は欠落)。rowid_alias の列はレコード内 NULL でも
 * 整数として扱う。 */
int db_value_type(const uint8_t *payload, size_t payload_len,
                  int idx, int rowid_alias);

/* 値を表示文字列にする。NULL は "NULL"、ブロブは
 * "X'..'" (長い場合は途中まで + *truncated)、テキストは
 * そのまま (UTF-16 は UTF-8 へ変換、制御文字は
 * \xNN 形式)。*out_type は DB_VAL_*。戻り値は書いた
 * 長さ (NUL 終端する)、負はエラー。 */
int db_format_value(uint32_t encoding, const uint8_t *payload,
                    size_t payload_len, int idx,
                    int64_t rowid, int rowid_alias,
                    char *out, size_t cap, int *out_type,
                    int *truncated);

/* 値同士の比較 (並び替え用)。-1 / 0 / 1 を返す。
 * 型順序 NULL < 数値 < テキスト < ブロブ、数値は
 * 整数・実数を混ぜて正確に比べる。 */
int db_compare_values(uint32_t encoding,
                      const uint8_t *pa, size_t la, int ia,
                      int64_t rowida, int aliasa,
                      const uint8_t *pb, size_t lb, int ib,
                      int64_t rowidb, int aliasb);

/* WHERE 相当: 値がリテラル (UTF-8 文字列) に対して
 * 演算子を満たすか。1=満たす、0=満たさない (NULL との
 * 比較は IS NULL / IS NOT NULL 以外すべて 0)。
 * 数値のセルはリテラルが数値なら数値として比べ、
 * テキストのセルは文字列として比べる (列の型親和性
 * までは再現しない)。CONTAINS は部分文字列。 */
int db_value_matches(uint32_t encoding,
                     const uint8_t *payload, size_t payload_len,
                     int idx, int64_t rowid, int rowid_alias,
                     int op, const char *literal);

/* IEEE 754 倍精度のビット列を十進文字列にする
 * (浮動小数点演算なし、有効数字 15 桁)。戻り値は
 * 書いた長さ、負はエラー。 */
int db_format_real_bits(uint64_t bits, char *out, size_t cap);

#endif /* PRISM_DBCORE_H */
