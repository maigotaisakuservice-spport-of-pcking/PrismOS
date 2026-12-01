/* PrismOS — 端末 (分離版)
 *
 * 内蔵版 (kernel/desktop.c のコンソール描画とシェルの
 * 行入力) と同じ表示と操作を、自分のアドレス空間で動く
 * ゲストとして実装し直したもの。端末はデスクトップの
 * 既定画面であり、アプリ異常時の復帰先でもあるため、
 * 方式は第 12/13 バッチと同じ委譲型 (遠隔描画) とした:
 * コマンド実行・履歴・パイプ/スクリプト・環境変数と
 * コンソールグリッド (スクロールバックを含む) はすべて
 * シェル側が保持し (GUI_TERMINAL = 49)、このゲストは
 * キーの受け渡しと表示だけを担う。可視グリッドの描画は
 * シェル側がサーフェスへ直接行う (DRAW_VIEW。ブラウザの
 * DRAW_IMAGE と同じ考え方で、ビットマップフォントを
 * ゲストの描画 API では再現できないため)。スクロール
 * バック全量は渡さず、可視範囲だけをシェルが描く。
 *
 * キーはシェル側のフックが内蔵版と同じ判定をする:
 * PgUp/PgDn はスクロールバック調整、0x80 以上の特殊
 * キーは飲み込み、それ以外は行入力へ渡す (消費しない)。
 * 内蔵版の端末には IME の経路が無い (F9 の切替対象に
 * 端末は含まれない) ため、このゲストも IME ブリッジは
 * 使わない。テキスト選択や貼り付けも内蔵版に無い。
 *
 * ゲストが異常終了したらシェルが内蔵端末へ戻し、シェル
 * 操作はそのまま続く (セッション開始に失敗した場合も
 * 内蔵端末のまま)。内蔵版との差は、ゲストのログに
 * "[app] " 接頭辞が付くことだけ。
 */
#include "guilib.h"

static gui_terminal_io tio;

static void draw(void) {
    /* テーマは描画のたびに取り直す (第 13 バッチの教訓:
     * 取り直し忘れで寸法が 0 のままになった)。 */
    gui_theme_refresh();
    /* サーフェスはターン間で残るため、全面を窓背景で
     * 塗り直してからグリッドを描く (内蔵版は毎回全体を
     * 描く前提でセル単位に背景まで塗る)。 */
    gui_clear(g_theme.window_bg);
    g_memset(&tio, 0, sizeof(tio));
    tio.op = GUI_TERMINAL_DRAW_VIEW;
    (void)gui_terminal(&tio);
}

void app_main(void) {
    gui_log("terminal: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            /* テスト専用: わざとフォルトし、シェルが内蔵
             * 端末へ戻ることを確認する (app-crash と同じ)。 */
            gui_log("terminal: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("terminal: fault did NOT happen (unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            /* 消費判定はシェル側のフックが内蔵版と同じに
             * 行う。ゲストは結果を受け取るだけで、行入力
             * への受け渡しはシェル側がそのまま行う。 */
            g_memset(&tio, 0, sizeof(tio));
            tio.op = GUI_TERMINAL_KEY;
            tio.code = ev.code;
            (void)gui_terminal(&tio);
        }
        /* クリック・マウス移動は内蔵版でも端末固有の
         * 振る舞いが無い (窓管理はシェル側) ため無視する。 */
        draw();
    }
}
