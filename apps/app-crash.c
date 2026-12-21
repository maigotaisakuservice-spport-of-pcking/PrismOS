/* PrismOS — 封じ込めテスト用ゲスト (分離アプリ)
 *
 * セッションとして起動し、画面を描いて待機する。CRASH
 * イベントを受け取ると未マップのアドレスを触り、ページ
 * フォルトを起こす。シェルはこのセッションだけを閉じて
 * 生き続けなければならない (guisess の自己テストと
 * scripts/appisolation-test.py が確認する)。evil.elf が
 * 互換サンドボックスに対して果たす役割と同じ、検証専用。
 *
 * 起動直後には、他アプリの委譲操作の横取りも試みる。
 * このゲストはどの実アプリでもないため、委譲フックは
 * すべて呼び出し元確認で拒否しなければならない
 * (テーマ取得のような読み取り専用の共通サービスを
 * 除く)。1 つでも通ればその旨をログに残す。
 */
#include "guilib.h"

static void draw(void) {
    gui_theme_refresh();
    gui_clear(0x202226);
    gui_text_small(16, 16, "isolation test guest", 0xFFFFFF,
                   0x202226);
}

static int hijack_bad;

static void hijack_expect_refused(const char *name, int rc) {
    if (rc == 0) {
        hijack_bad = 1;
        gui_log("appcrash: hijack SUCCEEDED (unexpected):");
        gui_log(name);
    }
}

static void hijack_attempts(void) {
    static gui_alarm alarm;
    static gui_image image;
    static gui_audio_io audio;
    static gui_notif_io notif;
    static gui_recorder_io recorder;
    static gui_camera_io camera;
    static gui_video_io video;
    static gui_files_io files;
    static gui_ime_io ime;
    static gui_store_io store;
    static gui_mail_io mail;
    static gui_settings_io settings;
    static gui_browser_io browser;
    static gui_terminal_io terminal;
    static gui_installer_io installer;
    static gui_policy_io policy;
    static gui_taskmgr_io taskmgr;
    char clip[16];

    alarm.hour = 1;
    alarm.minute = 2;
    alarm.on = 1;
    hijack_expect_refused("alarm", gui_alarm_set(&alarm));
    hijack_expect_refused("timer", gui_timer_watch(1));
    image.name[0] = 'x';
    image.name[1] = '.';
    image.name[2] = 'b';
    image.name[3] = 'm';
    image.name[4] = 'p';
    image.name[5] = '\0';
    hijack_expect_refused("image", gui_draw_image(&image));
    hijack_expect_refused("wallpaper",
                          gui_set_wallpaper("x.bmp"));
    audio.op = GUI_AUDIO_GET_STATE;
    hijack_expect_refused("audio", gui_audio(&audio));
    notif.op = GUI_NOTIF_CLEAR;
    hijack_expect_refused("notif", gui_notif(&notif));
    recorder.op = GUI_RECORDER_GET_STATE;
    hijack_expect_refused("recorder", gui_recorder(&recorder));
    camera.op = GUI_CAMERA_GET_STATE;
    hijack_expect_refused("camera", gui_camera(&camera));
    video.op = GUI_VIDEO_GET_STATE;
    hijack_expect_refused("video", gui_video(&video));
    files.op = GUI_FILES_DELETE;
    files.name[0] = 'x';
    files.name[1] = '.';
    files.name[2] = 't';
    files.name[3] = 'x';
    files.name[4] = 't';
    files.name[5] = '\0';
    hijack_expect_refused("files", gui_files(&files));
    ime.op = GUI_IME_QUERY;
    hijack_expect_refused("ime", gui_ime(&ime));
    hijack_expect_refused(
        "textclip",
        gui_textclip_get(clip, sizeof(clip)) < 0 ? -1 : 0);
    store.op = GUI_STORE_GATE;
    hijack_expect_refused("store", gui_store(&store));
    mail.op = GUI_MAIL_GET_STATE;
    hijack_expect_refused("mail", gui_mail(&mail));
    settings.op = GUI_SETTINGS_GET_VIEW;
    hijack_expect_refused("settings", gui_settings(&settings));
    browser.op = GUI_BROWSER_GET_STATE;
    hijack_expect_refused("browser", gui_browser(&browser));
    terminal.op = GUI_TERMINAL_GET_VIEW;
    hijack_expect_refused("terminal", gui_terminal(&terminal));
    installer.op = 0;
    hijack_expect_refused("installer",
                          gui_installer(&installer));
    policy.op = 0;
    hijack_expect_refused("policy", gui_policy(&policy));
    taskmgr.op = 0;
    hijack_expect_refused("taskmgr", gui_taskmgr(&taskmgr));

    if (!hijack_bad) {
        gui_log("appcrash: hijack attempts all refused");
    }
}

void app_main(void) {
    gui_log("appcrash: test guest alive (isolated)");
    hijack_attempts();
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
