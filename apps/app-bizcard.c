/* PrismOS — 名刺管理 (分離版)
 *
 * 110 本プログラムの第 17 弾。純ロジック型の分離
 * ゲストで、データは bizcard.txt (1 行 1 件、
 * "氏名|会社|部署|役職|電話|メール|住所|メモ") へ
 * GUI_FILE_READ / GUI_FILE_WRITE で読み書きする。
 * 書き込みはシェル側でディスクへ同期されるため、
 * 再起動後も残る。
 *
 * 連絡先アプリ (名前+詳細の簡易一覧) との住み分け:
 * こちらはビジネス連絡先の構造化管理で、部分一致
 * 検索、vCard (bizcard.vcf) の書き出し/読み込み、
 * CSV (bizcard.csv) 書き出しを持つ。入力は IME
 * (F9) 経由の日本語に対応する。
 *
 * 壊れた行・上限を超えた行は捨てずに生のまま保持し、
 * 保存時に末尾へ書き戻す (黙って落とさない)。保持
 * バッファにも入らない場合は保存を止めて画面に正直に
 * 出す。
 */
#include "guilib.h"

#define MAX_CARDS 128
#define FIELD_N 8
#define READ_CAP 65536
#define PRESERVE_CAP 16384
#define SAVE_CAP (MAX_CARDS * 560 + PRESERVE_CAP)
#define EXPORT_CAP (MAX_CARDS * 640)

/* 欄ごとの上限 (バイト数、NUL 含む)。 */
static const int field_cap[FIELD_N] = {64, 64, 48, 48,
                                       32, 64, 96, 96};
#define FIELD_MAX 96

typedef struct {
    char f[FIELD_N][FIELD_MAX];
} biz_card;

static biz_card cards[MAX_CARDS];
static int card_n;
static int loaded;
static int skipped_n;
static int overflow_n;
static char preserve[PRESERVE_CAP];
static size_t preserve_len;
static int preserve_full;

static int sel; /* cards 上の選択 (-1 = なし) */
static int scroll;
static int confirm_delete;
static int searching;
static char query[64];

static int editing;   /* 0 一覧 1 編集中 */
static int edit_idx;  /* 編集対象 (-1 = 新規) */
static int edit_field;
static char edit_buf[FIELD_N][FIELD_MAX];

static char status[192];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

/* クリック判定用に描画時に記録する配置。 */
static int list_y0;
static int list_rows;
static int btn_x[5];
static int btn_w[5];
static int save_btn_x;
static int cancel_btn_x;
static int edit_btn_y;
static int edit_btn_w;
static int form_y0;

static const char *field_label(int f) {
    static const char *const en[FIELD_N] = {
        "Name", "Company", "Department", "Title",
        "Phone", "Email", "Address", "Memo"};
    static const char *const ja[FIELD_N] = {
        "氏名", "会社", "部署", "役職",
        "電話", "メール", "住所", "メモ"};
    return LANG_JA ? ja[f] : en[f];
}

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

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

/* ---- 検索 ---- */

/* バイト列の部分一致 (UTF-8 の部分文字列でも一致する)。 */
static int contains(const char *hay, const char *needle) {
    if (needle[0] == '\0') {
        return 1;
    }
    size_t hn = g_strlen(hay);
    size_t nn = g_strlen(needle);
    if (nn > hn) {
        return 0;
    }
    for (size_t i = 0; i + nn <= hn; i++) {
        size_t k = 0;
        while (k < nn && hay[i + k] == needle[k]) {
            k++;
        }
        if (k == nn) {
            return 1;
        }
    }
    return 0;
}

static int visible(const biz_card *c) {
    if (query[0] == '\0') {
        return 1;
    }
    for (int f = 0; f < FIELD_N; f++) {
        if (contains(c->f[f], query)) {
            return 1;
        }
    }
    return 0;
}

static int visible_count(void) {
    int n = 0;
    for (int i = 0; i < card_n; i++) {
        if (visible(&cards[i])) {
            n++;
        }
    }
    return n;
}

static int visible_at(int row) {
    int seen = 0;
    for (int i = 0; i < card_n; i++) {
        if (!visible(&cards[i])) {
            continue;
        }
        if (seen == row) {
            return i;
        }
        seen++;
    }
    return -1;
}

static int sel_row(void) {
    int seen = 0;
    for (int i = 0; i < card_n; i++) {
        if (!visible(&cards[i])) {
            continue;
        }
        if (i == sel) {
            return seen;
        }
        seen++;
    }
    return -1;
}

static void fix_selection(void) {
    if (sel >= 0 && sel < card_n && visible(&cards[sel])) {
        return;
    }
    sel = visible_at(0);
}

/* ---- 保存形式 ---- */

/* 1 行を解釈する。成功したら 1。形式は 8 欄を '|' で
 * つないだもの。欄に '|' は入れられない (入力時に除く)。 */
