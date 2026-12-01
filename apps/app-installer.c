/* PrismOS — インストーラ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_installer と
 * installer_key_dispatch) と同じ表示と操作を、自分の
 * アドレス空間で動くゲストとして実装し直したもの。
 * インストーラはライブ環境のデスクトップで開く通常の
 * アプリであり、専用の起動環境は無いため、方式は
 * 第 12〜14 バッチと同じ委譲型 (遠隔描画) とした
 * (GUI_INSTALLER = 50):
 *
 * - ステップ・ディスク情報・対象/構成の判定と、
 *   ディスクへのすべての副作用 (初期化・ファイル
 *   コピー・検証・再起動) はシェル側に残る。ゲストは
 *   GET_VIEW のスナップショットで表示するだけ。
 * - キーはシェル側のフックが内蔵版と共有の
 *   installer_key_dispatch を実行する。確認ステップの
 *   'y' だけは例外で、実行 (同期処理で進捗の再描画を
 *   伴う) はターン終了後にシェル側が行い、実行中の
 *   進捗表示も内蔵版が描く。
 * - クリックは内蔵版と同じくキーへ変換するのが規則
 *   で、ゲストは自分の描いた形状で内蔵版と同じ順序に
 *   分類し、キーとして渡す。
 * - 秘密はこの画面には無い (初回アカウント作成は
 *   ログイン画面側の仕事で、インストーラには PIN 等の
 *   入力自体が無い)。
 *
 * セッション開始に失敗すれば内蔵インストーラのままに
 * なり、ゲストが異常終了したらシェルが端末へ戻す
 * (インストーラは内蔵版で開き直せる)。内蔵版との差は、
 * ゲストのログに "[app] " 接頭辞が付くことだけ。
 */
#include "guilib.h"

/* install.h の install_step / install_disk_kind と一致。 */
#define STEP_WELCOME    0
#define STEP_DISK       1
#define STEP_PROFILE    2
#define STEP_CONFIRM    3
#define STEP_INSTALLING 4
#define STEP_DONE       5
#define STEP_FAILED     6

#define KIND_BOOTABLE  3
#define KIND_DATA_ONLY 2

#define BAND_BG   0x5A2320u
#define BAND_TEXT 0xFFD9D0u
#define WHITE     0xFFFFFFu

static gui_installer_io vio;

/* クリック分類用に描画時に記録する形状 (内容相対、
 * 内蔵版の inst_nav_* / inst_tgt_* / inst_btn_* と同じ)。 */
static int nav_n;
static int nav_x[2];
static int nav_w[2];
static int nav_y;
static int nav_key[2];
static int tgt_x[3];
static int tgt_w[3];
static int btn_x[2];
static int btn_w[2];
static int btn_y;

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

static void append(char *dst, const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0') {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_u32(char *dst, uint32_t v) {
    char *end = g_append_u32(dst + g_strlen(dst), v);
    *end = '\0';
}

/* キーをシェル側へ渡す。終了を促されたら終わる。 */
static void send_key(uint32_t code) {
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_INSTALLER_KEY;
    vio.code = code;
    if (gui_installer(&vio) == 0 && vio.exit_req) {
        gui_exit(0);
    }
}

/* 内蔵版の inst_nav_draw と同じ。primary はアクセント
 * 塗りにするボタンの番号 (なければ -1)。 */
static void nav_draw(const char *label0, int key0,
                     const char *label1, int key1, int primary) {
    int rows = (int)((g_theme.surf_h - 16) / g_theme.cell_h);
    int by = 8 + (rows - 3) * cell_h();
    const char *labels[2] = {label0, label1};
    int keys[2] = {key0, key1};
    nav_y = by;
    nav_n = 0;
    int bx = 8;
    for (int i = 0; i < 2; i++) {
        if (labels[i] == NULL) {
            continue;
        }
        int bw = (int)gui_text_aa_w(labels[i],
                                    g_theme.aa_body_px) +
                 20;
        int slot = nav_n++;
        nav_x[slot] = bx;
        nav_w[slot] = bw;
        nav_key[slot] = keys[i];
        uint32_t face = i == primary ? col_acc() : col_title();
        if (i != primary &&
            gui_hover(bx, by, bw, cell_h() + 6)) {
            face = col_hover();
        }
        gui_fill((uint32_t)bx, (uint32_t)by, (uint32_t)bw,
                 (uint32_t)(cell_h() + 6), face);
        gui_text_small((uint32_t)(bx + 10), (uint32_t)(by + 3),
                       labels[i],
                       i == primary ? WHITE : col_text(),
                       (int32_t)face);
        bx += bw + 10;
    }
}

