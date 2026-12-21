/* PrismOS — GUI セッション (組み込みアプリのプロセス分離)
 *
 * 移行済みの組み込みアプリを、デスクトップシェルとは別の
 * アドレス空間で動かすための層。アプリは互換ゲストと同じ
 * サンドボックス (リング 3 + 専用 PML4) で実行され、自分の
 * サーフェス (ゲストに張ったピクセルバッファ) へ描く。
 * シェルはサーフェスをウィンドウのクライアント領域へ合成
 * し、入力イベントをメールボックス経由で届ける。
 *
 * 実行はターン制: シェルがイベントを 1 つ渡してアプリを
 * 再開し、アプリは処理と再描画を終えると GUI_WAIT で
 * yield して止まる。アプリがフォルトすれば例外ハンドラが
 * セッションだけを終わらせ (COMPAT_KILL_FAULT)、暴走は
 * ウォッチドッグが止める (COMPAT_KILL_WATCHDOG)。どちらの
 * 場合もシェルと他のアプリは生き続ける。
 *
 * 制約 (正直な範囲): セッションは前景アプリ用で、同時に
 * 動くのは 1 つだけ (ターンは同期的)。ゲストは yield を
 * またいでファイルを開いたままにできない (互換層の fd
 * 状態は実行ごとにリセットされるため)。アプリの状態は
 * セッションが生きている間は保たれる。ただしメモリが
 * 足りなくなったら、新しいセッションを作るために最も
 * 長く使われていない休止中セッションを破棄する (その
 * アプリの状態は失われ、開き直すと最初からになる)。
 * セッション 1 つが画面全体分のサーフェスを持つため、
 * アプリが増えるとこの退避が実際に起きる。
 */
#ifndef PRISM_GUISESS_H
#define PRISM_GUISESS_H

#include <stdint.h>

#include "../shell/compat.h"

/* ターンの結果。 */
#define GUISESS_YIELDED 0  /* イベント処理済み、休止中 (生存) */
#define GUISESS_EXITED 1   /* ゲストが exit した (終了済み) */
#define GUISESS_KILLED 2   /* フォルト/暴走で終了 (終了済み) */
#define GUISESS_NONE (-1)  /* セッションが無い */

/* 自己テスト用のアプリ ID (24 本の組み込みアプリとは別)。 */
#define GUISESS_TEST_APP 1000

/* HHDM のずれを覚える (kmain が起動時に呼ぶ)。 */
void guisess_set_hhdm(uint64_t hhdm_offset);

/* テーマ提供者: デスクトップが現在の色・言語・セル寸法・
 * マウス位置 (内容相対) を埋める。サーフェス寸法は
 * セッション側が上書きする。 */
typedef int (*guisess_theme_fn)(compat_gui_theme *out);
/* アラーム提供者: デスクトップが保持するアラーム設定の
 * 読み書き (set=1 で書き込み)。 */
typedef int (*guisess_alarm_fn)(int set, compat_gui_alarm *a);
/* タイマー完了通知の予約 (epoch 秒、0 = 解除)。 */
typedef int (*guisess_timer_watch_fn)(uint64_t deadline_epoch);
/* 画像描画: BMP をサーフェスへ描く。呼び出し中は描画先が
 * セッションのサーフェスへ差し替わっているので、提供者は
 * 内容相対座標で fb 描画関数を使ってよい。 */
typedef int (*guisess_draw_image_fn)(compat_gui_image *req);
/* 壁紙設定 (設定の保存までシェル側で行う)。 */
typedef int (*guisess_wallpaper_fn)(const char *name);
/* 音声の再生状態 (シェルがデバイスと状態を保持する)。 */
typedef int (*guisess_audio_fn)(compat_gui_audio *a);
/* 通知履歴 (シェルが保持する)。 */
typedef int (*guisess_notif_fn)(compat_gui_notif *n);
/* レコーダー (録音デバイスと再生状態はシェルが保持する)。 */
typedef int (*guisess_recorder_fn)(compat_gui_recorder *a);
/* カメラ (デバイスとフレームはシェルが保持する)。
 * DRAW_FRAME の間は画像描画と同じく描画先がセッションの
 * サーフェスへ差し替わっている。 */
