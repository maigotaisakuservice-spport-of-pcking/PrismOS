/* PrismOS — ポリシーエディター (分離版)
 *
 * 機械全体に適用する管理ポリシーを管理者だけが編集する
 * アプリ。110 本プログラムの第 1 弾で、最初から分離
 * ゲストとして作る。第 12〜15 バッチと同じ委譲型
 * (遠隔描画) とした (GUI_POLICY = 51):
 *
 * - ポリシーの値・保存・権限判定はすべてシェル側に残る。
 *   ゲストは GET_VIEW のスナップショットで表示し、
 *   キーとクリックをシェル側へ渡すだけ。
 * - 値は settings.txt のセキュリティ項目
 *   (pin_min_len / pin_require_digit / lockout_attempts /
 *   lockout_seconds / guest_login / store_admin_only /
 *   auto_security / usb_media)。保存は設定アプリと同じ
 *   合流保存で、変更は監査ログに残る。
 * - 開くこと自体が管理者限定で、一般ユーザーやゲストが
 *   開くとシェル側で拒否される。ゲストは拒否画面だけを
 *   描く。
 * - 秘密はこの画面には無い (PIN そのものは扱わず、
 *   最小文字数などの規則だけを編集する)。
 *
 * セッション開始に失敗すれば内蔵版は無く、開けない旨の
 * 代替表示になる。ゲストが異常終了したらシェルが端末へ
 * 戻す。内蔵版との差は無い (内蔵版自体が存在しない)。
 */
#include "guilib.h"

#define ROW_PIN_MIN    0
#define ROW_PIN_DIGIT  1
#define ROW_LOCK_ATT   2
#define ROW_LOCK_SEC   3
#define ROW_GUEST      4
#define ROW_STORE_ADM  5
#define ROW_AUTO_SEC   6
#define ROW_USB_MEDIA  7

static gui_policy_io vio;

/* クリック分類用に描画時に記録する形状 (内容相対)。 */
static int row_y[GUI_POLICY_ROWS];
static int save_x;
static int save_w;
static int save_y;
static int back_x;
static int back_w;

static uint32_t col_text(void) { return g_theme.text; }
static uint32_t col_bg(void) { return g_theme.window_bg; }
static uint32_t col_acc(void) { return g_theme.accent; }
static uint32_t col_dim(void) { return g_theme.dim; }
static uint32_t col_title(void) { return g_theme.title_bg; }
static uint32_t col_hover(void) { return g_theme.hover; }

static int cell_h(void) { return (int)g_theme.cell_h; }

