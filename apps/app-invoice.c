/* PrismOS — 請求書作成 (分離版)
 *
 * 110 本プログラムの第 18 弾。純ロジック型の分離
 * ゲストで、データは invoice.txt へ GUI_FILE_READ /
 * GUI_FILE_WRITE で読み書きする。書き込みはシェル側で
 * ディスクへ同期されるため、再起動後も残る。
 *
 * 形式 (1 行 1 件):
 *   I|番号|状態|発行日|支払期限|税率|請求先|件名
 *   L|番号|数量|単価|品目名
 * 状態は 0=下書き 1=発行済み 2=入金済み、日付は
 * YYYYMMDD の整数 (0 = 未設定)、税率はパーセントの
 * 整数。品目行は対応する請求書行の後ろに置く
 * (対応が取れない行は壊れた行として保持する)。
 *
 * 金額はすべて整数演算 (円)。品目金額 = 数量 x 単価、
 * 小計 = 品目金額の合計、消費税 = 小計 x 税率 / 100
 * の切り捨て、合計 = 小計 + 消費税。端数処理は
 * 切り捨てで、画面と書き出しにも明記する。
 *
 * ゲスト ABI に印刷経路が無いため、印刷用レイアウトは
 * 詳細画面で表示し、テキスト (invoice-<番号>.txt) と
 * HTML (invoice-<番号>.html) へ書き出す。入力は IME
 * (F9) 経由の日本語に対応する。
 *
 * 壊れた行・上限を超えた行は捨てずに生のまま保持し、
 * 保存時に末尾へ書き戻す (黙って落とさない)。保持
 * バッファにも入らない場合は保存を止めて画面に正直に
 * 出す。
 */
#include "guilib.h"

#define MAX_INV 64
#define MAX_ITEMS 32
#define NAME_CAP 64
#define READ_CAP 131072
#define PRESERVE_CAP 16384
/* 1 請求書あたり: 見出し約 200 + 品目 32 x 約 100。 */
#define SAVE_CAP (MAX_INV * 3400 + PRESERVE_CAP)
#define EXPORT_CAP 32768

#define QTY_MAX 9999
#define PRICE_MAX 99999999

typedef struct {
    char name[NAME_CAP];
    int32_t qty;
    int32_t price; /* 円 */
} inv_item;

typedef struct {
    int32_t id;
    int status; /* 0 下書き 1 発行済み 2 入金済み */
    uint32_t date; /* YYYYMMDD, 0 = 未設定 */
    uint32_t due;
    int tax_rate; /* パーセント */
    char client[NAME_CAP];
    char title[NAME_CAP];
    int item_n;
    inv_item items[MAX_ITEMS];
} invoice;

static invoice invs[MAX_INV];
static int inv_n;
static int loaded;
static int skipped_n;
static int overflow_n;
static char preserve[PRESERVE_CAP];
static size_t preserve_len;
static int preserve_full;

static int sel;      /* invs 上の選択 (-1 = なし) */
static int scroll;
static int confirm_delete;
static int view_detail; /* 0 一覧 1 詳細 (印刷用) */
static int item_sel;    /* 詳細での品目選択 */
static int item_scroll;
static int confirm_item_delete;

/* 編集フォーム: 0 なし 1 見出し 2 品目。 */
static int editing;
static int edit_idx;      /* 対象請求書 (-1 = 新規) */
static int edit_item_idx; /* 対象品目 (-1 = 新規) */
static int edit_field;
#define HEAD_FIELDS 5
#define ITEM_FIELDS 3
static char head_buf[HEAD_FIELDS][NAME_CAP];
static char item_buf[ITEM_FIELDS][NAME_CAP];

static char status[192];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* クリック判定用に描画時に記録する配置。 */
static int list_y0;
static int list_rows;
static int items_y0;
static int items_rows;
#define BTN_N 6
static int btn_x[BTN_N];
static int btn_w[BTN_N];
static int btn_n;
static int save_btn_x;
static int cancel_btn_x;
static int edit_btn_y;
static int edit_btn_w;
static int form_y0;
static int form_fields;

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void append_str(char *dst, size_t cap, const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_num(char *dst, size_t cap, uint32_t v) {
    char num[12];
    num[0] = '\0';
    (void)g_append_u32(num, v);
    append_str(dst, cap, num);
}

/* 64 ビット整数を 10 進で追加する (負数対応)。 */
static void append_i64(char *dst, size_t cap, int64_t v) {
    char num[24];
    int p = 0;
    uint64_t u = v < 0 ? (uint64_t)(-(v + 1)) + 1 : (uint64_t)v;
    if (v < 0) {
        append_str(dst, cap, "-");
    }
    if (u == 0) {
        append_str(dst, cap, "0");
        return;
    }
    while (u > 0 && p < (int)sizeof(num)) {
        num[p++] = (char)('0' + (int)(u % 10));
        u /= 10;
    }
    while (p > 0) {
        char s[2] = {num[--p], '\0'};
        append_str(dst, cap, s);
    }
}

/* 金額を 3 桁区切りで追加する。 */
static void append_money(char *dst, size_t cap, int64_t v) {
    char num[24];
    int p = 0;
    uint64_t u = v < 0 ? (uint64_t)(-(v + 1)) + 1 : (uint64_t)v;
    if (v < 0) {
        append_str(dst, cap, "-");
    }
    if (u == 0) {
        append_str(dst, cap, "0");
        return;
    }
    while (u > 0 && p < (int)sizeof(num)) {
        num[p++] = (char)('0' + (int)(u % 10));
        u /= 10;
    }
    for (int i = p - 1; i >= 0; i--) {
        char s[2] = {num[i], '\0'};
        append_str(dst, cap, s);
        if (i > 0 && i % 3 == 0) {
            append_str(dst, cap, ",");
        }
    }
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

static const char *status_label(int st) {
    static const char *const en[3] = {"Draft", "Issued",
                                      "Paid"};
    static const char *const ja[3] = {"下書き", "発行済み",
                                      "入金済み"};
    if (st < 0 || st > 2) {
        st = 0;
    }
    return LANG_JA ? ja[st] : en[st];
}

static const char *status_key(int st) {
    static const char *const k[3] = {"draft", "issued",
                                     "paid"};
    if (st < 0 || st > 2) {
        st = 0;
    }
    return k[st];
}

/* ---- 日付 ---- */

static uint32_t today_ymd(void) {
    gui_time t;
    gui_now(&t);
    if (t.year == 0 || t.month < 1 || t.month > 12 ||
        t.day < 1 || t.day > 31) {
        return 0;
    }
    return t.year * 10000u + t.month * 100u + t.day;
}

static int valid_ymd(uint32_t ymd) {
    uint32_t y = ymd / 10000u;
    uint32_t m = (ymd / 100u) % 100u;
    uint32_t d = ymd % 100u;
    if (y < 1970 || y > 9999 || m < 1 || m > 12 || d < 1) {
        return 0;
    }
    return d <= (uint32_t)g_days_in_month((int)y, (int)m);
}

/* YYYYMMDD に日数を足す (民用暦の通日換算、整数のみ)。 */
static uint32_t ymd_add_days(uint32_t ymd, int days) {
    if (!valid_ymd(ymd)) {
        return 0;
    }
    int y = (int)(ymd / 10000u);
    int m = (int)((ymd / 100u) % 100u);
    int d = (int)(ymd % 100u);
    /* 通日 (1970-01-01 = 0) への換算。 */
    int yy = m <= 2 ? y - 1 : y;
    int era = yy / 400;
    int yoe = yy - era * 400;
    int mp = m > 2 ? m - 3 : m + 9;
    int doy = (153 * mp + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int z = era * 146097 + doe - 719468 + days;
    /* 通日から戻す。 */
    z += 719468;
    era = z / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) /
          365;
    yy = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = m <= 2 ? yy + 1 : yy;
    if (y < 1970 || y > 9999) {
        return 0;
    }
    return (uint32_t)y * 10000u + (uint32_t)m * 100u +
           (uint32_t)d;
}

/* "YYYY-MM-DD" 形式で追加する (0 は "-")。 */
static void append_date(char *dst, size_t cap, uint32_t ymd) {
    if (ymd == 0) {
        append_str(dst, cap, "-");
        return;
    }
    append_num(dst, cap, ymd / 10000u);
    append_str(dst, cap, "-");
    uint32_t m = (ymd / 100u) % 100u;
    uint32_t d = ymd % 100u;
    if (m < 10) {
        append_str(dst, cap, "0");
    }
    append_num(dst, cap, m);
    append_str(dst, cap, "-");
    if (d < 10) {
        append_str(dst, cap, "0");
    }
    append_num(dst, cap, d);
}

/* "YYYY-MM-DD" / "YYYYMMDD" を解釈する。空は 0 で成功。 */
static int parse_date_text(const char *s, uint32_t *out) {
    *out = 0;
    if (s[0] == '\0') {
        return 1;
    }
    uint32_t v = 0;
    int digits = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] == '-' || s[i] == '/') {
            continue;
        }
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        v = v * 10u + (uint32_t)(s[i] - '0');
        digits++;
    }
    if (digits != 8 || !valid_ymd(v)) {
        return 0;
    }
    *out = v;
    return 1;
}