typedef int (*guisess_camera_fn)(compat_gui_camera *a);
/* 動画 (フレーム列とデコードと再生状態はシェルが保持
 * する)。DRAW_FRAME の間は描画先がサーフェスへ差し替
 * わっている。 */
typedef int (*guisess_video_fn)(compat_gui_video *a);
/* ファイル管理 (一覧のメタデータと表示用読み取りと、
 * 副作用のある操作の実行はシェルが保持する)。 */
typedef int (*guisess_files_fn)(compat_gui_files *a);
/* 日本語入力 (変換エンジンと状態はシェルが保持する)。 */
typedef int (*guisess_ime_fn)(compat_gui_ime *a);
/* テキストクリップボード (シェルが保持する)。 */
typedef int (*guisess_textclip_fn)(compat_gui_textclip *a);
/* ストア (カタログ・導入・設定・着脱はシェルが保持する)。 */
typedef int (*guisess_store_fn)(compat_gui_store *a);
/* メール (メッセージ実体・設定・ネットワーク送受信は
 * シェルが保持する)。 */
typedef int (*guisess_mail_fn)(compat_gui_mail *a);

/* 設定の委譲操作 (状態・権限判定はシェル側が保持)。 */
typedef int (*guisess_settings_fn)(compat_gui_settings *a);

/* ブラウザの委譲操作 (取得・解析・状態・Cookie はシェル
 * 側が保持)。DRAW_IMAGE の間は画像描画と同じく描画先が
 * セッションのサーフェスへ差し替わっている。 */
typedef int (*guisess_browser_fn)(compat_gui_browser *a);

/* 端末の委譲操作 (グリッド・シェル状態はシェル側が保持)。
 * DRAW_VIEW の間は描画先がセッションのサーフェスへ
 * 差し替わっている。 */
typedef int (*guisess_terminal_fn)(compat_gui_terminal *a);

/* インストーラの委譲操作 (ステップ・ディスク状態と
 * すべての副作用はシェル側が保持)。 */
typedef int (*guisess_installer_fn)(compat_gui_installer *a);

/* ポリシーエディターの委譲操作 (値・保存・権限判定は
 * シェル側が保持)。 */
typedef int (*guisess_policy_fn)(compat_gui_policy *a);

/* タスクマネージャーの委譲操作 (セッション台帳・実測値・
 * 終了の実行はシェル側が保持)。 */
typedef int (*guisess_taskmgr_fn)(compat_gui_taskmgr *a);

/* 監査ログビューアーの委譲操作 (ログ本体・連鎖検証・
 * 権限判定はシェル側が保持)。 */
typedef int (*guisess_auditview_fn)(compat_gui_auditview *a);

/* ディスク管理の委譲操作 (実測・同期の実行・権限判定は
 * シェル側が保持)。 */
typedef int (*guisess_diskmgmt_fn)(compat_gui_diskmgmt *a);

/* デバイスマネージャーの委譲操作 (列挙・状態判定は
 * シェル側が保持)。 */
typedef int (*guisess_devmgr_fn)(compat_gui_devmgr *a);

/* パフォーマンスモニターの委譲操作 (実測値の取得は
 * シェル側が保持)。 */
typedef int (*guisess_perfmon_fn)(compat_gui_perfmon *a);

/* Prism Security の委譲操作 (スキャン・判定は
 * シェル側が保持)。 */
typedef int (*guisess_prismsec_fn)(compat_gui_prismsec *a);

/* バックアップの委譲操作 (作成・復元・削除の実行は
 * シェル側が保持)。 */
typedef int (*guisess_backup_fn)(compat_gui_backup *a);

/* Prism-V の委譲操作 (VM 本体・実行はシェル側が保持)。 */
typedef int (*guisess_prismv_fn)(compat_gui_prismv *a);

/* アーカイブマネージャーの委譲操作 (ZIP 操作は
 * シェル側が保持)。 */
typedef int (*guisess_archive_fn)(compat_gui_archive *a);

/* APIクライアントの委譲操作 (送信・TLS・証明書
 * ピンはシェル側が保持)。 */
