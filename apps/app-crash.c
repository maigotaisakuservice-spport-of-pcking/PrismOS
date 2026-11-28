/* PrismOS — 封じ込めテスト用ゲスト (分離アプリ)
 *
 * セッションとして起動し、画面を描いて待機する。CRASH
 * イベントを受け取ると未マップのアドレスを触り、ページ
 * フォルトを起こす。シェルはこのセッションだけを閉じて
 * 生き続けなければならない (guisess の自己テストと
 * scripts/appisolation-test.py が確認する)。evil.elf が
 * 互換サンドボックスに対して果たす役割と同じ、検証専用。
 */
#include "guilib.h"

static void draw(void) {
    gui_theme_refresh();
    gui_clear(0x202226);
    gui_text_small(16, 16, "isolation test guest", 0xFFFFFF,
                   0x202226);
}

void app_main(void) {
    gui_log("appcrash: test guest alive (isolated)");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("appcrash: faulting now (on purpose)");
            /* 未マップ領域への書き込み: このセッションの
             * ページテーブルに無いアドレスなので、フォルト
             * はゲストだけを終わらせる。 */
            *(volatile uint8_t *)(uintptr_t)0x0000DEAD00000000ULL =
                0x41;
            gui_log("appcrash: fault did NOT happen (unexpected)");
        }
        draw();
    }
}