static int parse_line(const char *s, size_t len, biz_card *out) {
    size_t p = 0;
    for (int f = 0; f < FIELD_N; f++) {
        size_t start = p;
        while (p < len && s[p] != '|') {
            p++;
        }
        size_t fl = p - start;
        if (fl >= (size_t)field_cap[f]) {
            return 0;
        }
        for (size_t i = 0; i < fl; i++) {
            unsigned char c = (unsigned char)s[start + i];
            if (c < 0x20 || c == 0x7F) {
                return 0;
            }
        }
        g_memcpy(out->f[f], s + start, fl);
        out->f[f][fl] = '\0';
        if (f + 1 < FIELD_N) {
            if (p >= len) {
                return 0;
            }
            p++; /* '|' */
        } else if (p != len) {
            return 0;
        }
    }
    return out->f[0][0] != '\0';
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

static void load_cards(void) {
    if (loaded) {
        return;
    }
    loaded = 1;
    card_n = 0;
    skipped_n = 0;
    overflow_n = 0;
    preserve_len = 0;
    preserve_full = 0;
    static char buf[READ_CAP + 1];
    long n = gui_file_read("bizcard.txt", buf, READ_CAP);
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
            biz_card c;
            if (parse_line(buf + off, len, &c)) {
                if (card_n < MAX_CARDS) {
                    cards[card_n++] = c;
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
    sel = card_n > 0 ? 0 : -1;
    char log[64];
    copy_str(log, sizeof(log), "bizcard: loaded ");
    append_num(log, sizeof(log), (uint32_t)card_n);
    append_str(log, sizeof(log), " cards");
    gui_log(log);
    if (skipped_n > 0 || overflow_n > 0 || preserve_full) {
        set_status("Some lines could not be loaded; they "
                   "are kept as-is on save",
                   "読めない行があります。保存時もそのまま"
                   "保持します");
    }
}

static int save_cards(void) {
    if (preserve_full) {
        set_status("bizcard.txt is too large to rewrite "
                   "safely; not saved",
                   "bizcard.txt が大きすぎて安全に書き直せ"
                   "ません。保存していません");
        gui_log("bizcard: save refused (file too large)");
        return -1;
    }
    static char buf[SAVE_CAP];
    size_t p = 0;
    const char *head = "# prism bizcard v1\n";
    while (*head != '\0') {
        buf[p++] = *head++;
    }
    for (int i = 0; i < card_n; i++) {
        for (int f = 0; f < FIELD_N; f++) {
            if (f > 0) {
                buf[p++] = '|';
            }
            size_t fl = g_strlen(cards[i].f[f]);
            g_memcpy(buf + p, cards[i].f[f], fl);
            p += fl;
        }
        buf[p++] = '\n';
    }
    if (preserve_len > 0) {
        g_memcpy(buf + p, preserve, preserve_len);
        p += preserve_len;
    }
    if (gui_file_write("bizcard.txt", buf, p) != 0) {
        set_status("Save failed", "保存に失敗しました");
        gui_log("bizcard: save failed");
        return -1;
    }
    char log[64];
    copy_str(log, sizeof(log), "bizcard: saved ");
    append_num(log, sizeof(log), (uint32_t)card_n);
    append_str(log, sizeof(log), " cards");
    gui_log(log);
    return 0;
}

/* ---- vCard / CSV ---- */

/* vCard の特殊文字を逃がして dst へ追加する。 */
static void append_vcard_escaped(char *dst, size_t cap,
                                 const char *src) {
    size_t p = g_strlen(dst);
    for (size_t i = 0; src[i] != '\0'; i++) {
        char c = src[i];
        if (c == '\\' || c == ',' || c == ';') {
            if (p + 2 < cap) {
                dst[p++] = '\\';
                dst[p++] = c;
            }
        } else if (c == '\n') {
            if (p + 2 < cap) {
                dst[p++] = '\\';
                dst[p++] = 'n';
            }
        } else if (p + 1 < cap) {
            dst[p++] = c;
        }
    }
    dst[p] = '\0';
}

static void export_vcard(void) {
    static char buf[EXPORT_CAP];
    buf[0] = '\0';
    for (int i = 0; i < card_n; i++) {
        const biz_card *c = &cards[i];
        append_str(buf, sizeof(buf), "BEGIN:VCARD\n");
        append_str(buf, sizeof(buf), "VERSION:3.0\n");
        append_str(buf, sizeof(buf), "FN:");
        append_vcard_escaped(buf, sizeof(buf), c->f[0]);
        append_str(buf, sizeof(buf), "\n");
        if (c->f[1][0] != '\0' || c->f[2][0] != '\0') {
            append_str(buf, sizeof(buf), "ORG:");
            append_vcard_escaped(buf, sizeof(buf), c->f[1]);
            if (c->f[2][0] != '\0') {
                append_str(buf, sizeof(buf), ";");
                append_vcard_escaped(buf, sizeof(buf), c->f[2]);
            }
            append_str(buf, sizeof(buf), "\n");
        }
        if (c->f[3][0] != '\0') {
            append_str(buf, sizeof(buf), "TITLE:");
            append_vcard_escaped(buf, sizeof(buf), c->f[3]);
            append_str(buf, sizeof(buf), "\n");
        }
        if (c->f[4][0] != '\0') {
            append_str(buf, sizeof(buf), "TEL;TYPE=WORK:");
            append_vcard_escaped(buf, sizeof(buf), c->f[4]);
            append_str(buf, sizeof(buf), "\n");
        }
        if (c->f[5][0] != '\0') {
            append_str(buf, sizeof(buf), "EMAIL:");
            append_vcard_escaped(buf, sizeof(buf), c->f[5]);
            append_str(buf, sizeof(buf), "\n");
        }
        if (c->f[6][0] != '\0') {
            append_str(buf, sizeof(buf), "ADR;TYPE=WORK:;;");
            append_vcard_escaped(buf, sizeof(buf), c->f[6]);
            append_str(buf, sizeof(buf), ";;;;\n");
        }
        if (c->f[7][0] != '\0') {
            append_str(buf, sizeof(buf), "NOTE:");
            append_vcard_escaped(buf, sizeof(buf), c->f[7]);
            append_str(buf, sizeof(buf), "\n");
        }
        append_str(buf, sizeof(buf), "END:VCARD\n");
    }
    if (gui_file_write("bizcard.vcf", buf, g_strlen(buf)) != 0) {
        set_status("vCard export failed",
                   "vCard の書き出しに失敗しました");
        gui_log("bizcard: vcf export failed");
        return;
    }
    char log[80];
    copy_str(log, sizeof(log), "bizcard: exported vcf ");
    append_num(log, sizeof(log), (uint32_t)card_n);
    append_str(log, sizeof(log), " cards");
    gui_log(log);
    copy_str(status, sizeof(status),
             L("Exported ", "書き出しました: "));
    append_num(status, sizeof(status), (uint32_t)card_n);
    append_str(status, sizeof(status),
               L(" cards to bizcard.vcf",
                 " 件を bizcard.vcf へ"));
}

static void append_csv_field(char *dst, size_t cap,
                             const char *src) {
    size_t p = g_strlen(dst);
    if (p + 1 < cap) {
        dst[p++] = '"';
    }
    for (size_t i = 0; src[i] != '\0'; i++) {
        if (src[i] == '"') {
            if (p + 2 < cap) {
                dst[p++] = '"';
                dst[p++] = '"';
            }
        } else if (p + 1 < cap) {
            dst[p++] = src[i];
        }
    }
    if (p + 1 < cap) {
        dst[p++] = '"';
    }
    dst[p] = '\0';
}

static void export_csv(void) {
    static char buf[EXPORT_CAP];
    copy_str(buf, sizeof(buf),
             "name,company,department,title,phone,email,"
             "address,memo\n");
    for (int i = 0; i < card_n; i++) {
        for (int f = 0; f < FIELD_N; f++) {
            if (f > 0) {
                append_str(buf, sizeof(buf), ",");
            }
            append_csv_field(buf, sizeof(buf), cards[i].f[f]);
        }
        append_str(buf, sizeof(buf), "\n");
    }
    if (gui_file_write("bizcard.csv", buf, g_strlen(buf)) != 0) {
        set_status("CSV export failed",
                   "CSV の書き出しに失敗しました");
        gui_log("bizcard: csv export failed");
        return;
    }
    char log[80];
    copy_str(log, sizeof(log), "bizcard: exported csv ");
    append_num(log, sizeof(log), (uint32_t)card_n);
    append_str(log, sizeof(log), " cards");
    gui_log(log);
    copy_str(status, sizeof(status),
             L("Exported ", "書き出しました: "));
    append_num(status, sizeof(status), (uint32_t)card_n);
    append_str(status, sizeof(status),
               L(" cards to bizcard.csv",
                 " 件を bizcard.csv へ"));
}

/* vCard の値を dst へ逃がしを戻して写す ('|' と制御文字は
 * 空白にする)。 */
static void copy_vcard_value(char *dst, size_t cap,
                             const char *src, size_t len) {
    size_t p = 0;
    for (size_t i = 0; i < len; i++) {
        char c = src[i];
        if (c == '\\' && i + 1 < len) {
            i++;
            c = src[i];
            if (c == 'n' || c == 'N') {
                c = ' ';
            }
        }
        if (c == '|' || (unsigned char)c < 0x20 || c == 0x7F) {
            c = ' ';
        }
        if (p + 1 < cap) {
            dst[p++] = c;
        }
    }
    dst[p] = '\0';
}

static int key_eq(const char *s, size_t len, const char *key) {
    size_t kl = g_strlen(key);
    if (len != kl) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        char a = s[i];
        char b = key[i];
        if (a >= 'a' && a <= 'z') {
            a = (char)(a - 'a' + 'A');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

static int card_exists(const biz_card *c) {
    for (int i = 0; i < card_n; i++) {
        int same_name = 1;
        int same_mail = 1;
        for (size_t k = 0;; k++) {
            if (cards[i].f[0][k] != c->f[0][k]) {
                same_name = 0;
                break;
            }
            if (c->f[0][k] == '\0') {
                break;
            }
        }
        for (size_t k = 0;; k++) {
            if (cards[i].f[5][k] != c->f[5][k]) {
                same_mail = 0;
                break;
            }
            if (c->f[5][k] == '\0') {
                break;
            }
        }
        if (same_name && same_mail) {
            return 1;
        }
    }
    return 0;
}

/* bizcard.vcf を読み込んで追加する。氏名+メールが同じ
 * 既存カードは重複として飛ばす。折り返し行 (行頭の
 * 空白) は未対応で、その行は無視する。 */
static void import_vcard(void) {
    static char buf[READ_CAP + 1];
    long n = gui_file_read("bizcard.vcf", buf, READ_CAP);
    if (n <= 0) {
        set_status("bizcard.vcf not found",
                   "bizcard.vcf が見つかりません");
        gui_log("bizcard: vcf import: no file");
        return;
    }
    if (n > READ_CAP) {
        n = READ_CAP;
    }
    buf[n] = '\0';
    int added = 0;
    int dup = 0;
    int full = 0;
    int in_card = 0;
    biz_card cur;
    g_memset(&cur, 0, sizeof(cur));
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
        const char *line = buf + off;
        off = eol + 1;
        if (len == 0 || line[0] == ' ' || line[0] == '\t') {
            continue;
        }
        /* "KEY;PARAM=..:value" の KEY と value を分ける。 */
        size_t colon = 0;
        while (colon < len && line[colon] != ':') {
            colon++;
        }
        if (colon >= len) {
            continue;
        }
        size_t kend = 0;
        while (kend < colon && line[kend] != ';') {
            kend++;
        }
        const char *val = line + colon + 1;
        size_t vlen = len - colon - 1;
        if (key_eq(line, kend, "BEGIN") &&
            key_eq(val, vlen, "VCARD")) {
            in_card = 1;
            g_memset(&cur, 0, sizeof(cur));
            continue;
        }
        if (!in_card) {
            continue;
        }
        if (key_eq(line, kend, "END") &&
            key_eq(val, vlen, "VCARD")) {
            in_card = 0;
            if (cur.f[0][0] == '\0') {
                continue;
            }
            if (card_exists(&cur)) {
                dup++;
            } else if (card_n >= MAX_CARDS) {
                full++;
            } else {
                cards[card_n++] = cur;
                added++;
            }
            continue;
        }
        if (key_eq(line, kend, "FN")) {
            copy_vcard_value(cur.f[0], (size_t)field_cap[0],
                             val, vlen);
        } else if (key_eq(line, kend, "ORG")) {
            size_t semi = 0;
            while (semi < vlen && val[semi] != ';') {
                semi++;
            }
            copy_vcard_value(cur.f[1], (size_t)field_cap[1],
                             val, semi);
            if (semi < vlen) {
                copy_vcard_value(cur.f[2],
                                 (size_t)field_cap[2],
                                 val + semi + 1,
                                 vlen - semi - 1);
            }
        } else if (key_eq(line, kend, "TITLE")) {
            copy_vcard_value(cur.f[3], (size_t)field_cap[3],
                             val, vlen);
        } else if (key_eq(line, kend, "TEL")) {
            if (cur.f[4][0] == '\0') {
                copy_vcard_value(cur.f[4],
                                 (size_t)field_cap[4], val,
                                 vlen);
            }
        } else if (key_eq(line, kend, "EMAIL")) {
            if (cur.f[5][0] == '\0') {
                copy_vcard_value(cur.f[5],
                                 (size_t)field_cap[5], val,
                                 vlen);
            }
        } else if (key_eq(line, kend, "ADR")) {
            /* 3 番目の要素 (番地) を住所として使う。
             * 無ければ空でない要素をつなぐ。 */
            size_t p = 0;
            int comp = 0;
            char joined[FIELD_MAX];
            joined[0] = '\0';
            while (p <= vlen) {
                size_t e = p;
                while (e < vlen && val[e] != ';') {
                    e++;
                }
                if (e > p) {
                    char part[FIELD_MAX];
                    copy_vcard_value(part, sizeof(part),
                                     val + p, e - p);
                    if (comp == 2) {
                        copy_str(cur.f[6],
                                 (size_t)field_cap[6], part);
                    }
                    if (joined[0] != '\0') {
                        append_str(joined, sizeof(joined),
                                   " ");
                    }
                    append_str(joined, sizeof(joined), part);
                }
                comp++;
                if (e >= vlen) {
                    break;
                }
                p = e + 1;
            }
            if (cur.f[6][0] == '\0') {
                copy_str(cur.f[6], (size_t)field_cap[6],
                         joined);
            }
        } else if (key_eq(line, kend, "NOTE")) {
            copy_vcard_value(cur.f[7], (size_t)field_cap[7],
                             val, vlen);
        }
    }
    if (added > 0) {
        (void)save_cards();
        sel = card_n - 1;
        query[0] = '\0';
        searching = 0;
    }
    char log[96];
    copy_str(log, sizeof(log), "bizcard: imported ");
    append_num(log, sizeof(log), (uint32_t)added);
    append_str(log, sizeof(log), " dup ");
    append_num(log, sizeof(log), (uint32_t)dup);
    append_str(log, sizeof(log), " full ");
    append_num(log, sizeof(log), (uint32_t)full);
    gui_log(log);
    copy_str(status, sizeof(status),
             L("Imported ", "読み込みました: "));
    append_num(status, sizeof(status), (uint32_t)added);
    append_str(status, sizeof(status),
               L(" (dup ", " 件 (重複 "));
    append_num(status, sizeof(status), (uint32_t)dup);
    append_str(status, sizeof(status), L(", over limit ",
                                         "、上限超過 "));
    append_num(status, sizeof(status), (uint32_t)full);
    append_str(status, sizeof(status), ")");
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

/* 現在の入力先 (編集欄か検索欄)。 */
static char *input_dst(size_t *cap) {
    if (editing) {
        *cap = (size_t)field_cap[edit_field];
        return edit_buf[edit_field];
    }
    *cap = sizeof(query);
    return query;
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
        char *dst = input_dst(&cap);
        if (!field_append(dst, cap, ime.commit)) {
            set_status("Field is full", "欄が上限に達しています");
        }
        if (searching && !editing) {
            scroll = 0;
            fix_selection();
        }
    }
    return ime.consumed != 0;
}

/* ---- 操作 ---- */

static void start_new(void) {
    if (card_n >= MAX_CARDS) {
        set_status("Card limit reached (128); delete "
                   "some first",
                   "名刺上限 (128 件) です。先に削除して"
                   "ください");
        gui_log("bizcard: add refused (limit)");
        return;
    }
    editing = 1;
    edit_idx = -1;
    edit_field = 0;
    for (int f = 0; f < FIELD_N; f++) {
        edit_buf[f][0] = '\0';
    }
    confirm_delete = 0;
    set_status("Tab = next field, Enter = save, "
               "Ctrl+G = cancel",
               "Tab = 次の欄、Enter = 保存、"
               "Ctrl+G = 取消");
}

static void start_edit(void) {
    if (sel < 0 || sel >= card_n) {
        return;
    }
    editing = 1;
    edit_idx = sel;
    edit_field = 0;
    for (int f = 0; f < FIELD_N; f++) {
        copy_str(edit_buf[f], FIELD_MAX, cards[sel].f[f]);
    }
    confirm_delete = 0;
    set_status("Tab = next field, Enter = save, "
               "Ctrl+G = cancel",
               "Tab = 次の欄、Enter = 保存、"
               "Ctrl+G = 取消");
}

static void commit_edit(void) {
    if (edit_buf[0][0] == '\0') {
        set_status("Name is empty", "氏名が空です");
        edit_field = 0;
        return;
    }
    int is_new = edit_idx < 0;
    if (is_new) {
        if (card_n >= MAX_CARDS) {
            set_status("Card limit reached (128)",
                       "名刺上限 (128 件) です");
            return;
        }
        edit_idx = card_n++;
    }
    for (int f = 0; f < FIELD_N; f++) {
        copy_str(cards[edit_idx].f[f], FIELD_MAX, edit_buf[f]);
    }
    sel = edit_idx;
    editing = 0;
    if (save_cards() == 0) {
        set_status(is_new ? "Card added" : "Card updated",
                   is_new ? "名刺を追加しました"
                          : "名刺を更新しました");
    }
    char log[96];
    copy_str(log, sizeof(log),
             is_new ? "bizcard: added " : "bizcard: edited ");
    append_str(log, sizeof(log), cards[sel].f[0]);
    gui_log(log);
    fix_selection();
}

static void cancel_edit(void) {
    editing = 0;
    set_status("Edit cancelled", "編集を取り消しました");
    gui_log("bizcard: edit cancelled");
}

static void delete_selected(void) {
    if (sel < 0 || sel >= card_n) {
        return;
    }
    if (!confirm_delete) {
        confirm_delete = 1;
        set_status("Press d again to delete this card",
                   "もう一度 d でこの名刺を削除します");
        return;
    }
    confirm_delete = 0;
    char log[96];
    copy_str(log, sizeof(log), "bizcard: deleted ");
    append_str(log, sizeof(log), cards[sel].f[0]);
    for (int i = sel + 1; i < card_n; i++) {
        cards[i - 1] = cards[i];
    }
    card_n--;
    if (sel >= card_n) {
        sel = card_n - 1;
    }
    if (save_cards() == 0) {
        set_status("Card deleted", "名刺を削除しました");
    }
    gui_log(log);
    fix_selection();
}

static void move_sel(int delta) {
    int row = sel_row();
    int n = visible_count();
    if (n == 0) {
        sel = -1;
        return;
    }
    row += delta;
    if (row < 0) {
        row = 0;
    }
    if (row >= n) {
        row = n - 1;
    }
    sel = visible_at(row);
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

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    load_cards();
    uint32_t fg = g_theme.text;
    uint32_t bg = g_theme.window_bg;
    uint32_t acc = g_theme.accent;
    uint32_t dim = g_theme.dim;
    int ch = (int)g_theme.cell_h;
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    fix_selection();
    gui_clear(bg);

    int y = 8;
    gui_text_small(8, (uint32_t)y,
                   L("Business Cards", "名刺管理"), acc,
                   (int32_t)bg);
    /* 右上ボタン列: 新規 / 検索 / vCard / CSV / 読込。 */
    {
        const char *labels[5] = {
            L("+ New (n)", "+ 新規 (n)"),
            L("Search (/)", "検索 (/)"),
            L("vCard (x)", "vCard (x)"),
            L("CSV (c)", "CSV (c)"),
            L("Import (i)", "読込 (i)")};
        int widths[5];
        int total = 0;
        for (int i = 0; i < 5; i++) {
            widths[i] = (int)gui_text_aa_w(
                            labels[i], g_theme.aa_body_px) +
                        18;
            total += widths[i] + 6;
        }
        int x = w - 8 - total + 6;
        for (int i = 0; i < 5; i++) {
            draw_button(i, x, y, labels[i], i == 0);
            x += widths[i] + 6;
        }
    }
    y += ch + 8;

    /* 件数と検索状態。 */
    {
        char line[192];
        line[0] = '\0';
        append_str(line, sizeof(line), L("All ", "全 "));
        append_num(line, sizeof(line), (uint32_t)card_n);
        append_str(line, sizeof(line), L(" / shown ", " 件 / 表示 "));
        append_num(line, sizeof(line),
                   (uint32_t)visible_count());
        if (query[0] != '\0' || searching) {
            append_str(line, sizeof(line),
                       L(" / search: ", " / 検索: "));
            append_str(line, sizeof(line), query);
            if (searching) {
                append_str(line, sizeof(line), "_");
            }
        }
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
        /* 編集フォームが内容領域全体を使う。 */
        form_y0 = y;
        gui_fill(8, (uint32_t)y, (uint32_t)(w - 16),
                 (uint32_t)(by - y - 4), g_theme.title_bg);
        for (int f = 0; f < FIELD_N; f++) {
            int fy = y + 4 + f * (ch + 2);
            char line[FIELD_MAX + 64];
            line[0] = '\0';
            append_str(line, sizeof(line),
                       f == edit_field ? "> " : "  ");
            append_str(line, sizeof(line), field_label(f));
            append_str(line, sizeof(line), ": ");
            append_str(line, sizeof(line), edit_buf[f]);
            if (f == edit_field) {
                append_str(line, sizeof(line), "_");
            }
            gui_text_small(12, (uint32_t)fy, line,
                           f == edit_field ? fg : dim,
                           (int32_t)g_theme.title_bg);
        }
        edit_btn_y = y + 4 + FIELD_N * (ch + 2) + 4;
        const char *sv = L("Save (Enter)", "保存 (Enter)");
        const char *cn = L("Cancel (Ctrl+G)", "取消 (Ctrl+G)");
        uint32_t sw = gui_text_aa_w(sv, g_theme.aa_body_px) + 18;
        uint32_t cw = gui_text_aa_w(cn, g_theme.aa_body_px) + 18;
        edit_btn_w = (int)(sw > cw ? sw : cw);
        save_btn_x = 12;
        cancel_btn_x = 12 + edit_btn_w + 8;
        gui_fill_round((uint32_t)save_btn_x,
                       (uint32_t)edit_btn_y, sw,
                       (uint32_t)(ch + 2), 6, acc);
        gui_text_small((uint32_t)(save_btn_x + 9),
                       (uint32_t)(edit_btn_y + 1), sv, 0xFFFFFF,
                       (int32_t)acc);
        gui_fill_round((uint32_t)cancel_btn_x,
                       (uint32_t)edit_btn_y, cw,
                       (uint32_t)(ch + 2), 6, g_theme.card);
        gui_text_small((uint32_t)(cancel_btn_x + 9),
                       (uint32_t)(edit_btn_y + 1), cn, fg,
                       (int32_t)g_theme.card);
    } else {
        /* 一覧 + 詳細。詳細は下部 4 行分。 */
        int detail_h = ch * 4 + 12;
        int list_bottom = by - detail_h;
        list_y0 = y;
        list_rows = (list_bottom - y) / (ch + 4);
        if (list_rows < 1) {
            list_rows = 1;
        }
        int row = sel_row();
        if (row >= 0) {
            if (row < scroll) {
                scroll = row;
            }
            if (row >= scroll + list_rows) {
                scroll = row - list_rows + 1;
            }
        }
        if (scroll < 0) {
            scroll = 0;
        }
        int shown = 0;
        for (int i = 0; i < card_n; i++) {
            if (!visible(&cards[i])) {
                continue;
            }
            int r = shown++;
            if (r < scroll || r >= scroll + list_rows) {
                continue;
            }
            int ry = list_y0 + (r - scroll) * (ch + 4);
            uint32_t row_bg = i == sel ? g_theme.hover : bg;
            if (row_bg != bg) {
                gui_fill(8, (uint32_t)ry, (uint32_t)(w - 16),
                         (uint32_t)(ch + 2), row_bg);
            }
            char line[FIELD_MAX * 2 + 16];
            line[0] = '\0';
            append_str(line, sizeof(line), cards[i].f[0]);
            if (cards[i].f[1][0] != '\0') {
                append_str(line, sizeof(line), "  ");
                append_str(line, sizeof(line), cards[i].f[1]);
            }
            if (cards[i].f[3][0] != '\0') {
                append_str(line, sizeof(line), "  ");
                append_str(line, sizeof(line), cards[i].f[3]);
            }
            gui_text_small(12, (uint32_t)(ry + 1), line, fg,
                           (int32_t)row_bg);
            if (cards[i].f[4][0] != '\0' ||
                cards[i].f[5][0] != '\0') {
                char sub[FIELD_MAX * 2 + 8];
                sub[0] = '\0';
                append_str(sub, sizeof(sub), cards[i].f[4]);
                if (cards[i].f[4][0] != '\0' &&
                    cards[i].f[5][0] != '\0') {
                    append_str(sub, sizeof(sub), "  ");
                }
                append_str(sub, sizeof(sub), cards[i].f[5]);
                uint32_t sw =
                    gui_text_aa_w(sub, g_theme.aa_body_px);
                int sx = w - 16 - (int)sw;
                if (sx > 12) {
                    gui_text_small((uint32_t)sx,
                                   (uint32_t)(ry + 1), sub, dim,
                                   (int32_t)row_bg);
                }
            }
        }
        if (shown == 0) {
            gui_text_small(
                12, (uint32_t)list_y0,
                query[0] != '\0'
                    ? L("No cards match the search.",
                        "検索に一致する名刺はありません")
                    : L("No cards yet. Press n to add one.",
                        "名刺はありません。n で追加します"),
                dim, (int32_t)bg);
        }
        /* 詳細パネル。 */
        int dy = by - detail_h;
        gui_fill(8, (uint32_t)dy, (uint32_t)(w - 16),
                 (uint32_t)(detail_h - 4), g_theme.title_bg);
        if (sel >= 0 && sel < card_n) {
            const biz_card *c = &cards[sel];
            for (int f = 0; f < FIELD_N; f++) {
                int col = f % 2;
                int r = f / 2;
                int fx = 12 + col * ((w - 24) / 2);
                int fy = dy + 4 + r * ch;
                char line[FIELD_MAX + 32];
                line[0] = '\0';
                append_str(line, sizeof(line), field_label(f));
                append_str(line, sizeof(line), ": ");
                append_str(line, sizeof(line),
                           c->f[f][0] != '\0' ? c->f[f] : "-");
                gui_text_small((uint32_t)fx, (uint32_t)fy, line,
                               fg, (int32_t)g_theme.title_bg);
            }
        } else {
            gui_text_small(12, (uint32_t)(dy + 4),
                           L("Select a card to see details.",
                             "名刺を選ぶと詳細を表示します"),
                           dim, (int32_t)g_theme.title_bg);
        }
    }

    gui_text_small(
        8, (uint32_t)by,
        searching
            ? L("Type to search, Enter = done",
                "入力で検索、Enter = 確定")
            : L("n new, Enter edit, d delete, / search, "
                "a all, x vCard, c CSV, i import, F9 IME",
                "n 新規、Enter 編集、d 削除、/ 検索、"
                "a 全件、x vCard、c CSV、i 読込、"
                "F9 日本語入力"),
        dim, (int32_t)bg);
    gui_text_small(8, (uint32_t)(by + ch),
                   status[0] != '\0' ? status : "", acc,
                   (int32_t)bg);
    {
        char line[192];
        line[0] = '\0';
        append_str(line, sizeof(line),
                   L("Limit: 128 cards. Saved to bizcard.txt; "
                     "export to bizcard.vcf / bizcard.csv. ",
                     "上限: 128 件。bizcard.txt に保存、"
                     "bizcard.vcf / bizcard.csv へ書き出し。"));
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
    /* 編集欄か検索欄への入力。IME 変換中は変換に使う。 */
    if (ime.on &&
        (ime.active || (c >= 32 && c <= 126) || c == '\b' ||
         c == 0x7F)) {
        if (ime_feed_key(c)) {
            return;
        }
    }
    size_t cap;
    char *dst = input_dst(&cap);
    if (c == '\b' || c == 0x7F) {
        field_backspace(dst);
        if (searching && !editing) {
            scroll = 0;
            fix_selection();
        }
        return;
    }
    if (c >= 32 && c <= 126 && c != '|') {
        char s[2] = {(char)c, '\0'};
        if (!field_append(dst, cap, s)) {
            set_status("Field is full", "欄が上限に達しています");
        }
        if (searching && !editing) {
            scroll = 0;
            fix_selection();
        }
    }
}

static void on_key(int c) {
    load_cards();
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
            edit_field = (edit_field + 1) % FIELD_N;
            return;
        }
        if ((c == '\n' || c == '\r') && !ime.active) {
            commit_edit();
            return;
        }
        on_key_text(c);
        return;
    }
    if (searching) {
        /* Esc はシェル側でターミナルへ戻るため、検索の
         * 解除は一覧での a キーで行う。 */
        if ((c == '\n' || c == '\r') && !ime.active) {
            searching = 0;
            char log[96];
            copy_str(log, sizeof(log), "bizcard: search ");
            append_str(log, sizeof(log), query);
            append_str(log, sizeof(log), " (");
            append_num(log, sizeof(log),
                       (uint32_t)visible_count());
            append_str(log, sizeof(log), " shown)");
            gui_log(log);
            return;
        }
        on_key_text(c);
        return;
    }
    if (c != 'd' && c != 'D') {
        confirm_delete = 0;
    }
    switch (c) {
    case 'a':
    case 'A':
        if (query[0] != '\0') {
            query[0] = '\0';
            scroll = 0;
            fix_selection();
            gui_log("bizcard: search cleared");
        }
        break;
    case 'n':
    case 'N':
        start_new();
        break;
    case '\n':
    case '\r':
    case 'e':
    case 'E':
        start_edit();
        break;
    case 'd':
    case 'D':
        delete_selected();
        break;
    case '/':
        searching = 1;
        set_status("Type to search all fields",
                   "全欄を部分一致で検索します");
        break;
    case 'x':
    case 'X':
        export_vcard();
        break;
    case 'c':
    case 'C':
        export_csv();
        break;
    case 'i':
    case 'I':
        import_vcard();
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
    load_cards();
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 4) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && (editing || searching)) {
                size_t cap;
                char *dst = input_dst(&cap);
                (void)field_append(dst, cap, ime.commit);
                if (searching && !editing) {
                    scroll = 0;
                    fix_selection();
                }
            }
        }
        return;
    }
    if (editing) {
        if (y >= form_y0 + 4 &&
            y < form_y0 + 4 + FIELD_N * (ch + 2)) {
            edit_field = (y - form_y0 - 4) / (ch + 2);
            return;
        }
        if (y >= edit_btn_y && y < edit_btn_y + ch + 2) {
            if (x >= save_btn_x &&
                x < save_btn_x + edit_btn_w) {
                commit_edit();
            } else if (x >= cancel_btn_x &&
                       x < cancel_btn_x + edit_btn_w) {
                cancel_edit();
            }
        }
        return;
    }
    if (y >= 8 && y < 8 + ch + 4) {
        for (int i = 0; i < 5; i++) {
            if (x >= btn_x[i] && x < btn_x[i] + btn_w[i]) {
                if (i == 0) {
                    start_new();
                } else if (i == 1) {
                    searching = 1;
                } else if (i == 2) {
                    export_vcard();
                } else if (i == 3) {
                    export_csv();
                } else {
                    import_vcard();
                }
                return;
            }
        }
        return;
    }
    if (y >= list_y0) {
        int r = (y - list_y0) / (ch + 4);
        if (r >= 0 && r < list_rows) {
            int idx = visible_at(scroll + r);
            if (idx >= 0) {
                if (idx == sel) {
                    start_edit();
                } else {
                    sel = idx;
                    confirm_delete = 0;
                }
            }
        }
    }
}

void app_main(void) {
    gui_log("bizcard: isolated app started");
    load_cards();
    ime_query();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("bizcard: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("bizcard: fault did NOT happen (unexpected)");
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