/* 10 進整数を解釈する (符号なし、範囲付き)。 */
static int parse_uint_text(const char *s, int64_t max,
                           int64_t *out) {
    if (s[0] == '\0') {
        return 0;
    }
    int64_t v = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        v = v * 10 + (s[i] - '0');
        if (v > max) {
            return 0;
        }
    }
    *out = v;
    return 1;
}

/* ---- 金額 ---- */

static int64_t item_amount(const inv_item *it) {
    return (int64_t)it->qty * (int64_t)it->price;
}

static int64_t inv_subtotal(const invoice *v) {
    int64_t s = 0;
    for (int i = 0; i < v->item_n; i++) {
        s += item_amount(&v->items[i]);
    }
    return s;
}

/* 消費税 = 小計 x 税率 / 100 (切り捨て)。 */
static int64_t inv_tax(const invoice *v) {
    return inv_subtotal(v) * (int64_t)v->tax_rate / 100;
}

static int64_t inv_total(const invoice *v) {
    return inv_subtotal(v) + inv_tax(v);
}

/* ---- 保存形式 ---- */

/* '|' 区切りの欄を順に取り出す小さな走査器。 */
typedef struct {
    const char *s;
    size_t len;
    size_t p;
    int done;
} field_scan;

static int scan_field(field_scan *sc, char *dst, size_t cap) {
    if (sc->done) {
        return 0;
    }
    size_t start = sc->p;
    while (sc->p < sc->len && sc->s[sc->p] != '|') {
        sc->p++;
    }
    size_t fl = sc->p - start;
    if (fl >= cap) {
        return 0;
    }
    for (size_t i = 0; i < fl; i++) {
        unsigned char c = (unsigned char)sc->s[start + i];
        if (c < 0x20 || c == 0x7F) {
            return 0;
        }
        dst[i] = sc->s[start + i];
    }
    dst[fl] = '\0';
    if (sc->p < sc->len) {
        sc->p++; /* '|' */
    } else {
        sc->done = 1;
    }
    return 1;
}

static int scan_uint(field_scan *sc, int64_t max,
                     int64_t *out) {
    char buf[24];
    if (!scan_field(sc, buf, sizeof(buf))) {
        return 0;
    }
    return parse_uint_text(buf, max, out);
}

/* I 行を解釈する。成功したら 1。 */
static int parse_inv_line(const char *s, size_t len,
                          invoice *out) {
    field_scan sc = {s, len, 0, 0};
    char kind[4];
    int64_t v;
    g_memset(out, 0, sizeof(*out));
    if (!scan_field(&sc, kind, sizeof(kind)) ||
        kind[0] != 'I' || kind[1] != '\0') {
        return 0;
    }
    if (!scan_uint(&sc, 999999999, &v) || v < 1) {
        return 0;
    }
    out->id = (int32_t)v;
    if (!scan_uint(&sc, 2, &v)) {
        return 0;
    }
    out->status = (int)v;
    if (!scan_uint(&sc, 99999999, &v) ||
        (v != 0 && !valid_ymd((uint32_t)v))) {
        return 0;
    }
    out->date = (uint32_t)v;
    if (!scan_uint(&sc, 99999999, &v) ||
        (v != 0 && !valid_ymd((uint32_t)v))) {
        return 0;
    }
    out->due = (uint32_t)v;
    if (!scan_uint(&sc, 100, &v)) {
        return 0;
    }
    out->tax_rate = (int)v;
    if (!scan_field(&sc, out->client, NAME_CAP) ||
        out->client[0] == '\0') {
        return 0;
    }
    if (!scan_field(&sc, out->title, NAME_CAP) || !sc.done) {
        return 0;
    }
    out->item_n = 0;
    return 1;
}

/* L 行を解釈する。成功したら 1。 */
static int parse_item_line(const char *s, size_t len,
                           int32_t *id_out, inv_item *out) {
    field_scan sc = {s, len, 0, 0};
    char kind[4];
    int64_t v;
    g_memset(out, 0, sizeof(*out));
    if (!scan_field(&sc, kind, sizeof(kind)) ||
        kind[0] != 'L' || kind[1] != '\0') {
        return 0;
    }
    if (!scan_uint(&sc, 999999999, &v) || v < 1) {
        return 0;
    }
    *id_out = (int32_t)v;
    if (!scan_uint(&sc, QTY_MAX, &v) || v < 1) {
        return 0;
    }
    out->qty = (int32_t)v;
    if (!scan_uint(&sc, PRICE_MAX, &v)) {
        return 0;
    }
    out->price = (int32_t)v;
    if (!scan_field(&sc, out->name, NAME_CAP) ||
        out->name[0] == '\0' || !sc.done) {
        return 0;
    }
    return 1;
}

static void preserve_line(const char *s, size_t len) {
    if (preserve_len + len + 1 > PRESERVE_CAP) {
        preserve_full = 1;
        return;
    }
    g_memcpy(preserve + preserve_len, s, len);
    preserve_len += len;
    preserve[preserve_len++] = '\n';
}

static int find_inv(int32_t id) {
    for (int i = 0; i < inv_n; i++) {
        if (invs[i].id == id) {
            return i;
        }
    }
    return -1;
}

static void load_invs(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    inv_n = 0;
    skipped_n = 0;
    overflow_n = 0;
    preserve_len = 0;
    preserve_full = 0;
    static char buf[READ_CAP + 1];
    long n = gui_file_read("invoice.txt", buf, READ_CAP);
    if (n < 0) {
        n = 0;
    }
    if (n > READ_CAP) {
        n = READ_CAP;
    }
    buf[n] = '\0';
    int truncated = (n == READ_CAP);
    long off = 0;
    while (off < n) {
        long eol = off;
        while (eol < n && buf[eol] != '\n') {
            eol++;
        }
        size_t len = (size_t)(eol - off);
        if (len > 0 && buf[off + (long)len - 1] == '\r') {
            len--;
        }
        if (len > 0 && buf[off] != '#') {
            invoice v;
            int32_t lid;
            inv_item it;
            if (parse_inv_line(buf + off, len, &v)) {
                if (find_inv(v.id) >= 0) {
                    /* 番号の重複は壊れた行として保持。 */
                    skipped_n++;
                    preserve_line(buf + off, len);
                } else if (inv_n < MAX_INV) {
                    invs[inv_n++] = v;
                } else {
                    overflow_n++;
                    preserve_line(buf + off, len);
                }
            } else if (parse_item_line(buf + off, len, &lid,
                                       &it)) {
                int at = find_inv(lid);
                if (at < 0) {
                    skipped_n++;
                    preserve_line(buf + off, len);
                } else if (invs[at].item_n < MAX_ITEMS) {
                    invs[at].items[invs[at].item_n++] = it;
                } else {
                    overflow_n++;
                    preserve_line(buf + off, len);
                }
            } else {
                skipped_n++;
                preserve_line(buf + off, len);
            }
        }
        off = eol + 1;
    }
    if (truncated) {
        preserve_full = 1;
    }
    sel = inv_n > 0 ? 0 : -1;
    char log[64];
    copy_str(log, sizeof(log), "invoice: loaded ");
    append_num(log, sizeof(log), (uint32_t)inv_n);
    append_str(log, sizeof(log), " invoices");
    gui_log(log);
    if (skipped_n > 0 || overflow_n > 0 || preserve_full) {
        set_status("Some lines could not be loaded; they "
                   "are kept as-is on save",
                   "読めない行があります。保存時もそのまま"
                   "保持します");
    }
}