static void draw(void) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため全面を塗り直す
     * (第 13 バッチの教訓)。 */
    gui_clear(col_bg());
    g_memset(&vio, 0, sizeof(vio));
    vio.op = GUI_INSTALLER_GET_VIEW;
    if (gui_installer(&vio) != 0) {
        return;
    }
    uint32_t fg = col_text();
    uint32_t bg = col_bg();
    uint32_t acc = col_acc();
    uint32_t dim = col_dim();
    int ch = cell_h();
    char buf[128];

    line(0, L("PrismOS Installer", "PrismOS インストーラ"), acc,
         bg);
    /* ステップインジケータ (内蔵版と同じ)。 */
    {
        static const char *const st_en[6] = {
            "Welcome", "Disk", "Profile", "Confirm",
            "Install", "Done"};
        static const char *const st_ja[6] = {
            "ようこそ", "ディスク", "構成", "確認",
            "実行", "完了"};
        int cur = vio.step;
        if (cur > 5) {
            cur = 5;
        }
        int sx = 8;
        for (int i = 0; i < 6; i++) {
            const char *s = LANG_JA ? st_ja[i] : st_en[i];
            int sw = (int)gui_text_aa_w(s,
                                        g_theme.aa_body_px) +
                     14;
            uint32_t sc = i == cur ? acc
                          : i < cur ? dim
                                    : col_title();
            gui_fill((uint32_t)sx, (uint32_t)(8 + ch + 2),
                     (uint32_t)sw, (uint32_t)(ch - 4), sc);
            gui_text_small((uint32_t)(sx + 7),
                           (uint32_t)(8 + ch + 1), s,
                           i == cur ? WHITE : dim, (int32_t)sc);
            sx += sw + 6;
        }
    }
    if (vio.step == STEP_WELCOME) {
        line(2,
             L("This installs PrismOS to the attached disk.", "PrismOS を接続中のディスクにインストールします"),
             fg, bg);
        gui_fill(8 - 4, (uint32_t)(8 + 3 * ch - 2),
                 g_theme.surf_w - 24, (uint32_t)(ch + 4),
                 BAND_BG);
        line(3,
             L("Warning: the disk will be erased. Files on it are lost.", "警告: ディスクは消去されます。中身のファイルは失われます"),
             BAND_TEXT, BAND_BG);
        line(5, L("Enter = continue, Esc = back to Terminal", "Enter = 続行、Esc = ターミナルへ戻る"),
             dim, bg);
        nav_draw(L("Back", "戻る"), 0x1B, L("Next", "次へ"),
                 '\n', 1);
        return;
    }
    if (vio.step == STEP_DISK) {
        if (!vio.has_disk) {
            line(2,
                 L("No disk found. Attach a disk and reopen", "ディスクが見つかりません。ディスクを接続して"),
                 fg, bg);
            line(3, L("the Installer.", "インストーラを開き直してください"), fg, bg);
            line(5, L("Esc = back to Terminal", "Esc = ターミナルへ戻る"), dim, bg);
            nav_draw(L("Back", "戻る"), 0x1B, NULL, 0, -1);
            return;
        }
        buf[0] = '\0';
        append(buf, L("Disk: ", "ディスク: "));
        append(buf, vio.model);
        append(buf, " (");
        append_u32(buf, vio.sectors / 2048);
        append(buf, " MB)");
        line(2, buf, fg, bg);
        if (vio.kind == KIND_BOOTABLE) {
            line(3,
                 L("Bootable disk: install to the data partition.", "起動可能ディスク: データパーティションにインストール"),
                 fg, bg);
        } else if (vio.kind == KIND_DATA_ONLY) {
            line(3,
                 L("Data disk: files only, it cannot boot alone.", "データディスク: ファイル専用で、単独では起動できません"),
                 fg, bg);
        } else {
            line(3,
                 L("Blank disk: files only, it cannot boot alone.", "空のディスク: ファイル専用で、単独では起動できません"),
                 fg, bg);
        }
        for (int i = 0; i < vio.part_count && i < 4; i++) {
            buf[0] = '\0';
            append(buf, "  ");
            {
                char n1[2];
                n1[0] = (char)('1' + i);
                n1[1] = '\0';
                append(buf, n1);
            }
            append(buf, L(": type 0x", ": 種別 0x"));
            {
                static const char HEX[] = "0123456789ABCDEF";
                char hx[3];
                hx[0] = HEX[(vio.part_type[i] >> 4) & 0xF];
                hx[1] = HEX[vio.part_type[i] & 0xF];
                hx[2] = '\0';
                append(buf, hx);
            }
            append(buf, L(", LBA ", "、LBA "));
            append_u32(buf, vio.part_start[i]);
            append(buf, ", ");
            append_u32(buf, vio.part_sectors[i] / 2048);
            append(buf, " MB");
            if (vio.part_bootable[i]) {
                append(buf, L(" (boot)", " (起動)"));
            }
            line(4 + i, buf, fg, bg);
        }
        if (vio.part_count == 0) {
            line(4, L("  (no partitions)", "  (パーティションなし)"), fg, bg);
        }
        /* パーティションの割合バー (内蔵版と同じ)。 */
        if (vio.sectors > 0) {
            uint32_t bw2 = g_theme.surf_w - 40;
            for (int i = 0; i < vio.part_count && i < 4; i++) {
                uint32_t pw = (uint32_t)((uint64_t)bw2 *
                                         vio.part_sectors[i] /
                                         vio.sectors);
                if (pw < 2) {
                    pw = 2;
                }
                gui_fill(8,
                         (uint32_t)(8 +
                                    (5 + vio.part_count + i) *
                                        ch),
                         pw, 10,
                         vio.part_bootable[i] ? acc : dim);
            }
        }
        buf[0] = '\0';
        append(buf, L("Target: ", "対象: "));
        append(buf, vio.target == 1
                        ? L("data partition", "データパーティション")
                    : vio.target == 2
                        ? L("whole disk", "ディスク全体")
                        : L("Automatic", "自動"));
        line(9, buf, fg, bg);
        line(10,
             L("a = automatic, d = data partition, w = whole disk", "a = 自動、d = データパーティション、w = ディスク全体"),
             fg, bg);
        if (vio.error[0] != '\0') {
            line(11, vio.error, acc, bg);
        }
        /* 対象の選択ボタン (内蔵版と同じ形状を記録)。 */
        {
            static const char *const tg_en[3] = {
                "Automatic", "Data partition", "Whole disk"};
            static const char *const tg_ja[3] = {
                "自動", "データパーティション", "ディスク全体"};
            int bx = 8;
            int by = 8 + 12 * ch;
            for (int i = 0; i < 3; i++) {
                const char *s = LANG_JA ? tg_ja[i] : tg_en[i];
                int bw = (int)gui_text_aa_w(
                             s, g_theme.aa_body_px) +
                         20;
                tgt_x[i] = bx;
                tgt_w[i] = bw;
                int sel = vio.target == i;
                uint32_t face = sel ? acc : col_title();
                if (!sel && gui_hover(bx, by, bw, ch + 6)) {
                    face = col_hover();
                }
                gui_fill((uint32_t)bx, (uint32_t)by,
                         (uint32_t)bw, (uint32_t)(ch + 6),
                         face);
                gui_text_small((uint32_t)(bx + 10),
                               (uint32_t)(by + 3), s,
                               sel ? WHITE : fg, (int32_t)face);
                bx += bw + 10;
            }
        }
        line(14, L("Enter = continue, Esc = back", "Enter = 続行、Esc = 戻る"), dim, bg);
        nav_draw(L("Back", "戻る"), 0x1B, L("Next", "次へ"),
                 '\n', 1);
        return;
    }
    if (vio.step == STEP_PROFILE) {
        buf[0] = '\0';
        append(buf, L("1  Standard - all files (", "1  標準 - 全ファイル ("));
        append_u32(buf, (uint32_t)vio.total_files);
        append(buf, L(" files)", " ファイル)"));
        if (vio.profile == 0) {
            append(buf, "  *");
        }
        line(2, buf, fg, bg);
        buf[0] = '\0';
        append(buf,
               L("2  Minimal - browser, file manager, settings (", "2  最小 - ブラウザ、ファイル管理、設定 ("));
        append_u32(buf, (uint32_t)vio.minimal_files);
        append(buf, L(" files)", " ファイル)"));
        if (vio.profile == 1) {
            append(buf, "  *");
        }
        line(3, buf, fg, bg);
        line(5, L("Enter = continue, Esc = back", "Enter = 続行、Esc = 戻る"), dim, bg);
        nav_draw(L("Back", "戻る"), 0x1B, L("Next", "次へ"),
                 '\n', 1);
        return;
    }
    if (vio.step == STEP_CONFIRM) {
        buf[0] = '\0';
        append(buf, L("Disk: ", "ディスク: "));
        append(buf, vio.model);
        line(2, buf, fg, bg);
        buf[0] = '\0';
        append(buf, L("Target: ", "対象: "));
        append(buf, vio.target == 1
                        ? L("data partition", "データパーティション")
                    : vio.target == 2
                        ? L("whole disk", "ディスク全体")
                        : L("Automatic", "自動"));
        line(3, buf, fg, bg);
        buf[0] = '\0';
        append(buf, L("Profile: ", "プロファイル: "));
        append(buf, vio.profile_name);
        line(4, buf, fg, bg);
        gui_fill(8 - 4, (uint32_t)(8 + 5 * ch - 2),
                 g_theme.surf_w - 24, (uint32_t)(ch + 4),
                 BAND_BG);
        line(5, L("This erases the disk.", "ディスクを消去します"), BAND_TEXT, BAND_BG);
        {
            static const char *const cb_en[2] = {"Install now",
                                                 "Back"};
            static const char *const cb_ja[2] = {
                "今すぐインストール", "戻る"};
            int bx = 8;
            int by = 8 + 7 * ch;
            btn_y = by;
            for (int i = 0; i < 2; i++) {
                const char *s = LANG_JA ? cb_ja[i] : cb_en[i];
                int bw = (int)gui_text_aa_w(
                             s, g_theme.aa_body_px) +
                         20;
                btn_x[i] = bx;
                btn_w[i] = bw;
                uint32_t face = i == 0 ? acc : col_title();
                if (i == 1 && gui_hover(bx, by, bw, ch + 6)) {
                    face = col_hover();
                }
                gui_fill((uint32_t)bx, (uint32_t)by,
                         (uint32_t)bw, (uint32_t)(ch + 6),
                         face);
                gui_text_small((uint32_t)(bx + 10),
                               (uint32_t)(by + 3), s,
                               i == 0 ? WHITE : fg,
                               (int32_t)face);
                bx += bw + 10;
            }
        }
        line(9, L("y = install now, Esc = back", "y = 今すぐインストール、Esc = 戻る"), dim, bg);
        return;
    }
    if (vio.step == STEP_INSTALLING) {
        /* 実行中は内蔵版が進捗を描くため通常ここには
         * 来ないが、内蔵版と同じ内容を描く。 */
        line(2, vio.phase, fg, bg);
        uint32_t bw = g_theme.surf_w - 32;
        gui_fill(8, (uint32_t)(8 + 3 * ch), bw, 12,
                 col_title());
        uint32_t fill = (uint32_t)((uint64_t)bw *
                                   (uint32_t)vio.progress /
                                   100);
        if (fill > 0) {
            gui_fill(8, (uint32_t)(8 + 3 * ch), fill, 12, acc);
        }
        buf[0] = '\0';
        append_u32(buf, (uint32_t)vio.progress);
        append(buf, "% - please wait...");
        line(5, buf, dim, bg);
        return;
    }
    if (vio.step == STEP_DONE) {
        line(2, L("Install complete.", "インストール完了"), acc, bg);
        buf[0] = '\0';
        append_u32(buf, (uint32_t)vio.verified);
        append(buf, L(" files verified on disk.", " ファイルをディスクで検証済み"));
        line(3, buf, fg, bg);
        if (vio.kind == KIND_BOOTABLE) {
            line(4,
                 L("Reboot to start PrismOS from the disk.", "再起動するとディスクから PrismOS が起動します"),
                 fg, bg);
        } else {
            line(4, L("This disk holds files only.", "このディスクはファイル専用です"), fg, bg);
            line(5, L("Boot from the install media.", "インストールメディアから起動してください"), fg, bg);
        }
        line(7, L("r = reboot now, Esc = back to Terminal", "r = 今すぐ再起動、Esc = ターミナルへ戻る"),
             dim, bg);
        nav_draw(L("Reboot now", "今すぐ再起動"), 'r',
                 L("Back", "戻る"), 0x1B, 0);
        return;
    }
    /* FAILED */
    line(2, L("Install failed.", "インストールに失敗しました"), acc, bg);
    line(3, vio.error, fg, bg);
    line(5, L("Esc = back", "Esc = 戻る"), dim, bg);
    nav_draw(L("Back", "戻る"), 0x1B, NULL, 0, -1);
}