/* 内蔵版の inst_line と同じ (内容原点は余白 (8, 8))。 */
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
    vio.op = GUI_POLICY_KEY;
    vio.code = code;
    if (gui_policy(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

/* 保存をシェル側へ依頼する (設定ファイルへの書き込みと
 * 監査はシェル側)。 */
static void send_save(void) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_POLICY_SAVE;
    gui_policy(&vio);
}

static const char *row_label(int row) {
    switch (row) {
    case ROW_PIN_MIN:
        return L("PIN minimum length", "PIN の最小文字数");
    case ROW_PIN_DIGIT:
        return L("PIN must contain a digit", "PIN に数字を必須");
    case ROW_LOCK_ATT:
        return L("Failed logins before lockout", "ロックまでの失敗回数");
    case ROW_LOCK_SEC:
        return L("Lockout duration", "ロック時間");
    case ROW_GUEST:
        return L("Allow guest login", "ゲストログインを許可");
    case ROW_STORE_ADM:
        return L("Store installs: admin only", "ストア導入: 管理者のみ");
    case ROW_AUTO_SEC:
        return L("Auto-apply security updates", "セキュリティ更新を自動適用");
    default:
        return L("External media", "外部メディア");
    }
}

/* 行の値を表示文へ書く。 */
static void row_value(int row, char *dst, size_t cap) {
    if (cap == 0) {
        return;
    }
    dst[0] = '\0';
    switch (row) {
    case ROW_PIN_MIN:
        append_u32(dst, cap, (uint32_t)vio.pin_min_len);
        break;
    case ROW_PIN_DIGIT:
        append(dst, cap, vio.pin_require_digit ? L("On", "オン")
                                          : L("Off", "オフ"));
        break;
    case ROW_LOCK_ATT:
        append_u32(dst, cap, (uint32_t)vio.lockout_attempts);
        break;
    case ROW_LOCK_SEC:
        if (vio.lockout_seconds <= 0) {
            append(dst, cap, L("Off", "無効"));
        } else if (vio.lockout_seconds < 60) {
            append_u32(dst, cap, (uint32_t)vio.lockout_seconds);
            append(dst, cap, L(" sec", " 秒"));
        } else {
            append_u32(dst, cap, (uint32_t)(vio.lockout_seconds / 60));
            append(dst, cap, L(" min", " 分"));
        }
        break;
    case ROW_GUEST:
        append(dst, cap, vio.guest_login ? L("Allowed", "許可")
                                    : L("Denied", "禁止"));
        break;
    case ROW_STORE_ADM:
        append(dst, cap, vio.store_admin_only
                        ? L("Admin only", "管理者のみ")
                        : L("All users", "全員可"));
        break;
    case ROW_AUTO_SEC:
        append(dst, cap, vio.auto_security ? L("On", "オン")
                                      : L("Off", "オフ"));
        break;
    default:
        append(dst, cap, vio.usb_media ? L("Blocked", "禁止")
                                  : L("Allowed", "許可"));
        break;
    }
}

static void draw(void) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため全面を塗り直す
     * (第 13 バッチの教訓)。 */
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_POLICY_GET_VIEW;
    if (gui_policy(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();

    line(0, L("Policy Editor", "ポリシーエディター"), acc, bg);
    if (!vio.is_admin) {
        line(2, L("Admin only.", "管理者のみ開けます"), fg, bg);
        line(3, L("Sign in as an administrator to edit policies.",
                  "ポリシーを編集するには管理者でログインしてください"),
             dim, bg);
        line(5, L("Esc = back to Terminal", "Esc = ターミナルへ戻る"),
             dim, bg);
        return;
    }
    line(1,
         L("Admin only. Changes apply to the whole machine.",
           "管理者のみ。変更は機械全体に適用されます"),
         dim, bg);
    char val[32];
    for (int i = 0; i < GUI_POLICY_ROWS; i++) {
        int r = 2 + i;
        int y = 8 + r * ch;
        row_y[i] = y;
        int sel = vio.sel == i;
        if (sel) {
            gui_fill(8 - 4, (uint32_t)(y - 2),
                     g_theme.surf_w - 24, (uint32_t)(ch + 4),
                     col_title());
        }
        gui_text_small(8, (uint32_t)y, row_label(i),
                       sel ? acc : fg,
                       (int32_t)(sel ? col_title() : bg));
        row_value(i, val, sizeof(val));
        uint32_t vw = gui_text_aa_w(val, g_theme.aa_body_px);
        uint32_t vx = g_theme.surf_w - 8 - vw;
        gui_text_small(vx, (uint32_t)y, val, sel ? acc : fg,
                       (int32_t)(sel ? col_title() : bg));
    }
    /* 状態行。 */
    line(10, vio.status, vio.dirty ? acc : dim, bg);
    /* 保存・戻るボタン。 */
    {
        int by = 8 + 12 * ch;
        save_y = by;
        int bx = 8;
        static const char *const sv_en = "Save";
        static const char *const sv_ja = "保存";
        const char *sv = LANG_JA ? sv_ja : sv_en;
        int bw = (int)gui_text_aa_w(sv, g_theme.aa_body_px) + 20;
        save_x = bx;
        save_w = bw;
        uint32_t face = vio.dirty ? acc : col_title();
        if (!vio.dirty && gui_hover(bx, by, bw, ch + 6)) {
            face = col_hover();
        }
        gui_fill((uint32_t)bx, (uint32_t)by, (uint32_t)bw,
                 (uint32_t)(ch + 6), face);
        gui_text_small((uint32_t)(bx + 10), (uint32_t)(by + 3), sv,
                       vio.dirty ? 0xFFFFFFu : fg, (int32_t)face);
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
    line(14,
         L("Up/Down = select, Left/Right = change, S = save, R = reset, Esc = exit",
           "上下 = 選択、左右 = 変更、S = 保存、R = 破棄、Esc = 終了"),
         dim, bg);
}

/* クリックの分類。行のクリックは選択へ移動し、値の部分
 * なら 1 つ進める。ボタンは保存・終了。座標は内容相対。 */
static void handle_click(int x, int y) {
    int ch = cell_h();
    if (y >= save_y && y < save_y + ch + 6) {
        if (x >= save_x && x < save_x + save_w) {
            send_save();
            return;
        }
        if (x >= back_x && x < back_x + back_w) {
            gui_exit(0);
            return;
        }
    }
    for (int i = 0; i < GUI_POLICY_ROWS; i++) {
        if (y >= row_y[i] - 2 && y < row_y[i] + ch + 2) {
            /* 選択へ移動する (シェル側の選択をなぞる)。 */
            int cur = vio.sel;
            int steps = i - cur;
            uint32_t key = steps < 0 ? KEY_UP : KEY_DOWN;
            if (steps < 0) {
                steps = -steps;
            }
            for (int k = 0; k < steps; k++) {
                send_key(key);
            }
            /* 値の部分なら 1 つ進める。 */
            char val[32];
            row_value(i, val, sizeof(val));
            uint32_t vw = gui_text_aa_w(val, g_theme.aa_body_px);
            uint32_t vx = g_theme.surf_w - 8 - vw;
            if ((uint32_t)x >= vx - 8) {
                send_key(KEY_RIGHT);
            }
            return;
        }
    }
}

void app_main(void) {
    gui_log("policy: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが
             * 封じ込めて端末へ戻ることを確認する。 */
            gui_log("policy: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("policy: fault did NOT happen (unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            /* S は保存 (シェル側のキー処理では扱わない)。 */
            if (ev.code == 's' || ev.code == 'S' ||
                ev.code == KEY_F6) {
                send_save();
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