static int save_invs(void) {
    if (preserve_full) {
        set_status("invoice.txt is too large to rewrite "
                   "safely; not saved",
                   "invoice.txt が大きすぎて安全に書き直せ"
                   "ません。保存していません");
        gui_log("invoice: save refused (file too large)");
        return -1;
    }
    static char buf[SAVE_CAP];
    size_t p = 0;
    buf[0] = '\0';
    append_str(buf, sizeof(buf), "# prism invoice v1\n");
    p = g_strlen(buf);
    for (int i = 0; i < inv_n; i++) {
        const invoice *v = &invs[i];
        char line[NAME_CAP * 2 + 96];
        line[0] = '\0';
        append_str(line, sizeof(line), "I|");
        append_num(line, sizeof(line), (uint32_t)v->id);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), (uint32_t)v->status);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), v->date);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line), v->due);
        append_str(line, sizeof(line), "|");
        append_num(line, sizeof(line),
                   (uint32_t)v->tax_rate);
        append_str(line, sizeof(line), "|");
        append_str(line, sizeof(line), v->client);
        append_str(line, sizeof(line), "|");
        append_str(line, sizeof(line), v->title);
        append_str(line, sizeof(line), "\n");
        size_t ll = g_strlen(line);
        g_memcpy(buf + p, line, ll);
        p += ll;
        for (int k = 0; k < v->item_n; k++) {
            const inv_item *it = &v->items[k];
            line[0] = '\0';
            append_str(line, sizeof(line), "L|");
            append_num(line, sizeof(line), (uint32_t)v->id);
            append_str(line, sizeof(line), "|");
            append_num(line, sizeof(line),
                       (uint32_t)it->qty);
            append_str(line, sizeof(line), "|");
            append_num(line, sizeof(line),
                       (uint32_t)it->price);
            append_str(line, sizeof(line), "|");
            append_str(line, sizeof(line), it->name);
            append_str(line, sizeof(line), "\n");
            ll = g_strlen(line);
            g_memcpy(buf + p, line, ll);
            p += ll;
        }
    }
    if (preserve_len > 0) {
        g_memcpy(buf + p, preserve, preserve_len);
        p += preserve_len;
    }
    if (gui_file_write("invoice.txt", buf, p) != 0) {
        set_status("Save failed", "保存に失敗しました");
        gui_log("invoice: save failed");
        return -1;
    }
    char log[64];
    copy_str(log, sizeof(log), "invoice: saved ");
    append_num(log, sizeof(log), (uint32_t)inv_n);
    append_str(log, sizeof(log), " invoices");
    gui_log(log);
    return 0;
}

static int32_t next_id(void) {
    int32_t m = 0;
    for (int i = 0; i < inv_n; i++) {
        if (invs[i].id > m) {
            m = invs[i].id;
        }
    }
    return m + 1;
}

/* ---- 書き出し ---- */

static void export_name(char *dst, size_t cap, int32_t id,
                        const char *ext) {
    dst[0] = '\0';
    append_str(dst, cap, "invoice-");
    append_num(dst, cap, (uint32_t)id);
    append_str(dst, cap, ext);
}

static void log_totals(const invoice *v) {
    char log[128];
    log[0] = '\0';
    append_str(log, sizeof(log), "invoice: totals #");
    append_num(log, sizeof(log), (uint32_t)v->id);
    append_str(log, sizeof(log), " subtotal ");
    append_i64(log, sizeof(log), inv_subtotal(v));
    append_str(log, sizeof(log), " tax ");
    append_i64(log, sizeof(log), inv_tax(v));
    append_str(log, sizeof(log), " total ");
    append_i64(log, sizeof(log), inv_total(v));
    gui_log(log);
}

static void export_txt(const invoice *v) {
    static char buf[EXPORT_CAP];
    buf[0] = '\0';
    append_str(buf, sizeof(buf), L("Invoice\n", "請求書\n"));
    append_str(buf, sizeof(buf), L("No. ", "請求番号: "));
    append_num(buf, sizeof(buf), (uint32_t)v->id);
    append_str(buf, sizeof(buf), "\n");
    append_str(buf, sizeof(buf), L("Date: ", "発行日: "));
    append_date(buf, sizeof(buf), v->date);
    append_str(buf, sizeof(buf), "\n");
    append_str(buf, sizeof(buf), L("Due: ", "支払期限: "));
    append_date(buf, sizeof(buf), v->due);
    append_str(buf, sizeof(buf), "\n");
    append_str(buf, sizeof(buf), L("Status: ", "状態: "));
    append_str(buf, sizeof(buf), status_label(v->status));
    append_str(buf, sizeof(buf), "\n\n");
    append_str(buf, sizeof(buf), v->client);
    append_str(buf, sizeof(buf), L("\n", " 御中\n"));
    if (v->title[0] != '\0') {
        append_str(buf, sizeof(buf), L("Subject: ", "件名: "));
        append_str(buf, sizeof(buf), v->title);
        append_str(buf, sizeof(buf), "\n");
    }
    append_str(buf, sizeof(buf), "\n");
    append_str(buf, sizeof(buf),
               L("Item | Qty | Unit price | Amount\n",
                 "品目 | 数量 | 単価 | 金額\n"));
    for (int i = 0; i < v->item_n; i++) {
        const inv_item *it = &v->items[i];
        append_str(buf, sizeof(buf), it->name);
        append_str(buf, sizeof(buf), " | ");
        append_num(buf, sizeof(buf), (uint32_t)it->qty);
        append_str(buf, sizeof(buf), " | ");
        append_money(buf, sizeof(buf), it->price);
        append_str(buf, sizeof(buf), " | ");
        append_money(buf, sizeof(buf), item_amount(it));
        append_str(buf, sizeof(buf), "\n");
    }
    append_str(buf, sizeof(buf), "\n");
    append_str(buf, sizeof(buf), L("Subtotal: ", "小計: "));
    append_money(buf, sizeof(buf), inv_subtotal(v));
    append_str(buf, sizeof(buf), L("\n", "円\n"));
    append_str(buf, sizeof(buf),
               L("Tax (", "消費税 ("));
    append_num(buf, sizeof(buf), (uint32_t)v->tax_rate);
    append_str(buf, sizeof(buf),
               L("%, rounded down): ", "%、切り捨て): "));
    append_money(buf, sizeof(buf), inv_tax(v));
    append_str(buf, sizeof(buf), L("\n", "円\n"));
    append_str(buf, sizeof(buf), L("Total: ", "合計: "));
    append_money(buf, sizeof(buf), inv_total(v));
    append_str(buf, sizeof(buf), L("\n", "円\n"));
    char name[32];
    export_name(name, sizeof(name), v->id, ".txt");
    if (gui_file_write(name, buf, g_strlen(buf)) != 0) {
        set_status("Export failed", "書き出しに失敗しました");
        gui_log("invoice: txt export failed");
        return;
    }
    char log[64];
    copy_str(log, sizeof(log), "invoice: exported txt #");
    append_num(log, sizeof(log), (uint32_t)v->id);
    gui_log(log);
    log_totals(v);
    copy_str(status, sizeof(status),
             L("Exported ", "書き出しました: "));
    append_str(status, sizeof(status), name);
}

/* HTML の特殊文字を逃がして追加する。 */
static void append_html_escaped(char *dst, size_t cap,
                                const char *src) {
    for (int i = 0; src[i] != '\0'; i++) {
        char c = src[i];
        if (c == '&') {
            append_str(dst, cap, "&amp;");
        } else if (c == '<') {
            append_str(dst, cap, "&lt;");
        } else if (c == '>') {
            append_str(dst, cap, "&gt;");
        } else if (c == '"') {
            append_str(dst, cap, "&quot;");
        } else {
            char s[2] = {c, '\0'};
            append_str(dst, cap, s);
        }
    }
}