/* 「戻る」系のクリック。内蔵版ではボタンのキー (Esc) が
 * デスクトップの全域 Esc 処理に横取りされ、ステップを
 * 戻るのではなく端末へ戻る (キーボードの Esc も同じ。
 * installer_key_dispatch の Esc 節はキー経路からは届か
 * ない、バッチ前からの既存挙動)。ゲストでは終了する
 * ことで同じ結果 (端末へ戻る) を再現する。 */
static void go_back(void) {
    gui_exit(0);
}

/* クリックの分類 (内蔵版のクリック処理と同じ順序:
 * 確認ボタン → ナビ → 対象ボタン → プロファイル行)。
 * 座標は内容相対で、形状は直前の描画で記録したもの。 */
static void handle_click(int x, int y) {
    int ch = cell_h();
    if (vio.step == STEP_CONFIRM) {
        if (y >= btn_y && y < btn_y + ch + 6) {
            if (x >= btn_x[0] && x < btn_x[0] + btn_w[0]) {
                send_key('y');
                return;
            }
            if (x >= btn_x[1] && x < btn_x[1] + btn_w[1]) {
                go_back();
                return;
            }
        }
        return; /* 確認画面のクリックはここで消費される */
    }
    if (vio.step == STEP_INSTALLING) {
        return;
    }
    if (y >= nav_y && y < nav_y + ch + 6) {
        for (int i = 0; i < nav_n; i++) {
            if (x >= nav_x[i] && x < nav_x[i] + nav_w[i]) {
                if (nav_key[i] == 0x1B) {
                    go_back();
                    return;
                }
                send_key((uint32_t)nav_key[i]);
                return;
            }
        }
    }
    if (vio.step == STEP_DISK && vio.has_disk) {
        int ty = 8 + 12 * ch;
        if (y >= ty && y < ty + ch + 6) {
            static const char tkeys[3] = {'a', 'd', 'w'};
            for (int i = 0; i < 3; i++) {
                if (x >= tgt_x[i] && x < tgt_x[i] + tgt_w[i]) {
                    send_key((uint32_t)tkeys[i]);
                    return;
                }
            }
        }
    }
    if (vio.step == STEP_PROFILE) {
        if (y >= 8 + 2 * ch && y < 8 + 3 * ch && x >= 8) {
            send_key('1');
            return;
        }
        if (y >= 8 + 3 * ch && y < 8 + 4 * ch && x >= 8) {
            send_key('2');
            return;
        }
    }
}

void app_main(void) {
    gui_log("installer: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが
             * 封じ込めて端末へ戻ることを確認する。 */
            gui_log("installer: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("installer: fault did NOT happen (unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            send_key(ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            handle_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
