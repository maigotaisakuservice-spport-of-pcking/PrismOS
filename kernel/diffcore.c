/* PrismOS — 行単位差分の純粋ロジック (diffcore.h)。
 *
 * Hirschberg 法: 左の行列を真ん中で割り、LCS 長の
 * 前向き行と後ろ向き行から最適な分割点を求めて
 * 再帰する。表は 1 行分しか持たない。行の一致は
 * ハッシュ + 長さで先にふるい、一致しそうなとき
 * だけ中身を比べる。
 */
#include "diffcore.h"

/* 比較対象の範囲 (空白無視のときは行頭・行末の
 * 空白とタブを除く)。off/len を書き換えて返す。 */
static void cmp_range(const char *src, const diff_line *ln,
                      int ignore_ws, uint32_t *off_out,
                      uint32_t *len_out) {
    uint32_t off = ln->off;
    uint32_t len = ln->len;
    if (ignore_ws) {
        while (len > 0 &&
               (src[off] == ' ' || src[off] == '\t')) {
            off++;
            len--;
        }
        while (len > 0 && (src[off + len - 1] == ' ' ||
                           src[off + len - 1] == '\t')) {
            len--;
        }
    }
    *off_out = off;
    *len_out = len;
}

/* FNV-1a 32 ビット。 */
static uint32_t hash_bytes(const char *p, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) {
        h ^= (uint8_t)p[i];
        h *= 16777619u;
    }
    /* 長さも混ぜて、短い行同士の衝突を減らす。 */
    h ^= n * 2654435761u;
    return h;
}

/* テキストを行表へ分ける。行数が上限を超えたら
 * 上限 + 1 を返して止める。 */
static int split_lines(const char *src, size_t len,
                       int ignore_ws, diff_line *lines) {
    int count = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && src[pos] != '\n') {
            pos++;
        }
        size_t end = pos; /* \n の位置か末尾 */
        if (pos < len) {
            pos++; /* \n を読み飛ばす */
        }
        if (end > start && src[end - 1] == '\r') {
            end--; /* 行末の \r は落とす */
        }
        if (count >= DIFF_MAX_LINES) {
            return DIFF_MAX_LINES + 1;
        }
        lines[count].off = (uint32_t)start;
        lines[count].len = (uint32_t)(end - start);
        uint32_t coff;
        uint32_t clen;
        cmp_range(src, &lines[count], ignore_ws, &coff,
                  &clen);
        lines[count].hash = hash_bytes(src + coff, clen);
        count++;
    }
    return count;
}

/* 左の行 ai と右の行 bi が等しいか。 */
static int lines_equal(const diff_doc *doc, int ai, int bi) {
    const diff_line *la = &doc->a_lines[ai];
    const diff_line *lb = &doc->b_lines[bi];
    if (la->hash != lb->hash) {
        return 0;
    }
    int ignore_ws = (doc->options & DIFF_OPT_IGNORE_WS) != 0;
    uint32_t aoff;
    uint32_t alen;
    uint32_t boff;
    uint32_t blen;
    cmp_range(doc->a_src, la, ignore_ws, &aoff, &alen);
    cmp_range(doc->b_src, lb, ignore_ws, &boff, &blen);
    if (alen != blen) {
        return 0;
    }
    for (uint32_t i = 0; i < alen; i++) {
        if (doc->a_src[aoff + i] != doc->b_src[boff + i]) {
            return 0;
        }
    }
    return 1;
}

static void emit(diff_doc *doc, int kind, int ai, int bi) {
    if (doc->op_count >= DIFF_MAX_OPS) {
        return; /* 起こらない (行数の合計が上限) */
    }
    diff_op *op = &doc->ops[doc->op_count++];
    op->a = (int16_t)ai;
    op->b = (int16_t)bi;
    op->kind = (uint8_t)kind;
    op->pad = 0;
    if (kind == DIFF_OP_EQUAL) {
        doc->equal_count++;
    } else if (kind == DIFF_OP_DELETE) {
        doc->deleted_count++;
    } else {
        doc->added_count++;
    }
}