static void export_html(const invoice *v) {
    static char buf[EXPORT_CAP];
    buf[0] = '\0';
    append_str(buf, sizeof(buf),
               "<!DOCTYPE html>\n<html lang=\"");
    append_str(buf, sizeof(buf), LANG_JA ? "ja" : "en");
    append_str(buf, sizeof(buf),
               "\">\n<head><meta charset=\"utf-8\">"
               "<title>");
    append_str(buf, sizeof(buf), L("Invoice", "請求書"));
    append_str(buf, sizeof(buf), " #");
    append_num(buf, sizeof(buf), (uint32_t)v->id);
    append_str(buf, sizeof(buf),
               "</title><style>"
               "body{font-family:sans-serif;margin:40px}"
               "table{border-collapse:collapse;width:100%}"
               "th,td{border:1px solid #888;padding:6px}"
               "td.n{text-align:right}"
               ".total{font-size:1.3em;font-weight:bold}"
               "</style></head>\n<body>\n<h1>");
    append_str(buf, sizeof(buf), L("Invoice", "請求書"));
    append_str(buf, sizeof(buf), "</h1>\n<p>");
    append_str(buf, sizeof(buf), L("No. ", "請求番号: "));
    append_num(buf, sizeof(buf), (uint32_t)v->id);
    append_str(buf, sizeof(buf), "<br>");
    append_str(buf, sizeof(buf), L("Date: ", "発行日: "));
    append_date(buf, sizeof(buf), v->date);
    append_str(buf, sizeof(buf), "<br>");
    append_str(buf, sizeof(buf), L("Due: ", "支払期限: "));
    append_date(buf, sizeof(buf), v->due);
    append_str(buf, sizeof(buf), "<br>");
    append_str(buf, sizeof(buf), L("Status: ", "状態: "));
    append_str(buf, sizeof(buf), status_label(v->status));
    append_str(buf, sizeof(buf), "</p>\n<h2>");
    append_html_escaped(buf, sizeof(buf), v->client);
    append_str(buf, sizeof(buf), L("", " 御中"));
    append_str(buf, sizeof(buf), "</h2>\n");
    if (v->title[0] != '\0') {
        append_str(buf, sizeof(buf), "<p>");
        append_str(buf, sizeof(buf), L("Subject: ", "件名: "));
        append_html_escaped(buf, sizeof(buf), v->title);
        append_str(buf, sizeof(buf), "</p>\n");
    }
    append_str(buf, sizeof(buf), "<table>\n<tr><th>");
    append_str(buf, sizeof(buf), L("Item", "品目"));
    append_str(buf, sizeof(buf), "</th><th>");
    append_str(buf, sizeof(buf), L("Qty", "数量"));
    append_str(buf, sizeof(buf), "</th><th>");
    append_str(buf, sizeof(buf), L("Unit price", "単価"));
    append_str(buf, sizeof(buf), "</th><th>");
    append_str(buf, sizeof(buf), L("Amount", "金額"));
    append_str(buf, sizeof(buf), "</th></tr>\n");
    for (int i = 0; i < v->item_n; i++) {
        const inv_item *it = &v->items[i];
        append_str(buf, sizeof(buf), "<tr><td>");
        append_html_escaped(buf, sizeof(buf), it->name);
        append_str(buf, sizeof(buf), "</td><td class=\"n\">");
        append_num(buf, sizeof(buf), (uint32_t)it->qty);
        append_str(buf, sizeof(buf), "</td><td class=\"n\">");
        append_money(buf, sizeof(buf), it->price);
        append_str(buf, sizeof(buf), "</td><td class=\"n\">");
        append_money(buf, sizeof(buf), item_amount(it));
        append_str(buf, sizeof(buf), "</td></tr>\n");
    }
    append_str(buf, sizeof(buf), "</table>\n<p>");
    append_str(buf, sizeof(buf), L("Subtotal: ", "小計: "));
    append_money(buf, sizeof(buf), inv_subtotal(v));
    append_str(buf, sizeof(buf), L("<br>", "円<br>"));
    append_str(buf, sizeof(buf), L("Tax (", "消費税 ("));
    append_num(buf, sizeof(buf), (uint32_t)v->tax_rate);
    append_str(buf, sizeof(buf),
               L("%, rounded down): ", "%、切り捨て): "));
    append_money(buf, sizeof(buf), inv_tax(v));
    append_str(buf, sizeof(buf), L("</p>\n", "円</p>\n"));
    append_str(buf, sizeof(buf), "<p class=\"total\">");
    append_str(buf, sizeof(buf), L("Total: ", "合計: "));
    append_money(buf, sizeof(buf), inv_total(v));
    append_str(buf, sizeof(buf), L("", "円"));
    append_str(buf, sizeof(buf), "</p>\n</body>\n</html>\n");
    char name[32];
    export_name(name, sizeof(name), v->id, ".html");
    if (gui_file_write(name, buf, g_strlen(buf)) != 0) {
        set_status("Export failed", "書き出しに失敗しました");
        gui_log("invoice: html export failed");
        return;
    }
    char log[64];
    copy_str(log, sizeof(log), "invoice: exported html #");
    append_num(log, sizeof(log), (uint32_t)v->id);
    gui_log(log);
    log_totals(v);
    copy_str(status, sizeof(status),
             L("Exported ", "書き出しました: "));
    append_str(status, sizeof(status), name);
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

/* 欄へ文字列を足す。UTF-8 の途中では切らない。 */
static int field_append(char *dst, size_t cap, const char *s) {
    size_t cur = g_strlen(dst);
    size_t i = 0;
    int all = 1;
    while (s[i] != '\0') {
        unsigned char c = (unsigned char)s[i];
        size_t step = c < 0x80 ? 1
                      : (c & 0xE0) == 0xC0 ? 2
                      : (c & 0xF0) == 0xE0 ? 3
                      : (c & 0xF8) == 0xF0 ? 4
                                           : 1;
        if (s[i] == '|' || c < 0x20 || c == 0x7F) {
            i++;
            continue;
        }
        if (cur + step >= cap) {
            all = 0;
            break;
        }
        for (size_t k = 0; k < step && s[i + k] != '\0'; k++) {
            dst[cur++] = s[i + k];
        }
        i += step;
    }
    dst[cur] = '\0';
    return all;
}

static void field_backspace(char *dst) {
    size_t n = g_strlen(dst);
    if (n == 0) {
        return;
    }
    n--;
    while (n > 0 && ((unsigned char)dst[n] & 0xC0) == 0x80) {
        n--;
    }
    dst[n] = '\0';
}

/* 現在の入力先 (編集中の欄)。数値欄かどうかも返す。 */
static char *input_dst(size_t *cap, int *numeric) {
    *cap = NAME_CAP;
    *numeric = 0;
    if (editing == 1) {
        /* 見出し: 0 請求先 1 件名 2 発行日 3 期限 4 税率 */
        *numeric = edit_field >= 2;
        return head_buf[edit_field];
    }
    /* 品目: 0 品目名 1 数量 2 単価 */
    *numeric = edit_field >= 1;
    return item_buf[edit_field];
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0') {
        size_t cap;
        int numeric;
        char *dst = input_dst(&cap, &numeric);
        if (!numeric &&
            !field_append(dst, cap, ime.commit)) {
            set_status("Field is full",
                       "欄が上限に達しています");
        }
    }
    return ime.consumed != 0;
}

/* ---- 操作 ---- */

static const char *head_label(int f) {
    static const char *const en[HEAD_FIELDS] = {
        "Client", "Subject", "Date (YYYY-MM-DD)",
        "Due (YYYY-MM-DD)", "Tax rate (%)"};
    static const char *const ja[HEAD_FIELDS] = {
        "請求先", "件名", "発行日 (YYYY-MM-DD)",
        "支払期限 (YYYY-MM-DD)", "税率 (%)"};
    return LANG_JA ? ja[f] : en[f];
}

static const char *item_label(int f) {
    static const char *const en[ITEM_FIELDS] = {
        "Item", "Qty", "Unit price (yen)"};
    static const char *const ja[ITEM_FIELDS] = {
        "品目名", "数量", "単価 (円)"};
    return LANG_JA ? ja[f] : en[f];
}

static void form_status(void) {
    set_status("Tab = next field, Enter = save, "
               "Ctrl+G = cancel",
               "Tab = 次の欄、Enter = 保存、"
               "Ctrl+G = 取消");
}

static void start_new(void) {
    if (inv_n >= MAX_INV) {
        set_status("Invoice limit reached (64); delete "
                   "some first",
                   "請求書上限 (64 件) です。先に削除して"
                   "ください");
        gui_log("invoice: add refused (limit)");
        return;
    }
    editing = 1;
    edit_idx = -1;
    edit_field = 0;
    for (int f = 0; f < HEAD_FIELDS; f++) {
        head_buf[f][0] = '\0';
    }
    uint32_t today = today_ymd();
    if (today != 0) {
        append_date(head_buf[2], NAME_CAP, today);
        uint32_t due = ymd_add_days(today, 30);
        if (due != 0) {
            append_date(head_buf[3], NAME_CAP, due);
        }
    }
    copy_str(head_buf[4], NAME_CAP, "10");
    confirm_delete = 0;
    form_status();
}

static void start_edit_head(void) {
    if (sel < 0 || sel >= inv_n) {
        return;
    }
    const invoice *v = &invs[sel];
    editing = 1;
    edit_idx = sel;
    edit_field = 0;
    copy_str(head_buf[0], NAME_CAP, v->client);
    copy_str(head_buf[1], NAME_CAP, v->title);
    head_buf[2][0] = '\0';
    if (v->date != 0) {
        append_date(head_buf[2], NAME_CAP, v->date);
    }
    head_buf[3][0] = '\0';
    if (v->due != 0) {
        append_date(head_buf[3], NAME_CAP, v->due);
    }
    head_buf[4][0] = '\0';
    append_num(head_buf[4], NAME_CAP, (uint32_t)v->tax_rate);
    confirm_delete = 0;
    form_status();
}

