/* PrismOS — 監査ログビューアー (分離版)
 *
 * 監査ログ (audit.log) の全件をスクロール表示し、
 * ハッシュチェーンの検証結果を出すアプリ。110 本
 * プログラムの第 3 弾で、最初から分離ゲストとして作る。
 * タスクマネージャー (第 2 弾) と同じ委譲型
 * (遠隔描画) とした (GUI_AUDITVIEW = 53):
 *
 * - ログ本体・連鎖検証・管理者判定はすべてシェル側
 *   に残る。ゲストは GET_VIEW / GET_ENTRY のスナップ
 *   ショットで表示し、キーとクリックをシェル側へ渡す
 *   だけ。開けるのは管理者だけ (シェル側で判定)。
 * - 表示するのは実データのみ: 件数は audit_count、
 *   検証結果は audit_verify の戻り値そのもの、1 件分
 *   はログ行を解析した seq・時刻・イベント・詳細・
 *   hash 先頭。復号前 (sealed) は中身が渡らず、その
 *   旨だけ表示する。
 * - 「再検証」はシェル側で audit_verify をその場で
 *   やり直す実操作。
 *
 * セッション開始に失敗すれば内蔵版は無く、開けない旨の
 * 代替表示になる。ゲストが異常終了したらシェルが端末へ
 * 戻す。内蔵版との差は無い (内蔵版自体が存在しない)。
 */
#include "guilib.h"

/* 一覧の表示行数 (これを超える分は選択に合わせて
 * スクロールする)。 */
#define AV_VISIBLE 10

static gui_auditview_io vio;

/* 描画時に記録する形状 (内容相対)。 */
static int row_y[AV_VISIBLE];
static int row_idx[AV_VISIBLE];
static int verify_x;
static int verify_w;
static int btn_y;
static int back_x;
static int back_w;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }

static int cell_h(void) { return (int)g_theme.cell_h; }

/* タスクマネージャー版の line と同じ (内容原点は余白
 * (8, 8))。 */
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

static void append_i32(char *dst, size_t cap, int32_t v) {
    if (v < 0) {
        append(dst, cap, "-");
        append_u32(dst, cap, (uint32_t)(-v));
    } else {
        append_u32(dst, cap, (uint32_t)v);
    }
}