/* LCS 長の 1 行: out[j] = LCS(A[a0:a1], B[b0:b0+j])。
 * 作業領域は doc->row_prev / row_cur。 */
static void lcs_row_fwd(diff_doc *doc, int a0, int a1,
                        int b0, int b1, uint16_t *out) {
    int nb = b1 - b0;
    for (int j = 0; j <= nb; j++) {
        doc->row_prev[j] = 0;
    }
    for (int i = a0; i < a1; i++) {
        doc->row_cur[0] = 0;
        for (int j = 1; j <= nb; j++) {
            if (lines_equal(doc, i, b0 + j - 1)) {
                doc->row_cur[j] =
                    (uint16_t)(doc->row_prev[j - 1] + 1);
            } else {
                doc->row_cur[j] = doc->row_prev[j] >
                                          doc->row_cur[j - 1]
                                      ? doc->row_prev[j]
                                      : doc->row_cur[j - 1];
            }
        }
        for (int j = 0; j <= nb; j++) {
            doc->row_prev[j] = doc->row_cur[j];
        }
    }
    for (int j = 0; j <= nb; j++) {
        out[j] = doc->row_prev[j];
    }
}

/* 後ろ向きの 1 行: out[k] = LCS(A[a0:a1], B[b1-k:b1])。
 * 両列を逆転しても LCS 長は変わらないことを使う。 */
static void lcs_row_rev(diff_doc *doc, int a0, int a1,
                        int b0, int b1, uint16_t *out) {
    int nb = b1 - b0;
    for (int j = 0; j <= nb; j++) {
        doc->row_prev[j] = 0;
    }
    for (int i = a1 - 1; i >= a0; i--) {
        doc->row_cur[0] = 0;
        for (int k = 1; k <= nb; k++) {
            if (lines_equal(doc, i, b1 - k)) {
                doc->row_cur[k] =
                    (uint16_t)(doc->row_prev[k - 1] + 1);
            } else {
                doc->row_cur[k] = doc->row_prev[k] >
                                          doc->row_cur[k - 1]
                                      ? doc->row_prev[k]
                                      : doc->row_cur[k - 1];
            }
        }
        for (int j = 0; j <= nb; j++) {
            doc->row_prev[j] = doc->row_cur[j];
        }
    }
    for (int j = 0; j <= nb; j++) {
        out[j] = doc->row_prev[j];
    }
}