static void commit_head(void) {
    if (head_buf[0][0] == '\0') {
        set_status("Client is empty", "請求先が空です");
        edit_field = 0;
        return;
    }
    uint32_t date, due;
    if (!parse_date_text(head_buf[2], &date)) {
        set_status("Date must be YYYY-MM-DD",
                   "発行日は YYYY-MM-DD 形式です");
        edit_field = 2;
        return;
    }
    if (!parse_date_text(head_buf[3], &due)) {
        set_status("Due must be YYYY-MM-DD",
                   "支払期限は YYYY-MM-DD 形式です");
        edit_field = 3;
        return;
    }
    int64_t rate;
    if (!parse_uint_text(head_buf[4], 100, &rate)) {
        set_status("Tax rate must be 0-100",
                   "税率は 0〜100 の整数です");
        edit_field = 4;
        return;
    }
    int is_new = edit_idx < 0;
    if (is_new) {
        if (inv_n >= MAX_INV) {
            set_status("Invoice limit reached (64)",
                       "請求書上限 (64 件) です");
            return;
        }
        edit_idx = inv_n++;
        g_memset(&invs[edit_idx], 0, sizeof(invoice));
        invs[edit_idx].id = next_id();
        invs[edit_idx].status = 0;
    }
    invoice *v = &invs[edit_idx];
    copy_str(v->client, NAME_CAP, head_buf[0]);
    copy_str(v->title, NAME_CAP, head_buf[1]);
    v->date = date;
    v->due = due;
    v->tax_rate = (int)rate;
    sel = edit_idx;
    editing = 0;
    if (is_new) {
        /* 新規はそのまま詳細へ進んで品目を足せる。 */
        view_detail = 1;
        item_sel = 0;
        item_scroll = 0;
    }
    if (save_invs() == 0) {
        set_status(is_new ? "Invoice added; press i to "
                            "add items"
                          : "Invoice updated",
                   is_new ? "請求書を追加しました。"
                            "i で品目を追加します"
                          : "請求書を更新しました");
    }
    char log[64];
    copy_str(log, sizeof(log),
             is_new ? "invoice: added #" : "invoice: edited #");
    append_num(log, sizeof(log), (uint32_t)v->id);
    gui_log(log);
}

static void start_new_item(void) {
    if (sel < 0 || sel >= inv_n) {
        return;
    }
    if (invs[sel].item_n >= MAX_ITEMS) {
        set_status("Item limit reached (32)",
                   "品目上限 (32 件) です");
        gui_log("invoice: item add refused (limit)");
        return;
    }
    editing = 2;
    edit_idx = sel;
    edit_item_idx = -1;
    edit_field = 0;
    for (int f = 0; f < ITEM_FIELDS; f++) {
        item_buf[f][0] = '\0';
    }
    copy_str(item_buf[1], NAME_CAP, "1");
    confirm_item_delete = 0;
    form_status();
}

static void start_edit_item(void) {
    if (sel < 0 || sel >= inv_n) {
        return;
    }
    const invoice *v = &invs[sel];
    if (item_sel < 0 || item_sel >= v->item_n) {
        return;
    }
    const inv_item *it = &v->items[item_sel];
    editing = 2;
    edit_idx = sel;
    edit_item_idx = item_sel;
    edit_field = 0;
    copy_str(item_buf[0], NAME_CAP, it->name);
    item_buf[1][0] = '\0';
    append_num(item_buf[1], NAME_CAP, (uint32_t)it->qty);
    item_buf[2][0] = '\0';
    append_num(item_buf[2], NAME_CAP, (uint32_t)it->price);
    confirm_item_delete = 0;
    form_status();
}

static void commit_item(void) {
    if (item_buf[0][0] == '\0') {
        set_status("Item name is empty", "品目名が空です");
        edit_field = 0;
        return;
    }
    int64_t qty, price;
    if (!parse_uint_text(item_buf[1], QTY_MAX, &qty) ||
        qty < 1) {
        set_status("Qty must be 1-9999",
                   "数量は 1〜9999 の整数です");
        edit_field = 1;
        return;
    }
    if (!parse_uint_text(item_buf[2], PRICE_MAX, &price)) {
        set_status("Unit price must be 0-99999999",
                   "単価は 0〜99999999 の整数です");
        edit_field = 2;
        return;
    }
    invoice *v = &invs[edit_idx];
    int is_new = edit_item_idx < 0;
    if (is_new) {
        if (v->item_n >= MAX_ITEMS) {
            set_status("Item limit reached (32)",
                       "品目上限 (32 件) です");
            return;
        }
        edit_item_idx = v->item_n++;
    }
    inv_item *it = &v->items[edit_item_idx];
    copy_str(it->name, NAME_CAP, item_buf[0]);
    it->qty = (int32_t)qty;
    it->price = (int32_t)price;
    item_sel = edit_item_idx;
    editing = 0;
    if (save_invs() == 0) {
        set_status(is_new ? "Item added" : "Item updated",
                   is_new ? "品目を追加しました"
                          : "品目を更新しました");
    }
    char log[64];
    copy_str(log, sizeof(log),
             is_new ? "invoice: item added #"
                    : "invoice: item edited #");
    append_num(log, sizeof(log), (uint32_t)v->id);
    gui_log(log);
    log_totals(v);
}

static void cancel_edit(void) {
    editing = 0;
    set_status("Edit cancelled", "編集を取り消しました");
    gui_log("invoice: edit cancelled");
}

static void delete_selected(void) {
    if (sel < 0 || sel >= inv_n) {
        return;
    }
    if (!confirm_delete) {
        confirm_delete = 1;
        set_status("Press d again to delete this invoice",
                   "もう一度 d でこの請求書を削除します");
        return;
    }
    confirm_delete = 0;
    char log[64];
    copy_str(log, sizeof(log), "invoice: deleted #");
    append_num(log, sizeof(log), (uint32_t)invs[sel].id);
    for (int i = sel + 1; i < inv_n; i++) {
        invs[i - 1] = invs[i];
    }
    inv_n--;
    if (sel >= inv_n) {
        sel = inv_n - 1;
    }
    view_detail = 0;
    if (save_invs() == 0) {
        set_status("Invoice deleted", "請求書を削除しました");
    }
    gui_log(log);
}

static void delete_item(void) {
    if (sel < 0 || sel >= inv_n) {
        return;
    }
    invoice *v = &invs[sel];
    if (item_sel < 0 || item_sel >= v->item_n) {
        return;
    }
    if (!confirm_item_delete) {
        confirm_item_delete = 1;
        set_status("Press d again to delete this item",
                   "もう一度 d でこの品目を削除します");
        return;
    }
    confirm_item_delete = 0;
    char log[64];
    copy_str(log, sizeof(log), "invoice: item deleted #");
    append_num(log, sizeof(log), (uint32_t)v->id);
    for (int i = item_sel + 1; i < v->item_n; i++) {
        v->items[i - 1] = v->items[i];
    }
    v->item_n--;
    if (item_sel >= v->item_n) {
        item_sel = v->item_n - 1;
    }
    if (save_invs() == 0) {
        set_status("Item deleted", "品目を削除しました");
    }
    gui_log(log);
    log_totals(v);
}

static void cycle_status(void) {
    if (sel < 0 || sel >= inv_n) {
        return;
    }
    invoice *v = &invs[sel];
    v->status = (v->status + 1) % 3;
    if (save_invs() == 0) {
        copy_str(status, sizeof(status),
                 L("Status: ", "状態: "));
        append_str(status, sizeof(status),
                   status_label(v->status));
    }
    char log[64];
    copy_str(log, sizeof(log), "invoice: status #");
    append_num(log, sizeof(log), (uint32_t)v->id);
    append_str(log, sizeof(log), " ");
    append_str(log, sizeof(log), status_key(v->status));
    gui_log(log);
}

static void move_sel(int delta) {
    if (inv_n == 0) {
        sel = -1;
        return;
    }
    sel += delta;
    if (sel < 0) {
        sel = 0;
    }
    if (sel >= inv_n) {
        sel = inv_n - 1;
    }
}

static void move_item_sel(int delta) {
    if (sel < 0 || sel >= inv_n) {
        return;
    }
    int n = invs[sel].item_n;
    if (n == 0) {
        item_sel = 0;
        return;
    }
    item_sel += delta;
    if (item_sel < 0) {
        item_sel = 0;
    }
    if (item_sel >= n) {
        item_sel = n - 1;
    }
}

