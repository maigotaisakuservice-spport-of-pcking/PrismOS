/* PrismOS — JSON / XML パーサの純粋ロジック
 * (110 本プログラム第 23 弾)
 *
 * 自前実装の JSON / XML パーサと整形・圧縮の
 * 出力器。ハードウェアに触らないので、ホスト単体
 * テスト (tests/test_jsonxml.c) と分離ゲスト
 * (apps/app-jsonxml.c) で同じソースを使う。
 * 浮動小数点は使わない (JSON の数値は元の字句を
 * そのまま保持するので、精度も表記も失われない)。
 *
 * JSON で読めるもの:
 *   オブジェクト / 配列 / 文字列 (エスケープと
 *   \uXXXX、サロゲートペアを含む) / 数値 (整数・
 *   小数・指数。文法だけ検査し字句を保持) /
 *   true / false / null。重複キーはそのまま両方
 *   残す。文字列中の生の制御文字、単独サロゲート、
 *   末尾の余分な内容は構文エラー。
 *
 * XML で読めるもの:
 *   要素 / 属性 (単一引用符・二重引用符) / テキスト /
 *   コメント / 処理命令 / CDATA / 実体参照
 *   (&amp; &lt; &gt; &quot; &apos; と数値文字参照
 *   &#123; &#x7B;)。属性値のタブ・改行は空白へ、
 *   改行コードは \n へ正規化する (XML の規則)。
 *   名前空間は解決せず、接頭辞込みの名前
 *   (例 ns:item) としてそのまま扱う。
 *   DTD と外部実体は読み込まない。外部参照
 *   (SYSTEM / PUBLIC) や実体宣言を含む DOCTYPE、
 *   未定義の実体参照は、理由付きの構文エラーに
 *   する (黙って無視しない)。単純な
 *   <!DOCTYPE 名前> だけはノードとして残す。
 *   文字コード宣言は UTF-8 / US-ASCII のみ対応し、
 *   それ以外は理由付きで拒否する。
 *
 * 整形 (pretty) と圧縮 (minify) の出力:
 *   JSON はインデント 2 空白で整形し、空の
 *   オブジェクト / 配列は {} / [] と書く。文字列は
 *   必要なエスケープだけをして再出力する
 *   (非 ASCII は UTF-8 のまま)。
 *   XML は要素の子だけを持つ要素をインデントして
 *   書き、テキストを含む要素 (混合内容) は中身を
 *   変えないよう 1 行のまま書く。要素間の空白だけの
 *   テキストは整形・圧縮のどちらでも落とす。
 *   空要素は <名前/> と書く。
 *
 * 上限 (超えたら構文エラー。黙って切り捨てない):
 *   入力 65535 バイト、ネスト 64 段、ノード
 *   4096 個、文字列プール 96KB。深いネストや巨大
 *   入力でも再帰は深さ上限で止まり、固まらない。
 *
 * jx_doc は大きい (約 240KB)。スタックには置かず、
 * 静的領域に置くこと。
 */
#ifndef PRISM_JSONXML_H
#define PRISM_JSONXML_H

#include <stddef.h>
#include <stdint.h>

#define JX_MAX_INPUT 65535
#define JX_MAX_DEPTH 64
#define JX_MAX_NODES 4096
#define JX_POOL_SIZE (96 * 1024)

/* 入力形式。 */
#define JX_FMT_AUTO 0
#define JX_FMT_JSON 1
#define JX_FMT_XML 2

/* ノードの種類。 */
enum {
    JX_NULL = 0,
    JX_BOOL,     /* flag: 0 = false、1 = true */
    JX_NUMBER,   /* str: 元の字句 */
    JX_STRING,   /* str: 復号済み文字列 */
    JX_ARRAY,    /* 子: 値 */
    JX_OBJECT,   /* 子: JX_MEMBER */
    JX_MEMBER,   /* str: キー、子: 値 1 個 */
    JX_DOCUMENT, /* 子: DOCTYPE / 処理命令 / ルート要素等 */
    JX_ELEMENT,  /* str: 名前、子: 属性と内容 */
    JX_ATTR,     /* str: 名前、aux: 値 */
    JX_TEXT,     /* str: 復号済みテキスト */
    JX_CDATA,    /* str: 中身そのまま */
    JX_COMMENT,  /* str: 中身 */
    JX_PI,       /* str: 対象、aux: データ */
    JX_DOCTYPE   /* str: 名前 */
};

/* エラー番号 (0 = 成功)。 */
#define JX_OK 0
#define JX_ERR_SYNTAX (-1) /* 構文が読めない */
#define JX_ERR_LIMIT (-2)  /* 上限超過 */

