/* PrismOS — 分離アプリ用ライブラリ (ゲスト側)
 *
 * syscall ラッパと、デスクトップと同じ見た目を出すための
 * 小さな描画ヘルパ。アプリは app_main() を実装し、この
 * ライブラリの _start から呼ばれる。イベントループは
 *   for (;;) { gui_wait_event(&ev); ...処理と描画... }
 * の形にする (wait が戻るたびに 1 イベント)。
 */
#ifndef PRISM_GUILIB_H
#define PRISM_GUILIB_H

#include "guiabi.h"

/* アプリ本体 (各アプリが実装する)。 */
void app_main(void);

/* 終了 (シェルがアプリを閉じる)。戻らない。 */
void gui_exit(int code);

/* イベントを 1 つ受け取る。イベントが無ければカーネル側で
 * yield し、次のイベントで再開してから戻る。受け取った
 * イベントはメールボックスから *ev へ写す。 */
void gui_wait_event(gui_event *ev);

/* 現在時刻 (RTC)。失敗したら 0 で埋める。 */
void gui_now(gui_time *t);

/* テーマと寸法を取り直す (描画の前に呼ぶ)。 */
void gui_theme_refresh(void);
/* 直近に取得したテーマ。 */
extern gui_theme g_theme;
/* 言語: 0 = 英語、1 = 日本語。 */
#define LANG_JA (g_theme.language != 0)
#define L(en, ja) (LANG_JA ? (ja) : (en))

/* シリアルログ (シェル側で [app] 付きで出る)。 */
void gui_log(const char *s);

/* ---- 描画 (座標はサーフェス = 内容相対) ---- */
void gui_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
              uint32_t rgb);
void gui_fill_round(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t r, uint32_t rgb);
void gui_stroke_round(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                      uint32_t r, uint32_t rgb);
/* 直線をサーフェスへ描く (範囲外は切り捨て)。 */
void gui_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
              uint32_t rgb);
/* AA テキスト (y は上端)。戻り値は描画幅。bg = -1 で透明。 */
uint32_t gui_text_aa(uint32_t x, uint32_t y, const char *s,
                     uint32_t fg, int32_t bg, uint32_t px);
uint32_t gui_text_aa_w(const char *s, uint32_t px);
/* 太字つき (文書の太字区間・見出し用)。px は寸法のみ。 */
uint32_t gui_text_aa_b(uint32_t x, uint32_t y, const char *s,
                       uint32_t fg, int32_t bg, uint32_t px,
                       int bold);
uint32_t gui_text_aa_w_b(const char *s, uint32_t px, int bold);
/* デスクトップの draw_text_small と同じ (本文 AA サイズ)。 */
uint32_t gui_text_small(uint32_t x, uint32_t y, const char *s,
                        uint32_t fg, int32_t bg);
/* サーフェス全体を 1 色で塗る。 */
void gui_clear(uint32_t rgb);

/* ホバー判定 (テーマ取得時点のマウス位置)。 */
int gui_hover(int x, int y, int w, int h);

/* ---- ファイル ---- */
/* ファイルへ書き出す (保護ファイル不可)。0 = 成功。 */
int gui_file_write(const char *name, const void *data, size_t len);
/* suffix に一致する index 番目のファイルを得る。
 * 0 = 見つかった、-1 = もう無い/失敗。 */
int gui_file_list(const char *suffix, uint32_t index,
                  gui_file_ent *out);
/* ファイルの中身を読む。戻り値は読んだ長さ (cap より
 * 大きいファイルは cap まで)。失敗は負。 */
long gui_file_read(const char *name, void *buf, size_t cap);

/* ---- 画像・壁紙 (シェル側で解釈・保存する) ---- */
/* BMP をサーフェスへ描く。0 = 成功。 */
int gui_draw_image(gui_image *req);
/* 画像を壁紙にする。0 = 成功、-1 = 24bit BMP でない。 */
int gui_set_wallpaper(const char *name);

/* ---- 音声・通知 (状態はシェル保持) ---- */
/* 音声の操作と状態取得。0 = 成功。 */
int gui_audio(gui_audio_io *a);
/* 通知履歴の取得と消去。0 = 成功。 */
int gui_notif(gui_notif_io *n);

/* ---- ファイル管理 (操作の実行はシェル保持) ---- */
/* ファイル管理の操作と一覧取得。0 = 成功、負はエラー
 * 番号 (-13 = 保護ファイル)。 */
int gui_files(gui_files_io *a);

/* ---- 日本語入力・クリップボード (状態はシェル保持) ---- */
/* IME の操作と状態取得。0 = 成功。 */
int gui_ime(gui_ime_io *a);
/* クリップボードの読み取り。戻り値は長さ (失敗は負)。 */
long gui_textclip_get(char *buf, size_t cap);
/* クリップボードへ置く。note は通知指定。0 = 成功。 */
int gui_textclip_set(const char *text, size_t len, uint32_t note);