/* ---- 描画 ---- */

static void draw_ime_panel(int bottom_y) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    int px_body = (int)g_theme.aa_body_px;
    uint32_t w = gui_text_aa_w(ime.display, (uint32_t)px_body) +
                 96;
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        uint32_t cw =
            gui_text_aa_w(ime.cand[i], (uint32_t)px_body) + 96;
        if (cw > w) {
            w = cw;
        }
    }
    uint32_t maxw = g_theme.surf_w > 24 ? g_theme.surf_w - 24 : w;
    if (w > maxw) {
        w = maxw;
    }
    int rows = 1 + (int)ime.cand_count;
    uint32_t h = (uint32_t)(rows * ch) + 8;
    int px = 8;
    int py = bottom_y - (int)h - 2;
    if (py < 0) {
        py = 0;
    }
    uint32_t panel = g_theme.title_bg;
    uint32_t acc = g_theme.accent;
    gui_fill((uint32_t)px, (uint32_t)py, w, h, panel);
    gui_fill((uint32_t)px, (uint32_t)py, w, 2, acc);
    gui_fill((uint32_t)px, (uint32_t)(py + (int)h - 2), w, 2,
             acc);
    gui_text_small((uint32_t)(px + 8), (uint32_t)(py + 4),
                   ime.display, 0xFFFFFF, (int32_t)panel);
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        int ry = py + 4 + (int)(i + 1) * ch;
        int chosen = (int)i == (int)ime.cand_index;
        if (chosen) {
            gui_fill((uint32_t)(px + 2), (uint32_t)ry, w - 4,
                     (uint32_t)ch, acc);
        }
        gui_text_small((uint32_t)(px + 8), (uint32_t)ry,
                       ime.cand[i],
                       chosen ? 0xFFFFFF : g_theme.text,
                       (int32_t)(chosen ? acc : panel));
    }
    ime_panel_x = px;
    ime_panel_y = py;
    ime_panel_w = (int)w;
    ime_panel_rows = rows;
}

static void draw_button(int idx, int x, int y, const char *label,
                        int primary) {
    int ch = (int)g_theme.cell_h;
    uint32_t bw = gui_text_aa_w(label, g_theme.aa_body_px) + 18;
    btn_x[idx] = x;
    btn_w[idx] = (int)bw;
    uint32_t face = primary ? g_theme.accent : g_theme.card;
    gui_fill_round((uint32_t)x, (uint32_t)y, bw,
                   (uint32_t)(ch + 4), 6, face);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2), label,
                   primary ? 0xFFFFFF : g_theme.text,
                   (int32_t)face);
}

/* 右上ボタン列を描く。戻り値は使ったボタン数。 */
static int draw_buttons(int w, int y, const char *const *labels,
                        int n) {
    int widths[BTN_N];
    int total = 0;
    for (int i = 0; i < n; i++) {
        widths[i] =
            (int)gui_text_aa_w(labels[i], g_theme.aa_body_px) +
            18;
        total += widths[i] + 6;
    }
    int x = w - 8 - total + 6;
    for (int i = 0; i < n; i++) {
        draw_button(i, x, y, labels[i], i == 0);
        x += widths[i] + 6;
    }
    btn_n = n;
    return n;
}

static void draw_form(int w, int y, int by) {
    int ch = (int)g_theme.cell_h;
    uint32_t fg = g_theme.text;
    uint32_t dim = g_theme.dim;
    uint32_t acc = g_theme.accent;
    form_y0 = y;
    form_fields = editing == 1 ? HEAD_FIELDS : ITEM_FIELDS;
    gui_fill(8, (uint32_t)y, (uint32_t)(w - 16),
             (uint32_t)(by - y - 4), g_theme.title_bg);
    for (int f = 0; f < form_fields; f++) {
        int fy = y + 4 + f * (ch + 2);
        char line[NAME_CAP + 64];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   f == edit_field ? "> " : "  ");
        append_str(line, sizeof(line),
                   editing == 1 ? head_label(f)
                                : item_label(f));
        append_str(line, sizeof(line), ": ");
        append_str(line, sizeof(line),
                   editing == 1 ? head_buf[f] : item_buf[f]);
        if (f == edit_field) {
            append_str(line, sizeof(line), "_");
        }
        gui_text_small(12, (uint32_t)fy, line,
                       f == edit_field ? fg : dim,
                       (int32_t)g_theme.title_bg);
    }
    edit_btn_y = y + 4 + form_fields * (ch + 2) + 4;
    const char *sv = L("Save (Enter)", "保存 (Enter)");
    const char *cn = L("Cancel (Ctrl+G)", "取消 (Ctrl+G)");
    uint32_t sw = gui_text_aa_w(sv, g_theme.aa_body_px) + 18;
    uint32_t cw = gui_text_aa_w(cn, g_theme.aa_body_px) + 18;
    edit_btn_w = (int)(sw > cw ? sw : cw);
    save_btn_x = 12;
    cancel_btn_x = 12 + edit_btn_w + 8;
    gui_fill_round((uint32_t)save_btn_x, (uint32_t)edit_btn_y,
                   sw, (uint32_t)(ch + 2), 6, acc);
    gui_text_small((uint32_t)(save_btn_x + 9),
                   (uint32_t)(edit_btn_y + 1), sv, 0xFFFFFF,
                   (int32_t)acc);
    gui_fill_round((uint32_t)cancel_btn_x,
                   (uint32_t)edit_btn_y, cw,
                   (uint32_t)(ch + 2), 6, g_theme.card);
    gui_text_small((uint32_t)(cancel_btn_x + 9),
                   (uint32_t)(edit_btn_y + 1), cn, fg,
                   (int32_t)g_theme.card);
}

static void draw_list(int w, int y, int by) {
    int ch = (int)g_theme.cell_h;
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t dim = g_theme.dim;
    list_y0 = y;
    list_rows = (by - y) / (ch + 4);
    if (list_rows < 1) {
        list_rows = 1;
    }
    if (sel >= 0) {
        if (sel < scroll) {
            scroll = sel;
        }
        if (sel >= scroll + list_rows) {
            scroll = sel - list_rows + 1;
        }
    }
    if (scroll < 0) {
        scroll = 0;
    }
    for (int i = 0; i < inv_n; i++) {
        if (i < scroll || i >= scroll + list_rows) {
            continue;
        }
        const invoice *v = &invs[i];
        int ry = list_y0 + (i - scroll) * (ch + 4);
        uint32_t row_bg = i == sel ? g_theme.hover : bg;
        if (row_bg != bg) {
            gui_fill(8, (uint32_t)ry, (uint32_t)(w - 16),
                     (uint32_t)(ch + 2), row_bg);
        }
        char line[NAME_CAP * 2 + 96];
        line[0] = '\0';
        append_str(line, sizeof(line), "#");
        append_num(line, sizeof(line), (uint32_t)v->id);
        append_str(line, sizeof(line), "  [");
        append_str(line, sizeof(line), status_label(v->status));
        append_str(line, sizeof(line), "]  ");
        append_str(line, sizeof(line), v->client);
        if (v->title[0] != '\0') {
            append_str(line, sizeof(line), "  ");
            append_str(line, sizeof(line), v->title);
        }
        gui_text_small(12, (uint32_t)(ry + 1), line, fg,
                       (int32_t)row_bg);
        char sub[128];
        sub[0] = '\0';
        append_str(sub, sizeof(sub), L("Total ", "合計 "));
        append_money(sub, sizeof(sub), inv_total(v));
        append_str(sub, sizeof(sub), L("", "円"));
        if (v->due != 0) {
            append_str(sub, sizeof(sub), L("  Due ", "  期限 "));
            append_date(sub, sizeof(sub), v->due);
        }
        uint32_t sw = gui_text_aa_w(sub, g_theme.aa_body_px);
        int sx = w - 16 - (int)sw;
        if (sx > 12) {
            gui_text_small((uint32_t)sx, (uint32_t)(ry + 1),
                           sub, dim, (int32_t)row_bg);
        }
    }
    if (inv_n == 0) {
        gui_text_small(12, (uint32_t)list_y0,
                       L("No invoices yet. Press n to add one.",
                         "請求書はありません。n で追加します"),
                       dim, (int32_t)bg);
    }
}

