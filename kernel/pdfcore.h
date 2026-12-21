/* PrismOS — PDF パーサ/レンダラ (純粋ロジック)
 *
 * 110 本プログラム第 19 弾 PDF ビューアーの中核。
 * ハードウェアに触らないため、ゲストアプリとホスト
 * テストで同じソースを使う。浮動小数点は使わず、
 * 座標は 16.16 固定小数点 (pdf_fx、単位はポイント)。
 *
 * 対応範囲:
 *   - xref テーブル / xref ストリーム、オブジェクト
 *     ストリーム、増分更新 (/Prev)、壊れた xref の
 *     再構築 (obj 走査)
 *   - FlateDecode (予測子つき含む)、ASCIIHexDecode、
 *     ASCII85Decode、RunLengthDecode
 *   - ページツリー (MediaBox/CropBox/Rotate/Resources
 *     の継承)、コンテンツストリームの図形・色・
 *     テキスト (Tj/TJ 等)、フォーム XObject、画像
 *     XObject (生サンプル形式)、インライン画像
 *   - 標準 14 フォント相当 (システムフォントで代替、
 *     太字/斜体の区別あり)、WinAnsi 系エンコーディング
 *     + Differences、Type0/CID フォントは
 *     ToUnicode による Unicode 対応付け
 *   - しおり (Outlines)、テキスト抽出
 *   - 署名フィールドの検出と ByteRange 整合確認。
 *     PrismOS 形式 (/SubFilter /PrismMLDSA、公開鍵を
 *     辞書に埋め込み) は ML-DSA で実際に検証する
 *
 * 未対応 (警告として呼び出し側へ知らせる):
 *   - 暗号化 PDF (/Encrypt) は開けない
 *   - DCTDecode (JPEG) 等の画像圧縮、JBIG2/JPX/CCITT
 *   - 埋め込みフォントのグリフ形状そのもの
 *     (システムフォントで代替描画する)
 *   - 透明度・ブレンドモード、シェーディング、
 *     パターン塗り、Type3 フォント
 *
 * 悪意ある入力への上限: オブジェクト数、ページ数、
 * 展開後ストリーム長、画像ピクセル数、描画命令数、
 * 再帰深さにすべて上限があり、超えたら警告または
 * エラーで止まる (無限ループしない)。
 */
#ifndef PRISM_PDFCORE_H
#define PRISM_PDFCORE_H

#include <stddef.h>
#include <stdint.h>

typedef int32_t pdf_fx; /* 16.16 固定小数点 (ポイント) */
#define PDF_FX_ONE 65536
#define PDF_FX(n) ((pdf_fx)((n) * 65536))

/* 上限は取り込む側で事前に定義して縮小できる
 * (編集ゲストは複数文書を同時に開くため小さくする)。 */
#ifndef PDF_MAX_OBJ
#define PDF_MAX_OBJ 2048
#endif
#ifndef PDF_MAX_PAGES
#define PDF_MAX_PAGES 256
#endif
#ifndef PDF_MAX_OUTLINE
#define PDF_MAX_OUTLINE 64
#endif
#ifndef PDF_STREAM_CAP
#define PDF_STREAM_CAP (96 * 1024)
#endif
#ifndef PDF_IMAGE_MAX_W
#define PDF_IMAGE_MAX_W 192
#endif
#ifndef PDF_IMAGE_MAX_H
#define PDF_IMAGE_MAX_H 192
#endif

/* 警告ビット (pdf_doc.warnings / pdf_render の戻り)。 */
#define PDF_WARN_ENCRYPTED   (1u << 0)
#define PDF_WARN_IMAGE_FILTER (1u << 1) /* 未対応の画像圧縮 */
#define PDF_WARN_TRANSPARENCY (1u << 2)
#define PDF_WARN_SHADING     (1u << 3)
#define PDF_WARN_PATTERN     (1u << 4)
#define PDF_WARN_FONT        (1u << 5) /* 対応付けできない文字 */
#define PDF_WARN_TYPE3       (1u << 6)
#define PDF_WARN_LIMIT       (1u << 7) /* 上限到達で打ち切り */
#define PDF_WARN_XREF_REBUILT (1u << 8)
#define PDF_WARN_OPERATOR    (1u << 9) /* 未対応の演算子 */
#define PDF_WARN_COLORSPACE  (1u << 10)
#define PDF_WARN_CLIP        (1u << 11) /* 複雑なクリップ無視 */

#define PDF_OK 0
#define PDF_ERR_NOT_PDF (-1)
#define PDF_ERR_ENCRYPTED (-2)
#define PDF_ERR_NO_PAGES (-3)
#define PDF_ERR_BROKEN (-4)
#define PDF_ERR_RANGE (-5)
#define PDF_ERR_TOO_BIG (-6)     /* 出力/上限超過 */
#define PDF_ERR_UNSUPPORTED (-7) /* 対応できない構造 */

typedef struct {
    pdf_fx x;
    pdf_fx y;
} pdf_pt;

/* 描画先。座標はページ空間 (原点は CropBox 左上、
 * y は下向き、単位ポイント)。text の y はベース
 * ライン、size はポイント。image は RGB 24bit の
 * 行優先バッファ (呼び出し中だけ有効)。 */