/* エラーの理由 (詳細)。表示文は呼び出し側が持つ。 */
enum {
    JX_DET_NONE = 0,
    JX_DET_EMPTY,          /* 入力が空 */
    JX_DET_TOO_BIG,        /* 入力が大きすぎる */
    JX_DET_TOO_DEEP,       /* ネストが深すぎる */
    JX_DET_TOO_MANY_NODES, /* ノードが多すぎる */
    JX_DET_POOL_FULL,      /* 文字列プール不足 */
    JX_DET_EXPECT_VALUE,   /* 値が来るはずの場所 */
    JX_DET_EXPECT_KEY,     /* オブジェクトのキーが無い */
    JX_DET_EXPECT_COLON,   /* ':' が無い */
    JX_DET_EXPECT_COMMA,   /* ',' か閉じ括弧が無い */
    JX_DET_TRAILING,       /* 末尾に余分な内容 */
    JX_DET_BAD_STRING,     /* 文字列が閉じていない等 */
    JX_DET_BAD_ESCAPE,     /* 不正なエスケープ */
    JX_DET_BAD_UNICODE,    /* 不正な \u / サロゲート */
    JX_DET_BAD_NUMBER,     /* 数値の文法違反 */
    JX_DET_BAD_LITERAL,    /* true/false/null の綴り */
    JX_DET_CONTROL_CHAR,   /* 生の制御文字 */
    JX_DET_BAD_NAME,       /* XML の名前が不正 */
    JX_DET_MISMATCH_TAG,   /* 開始/終了タグ不一致 */
    JX_DET_UNCLOSED_TAG,   /* タグが閉じていない */
    JX_DET_BAD_ATTR,       /* 属性の書き方 */
    JX_DET_DUP_ATTR,       /* 属性の重複 */
    JX_DET_BAD_ENTITY,     /* 実体参照の書き方 */
    JX_DET_UNKNOWN_ENTITY, /* 未定義の実体 (外部実体等) */
    JX_DET_EXTERNAL_DTD,   /* DTD / 外部参照は読まない */
    JX_DET_BAD_COMMENT,    /* コメントの書き方 */
    JX_DET_BAD_CDATA,      /* CDATA の書き方 */
    JX_DET_BAD_PI,         /* 処理命令の書き方 */
    JX_DET_TEXT_OUTSIDE,   /* ルート要素の外のテキスト */
    JX_DET_MULTI_ROOT,     /* ルート要素が複数 */
    JX_DET_NO_ROOT,        /* ルート要素が無い */
    JX_DET_BAD_CHARREF,    /* 数値文字参照が不正 */
    JX_DET_ENCODING,       /* 対応外の文字コード宣言 */
    JX_DET_BAD_MARKUP      /* その他のマークアップ不正 */
};

typedef struct {
    uint8_t kind;
    uint8_t flag;
    int32_t first_child;  /* -1 = 子なし */
    int32_t next_sibling; /* -1 = 次なし */
    int32_t parent;       /* -1 = ルート */
    uint32_t str_off;     /* プール内オフセット */
    uint32_t str_len;
    uint32_t aux_off;
    uint32_t aux_len;
    int32_t src_pos; /* 入力中のバイト位置 */
} jx_node;

typedef struct {
    jx_node nodes[JX_MAX_NODES];
    int node_count;
    char pool[JX_POOL_SIZE];
    uint32_t pool_used;
    int root;   /* ルートノード番号、-1 = なし */
    int format; /* 実際に読んだ形式 (JX_FMT_*) */
    /* 直近のエラー (JX_OK のときは無意味)。 */
    int err_code;
    int err_detail;
    int err_pos;  /* バイト位置 */
    int err_line; /* 1 起点 */
    int err_col;  /* 1 起点、文字数 */
} jx_doc;

/* text[0..len) を解析する。format は JX_FMT_*。
 * 成功で JX_OK、失敗で負のエラー番号を返し、
 * doc の err_* に位置 (行・列) と理由を入れる。 */
int jx_parse(jx_doc *doc, const char *text, size_t len,
             int format);

/* 整形して out へ書く (NUL 終端)。戻り値は書いた
 * バイト数 (NUL を除く)。収まらない場合は -1 を
 * 返し、out には収まる分だけ入る (切り捨てを
 * 黙って成功にしない)。 */
int jx_format_pretty(const jx_doc *doc, char *out,
                     size_t cap);
int jx_format_minified(const jx_doc *doc, char *out,
                       size_t cap);

/* ノードの文字列 (プール内、NUL 終端ではない)。
 * len に長さを入れる。 */
const char *jx_node_str(const jx_doc *doc, int node,
                        uint32_t *len);
const char *jx_node_aux(const jx_doc *doc, int node,
                        uint32_t *len);

/* バイト位置から行・列 (どちらも 1 起点、列は
 * UTF-8 の文字数) を求める。 */
void jx_line_col(const char *text, size_t len, int pos,
                 int *line, int *col);

#endif /* PRISM_JSONXML_H */