/* 詳細 = 印刷用レイアウト。 */
static void draw_detail(int w, int y, int by) {
    int ch = (int)g_theme.cell_h;
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    if (sel < 0 || sel >= inv_n) {
        view_detail = 0;
        draw_list(w, y, by);
        return;
    }
    const invoice *v = &invs[sel];
    gui_fill(8, (uint32_t)y, (uint32_t)(w - 16),
             (uint32_t)(by - y - 4), g_theme.title_bg);
    uint32_t panel = g_theme.title_bg;
    int x = 16;
    int cy = y + 6;
    char line[NAME_CAP * 2 + 128];
    line[0] = '\0';
    append_str(line, sizeof(line), L("Invoice", "請求書"));
    append_str(line, sizeof(line), "  #");
    append_num(line, sizeof(line), (uint32_t)v->id);
    append_str(line, sizeof(line), "  [");
    append_str(line, sizeof(line), status_label(v->status));
    append_str(line, sizeof(line), "]");
    gui_text_small((uint32_t)x, (uint32_t)cy, line, acc,
                   (int32_t)panel);
    line[0] = '\0';
    append_str(line, sizeof(line), L("Date: ", "発行日: "));
    append_date(line, sizeof(line), v->date);
    append_str(line, sizeof(line), L("   Due: ", "   支払期限: "));
    append_date(line, sizeof(line), v->due);
    uint32_t lw = gui_text_aa_w(line, g_theme.aa_body_px);
    int rx = w - 16 - (int)lw;
    if (rx > x) {
        gui_text_small((uint32_t)rx, (uint32_t)cy, line, dim,
                       (int32_t)panel);
    }
    cy += ch + 6;
    line[0] = '\0';
    append_str(line, sizeof(line), v->client);
    append_str(line, sizeof(line), L("", " 御中"));
    gui_text_small((uint32_t)x, (uint32_t)cy, line, fg,
                   (int32_t)panel);
    cy += ch + 2;
    if (v->title[0] != '\0') {
        line[0] = '\0';
        append_str(line, sizeof(line), L("Subject: ", "件名: "));
        append_str(line, sizeof(line), v->title);
        gui_text_small((uint32_t)x, (uint32_t)cy, line, fg,
                       (int32_t)panel);
        cy += ch + 2;
    }
    cy += 4;
    /* 品目表の見出し。 */
    gui_text_small((uint32_t)x, (uint32_t)cy,
                   L("Item", "品目"), dim, (int32_t)panel);
    const char *heads[3] = {L("Qty", "数量"),
                            L("Unit price", "単価"),
                            L("Amount", "金額")};
    int col_x[3];
    col_x[0] = w - 420;
    col_x[1] = w - 300;
    col_x[2] = w - 150;
    for (int i = 0; i < 3; i++) {
        gui_text_small((uint32_t)col_x[i], (uint32_t)cy,
                       heads[i], dim, (int32_t)panel);
    }
    cy += ch + 2;
    gui_fill((uint32_t)x, (uint32_t)cy, (uint32_t)(w - 32), 1,
             dim);
    cy += 4;
    /* 合計欄 4 行分を下に確保する。 */
    int totals_h = ch * 4 + 8;
    items_y0 = cy;
    items_rows = (by - totals_h - cy) / (ch + 4);
    if (items_rows < 1) {
        items_rows = 1;
    }
    if (item_sel >= v->item_n) {
        item_sel = v->item_n - 1;
    }
    if (item_sel < 0) {
        item_sel = 0;
    }
    if (item_sel < item_scroll) {
        item_scroll = item_sel;
    }
    if (item_sel >= item_scroll + items_rows) {
        item_scroll = item_sel - items_rows + 1;
    }
    if (item_scroll < 0) {
        item_scroll = 0;
    }
    for (int i = 0; i < v->item_n; i++) {
        if (i < item_scroll ||
            i >= item_scroll + items_rows) {
            continue;
        }
        const inv_item *it = &v->items[i];
        int ry = items_y0 + (i - item_scroll) * (ch + 4);
        uint32_t row_bg = i == item_sel ? g_theme.hover
                                        : panel;
        if (row_bg != panel) {
            gui_fill(12, (uint32_t)ry, (uint32_t)(w - 24),
                     (uint32_t)(ch + 2), row_bg);
        }
        gui_text_small((uint32_t)x, (uint32_t)(ry + 1),
                       it->name, fg, (int32_t)row_bg);
        char num[64];
        num[0] = '\0';
        append_num(num, sizeof(num), (uint32_t)it->qty);
        gui_text_small((uint32_t)col_x[0], (uint32_t)(ry + 1),
                       num, fg, (int32_t)row_bg);
        num[0] = '\0';
        append_money(num, sizeof(num), it->price);
        gui_text_small((uint32_t)col_x[1], (uint32_t)(ry + 1),
                       num, fg, (int32_t)row_bg);
        num[0] = '\0';
        append_money(num, sizeof(num), item_amount(it));
        gui_text_small((uint32_t)col_x[2], (uint32_t)(ry + 1),
                       num, fg, (int32_t)row_bg);
    }
    if (v->item_n == 0) {
        gui_text_small((uint32_t)x, (uint32_t)items_y0,
                       L("No items yet. Press i to add one.",
                         "品目はありません。i で追加します"),
                       dim, (int32_t)panel);
    }
    /* 合計欄。 */
    int ty = by - totals_h;
    gui_fill((uint32_t)x, (uint32_t)ty, (uint32_t)(w - 32), 1,
             dim);
    ty += 4;
    const char *labels[3] = {L("Subtotal", "小計"),
                             L("Tax", "消費税"),
                             L("Total", "合計")};
    int64_t amounts[3] = {inv_subtotal(v), inv_tax(v),
                          inv_total(v)};
    for (int i = 0; i < 3; i++) {
        line[0] = '\0';
        append_str(line, sizeof(line), labels[i]);
        if (i == 1) {
            append_str(line, sizeof(line), " (");
            append_num(line, sizeof(line),
                       (uint32_t)v->tax_rate);
            append_str(line, sizeof(line),
                       L("%, rounded down)",
                         "%、切り捨て)"));
        }
        append_str(line, sizeof(line), ":");
        gui_text_small((uint32_t)col_x[1], (uint32_t)ty, line,
                       i == 2 ? acc : fg, (int32_t)panel);
        char num[64];
        num[0] = '\0';
        append_money(num, sizeof(num), amounts[i]);
        append_str(num, sizeof(num), L("", "円"));
        gui_text_small((uint32_t)col_x[2], (uint32_t)ty, num,
                       i == 2 ? acc : fg, (int32_t)panel);
        ty += ch + 2;
    }
    (void)bg;
}

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    load_invs();
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = (int)g_theme.cell_h;
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    gui_clear(bg);

    int y = 8;
    gui_text_small(8, (uint32_t)y, L("Invoicing", "請求書作成"),
                   acc, (int32_t)bg);
    if (editing) {
        btn_n = 0;
    } else if (view_detail) {
        const char *labels[6] = {
            L("+ Item (i)", "+ 品目 (i)"),
            L("Edit (e)", "編集 (e)"),
            L("Status (s)", "状態 (s)"),
            L("Text (x)", "テキスト (x)"),
            L("HTML (h)", "HTML (h)"),
            L("Back (b)", "戻る (b)")};
        draw_buttons(w, y, labels, 6);
    } else {
        const char *labels[4] = {
            L("+ New (n)", "+ 新規 (n)"),
            L("Status (s)", "状態 (s)"),
            L("Text (x)", "テキスト (x)"),
            L("HTML (h)", "HTML (h)")};
        draw_buttons(w, y, labels, 4);
    }
    y += ch + 8;

    /* 件数と保持行。 */
    {
        char line[192];
        line[0] = '\0';
        append_str(line, sizeof(line), L("All ", "全 "));
        append_num(line, sizeof(line), (uint32_t)inv_n);
        append_str(line, sizeof(line),
                   L(" invoices", " 件"));
        if (skipped_n > 0 || overflow_n > 0) {
            append_str(line, sizeof(line),
                       L(" / kept lines ", " / 保持行 "));
            append_num(line, sizeof(line),
                       (uint32_t)(skipped_n + overflow_n));
        }
        gui_text_small(8, (uint32_t)y, line, dim, (int32_t)bg);
    }
    y += ch + 4;

    int bottom_h = ch * 3 + 8;
    int by = h - bottom_h;
    if (editing) {
        draw_form(w, y, by);
    } else if (view_detail) {
        draw_detail(w, y, by);
    } else {
        draw_list(w, y, by);
    }

    gui_text_small(
        8, (uint32_t)by,
        editing ? L("Tab next field, Enter save, "
                    "Ctrl+G cancel",
                    "Tab 次の欄、Enter 保存、Ctrl+G 取消")
        : view_detail
            ? L("i item, Enter edit item, d delete item, "
                "e edit, s status, x text, h HTML, b back",
                "i 品目追加、Enter 品目編集、d 品目削除、"
                "e 編集、s 状態、x テキスト、h HTML、"
                "b 戻る")
            : L("n new, Enter detail, e edit, d delete, "
                "s status, x text, h HTML, F9 IME",
                "n 新規、Enter 詳細、e 編集、d 削除、"
                "s 状態、x テキスト、h HTML、"
                "F9 日本語入力"),
        dim, (int32_t)bg);
    gui_text_small(8, (uint32_t)(by + ch),
                   status[0] != '\0' ? status : "", acc,
                   (int32_t)bg);
    {
        char line[224];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Limit: 64 invoices, 32 items each. "
                     "Tax is rounded down. Saved to "
                     "invoice.txt. ",
                     "上限: 請求書 64 件、品目各 32 件。"
                     "消費税は切り捨て。invoice.txt に"
                     "保存。"));
        if (ime.on) {
            append_str(line, sizeof(line), "[IME F9] ");
        }
        gui_text_small(8, (uint32_t)(by + ch * 2), line, dim,
                       (int32_t)bg);
    }
    draw_ime_panel(by);
}