typedef struct {
    void (*fill_rect)(void *user, pdf_fx x, pdf_fx y,
                      pdf_fx w, pdf_fx h, uint32_t rgb);
    void (*fill_path)(void *user, const pdf_pt *pts,
                      const int *sub_counts, int n_sub,
                      int even_odd, uint32_t rgb);
    void (*stroke_line)(void *user, pdf_fx x0, pdf_fx y0,
                        pdf_fx x1, pdf_fx y1, pdf_fx width,
                        uint32_t rgb);
    void (*text)(void *user, pdf_fx x, pdf_fx y_base,
                 pdf_fx size, uint32_t rgb, int bold,
                 int italic, const char *utf8, int len);
    void (*image)(void *user, pdf_fx x, pdf_fx y, pdf_fx w,
                  pdf_fx h, const uint8_t *rgb, int iw,
                  int ih);
} pdf_sink;

typedef struct {
    char title[96]; /* UTF-8 */
    int page;       /* 0 始まり、-1 = 不明 */
    int depth;
} pdf_outline_ent;

typedef struct {
    int present;      /* 署名フィールドがある */
    int prism_format; /* PrismOS 形式 (ML-DSA) */
    int byte_range_ok; /* ByteRange が全体を覆う */
    int verified;     /* ML-DSA 検証成功 (PrismOS 形式) */
    int modified_after; /* 署名後に追記がある */
    char name[64];
    char reason[96];
    char date[32];
} pdf_sig_info;

typedef struct pdf_doc {
    const uint8_t *data;
    size_t len;
    int page_count;
    uint32_t warnings;
    int encrypted;
    char title[128];  /* /Info /Title (UTF-8、無ければ空) */
    char author[128];
    pdf_outline_ent outline[PDF_MAX_OUTLINE];
    int outline_count;
    pdf_sig_info sig;
    /* 以下は内部状態。呼び出し側は触らない。 */
    int32_t obj_off[PDF_MAX_OBJ]; /* -1 = なし、-2 = objstm 内 */
    int32_t obj_stm[PDF_MAX_OBJ]; /* objstm 番号 */
    int32_t obj_idx[PDF_MAX_OBJ]; /* objstm 内の順序 */
    int obj_max;
    int32_t page_obj[PDF_MAX_PAGES];
    pdf_fx page_w[PDF_MAX_PAGES];
    pdf_fx page_h[PDF_MAX_PAGES];
    int root_obj;
    uint8_t stream_buf[PDF_STREAM_CAP];
    uint8_t stream_buf2[PDF_STREAM_CAP];
    uint8_t image_buf[PDF_IMAGE_MAX_W * PDF_IMAGE_MAX_H * 3];
} pdf_doc;

/* data は呼び出し側が保持し続けること。0 = 成功。 */
int pdf_open(pdf_doc *doc, const uint8_t *data, size_t len);

/* ページ寸法 (ポイント、回転適用後)。 */
int pdf_page_size(const pdf_doc *doc, int page, pdf_fx *w,
                  pdf_fx *h);

/* ページを描画する。戻り値は警告ビット (負はエラー)。 */
int pdf_render_page(pdf_doc *doc, int page,
                    const pdf_sink *sink, void *user);

/* ページのテキストを UTF-8 で抽出する。戻り値は
 * 書いたバイト数 (NUL 含まず)、負はエラー。 */
int pdf_extract_text(pdf_doc *doc, int page, char *out,
                     size_t cap);

/* ---- 書き出し (PDF 編集) ----
 *
 * 選択したページ群を新しい PDF として書き出す。
 * ページが参照するオブジェクトはグラフを辿って
 * コピーし (ストリームは圧縮のまま生コピー)、
 * 番号を振り直して xref テーブルを再生成する。
 * 結合 (複数文書から選択)・分割 (範囲抽出)・
 * 並び替え・削除はページ選択の組み合わせで表す。
 *
 * 未対応・上限 (エラーで止まる。壊れた出力は出さない):
 *   - 暗号化 PDF は入力にできない
 *   - 注釈 (/Annots) としおりは引き継がない
 *   - 署名は引き継がない (編集で無効になるため)
 *   - コピーするオブジェクト数・出力サイズに上限
 *   - スタンプ文字列は ASCII 印字可能文字のみ
 */
#define PDF_WRITE_MAX_PAGES 256
#define PDF_WRITE_MAX_OBJECTS 1024

typedef struct {
    pdf_doc *doc;      /* pdf_open 済みの文書 */
    int page;          /* 0 始まり */
    int rotate;        /* 追加回転 (度、90 の倍数) */
    const char *stamp; /* 追記テキスト (ASCII) または NULL */
} pdf_page_src;

/* srcs の順序でページを並べた PDF を out へ書く。
 * 成功時は PDF_OK で *out_len にバイト数。 */
int pdf_write_pages(const pdf_page_src *srcs, int n,
                    uint8_t *out, size_t cap,
                    size_t *out_len);

#endif /* PRISM_PDFCORE_H */
