/* PrismOS — Prism Security (分離版)
 *
 * 振る舞い・ルールベースの保護アプリ。110 本
 * プログラムの第 7 弾で、最初から分離ゲストとして
 * 作る。監査ログビューアーと同じ委譲型
 * (遠隔描画) とした (GUI_PRISMSEC = 57):
 *
 * - 完全性スキャン (保護ファイルの SHA-256 と
 *   基準値の比較)、監査ログの振る舞い判定、
 *   ポリシー姿勢の判定、ベースライン更新、
 *   管理者判定はすべてシェル側に残る。ゲストは
 *   GET_VIEW / GET_FINDING のスナップショットで
 *   表示し、キーとクリックをシェル側へ渡すだけ。
 *   開けるのは管理者だけ (シェル側で判定)。
 * - 検出はルールベースで、機械学習は使わない。
 *   表示するのは実測の判定結果のみ (ファイル名と
 *   件数。秘密情報は渡らない)。
 * - 「再スキャン」「基準値を更新」はシェル側で
 *   その場で実行する実操作。基準値更新は監査
 *   記録に残る。
 *
 * セッション開始に失敗すれば内蔵版は無く、開けない
 * 旨の代替表示になる。ゲストが異常終了したら
 * シェルが端末へ戻す。
 */
#include "guilib.h"

/* 一覧の表示行数 (これを超える分は選択に合わせて
 * スクロールする)。 */
#define PS_VISIBLE 10

static gui_prismsec_io vio;

/* 描画時に記録する形状 (内容相対)。 */
static int row_y[PS_VISIBLE];
static int row_idx[PS_VISIBLE];
static int scan_x;
static int scan_w;
static int base_x;
static int base_w;
static int back_x;
static int back_w;
static int btn_y;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }

static int cell_h(void) { return (int)g_theme.cell_h; }

static void line(int row, const char *s, uint32_t fg, uint32_t bg) {
    gui_text_small(8, (uint32_t)(8 + row * cell_h()), s, fg,
                   (int32_t)bg);
}