/* ---- キー ---- */

#define K_CTRL_G 0xB6

static void on_key_text(int c) {
    /* 編集欄への入力。IME 変換中は変換に使う。 */
    size_t cap;
    int numeric;
    char *dst = input_dst(&cap, &numeric);
    if (!numeric && ime.on &&
        (ime.active || (c >= 32 && c <= 126) || c == '\b' ||
         c == 0x7F)) {
        if (ime_feed_key(c)) {
            return;
        }
    }
    if (c == '\b' || c == 0x7F) {
        field_backspace(dst);
        return;
    }
    if (numeric) {
        /* 数値欄: 数字と日付の区切りだけ受ける。 */
        if ((c >= '0' && c <= '9') ||
            (editing == 1 && edit_field >= 2 &&
             edit_field <= 3 && (c == '-' || c == '/'))) {
            char s[2] = {(char)c, '\0'};
            if (!field_append(dst, cap, s)) {
                set_status("Field is full",
                           "欄が上限に達しています");
            }
        }
        return;
    }
    if (c >= 32 && c <= 126 && c != '|') {
        char s[2] = {(char)c, '\0'};
        if (!field_append(dst, cap, s)) {
            set_status("Field is full",
                       "欄が上限に達しています");
        }
    }
}

static void on_key(int c) {
    load_invs();
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (editing) {
        if (c == K_CTRL_G) {
            if (ime.active) {
                g_memset(&ime, 0, sizeof(ime));
                ime.op = GUI_IME_CANCEL;
                (void)gui_ime(&ime);
                return;
            }
            cancel_edit();
            return;
        }
        if (c == '\t') {
            int fields = editing == 1 ? HEAD_FIELDS
                                      : ITEM_FIELDS;
            edit_field = (edit_field + 1) % fields;
            return;
        }
        if ((c == '\n' || c == '\r') && !ime.active) {
            if (editing == 1) {
                commit_head();
            } else {
                commit_item();
            }
            return;
        }
        on_key_text(c);
        return;
    }
    if (c != 'd' && c != 'D') {
        confirm_delete = 0;
        confirm_item_delete = 0;
    }
    if (view_detail) {
        switch (c) {
        case 'b':
        case 'B':
            view_detail = 0;
            break;
        case 'i':
        case 'I':
            start_new_item();
            break;
        case '\n':
        case '\r':
        case 'e':
            /* Enter は品目編集、e は見出し編集。 */
            if (c == 'e') {
                start_edit_head();
            } else if (sel >= 0 && sel < inv_n &&
                       invs[sel].item_n > 0) {
                start_edit_item();
            } else {
                start_new_item();
            }
            break;
        case 'E':
            start_edit_head();
            break;
        case 'd':
        case 'D':
            delete_item();
            break;
        case 's':
        case 'S':
            cycle_status();
            break;
        case 'x':
        case 'X':
            if (sel >= 0 && sel < inv_n) {
                export_txt(&invs[sel]);
            }
            break;
        case 'h':
        case 'H':
            if (sel >= 0 && sel < inv_n) {
                export_html(&invs[sel]);
            }
            break;
        case KEY_UP:
            move_item_sel(-1);
            break;
        case KEY_DOWN:
            move_item_sel(1);
            break;
        case KEY_PGUP:
            move_item_sel(-10);
            break;
        case KEY_PGDN:
            move_item_sel(10);
            break;
        default:
            break;
        }
        return;
    }
    switch (c) {
    case 'n':
    case 'N':
        start_new();
        break;
    case '\n':
    case '\r':
        if (sel >= 0 && sel < inv_n) {
            view_detail = 1;
            item_sel = 0;
            item_scroll = 0;
            log_totals(&invs[sel]);
        }
        break;
    case 'e':
    case 'E':
        start_edit_head();
        break;
    case 'd':
    case 'D':
        delete_selected();
        break;
    case 's':
    case 'S':
        cycle_status();
        break;
    case 'x':
    case 'X':
        if (sel >= 0 && sel < inv_n) {
            export_txt(&invs[sel]);
        }
        break;
    case 'h':
    case 'H':
        if (sel >= 0 && sel < inv_n) {
            export_html(&invs[sel]);
        }
        break;
    case KEY_UP:
        move_sel(-1);
        break;
    case KEY_DOWN:
        move_sel(1);
        break;
    case KEY_PGUP:
        move_sel(-10);
        break;
    case KEY_PGDN:
        move_sel(10);
        break;
    default:
        break;
    }
}

static void on_click(int x, int y) {
    load_invs();
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && editing) {
                size_t cap;
                int numeric;
                char *dst = input_dst(&cap, &numeric);
                if (!numeric) {
                    (void)field_append(dst, cap, ime.commit);
                }
            }
        }
        return;
    }
    if (editing) {
        if (y >= form_y0 + 4 &&
            y < form_y0 + 4 + form_fields * (ch + 2)) {
            edit_field = (y - form_y0 - 4) / (ch + 2);
            return;
        }
        if (y >= edit_btn_y && y < edit_btn_y + ch + 2) {
            if (x >= save_btn_x &&
                x < save_btn_x + edit_btn_w) {
                if (editing == 1) {
                    commit_head();
                } else {
                    commit_item();
                }
            } else if (x >= cancel_btn_x &&
                       x < cancel_btn_x + edit_btn_w) {
                cancel_edit();
            }
        }
        return;
    }
    if (y >= 8 && y < 8 + ch + 4) {
        for (int i = 0; i < btn_n; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (view_detail) {
                    if (i == 0) {
                        start_new_item();
                    } else if (i == 1) {
                        start_edit_head();
                    } else if (i == 2) {
                        cycle_status();
                    } else if (i == 3) {
                        if (sel >= 0 && sel < inv_n) {
                            export_txt(&invs[sel]);
                        }
                    } else if (i == 4) {
                        if (sel >= 0 && sel < inv_n) {
                            export_html(&invs[sel]);
                        }
                    } else {
                        view_detail = 0;
                    }
                } else {
                    if (i == 0) {
                        start_new();
                    } else if (i == 1) {
                        cycle_status();
                    } else if (i == 2) {
                        if (sel >= 0 && sel < inv_n) {
                            export_txt(&invs[sel]);
                        }
                    } else {
                        if (sel >= 0 && sel < inv_n) {
                            export_html(&invs[sel]);
                        }
                    }
                }
                return;
            }
        }
        return;
    }
    if (view_detail) {
        if (y >= items_y0) {
            int r = (y - items_y0) / (ch + 4);
            if (r >= 0 && r < items_rows && sel >= 0 &&
                sel < inv_n) {
                int idx = item_scroll + r;
                if (idx < invs[sel].item_n) {
                    if (idx == item_sel) {
                        start_edit_item();
                    } else {
                        item_sel = idx;
                        confirm_item_delete = 0;
                    }
                }
            }
        }
        return;
    }
    if (y >= list_y0) {
        int r = (y - list_y0) / (ch + 4);
        if (r >= 0 && r < list_rows) {
            int idx = scroll + r;
            if (idx >= 0 && idx < inv_n) {
                if (idx == sel) {
                    view_detail = 1;
                    item_sel = 0;
                    item_scroll = 0;
                } else {
                    sel = idx;
                    confirm_delete = 0;
                }
            }
        }
    }
}

void app_main(void) {
    gui_log("invoice: isolated app started");
    load_invs();
    ime_query();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("invoice: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("invoice: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