/* A[a0:a1] と B[b0:b1] の差分操作を出す (再帰)。 */
static void diff_range(diff_doc *doc, int a0, int a1, int b0,
                       int b1) {
    /* 共通の接頭辞・接尾辞はそのまま等しい行として
     * 出し、再帰の対象を小さくする。 */
    while (a0 < a1 && b0 < b1 &&
           lines_equal(doc, a0, b0)) {
        emit(doc, DIFF_OP_EQUAL, a0, b0);
        a0++;
        b0++;
    }
    int suffix = 0;
    while (a1 - suffix > a0 && b1 - suffix > b0 &&
           lines_equal(doc, a1 - suffix - 1,
                       b1 - suffix - 1)) {
        suffix++;
    }
    int a1m = a1 - suffix;
    int b1m = b1 - suffix;
    if (a0 >= a1m) {
        for (int j = b0; j < b1m; j++) {
            emit(doc, DIFF_OP_INSERT, -1, j);
        }
    } else if (b0 >= b1m) {
        for (int i = a0; i < a1m; i++) {
            emit(doc, DIFF_OP_DELETE, i, -1);
        }
    } else if (a1m - a0 == 1) {
        /* 左が 1 行だけ: 右に同じ行があればそこを
         * 等しい行とし、前後は追加。無ければ削除 +
         * 追加 (変更として組になる順序)。 */
        int found = -1;
        for (int j = b0; j < b1m; j++) {
            if (lines_equal(doc, a0, j)) {
                found = j;
                break;
            }
        }
        if (found < 0) {
            emit(doc, DIFF_OP_DELETE, a0, -1);
            for (int j = b0; j < b1m; j++) {
                emit(doc, DIFF_OP_INSERT, -1, j);
            }
        } else {
            for (int j = b0; j < found; j++) {
                emit(doc, DIFF_OP_INSERT, -1, j);
            }
            emit(doc, DIFF_OP_EQUAL, a0, found);
            for (int j = found + 1; j < b1m; j++) {
                emit(doc, DIFF_OP_INSERT, -1, j);
            }
        }
    } else {
        int amid = a0 + (a1m - a0) / 2;
        lcs_row_fwd(doc, a0, amid, b0, b1m, doc->row_fwd);
        lcs_row_rev(doc, amid, a1m, b0, b1m, doc->row_rev);
        int nb = b1m - b0;
        int best_k = 0;
        int best = -1;
        for (int k = 0; k <= nb; k++) {
            int v = (int)doc->row_fwd[k] +
                    (int)doc->row_rev[nb - k];
            if (v > best) {
                best = v;
                best_k = k;
            }
        }
        diff_range(doc, a0, amid, b0, b0 + best_k);
        diff_range(doc, amid, a1m, b0 + best_k, b1m);
    }
    for (int s = 0; s < suffix; s++) {
        emit(doc, DIFF_OP_EQUAL, a1m + s, b1m + s);
    }
}

int diff_compute(diff_doc *doc, const char *a, size_t a_len,
                 const char *b, size_t b_len, int options) {
    if (doc == NULL || (a == NULL && a_len > 0) ||
        (b == NULL && b_len > 0)) {
        return DIFF_ERR_BAD_ARG;
    }
    doc->a_src = a;
    doc->b_src = b;
    doc->options = options;
    doc->op_count = 0;
    doc->equal_count = 0;
    doc->added_count = 0;
    doc->deleted_count = 0;
    doc->hunk_count = 0;
    doc->a_count = 0;
    doc->b_count = 0;
    if (a_len > DIFF_MAX_BYTES || b_len > DIFF_MAX_BYTES) {
        return DIFF_ERR_TOO_BIG;
    }
    int ignore_ws = (options & DIFF_OPT_IGNORE_WS) != 0;
    doc->a_count = split_lines(a, a_len, ignore_ws,
                               doc->a_lines);
    doc->b_count = split_lines(b, b_len, ignore_ws,
                               doc->b_lines);
    if (doc->a_count > DIFF_MAX_LINES ||
        doc->b_count > DIFF_MAX_LINES) {
        return DIFF_ERR_TOO_MANY_LINES;
    }
    diff_range(doc, 0, doc->a_count, 0, doc->b_count);
    int in_hunk = 0;
    for (int i = 0; i < doc->op_count; i++) {
        if (doc->ops[i].kind == DIFF_OP_EQUAL) {
            in_hunk = 0;
        } else if (!in_hunk) {
            in_hunk = 1;
            doc->hunk_count++;
        }
    }
    return DIFF_OK;
}

const char *diff_line_text(const diff_doc *doc, int side,
                           int index, uint32_t *len_out) {
    if (len_out != NULL) {
        *len_out = 0;
    }
    if (doc == NULL) {
        return NULL;
    }
    const diff_line *lines =
        side == 0 ? doc->a_lines : doc->b_lines;
    int count = side == 0 ? doc->a_count : doc->b_count;
    const char *src = side == 0 ? doc->a_src : doc->b_src;
    if (index < 0 || index >= count || src == NULL) {
        return NULL;
    }
    if (len_out != NULL) {
        *len_out = lines[index].len;
    }
    return src + lines[index].off;
}