static void append(char *dst, size_t cap, const char *src) {
    if (cap == 0) {
        return;
    }
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_u32(char *dst, size_t cap, uint32_t v) {
    char tmp[16];
    tmp[0] = '\0';
    char *end = g_append_u32(tmp, v);
    *end = '\0';
    append(dst, cap, tmp);
}

/* キーをシェル側へ渡す。終了を促されたら終わる。 */
static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_PRISMSEC_KEY;
    vio.code = code;
    if (gui_prismsec(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

/* スキャン / 基準値更新をシェル側へ依頼する。 */
static void send_op(uint32_t op) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = op;
    gui_prismsec(&vio);
}

static const char *sev_label(uint32_t sev) {
    if (sev >= 2) {
        return L("[high] ", "[高] ");
    }
    if (sev == 1) {
        return L("[warn] ", "[警告] ");
    }
    return L("[info] ", "[情報] ");
}

static const char *cat_label(uint32_t cat) {
    switch (cat) {
    case 0:
        return L("integrity", "完全性");
    case 1:
        return L("behavior", "振る舞い");
    case 2:
        return L("posture", "姿勢");
    default:
        return L("audit log", "監査ログ");
    }
}

static void draw_button(int x, int y, int w, const char *label,
                        uint32_t face, uint32_t fg) {
    int ch = cell_h();
    if (gui_hover(x, y, w, ch + 6)) {
        face = col_hover();
    }
    gui_fill((uint32_t)x, (uint32_t)y, (uint32_t)w,
             (uint32_t)(ch + 6), face);
    gui_text_small((uint32_t)(x + 10), (uint32_t)(y + 3), label,
                   fg, (int32_t)face);
}

static void draw(void) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため全面を塗り直す
     * (第 13 バッチの教訓)。 */
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_PRISMSEC_GET_VIEW;
    if (gui_prismsec(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    uint32_t findings = vio.findings;
    uint32_t warnings = vio.warnings;
    int sel = vio.sel;
    char status[128];
    {
        size_t i = 0;
        while (vio.status[i] != '\0' && i + 1 < sizeof(status)) {
            status[i] = vio.status[i];
            i++;
        }
        status[i] = '\0';
    }

    line(0, L("Prism Security", "Prism Security"), acc, bg);
    line(1,
         L("Rule-based checks: file integrity, audit-log "
           "behavior, policy posture.",
           "ルールベースの確認: ファイル完全性、監査ログの"
           "振る舞い、ポリシー姿勢"),
         dim, bg);

    /* サマリ (すべてシェル側の実測)。 */
    {
        char buf[160];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Findings: ", "検出: "));
        append_u32(buf, sizeof(buf), findings);
        append(buf, sizeof(buf), L("  Warnings: ", "  警告: "));
        append_u32(buf, sizeof(buf), warnings);
        append(buf, sizeof(buf),
               L("  Protected files scanned: ",
                 "  実測した保護ファイル: "));
        append_u32(buf, sizeof(buf), vio.scanned_files);
        line(2, buf, warnings > 0 ? acc : fg, bg);
    }
    {
        char buf[192];
        buf[0] = '\0';
        if (vio.baseline_exists) {
            append(buf, sizeof(buf),
                   L("Baseline: ", "基準値: "));
            append_u32(buf, sizeof(buf), vio.baseline_files);
            append(buf, sizeof(buf),
                   L(" files recorded", " ファイル記録済み"));
        } else {
            append(buf, sizeof(buf),
                   L("Baseline: none yet",
                     "基準値: まだありません"));
        }
        append(buf, sizeof(buf),
               L("  Audit log: ", "  監査ログ: "));
        append_u32(buf, sizeof(buf), vio.audit_entries);
        append(buf, sizeof(buf), L(" entries, chain ",
                                   " 件、連鎖 "));
        if (vio.chain_rc == 0) {
            append(buf, sizeof(buf), L("OK", "正常"));
        } else if (vio.chain_rc == 1) {
            append(buf, sizeof(buf), L("sealed", "復号前"));
        } else if (vio.chain_rc == -1) {
            append(buf, sizeof(buf), L("BROKEN", "破損"));
        } else {
            append(buf, sizeof(buf), L("unreadable", "読めません"));
        }
        append(buf, sizeof(buf),
               L("  Denied apps: ", "  止めたアプリ: "));
        append_u32(buf, sizeof(buf), vio.denied_apps);
        append(buf, sizeof(buf),
               L("  Sessions: ", "  セッション: "));
        append_u32(buf, sizeof(buf), vio.sessions);
        line(3, buf, fg, bg);
    }

    /* 検出一覧の見出しと現在位置。 */
    {
        char buf[96];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Findings", "検出一覧"));
        if (findings > 0) {
            append(buf, sizeof(buf), "  ");
            append_u32(buf, sizeof(buf), (uint32_t)(sel + 1));
            append(buf, sizeof(buf), " / ");
            append_u32(buf, sizeof(buf), findings);
        }
        line(5, buf, acc, bg);
    }

    /* 表示窓 (選択が見えるよう先頭を決める)。 */
    int top = 0;
    if ((int)findings > PS_VISIBLE) {
        top = sel - PS_VISIBLE / 2;
        if (top < 0) {
            top = 0;
        }
        if (top > (int)findings - PS_VISIBLE) {
            top = (int)findings - PS_VISIBLE;
        }
    }
    for (int vi = 0; vi < PS_VISIBLE; vi++) {
        row_idx[vi] = -1;
    }
    for (int vi = 0; vi < PS_VISIBLE; vi++) {
        int idx = top + vi;
        if (idx >= (int)findings) {
            break;
        }
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_PRISMSEC_GET_FINDING;
        vio.index = (uint32_t)idx;
        if (gui_prismsec(&vio) != 0) {
            break;
        }
        int r = 6 + vi;
        int y = 8 + r * ch;
        row_y[vi] = y;
        row_idx[vi] = idx;
        int is_sel = idx == sel;
        if (is_sel) {
            gui_fill(8 - 4, (uint32_t)(y - 2),
                     g_theme.surf_w - 24, (uint32_t)(ch + 4),
                     col_title());
        }
        uint32_t rowfg = vio.severity >= 1 ? acc : fg;
        if (is_sel) {
            rowfg = acc;
        }
        int32_t rowbg = (int32_t)(is_sel ? col_title() : bg);
        char left[160];
        left[0] = '\0';
        append(left, sizeof(left), sev_label(vio.severity));
        append(left, sizeof(left), vio.text);
        gui_text_small(8, (uint32_t)y, left, rowfg, rowbg);
        /* 右側: 分類。 */
        const char *cat = cat_label(vio.category);
        uint32_t rw = gui_text_aa_w(cat, g_theme.aa_body_px);
        uint32_t rx = g_theme.surf_w - 8 - rw;
        gui_text_small(rx, (uint32_t)y, cat, dim, rowbg);
    }
    if (findings == 0) {
        line(6, L("No findings.", "検出はありません"), dim, bg);
    }

    /* 状態行。 */
    line(17, status, dim, bg);
    line(18,
         L("Changed files may be legitimate; review, then "
           "update the baseline.",
           "変更は正規の操作の場合もあります。確認のうえ"
           "基準値を更新してください"),
         dim, bg);

    /* ボタン: 再スキャン、基準値を更新、戻る。 */
    {
        int brow = 20;
        int by = 8 + brow * ch;
        btn_y = by;
        int bx = 8;
        const char *sc = L("Rescan", "再スキャン");
        int bw = (int)gui_text_aa_w(sc, g_theme.aa_body_px) + 20;
        scan_x = bx;
        scan_w = bw;
        draw_button(bx, by, bw, sc, col_acc(), 0xFFFFFFu);
        bx += bw + 10;
        const char *bs = L("Update baseline", "基準値を更新");
        bw = (int)gui_text_aa_w(bs, g_theme.aa_body_px) + 20;
        base_x = bx;
        base_w = bw;
        draw_button(bx, by, bw, bs, col_title(), fg);
        bx += bw + 10;
        const char *bk = L("Back", "戻る");
        bw = (int)gui_text_aa_w(bk, g_theme.aa_body_px) + 20;
        back_x = bx;
        back_w = bw;
        draw_button(bx, by, bw, bk, col_title(), fg);
    }
    line(22,
         L("Up/Down/PgUp/PgDn = scroll, S = rescan, "
           "B = update baseline, Esc = exit",
           "上下/PgUp/PgDn = スクロール、S = 再スキャン、"
           "B = 基準値更新、Esc = 閉じる"),
         dim, bg);
}

/* クリックの分類。行のクリックは選択へ移動する。
 * ボタンは再スキャン・基準値更新・戻る。座標は
 * 内容相対。 */
static void handle_click(int x, int y) {
    int ch = cell_h();
    if (y >= btn_y && y < btn_y + ch + 6) {
        if (x >= scan_x && x < scan_x + scan_w) {
            send_op(GUI_PRISMSEC_SCAN);
            return;
        }
        if (x >= base_x && x < base_x + base_w) {
            send_op(GUI_PRISMSEC_BASELINE);
            return;
        }
        if (x >= back_x && x < back_x + back_w) {
            gui_exit(0);
            return;
        }
    }
    /* 現在の選択はシェル側が持つので、GET_VIEW で
     * 取り直してから差分だけキーを送る。 */
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_PRISMSEC_GET_VIEW;
    if (gui_prismsec(&vio) != 0) {
        return;
    }
    int cur = vio.sel;
    for (int vi = 0; vi < PS_VISIBLE; vi++) {
        if (row_idx[vi] < 0) {
            continue;
        }
        if (y >= row_y[vi] - 2 && y < row_y[vi] + ch + 2) {
            int steps = row_idx[vi] - cur;
            uint32_t key = steps < 0 ? KEY_UP : KEY_DOWN;
            if (steps < 0) {
                steps = -steps;
            }
            for (int k = 0; k < steps; k++) {
                send_key(key);
            }
            return;
        }
    }
}

void app_main(void) {
    gui_log("prismsec: isolated app started");
    for (int i = 0; i < PS_VISIBLE; i++) {
        row_idx[i] = -1;
    }
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが
             * 封じ込めて端末へ戻ることを確認する。 */
            gui_log("prismsec: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("prismsec: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            /* S / B はスキャンと基準値更新 (シェル側の
             * キー処理では扱わない)。 */
            if (ev.code == 's' || ev.code == 'S') {
                send_op(GUI_PRISMSEC_SCAN);
            } else if (ev.code == 'b' || ev.code == 'B') {
                send_op(GUI_PRISMSEC_BASELINE);
            } else {
                send_key(ev.code);
            }
        }
        if (ev.type == GUI_EV_CLICK) {
            handle_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