typedef int (*guisess_apiclient_fn)(
    compat_gui_apiclient *a);

/* スタートアップ管理の委譲操作 (状態と副作用はシェル側が保持)。 */
typedef int (*guisess_startup_fn)(compat_gui_startup *a);

/* アンインストーラーの委譲操作 (状態と副作用はシェル側が保持)。 */
typedef int (*guisess_uninstaller_fn)(compat_gui_uninstaller *a);

/* ディスク使用量の委譲操作 (状態と副作用はシェル側が保持)。 */
typedef int (*guisess_diskusage_fn)(compat_gui_diskusage *a);

/* 高速ファイル検索の委譲操作 (状態と副作用はシェル側が保持)。 */
typedef int (*guisess_filesearch_fn)(compat_gui_filesearch *a);

/* 重複ファイル検索の委譲操作 (状態と副作用はシェル側が保持)。 */
typedef int (*guisess_dupfinder_fn)(compat_gui_dupfinder *a);

/* ファイル完全消去の委譲操作 (状態と副作用はシェル側が保持)。 */
typedef int (*guisess_shredder_fn)(compat_gui_shredder *a);

typedef int (*guisess_sysinfo_fn)(compat_gui_sysinfo *a);

typedef int (*guisess_fontmgr_fn)(compat_gui_fontmgr *a);

typedef int (*guisess_scheduler_fn)(compat_gui_scheduler *a);

typedef int (*guisess_cliphist_fn)(compat_gui_cliphist *a);

typedef int (*guisess_vault_fn)(compat_gui_vault *a);

typedef int (*guisess_pwgen_fn)(compat_gui_pwgen *a);

typedef int (*guisess_filecrypt_fn)(compat_gui_filecrypt *a);

typedef int (*guisess_totpapp_fn)(compat_gui_totpapp *a);

typedef int (*guisess_certmgr_fn)(compat_gui_certmgr *a);

typedef int (*guisess_firewall_fn)(compat_gui_firewall *a);

typedef int (*guisess_seccheck_fn)(compat_gui_seccheck *a);

typedef int (*guisess_usbkey_fn)(compat_gui_usbkey *a);

typedef int (*guisess_auditreport_fn)(
    compat_gui_auditreport *a);

typedef int (*guisess_secnotes_fn)(compat_gui_secnotes *a);

typedef int (*guisess_vnc_fn)(compat_gui_vnc *a);

typedef int (*guisess_ftp_fn)(compat_gui_ftp *a);

typedef int (*guisess_speed_fn)(compat_gui_speed *a);

typedef int (*guisess_portscan_fn)(compat_gui_portscan *a);

typedef int (*guisess_dnslook_fn)(compat_gui_dnslook *a);

typedef int (*guisess_wol_fn)(compat_gui_wol *a);

typedef int (*guisess_share_fn)(compat_gui_share *a);

typedef int (*guisess_traffic_fn)(compat_gui_traffic *a);

typedef int (*guisess_download_fn)(compat_gui_download *a);

typedef int (*guisess_connlist_fn)(compat_gui_connlist *a);

typedef int (*guisess_screc_fn)(compat_gui_screc *a);
typedef int (*guisess_shotedit_fn)(compat_gui_shotedit *a);
typedef int (*guisess_a11y_fn)(compat_gui_a11y *a);