/* キーをシェル側へ渡す。終了を促されたら終わる。 */
static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_AUDITVIEW_KEY;
    vio.code = code;
    if (gui_auditview(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

/* 連鎖検証のやり直しをシェル側へ依頼する。 */
static void send_verify(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_AUDITVIEW_VERIFY;
    gui_auditview(&vio);
}

static void draw(void) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため全面を塗り直す
     * (第 13 バッチの教訓)。 */
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_AUDITVIEW_GET_VIEW;
    if (gui_auditview(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    uint32_t total = vio.total;
    int sel = vio.sel;
    uint32_t sealed = vio.sealed;
    int32_t verify_rc = vio.verify_rc;
    int32_t bad_seq = vio.bad_seq;
    char status[128];
    {
        size_t i = 0;
        while (vio.status[i] != '\0' && i + 1 < sizeof(status)) {
            status[i] = vio.status[i];
            i++;
        }
        status[i] = '\0';
    }

    line(0, L("Audit Log Viewer", "監査ログビューアー"), acc, bg);

    /* サマリ (件数と検証結果はシェル側の実測)。 */
    {
        char buf[128];
        buf[0] = '\0';
        append(buf, sizeof(buf), L("Entries: ", "件数: "));
        append_u32(buf, sizeof(buf), total);
        append(buf, sizeof(buf), "    ");
        if (sealed) {
            append(buf, sizeof(buf),
                   L("Sealed (not decrypted yet)",
                     "復号前で読めません"));
        } else if (verify_rc == 0) {
            append(buf, sizeof(buf),
                   L("Hash chain: OK", "ハッシュチェーン: 正常"));
        } else if (verify_rc == -1) {
            append(buf, sizeof(buf),
                   L("Hash chain: BROKEN at seq ",
                     "ハッシュチェーン: 破損 seq "));
            append_i32(buf, sizeof(buf), bad_seq);
        } else {
            append(buf, sizeof(buf),
                   L("Hash chain: unreadable",
                     "ハッシュチェーン: 読めません"));
        }
        line(1, buf, fg, bg);
    }

    /* 一覧の見出しと現在位置。 */
    {
        char buf[96];
        buf[0] = '\0';
        append(buf, sizeof(buf),
               L("Audit log (oldest first)",
                 "監査ログ (古い順)"));
        if (total > 0) {
            append(buf, sizeof(buf), "  ");
            append_u32(buf, sizeof(buf), (uint32_t)(sel + 1));
            append(buf, sizeof(buf), " / ");
            append_u32(buf, sizeof(buf), total);
        }
        line(3, buf, acc, bg);
    }

    /* 表示窓 (選択が見えるよう先頭を決める)。 */
    int top = 0;
    if ((int)total > AV_VISIBLE) {
        top = sel - AV_VISIBLE / 2;
        if (top < 0) {
            top = 0;
        }
        if (top > (int)total - AV_VISIBLE) {
            top = (int)total - AV_VISIBLE;
        }
    }
    for (int vi = 0; vi < AV_VISIBLE; vi++) {
        row_idx[vi] = -1;
    }
    /* 選択中の 1 件 (詳細表示用に控える)。 */
    char sel_head[96];
    char sel_detail[64];
    char sel_hash[48];
    sel_head[0] = '\0';
    sel_detail[0] = '\0';
    sel_hash[0] = '\0';
    for (int vi = 0; vi < AV_VISIBLE; vi++) {
        int idx = top + vi;
        if (idx >= (int)total) {
            break;
        }
        g_memset(&vio, 0, sizeof(vio));
        vio.op = GUI_AUDITVIEW_GET_ENTRY;
        vio.index = (uint32_t)idx;
        if (gui_auditview(&vio) != 0) {
            break;
        }
        int r = 4 + vi;
        int y = 8 + r * ch;
        row_y[vi] = y;
        row_idx[vi] = idx;
        int is_sel = idx == sel;
        if (is_sel) {
            gui_fill(8 - 4, (uint32_t)(y - 2),
                     g_theme.surf_w - 24, (uint32_t)(ch + 4),
                     col_title());
        }
        uint32_t rowfg = is_sel ? acc : fg;
        int32_t rowbg = (int32_t)(is_sel ? col_title() : bg);
        char left[96];
        left[0] = '\0';
        append(left, sizeof(left), "#");
        append_u32(left, sizeof(left), vio.seq);
        append(left, sizeof(left), "  ");
        append(left, sizeof(left), vio.time);
        append(left, sizeof(left), "  ");
        append(left, sizeof(left), vio.event);
        gui_text_small(8, (uint32_t)y, left, rowfg, rowbg);
        /* 右側: 詳細 (そのまま)。 */
        uint32_t rw = gui_text_aa_w(vio.detail,
                                    g_theme.aa_body_px);
        uint32_t rx = g_theme.surf_w - 8 - rw;
        gui_text_small(rx, (uint32_t)y, vio.detail, dim, rowbg);
        if (is_sel) {
            append(sel_head, sizeof(sel_head), left);
            append(sel_detail, sizeof(sel_detail),
                   L("Detail: ", "詳細: "));
            append(sel_detail, sizeof(sel_detail), vio.detail);
            append(sel_hash, sizeof(sel_hash), "hash: ");
            append(sel_hash, sizeof(sel_hash), vio.hash);
            append(sel_hash, sizeof(sel_hash), "...");
        }
    }
    if (total == 0) {
        line(4, sealed ? L("The log is sealed.",
                           "ログは復号前です")
                       : L("No entries.", "記録がありません"),
             dim, bg);
    }

    /* 選択中の 1 件の詳細。 */
    if (total > 0) {
        line(15, sel_head, acc, bg);
        line(16, sel_detail, fg, bg);
        line(17, sel_hash, dim, bg);
    }

    /* 状態行。 */
    line(19, status, dim, bg);

    /* ボタン: 再検証と戻る。 */
    {
        int brow = 21;
        int by = 8 + brow * ch;
        btn_y = by;
        int bx = 8;
        static const char *const vf_en = "Verify chain";
        static const char *const vf_ja = "連鎖を再検証";
        const char *vf = LANG_JA ? vf_ja : vf_en;
        int bw = (int)gui_text_aa_w(vf, g_theme.aa_body_px) + 20;
        verify_x = bx;
        verify_w = bw;
        uint32_t face = col_acc();
        if (gui_hover(bx, by, bw, ch + 6)) {
            face = col_hover();
        }
        gui_fill((uint32_t)bx, (uint32_t)by, (uint32_t)bw,
                 (uint32_t)(ch + 6), face);
        gui_text_small((uint32_t)(bx + 10), (uint32_t)(by + 3),
                       vf, 0xFFFFFFu, (int32_t)face);
        bx += bw + 10;
        static const char *const bk_en = "Back";
        static const char *const bk_ja = "戻る";
        const char *bk = LANG_JA ? bk_ja : bk_en;
        bw = (int)gui_text_aa_w(bk, g_theme.aa_body_px) + 20;
        back_x = bx;
        back_w = bw;
        face = col_title();
        if (gui_hover(bx, by, bw, ch + 6)) {
            face = col_hover();
        }
        gui_fill((uint32_t)bx, (uint32_t)by, (uint32_t)bw,
                 (uint32_t)(ch + 6), face);
        gui_text_small((uint32_t)(bx + 10), (uint32_t)(by + 3), bk,
                       fg, (int32_t)face);
    }
    line(23,
         L("Up/Down/PgUp/PgDn = scroll, V = verify, Esc = exit",
           "上下/PgUp/PgDn = スクロール、V = 再検証、Esc = 閉じる"),
         dim, bg);
}

/* クリックの分類。行のクリックは選択へ移動する。
 * ボタンは再検証・戻る。座標は内容相対。 */
static void handle_click(int x, int y) {
    int ch = cell_h();
    if (y >= btn_y && y < btn_y + ch + 6) {
        if (x >= verify_x && x < verify_x + verify_w) {
            send_verify();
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
    vio.op = GUI_AUDITVIEW_GET_VIEW;
    if (gui_auditview(&vio) != 0) {
        return;
    }
    int cur = vio.sel;
    for (int vi = 0; vi < AV_VISIBLE; vi++) {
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
    gui_log("auditviewer: isolated app started");
    for (int i = 0; i < AV_VISIBLE; i++) {
        row_idx[i] = -1;
    }
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが
             * 封じ込めて端末へ戻ることを確認する。 */
            gui_log("auditviewer: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("auditviewer: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            /* V は再検証 (シェル側のキー処理では扱わない)。 */
            if (ev.code == 'v' || ev.code == 'V') {
                send_verify();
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