/* ---- ストア (カタログ・導入・設定はシェル保持) ---- */
/* ストアの操作と状態取得。0 = 成功。 */
int gui_store(gui_store_io *a);

/* ---- メール (実体・設定・ネットワークはシェル保持) ---- */
/* メールの操作と状態取得。0 = 成功。 */
int gui_mail(gui_mail_io *a);

/* ---- 設定 (状態・権限判定・秘密はシェル保持) ---- */
/* 設定の状態取得と操作の委譲。0 = 成功。 */
int gui_settings(gui_settings_io *a);

int gui_browser(gui_browser_io *a);

/* ---- 端末 (グリッド・シェル状態はシェル保持) ---- */
/* 端末の状態取得・キー転送・可視グリッドの描画。0 = 成功。 */
int gui_terminal(gui_terminal_io *a);
int gui_installer(gui_installer_io *a);
int gui_policy(gui_policy_io *a);
int gui_taskmgr(gui_taskmgr_io *a);
int gui_auditview(gui_auditview_io *a);
int gui_diskmgmt(gui_diskmgmt_io *a);
int gui_devmgr(gui_devmgr_io *a);
int gui_perfmon(gui_perfmon_io *a);
int gui_prismsec(gui_prismsec_io *a);
int gui_backup(gui_backup_io *a);
int gui_prismv(gui_prismv_io *a);
int gui_archive(gui_archive_io *a);
int gui_apiclient(gui_apiclient_io *a);
int gui_startup(gui_startup_io *a);
int gui_uninstaller(gui_uninstaller_io *a);
int gui_diskusage(gui_diskusage_io *a);
int gui_filesearch(gui_filesearch_io *a);
int gui_dupfinder(gui_dupfinder_io *a);
int gui_shredder(gui_shredder_io *a);
int gui_sysinfo(gui_sysinfo_io *a);

int gui_fontmgr(gui_fontmgr_io *a);

int gui_scheduler(gui_scheduler_io *a);

int gui_cliphist(gui_cliphist_io *a);

int gui_vault(gui_vault_io *a);

int gui_pwgen(gui_pwgen_io *a);

int gui_filecrypt(gui_filecrypt_io *a);

int gui_totpapp(gui_totpapp_io *a);

int gui_certmgr(gui_certmgr_io *a);

int gui_firewall(gui_firewall_io *a);

int gui_seccheck(gui_seccheck_io *a);

int gui_usbkey(gui_usbkey_io *a);

int gui_auditreport(gui_auditreport_io *a);

int gui_secnotes(gui_secnotes_io *a);

int gui_vnc(gui_vnc_io *a);

int gui_ftp(gui_ftp_io *a);

int gui_speed(gui_speed_io *a);

int gui_portscan(gui_portscan_io *a);

int gui_dnslook(gui_dnslook_io *a);

int gui_wol(gui_wol_io *a);

int gui_share(gui_share_io *a);

int gui_traffic(gui_traffic_io *a);

int gui_download(gui_download_io *a);

int gui_connlist(gui_connlist_io *a);

int gui_screc(gui_screc_io *a);
int gui_shotedit(gui_shotedit_io *a);
/* アクセシビリティ委譲。0 = 成功。 */
int gui_a11y(gui_a11y_io *a);

/* ---- 録音・カメラ・動画 (状態はシェル保持) ---- */
/* レコーダーの操作と状態取得。0 = 成功。 */
int gui_recorder(gui_recorder_io *a);
/* カメラの操作と状態取得、フレーム描画。0 = 成功。 */
int gui_camera(gui_camera_io *a);
/* 動画の操作と状態取得、フレーム描画。0 = 成功。 */
int gui_video(gui_video_io *a);

/* ---- 時計サービス (シェル保持) ---- */
int gui_alarm_get(gui_alarm *a);
int gui_alarm_set(const gui_alarm *a);
int gui_timer_watch(uint64_t deadline_epoch);

/* ---- 小物 ---- */
size_t g_strlen(const char *s);
void g_strcpy(char *dst, const char *src);
char *g_strcat(char *dst, const char *src);
/* 10 進で dst へ追加し、書き込み位置を返す。 */
char *g_append_u32(char *dst, uint32_t v);
char *g_append_2digit(char *dst, uint32_t v); /* ゼロ埋め 2 桁 */
int g_weekday(int year, int month, int day);  /* 0 = 日曜 */
int g_days_in_month(int year, int month);
void *g_memset(void *dst, int v, size_t n);
void *g_memcpy(void *dst, const void *src, size_t n);

#endif /* PRISM_GUILIB_H */