typedef struct {
    guisess_theme_fn theme;
    guisess_alarm_fn alarm;
    guisess_timer_watch_fn timer_watch;
    guisess_draw_image_fn draw_image;
    guisess_wallpaper_fn set_wallpaper;
    guisess_audio_fn audio;
    guisess_notif_fn notif;
    guisess_recorder_fn recorder;
    guisess_camera_fn camera;
    guisess_video_fn video;
    guisess_files_fn files;
    guisess_ime_fn ime;
    guisess_textclip_fn textclip;
    guisess_store_fn store;
    guisess_mail_fn mail;
    guisess_settings_fn settings;
    guisess_browser_fn browser;
    guisess_terminal_fn terminal;
    guisess_installer_fn installer;
    guisess_policy_fn policy;
    guisess_taskmgr_fn taskmgr;
    guisess_auditview_fn auditview;
    guisess_diskmgmt_fn diskmgmt;
    guisess_devmgr_fn devmgr;
    guisess_perfmon_fn perfmon;
    guisess_prismsec_fn prismsec;
    guisess_backup_fn backup;
    guisess_prismv_fn prismv;
    guisess_archive_fn archive;
    guisess_apiclient_fn apiclient;
    guisess_startup_fn startup;
    guisess_uninstaller_fn uninstaller;
    guisess_diskusage_fn diskusage;
    guisess_filesearch_fn filesearch;
    guisess_dupfinder_fn dupfinder;
    guisess_shredder_fn shredder;
    guisess_sysinfo_fn sysinfo;
    guisess_fontmgr_fn fontmgr;
    guisess_scheduler_fn scheduler;
    guisess_cliphist_fn cliphist;
    guisess_vault_fn vault;
    guisess_pwgen_fn pwgen;
    guisess_filecrypt_fn filecrypt;
    guisess_totpapp_fn totpapp;
    guisess_certmgr_fn certmgr;
    guisess_firewall_fn firewall;
    guisess_seccheck_fn seccheck;
    guisess_usbkey_fn usbkey;
    guisess_auditreport_fn auditreport;
    guisess_secnotes_fn secnotes;
    guisess_vnc_fn vnc;
    guisess_ftp_fn ftp;
    guisess_speed_fn speed;
    guisess_portscan_fn portscan;
    guisess_dnslook_fn dnslook;
    guisess_wol_fn wol;
    guisess_share_fn share;
    guisess_traffic_fn traffic;
    guisess_download_fn download;
    guisess_connlist_fn connlist;
    guisess_screc_fn screc;
    guisess_shotedit_fn shotedit;
    guisess_a11y_fn a11y;
} guisess_hooks;

void guisess_register_hooks(const guisess_hooks *hooks);

/* セッションを用意する (無ければ ELF を載せて作る)。
 * surf_w/surf_h はサーフェス寸法 (ウィンドウの内容寸法)。
 * 0 = 成功。失敗したらセッションは作られない。 */
int guisess_start(int app_id, const char *elf_name, uint32_t surf_w,
                  uint32_t surf_h);

/* セッションが生きているか。 */
int guisess_alive(int app_id);

/* ターン実行中のセッションのアプリ ID。ターン外は -1。
 * 委譲フック側が、呼び出し元が本来のアプリかどうかを
 * 確かめるために使う (他のアプリのゲストが委譲操作を
 * 横取りできないようにする)。 */
int guisess_current_app(void);

/* イベントを 1 つ届けて 1 ターン実行する。戻り値は
 * GUISESS_*。EXITED/KILLED のときセッションは破棄済み。 */
int guisess_event(int app_id, const compat_gui_event *ev);

/* サーフェスを現在の描画先の (x, y) へ合成する。 */
void guisess_composite(int app_id, uint64_t x, uint64_t y);

/* サーフェス寸法が変わっていたら作り直す。作り直したら
 * 1 (呼び出し側は RESIZE イベントを送ること)。 */
int guisess_ensure_size(int app_id, uint32_t surf_w, uint32_t surf_h);

/* セッションを破棄する (アプリを閉じるとき)。 */
void guisess_close(int app_id);

/* セッション台帳の写し 1 件分 (タスクマネージャー用)。
 * surf_bytes は確保済みサーフェスのバイト数。 */
typedef struct {
    int app_id;
    uint32_t surf_w;
    uint32_t surf_h;
    uint64_t surf_bytes;
} guisess_session_info;

/* 生きているセッションの件数。 */
int guisess_session_count(void);

/* アプリ ID の昇順で index 番目のセッションを書く。
 * 0 = 成功、-1 = 範囲外。 */
int guisess_session_at(int index, guisess_session_info *out);

/* 封じ込めの自己テスト: テストゲストを起動し、描画させ、
 * わざとフォルトさせて、セッションだけが終わることを
 * 確認する。結果はシリアルへ出す (シェルの `appisol test`
 * から呼ばれる)。 */
void guisess_selftest(void);

#endif /* PRISM_GUISESS_H */
