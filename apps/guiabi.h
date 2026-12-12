/* PrismOS — 分離アプリ (GUI セッション) の ABI
 *
 * このヘッダはゲスト側 (apps/) 専用。カーネル側の定義は
 * shell/compat.h の COMPAT_SYS_GUI_* / GUI_* と一致させる
 * こと (こちらが「線の上の形式」)。
 *
 * 呼び出しは int $0x80、番号は rax、引数は rdi/rsi/rdx/
 * r10/r8/r9。アプリはリング 3 で自分のページテーブル上で
 * 動き、サーフェス (GUI_SURFACE_VA) とメールボックス
 * (GUI_MAILBOX_VA) だけをシェルと共有する。
 */
#ifndef PRISM_GUIABI_H
#define PRISM_GUIABI_H

#include <stddef.h>
#include <stdint.h>

/* 互換層と共通の基本呼び出し (抜粋)。 */
#define SYS_EXIT 0
#define SYS_WRITE 1
#define SYS_FB_INFO 9   /* (ptr {u32 w, u32 h}) -> 0 */
#define SYS_FB_FILL 10  /* (x, y, w, h, color=r8) */
#define SYS_FB_BLIT 11  /* (x, y, w, h, ptr=r8: u32[]) */
#define SYS_FB_TEXT 12  /* (x, y, ptr str, color=r10) */
#define SYS_FB_FLUSH 13 /* () -> 0 */

/* GUI セッション専用。 */
#define SYS_GUI_WAIT 19        /* () -> 1 (イベントあり) */
#define SYS_GUI_TIME 20        /* (ptr gui_time) -> 0 */
#define SYS_GUI_TEXT_AA 21     /* (x, y, ptr str, fg=r10,
                                * bg=r8 (-1 = 透明), px=r9) -> 幅 */
#define SYS_GUI_TEXT_AA_W 22   /* (ptr str, px=r9) -> 幅 */
/* TEXT_AA / TEXT_AA_W の px の最上位ビットは太字指定。
 * 残りのビットがピクセル寸法 (1..128)。 */
#define GUI_TEXT_AA_BOLD (1u << 31)
#define SYS_GUI_THEME 23       /* (ptr gui_theme) -> 0 */
#define SYS_GUI_LOG 24         /* (ptr str) -> 0 */
#define SYS_GUI_FILL_ROUND 25  /* (x, y, w, h, r=r8, color=r9) */
#define SYS_GUI_STROKE_ROUND 26 /* (x, y, w, h, r=r8, color=r9) */
#define SYS_GUI_ALARM 27       /* (ptr gui_alarm, set=rsi) */
#define SYS_GUI_TIMER_WATCH 28 /* (deadline epoch=rdi, 0=解除) */
#define SYS_GUI_FILE_WRITE 29  /* (ptr name, ptr data, len) -> 0 */
#define SYS_GUI_FILE_LIST 31   /* (ptr gui_file_ent) -> 0/-2 */
#define SYS_GUI_FILE_READ 32   /* (ptr name, ptr buf, cap)
                                * -> 読んだ長さ / 負は失敗 */
#define SYS_GUI_DRAW_IMAGE 33  /* (ptr gui_image) -> 0/-22 */
#define SYS_GUI_SET_WALLPAPER 34 /* (ptr name) -> 0/-22 */
#define SYS_GUI_AUDIO 35       /* (ptr gui_audio) -> 0/-22 */
#define SYS_GUI_NOTIF 36       /* (ptr gui_notif) -> 0/-22 */
#define SYS_GUI_RECORDER 38    /* (ptr gui_recorder) -> 0/-22 */
#define SYS_GUI_CAMERA 39      /* (ptr gui_camera) -> 0/-22 */
#define SYS_GUI_VIDEO 40       /* (ptr gui_video) -> 0/-22 */
#define SYS_GUI_LINE 41        /* (x0, y0, x1, y1, color=r8)
                                * -> 0 (直線をサーフェスへ描く) */
#define SYS_GUI_FILES 42       /* (ptr gui_files_io)
                                * -> 0/-22/-13 */
#define SYS_GUI_IME 43         /* (ptr gui_ime_io) -> 0/-22 */
#define SYS_GUI_TEXTCLIP 44    /* (ptr gui_textclip_io)
                                * -> 0/-22 */
#define SYS_GUI_STORE 45       /* (ptr gui_store_io)
                                * -> 0/-22 */
#define SYS_GUI_MAIL 46        /* (ptr gui_mail_io)
                                * -> 0/-22 */
#define SYS_GUI_SETTINGS 47    /* (ptr gui_settings_io)
                                * -> 0/-22 */
#define SYS_GUI_BROWSER 48     /* (ptr gui_browser_io)
                                * -> 0/-22 */
#define SYS_GUI_TERMINAL 49    /* (ptr gui_terminal_io)
                                * -> 0/-22 */
/* アプリ分離の第 15 バッチ (インストーラ、遠隔描画)。
 * ディスクへの副作用とステップ判定はすべてシェル側。
 * インストールの実行はターン終了後にシェル側が行う。 */
#define SYS_GUI_INSTALLER 50   /* (ptr gui_installer_io)
                                * -> 0/-22 */
/* 110 本プログラム第 1 弾 (ポリシーエディター、遠隔描画)。
 * 値・保存・権限判定はすべてシェル側。 */
#define SYS_GUI_POLICY 51      /* (ptr gui_policy_io)
                                * -> 0/-22 */
/* 110 本プログラム第 2 弾 (タスクマネージャー、遠隔描画)。
 * セッション台帳・実測値・終了の実行はすべてシェル側。 */
#define SYS_GUI_TASKMGR 52     /* (ptr gui_taskmgr_io)
                                * -> 0/-22 */
/* 110 本プログラム第 3 弾 (監査ログビューアー、遠隔描画)。
 * ログ本体・連鎖検証・権限判定はすべてシェル側。 */
#define SYS_GUI_AUDITVIEW 53   /* (ptr gui_auditview_io)
                                * -> 0/-22 */

#define GUI_MAILBOX_VA 0x0000600000000000ULL
#define GUI_SURFACE_VA 0x0000600000100000ULL

/* イベント種別。 */
#define GUI_EV_NONE 0
#define GUI_EV_INIT 1
#define GUI_EV_KEY 2
#define GUI_EV_CLICK 3
#define GUI_EV_MOVE 4
#define GUI_EV_TICK 5
#define GUI_EV_RESIZE 6
#define GUI_EV_REDRAW 7
#define GUI_EV_CRASH 8

typedef struct {
    uint32_t type;
    uint32_t code; /* KEY: キーコード / MOUSE: ボタン状態 */
    int32_t x;     /* 内容相対 (マウス) */
    int32_t y;
    uint32_t w; /* RESIZE: 新しいサーフェス寸法 */
    uint32_t h;
} gui_event;

typedef struct {
    uint32_t year;
    uint32_t month;
    uint32_t day;
    uint32_t hour;
    uint32_t minute;
    uint32_t second;
    uint64_t epoch;
} gui_time;

typedef struct {
    uint32_t text;
    uint32_t window_bg;
    uint32_t accent;
    uint32_t title_bg;
    uint32_t dim;
    uint32_t border;
    uint32_t hover;
    uint32_t card;
    uint32_t language; /* 0 = 英語、1 = 日本語 */
    uint32_t cell_w;
    uint32_t cell_h;
    uint32_t aa_body_px;
    uint32_t surf_w;
    uint32_t surf_h;
    int32_t mouse_x; /* 内容相対 */
    int32_t mouse_y;
} gui_theme;

typedef struct {
    uint32_t hour;
    uint32_t minute;
    uint32_t on;
} gui_alarm;

/* FILE_LIST: suffix に一致する index 番目のファイル。 */
typedef struct {
    char suffix[16]; /* in */
    uint32_t index;  /* in */
    char name[64];   /* out */
    uint32_t size;   /* out */
} gui_file_ent;

/* DRAW_IMAGE: BMP を回転してから切り出して描く。
 * dw か dh が 0 なら描かず寸法だけが返る。 */
typedef struct {
    char name[64]; /* in */
    int32_t dx;    /* in */
    int32_t dy;    /* in */
    uint32_t dw;   /* in */
    uint32_t dh;   /* in */
    int32_t sx;    /* in */
    int32_t sy;    /* in */
    uint32_t sw;   /* in */
    uint32_t sh;   /* in */
    uint32_t rot;  /* in: 0..3 (90 度単位、時計回り) */
    uint32_t img_w; /* out */
    uint32_t img_h; /* out */
} gui_image;

/* AUDIO の操作番号。 */
#define GUI_AUDIO_GET_STATE 0
#define GUI_AUDIO_PLAY 1
#define GUI_AUDIO_STOP 2
#define GUI_AUDIO_PAUSE 3
#define GUI_AUDIO_VOLUME 4

/* AUDIO: 操作のたびに最新状態が戻る。 */
typedef struct {
    uint32_t op;    /* in */
    int32_t delta;  /* in: VOLUME のとき */
    char name[64];  /* in: PLAY のとき */
    uint32_t play_state; /* out: 0 停止, 1 再生中, 2 一時停止 */
    int32_t state;  /* out: 0 通常, 1 再生済み, -1 失敗,
                     * -2 デバイスなし */
    uint32_t has_device; /* out */
    uint32_t checked;    /* out */
    uint32_t volume;     /* out: 0..100 */
    uint32_t rate;       /* out */
    uint32_t total;      /* out: 総サンプル数 */
    uint32_t played;     /* out: 再生済みサンプル数 */
    char track[64];      /* out */
} gui_audio_io;

/* NOTIF の操作番号。 */
#define GUI_NOTIF_COUNT 0
#define GUI_NOTIF_GET 1 /* index は新しい順 (0 = 最新) */
#define GUI_NOTIF_CLEAR 2

/* NOTIF: 通知履歴 (シェル保持) の読み取りと消去。 */
typedef struct {
    uint32_t op;    /* in */
    uint32_t index; /* in: GET のとき */
    uint32_t count; /* out */
    char time[8];   /* out: "HH:MM" */
    char text[64];  /* out */
} gui_notif_io;

/* RECORDER の操作番号。 */
#define GUI_RECORDER_GET_STATE 0
#define GUI_RECORDER_RECORD 1 /* secs 秒録音して保存 */
#define GUI_RECORDER_PLAY 2   /* name を再生 */
#define GUI_RECORDER_STOP 3
#define GUI_RECORDER_DELETE 4 /* name を削除 */

/* RECORDER: 録音デバイスと再生状態と状態欄はシェル保持。
 * 操作のたびに最新状態が戻る。 */
typedef struct {
    uint32_t op;    /* in */
    uint32_t secs;  /* in: RECORD のとき (1..3) */
    char name[64];  /* in: PLAY / DELETE、out: RECORD 保存名 */
    uint32_t has_device; /* out */
    uint32_t playing;    /* out */
    int32_t result; /* out: RECORD の結果 (0 保存、1 デバイス
                     * なし、2 採取失敗、3 保存失敗、他は -1) */
    char status[96]; /* out: 状態欄の文 (シェル保持) */
} gui_recorder_io;

/* CAMERA の操作番号。 */
#define GUI_CAMERA_GET_STATE 0
#define GUI_CAMERA_START 1
#define GUI_CAMERA_STOP 2
#define GUI_CAMERA_SET_FORMAT 3 /* delta 方向へ形式切替 */
#define GUI_CAMERA_CAPTURE 4
#define GUI_CAMERA_DRAW_FRAME 5 /* 現在フレームを描く */

/* CAMERA: デバイスとフレームと状態欄はシェル保持。
 * DRAW_FRAME は (dx, dy, dw, dh) へ現在のフレームを
 * 描き、描けたら frame_drawn が 1 になる。 */
typedef struct {
    uint32_t op;    /* in */
    int32_t delta;  /* in: SET_FORMAT のとき */
    int32_t dx;     /* in: DRAW_FRAME のとき */
    int32_t dy;     /* in: DRAW_FRAME のとき */
    uint32_t dw;    /* in: DRAW_FRAME のとき */
    uint32_t dh;    /* in: DRAW_FRAME のとき */
    uint32_t present;    /* out */
    uint32_t streaming;  /* out */
    uint32_t have_frame; /* out */
    uint32_t fmt_count;  /* out */
    uint32_t fmt_idx;    /* out */
    uint32_t fmt_w;      /* out */
    uint32_t fmt_h;      /* out */
    uint32_t fmt_mjpeg;  /* out */
    uint32_t frame_drawn; /* out */
    char status[96];      /* out: 状態欄の文 (シェル保持) */
} gui_camera_io;

/* VIDEO の操作番号。 */
#define GUI_VIDEO_GET_STATE 0
#define GUI_VIDEO_PLAY_PAUSE 1
#define GUI_VIDEO_SEEK_REL 2 /* delta フレーム前後 */
#define GUI_VIDEO_SEEK_TO 3  /* frame へ移動 */
#define GUI_VIDEO_RESTART 4
#define GUI_VIDEO_VOLUME 5   /* delta だけ音量変更 */
#define GUI_VIDEO_DRAW_FRAME 6 /* 現在フレームを描く */

/* VIDEO: フレーム列とデコードと再生状態はシェル保持。
 * DRAW_FRAME は PV1 の現在フレームを (dx, dy, dw, dh)
 * へ描く。dw か dh が 0 なら描かず寸法だけが返る。
 * BMP 列では decode_ok が 0 になるので DRAW_IMAGE で
 * 描くこと。 */
typedef struct {
    uint32_t op;    /* in */
    int32_t delta;  /* in: SEEK_REL / VOLUME のとき */
    uint32_t frame; /* in: SEEK_TO、out: 現在フレーム */
    int32_t dx;     /* in: DRAW_FRAME のとき */
    int32_t dy;     /* in: DRAW_FRAME のとき */
    uint32_t dw;    /* in: DRAW_FRAME のとき */
    uint32_t dh;    /* in: DRAW_FRAME のとき */
    uint32_t frame_count; /* out */
    uint32_t playing;     /* out */
    uint32_t is_pv1;      /* out */
    uint32_t volume;      /* out */
    uint32_t img_w;       /* out */
    uint32_t img_h;       /* out */
    uint32_t loaded;      /* out: 現在フレームをデコード
                           * できたか */
    uint32_t decode_ok;   /* out */
    char name[64];        /* out: 現在フレームのファイル名 */
} gui_video_io;

/* FILES の操作番号。 */
#define GUI_FILES_GET_STATE 0
#define GUI_FILES_GET_ENTRY 1
#define GUI_FILES_READ 2
#define GUI_FILES_CREATE 3
#define GUI_FILES_MKDIR 4
#define GUI_FILES_RENAME 5
#define GUI_FILES_COPY 6
#define GUI_FILES_TRASH 7
#define GUI_FILES_RESTORE 8
#define GUI_FILES_DELETE 9
#define GUI_FILES_EMPTY_TRASH 10
#define GUI_FILES_DELETE_DIR 11
#define GUI_FILES_RUN_APP 12
#define GUI_FILES_READ_RAW 13 /* 無変換の読み取り */

/* FILES: 一覧・並べ替え・選択・描画はゲスト側、副作用の
 * ある操作の実行と表示用の中身の変換はシェル側。名前を
 * 取る操作はシェル側で保護ファイル検査を通る (保護対象
 * は呼び出し自体が -13 で拒否される)。 */
typedef struct {
    uint32_t op;    /* in */
    uint32_t index; /* in: GET_ENTRY の VFS 並び順 */
    uint64_t buf;   /* in: READ のバッファ */
    uint32_t cap;   /* in: READ の容量 */
    uint32_t result; /* out: 0 = 成功、1 = 対象なし/失敗 */
    uint32_t count;  /* out: VFS のファイル総数 */
    uint64_t size;   /* out: GET_ENTRY の大きさ */
    uint32_t mtime;  /* out: GET_ENTRY の更新時刻 (epoch) */
    uint64_t now_ticks; /* out: GET_STATE */
    uint32_t ticks_per_sec; /* out: GET_STATE */
    uint32_t dblclick_ms;   /* out: GET_STATE */
    int32_t tz_offset;      /* out: GET_STATE (分) */
    uint32_t len;    /* out: READ で写した長さ */
    uint64_t total;  /* out: READ の変換後の全長 */
    char name[64];   /* in/out */
    char name2[64];  /* in: RENAME/COPY の行き先 */
} gui_files_io;

/* IME の操作番号。 */
#define GUI_IME_QUERY 0
#define GUI_IME_FEED 1   /* キー 1 つを入力する */
#define GUI_IME_TOGGLE 2 /* オン/オフ (通知はシェル側) */
#define GUI_IME_CANCEL 3 /* 変換中なら取り消す */
#define GUI_IME_SELECT 4 /* 候補を番号で選ぶ (クリック用) */

/* IME: 変換エンジンと状態はシェル保持 (内蔵アプリと
 * 共有の 1 つ)。FEED でキーを渡すと、消費したかどうか
 * と確定文字列と表示状態 (候補一覧を含む) が戻る。
 * 候補の表示と選択はこのゲストのウィンドウ内で行う。 */
#define GUI_IME_CAND_MAX 5
typedef struct {
    uint32_t op;    /* in */
    int32_t c;      /* in: FEED のキーコード */
    uint32_t index; /* in: SELECT の候補番号 */
    uint32_t consumed; /* out */
    uint32_t on;       /* out */
    uint32_t active;   /* out */
    uint32_t cand_count; /* out */
    uint32_t cand_index; /* out */
    char commit[192];  /* out: 確定文字列 (無ければ空) */
    char display[176]; /* out: 表示中の文字列 */
    char cand[GUI_IME_CAND_MAX][64]; /* out: 候補 */
} gui_ime_io;

/* TEXTCLIP の操作番号。 */
#define GUI_TEXTCLIP_GET 0
#define GUI_TEXTCLIP_SET 1

/* TEXTCLIP: クリップボード本体はシェル保持 (内蔵
 * アプリと共有)。SET の note: 1 = 行コピーの通知、
 * 2 = 行切り取りの通知をシェル側が出す。 */
#define GUI_TEXTCLIP_MAX 1023
typedef struct {
    uint32_t op;   /* in */
    uint32_t note; /* in: SET のとき */
    uint32_t len;  /* out: GET の長さ */
    char text[GUI_TEXTCLIP_MAX + 1]; /* in/out */
} gui_textclip_io;

/* STORE の操作番号。 */
#define GUI_STORE_GATE 0        /* 入口ゲート検査 */
#define GUI_STORE_GET_CATALOG 1 /* カタログ状態の取得 */
#define GUI_STORE_REFRESH 2     /* カタログ取得 (通信) */
#define GUI_STORE_INSTALL 3     /* index を導入 */
#define GUI_STORE_UNINSTALL 4   /* index を削除 */
#define GUI_STORE_SERVER_GET 5  /* サーバー設定を読む */
#define GUI_STORE_SERVER_SAVE 6 /* サーバー設定を保存 */
#define GUI_STORE_APP_LIST 7    /* 標準アプリ 1 件 */
#define GUI_STORE_APP_TOGGLE 8  /* 標準アプリの着脱 */

/* STORE: カタログ本体・導入状態・サーバー設定・標準
 * アプリの着脱状態はシェル保持 (カタログ取得の通信、
 * パッケージの署名検証と導入、削除、設定保存の管理者
 * 判定、ゲストアカウントの拒否はすべてシェル側)。
 * 操作のたびに最新状態が戻る。app_state: 0 = シス
 * テム (着脱不可)、1 = 導入済み、2 = 取り外し済み。 */
#define GUI_STORE_MAX 16
typedef struct {
    uint32_t op;    /* in */
    uint32_t index; /* in: INSTALL / UNINSTALL /
                     * APP_LIST / APP_TOGGLE */
    uint32_t refused; /* out: ゲストアカウントで拒否 */
    uint32_t count;   /* out: カタログ件数 */
    uint32_t configured; /* out: SERVER_GET */
    uint32_t saved;   /* out: SERVER_SAVE */
    uint32_t app_count;  /* out: APP_LIST */
    uint32_t app_state;  /* out: APP_LIST / APP_TOGGLE */
    uint32_t close_pending; /* out: APP_TOGGLE */
    char status[96];  /* out: 状態欄の文 */
    char host[64];    /* in/out: SERVER_GET / SAVE */
    char port[8];     /* in/out: SERVER_GET / SAVE */
    char base[64];    /* in/out: SERVER_GET / SAVE */
    char app_name[32]; /* out: APP_LIST / APP_TOGGLE */
    char names[GUI_STORE_MAX][32];  /* out */
    char vers[GUI_STORE_MAX][16];   /* out */
    uint8_t installed[GUI_STORE_MAX]; /* out */
} gui_store_io;

/* MAIL の操作番号。 */
#define GUI_MAIL_GET_STATE 0  /* 設定状態とフォルダ一覧 */
#define GUI_MAIL_LIST 1       /* 一覧を再構築して件数 */
#define GUI_MAIL_GET_ENTRY 2  /* 一覧 1 件の見出し */
#define GUI_MAIL_GET_VIEW 3   /* 閲覧用テキスト (buf) */
#define GUI_MAIL_GET_PREVIEW 4 /* プレビュー (見出し+本文) */
#define GUI_MAIL_RECEIVE 5    /* 受信 (通信はシェル側) */
#define GUI_MAIL_SEND 6       /* 送信 (通信はシェル側) */
#define GUI_MAIL_REPLY 7      /* 返信/転送の作成データを用意 */
#define GUI_MAIL_MOVE 8       /* フォルダへ移動 */
#define GUI_MAIL_DELETE 9     /* ゴミ箱へ移動 / 削除 */
#define GUI_MAIL_SETUP_GET 10 /* 設定フォームの値 */
#define GUI_MAIL_SETUP_SAVE 11 /* 設定フォームの保存 */
#define GUI_MAIL_SETUP_CANCEL 12 /* 設定フォームを閉じる */

/* MAIL: メッセージ実体・フォルダ対応表・設定
 * (mail.conf)・ネットワーク接続はシェル保持。操作の
 * たびに最新状態が戻る。status は内蔵版の状態欄と
 * 同じ文。一覧位置 (index) を取る操作は folder と
 * filter でシェル側の一覧を再構築してから位置を
 * 解決する。GET_VIEW / GET_PREVIEW / REPLY は表示用
 * テキストを buf へ書き、SEND は本文を buf から読む。
 * 設定フォーム: SETUP_GET ではパスワードは返らず、
 * 保存済みかどうか (pass_stored) だけが返る。
 * SETUP_SAVE で s_pass が空なら保存済みパスワードを
 * 保持する。tls は bit0 = SMTP、bit1 = POP3、
 * bit2 = IMAP。 */
#define GUI_MAIL_FOLDERS 8
#define GUI_MAIL_TEXT_MAX (16384 + 512)
#define GUI_MAIL_BODY_MAX 4095
typedef struct {
    uint32_t op;    /* in */
    uint32_t index; /* in: 一覧位置 */
    uint32_t forward; /* in: REPLY で 1 なら転送 */
    uint32_t count;   /* out */
    uint32_t configured; /* out */
    uint32_t setup_mode; /* out */
    uint32_t sent;    /* out: SEND */
    uint32_t saved;   /* out: SETUP_SAVE */
    uint32_t pass_stored; /* out: SETUP_GET */
    uint32_t tls;     /* in/out: SETUP */
    uint32_t field;   /* out: REPLY の初期フィールド */
    uint64_t buf;     /* in: テキストの受け渡し先 */
    uint32_t cap;     /* in: buf の容量 */
    uint32_t len;     /* out/in: 書いた長さ / SEND 本文 */
    uint32_t total;   /* out: テキストの全長 */
    char status[96];  /* out: 状態欄の文 */
    char folder[24];  /* in/out */
    char filter[48];  /* in: LIST の絞り込み */
    char name[64];    /* out: GET_VIEW のファイル名、
                       * in: MOVE の移動先フォルダ */
    char from[160];   /* out */
    char subject[192]; /* out / in: SEND の件名 */
    char date[64];    /* out */
    char to[96];      /* out: REPLY / in: SEND の宛先 */
    char attach[32];  /* in: SEND の添付ファイル名 */
    char folders[GUI_MAIL_FOLDERS][24]; /* out */
    /* 設定フォーム (SETUP_GET は out、SETUP_SAVE は in)。 */
    char s_from[96];
    char s_smtp_host[64];
    char s_smtp_port[8];
    char s_pop3_host[64];
    char s_pop3_port[8];
    char s_imap_host[64];
    char s_imap_port[8];
    char s_user[64];
    char s_pass[64];  /* in: SETUP_SAVE の新しいパスワード */
} gui_mail_io;

/* SETTINGS の操作番号 (shell/compat.h と一致)。 */
#define GUI_SETTINGS_GET_VIEW 0 /* 描画用スナップショット */
#define GUI_SETTINGS_KEY 1      /* キー 1 つ (シェル側で処理) */
#define GUI_SETTINGS_CLICK_CARD 2 /* カード (id, sub) */
#define GUI_SETTINGS_CLICK_SIDEBAR 3 /* id: -1=検索 0..7=ページ */
#define GUI_SETTINGS_CLICK_PINBTN 4  /* id: 0=確認 1=中止 */
#define GUI_SETTINGS_CLICK_ADMTAB 5  /* id: 管理の分類 0..4 */

/* SETTINGS: すべての設定状態と権限判定はシェル保持。
 * GET_VIEW が描画に必要な状態一式を返し、KEY / CLICK
 * は内蔵版のキー処理・クリック変換をシェル側で実行
 * する。秘密情報は長さだけが返る。レイアウトは
 * shell/compat.h の compat_gui_settings と一致。 */
#define GUI_SETTINGS_USERS 24
#define GUI_SETTINGS_SCAN 16
#define GUI_SETTINGS_SAVED 8
#define GUI_SETTINGS_SNAPS 4
#define GUI_SETTINGS_DRV 16
#define GUI_SETTINGS_FW 16
#define GUI_SETTINGS_AUDIT_LINES 32
typedef struct {
    uint32_t op;    /* in */
    uint32_t code;  /* in: KEY のキーコード */
    int32_t id;     /* in: CLICK の対象 id */
    int32_t sub;    /* in: CLICK の sub (色チップ等) */
    uint32_t content_h; /* in: GET_VIEW の前回内容高 */
    uint32_t exit_req;  /* out: KEY(Esc) で終了を促す */
    uint32_t page;      /* out: 現在のページ 0..7 */
    uint32_t is_admin;  /* out */
    uint32_t is_guest;  /* out */
    uint32_t saved;     /* out: 設定の保存状態 */
    uint32_t save_failed; /* out */
    uint32_t wp_custom_ok; /* out: カスタム壁紙が読める */
    uint32_t scroll;    /* out: ページのスクロール量 */
    uint32_t view_h;    /* out: カード列の表示高 */
    char user_name[24]; /* out: ログイン中の名前 */
    char prism_version[16]; /* out */
    /* desk_settings の写し (描画に要る分)。 */
    uint32_t accent_rgb;
    uint32_t taskbar_side;
    uint32_t taskbar_top;
    uint32_t taskbar_center;
    uint32_t dark_mode;
    uint32_t wallpaper_image;
    char wallpaper_file[64];
    uint32_t dock_show;
    uint32_t dock_pos;
    uint32_t dock_size;
    uint32_t dock_autohide;
    uint32_t language;
    uint32_t kbd_layout;
    uint32_t high_contrast;
    uint32_t text_scale;
    uint32_t osk;
    uint32_t narrator;
    uint32_t mouse_speed;
    uint32_t key_repeat;
    uint32_t dblclick_ms;
    uint32_t ui_motion;
    int32_t tz_offset;
    uint32_t update_channel;
    uint32_t auto_security;
    char update_host[64];
    char update_path[128];
    uint32_t net_static;
    /* desk_settings のセキュリティ項目 (保存済みの値。
     * セキュリティページの仮値とは別に返す)。 */
    uint32_t ds_usb_media;
    uint32_t ds_pin_min_len;
    uint32_t ds_pin_require_digit;
    uint32_t fb_w; /* out: 画面解像度 (見た目ページ用) */
    uint32_t fb_h;
    uint8_t binds[27]; /* out: ショートカット割り当て */
    /* ショートカットページ。 */
    uint32_t bind_selected;
    uint32_t bind_capture;
    /* アカウントページ。pin1_len / pin2_len は長さのみ。 */
    uint32_t acct_mode; /* 0=一覧 1=追加 2=PIN変更 3=削除
                         * 4=TOTP表示 */
    uint32_t acct_selected;
    uint32_t acct_field;
    char acct_name[24];
    uint32_t pin1_len;
    uint32_t pin2_len;
    uint32_t acct_role_admin;
    char acct_target[24];
    char acct_status[128];
    char acct_totp_secret[32]; /* 表示モードのときだけ */
    uint32_t acct_admin_totp;  /* admin 行の TOTP 状態 */
    uint32_t user_count;
    char user_names[GUI_SETTINGS_USERS][24];
    uint8_t user_is_admin[GUI_SETTINGS_USERS];
    uint8_t user_totp[GUI_SETTINGS_USERS];
    /* セキュリティページ (仮値と状態)。 */
    uint32_t sec_selected;
    uint32_t sec_usb;
    uint32_t sec_pin_min;
    uint32_t sec_pin_digit;
    uint32_t sec_lock_attempts;
    uint32_t sec_lock_seconds;
    uint32_t sec_dirty;
    char sec_status[128];
    uint8_t desk_allowed[27];
    /* 更新ページ。 */
    uint32_t upd_selected;
    int32_t upd_check_rc;
    char upd_status[160];
    char upd_version[16];
    char upd_type[16];
    char upd_channel[16];
    uint32_t upd_has_kernel;
    uint32_t upd_interrupted; /* update.state が applying */
    uint32_t upd_snap_count;
    char upd_snaps[GUI_SETTINGS_SNAPS][32];
    /* 時計ページ。 */
    uint32_t clk_row;
    char clk_buf[24];
    char clk_status[96];
    char clk_now[24]; /* "Now (RTC)" 用に整形済み (空=読めない) */
    /* ネットワークページ。 */
    uint32_t net_row;
    uint32_t net_mode_static;
    char net_fields[4][16];
    char net_feed_fields[2][128];
    char net_status_msg[96];
    char net_cur[96]; /* net_status() の現在状態行 */
    uint32_t wifi_enabled;
    uint32_t wifi_hw;
    char wifi_state_text[96];
    uint32_t wifi_note; /* 0=なし 1=HWなし 2=オフ 3=空 */
    uint32_t scan_count;
    char scan_ssid[GUI_SETTINGS_SCAN][33];
    uint8_t scan_signal[GUI_SETTINGS_SCAN];
    uint8_t scan_secured[GUI_SETTINGS_SCAN];
    uint8_t scan_connected[GUI_SETTINGS_SCAN];
    uint8_t scan_saved[GUI_SETTINGS_SCAN];
    uint32_t other_row;
    uint32_t saved_base;
    uint32_t saved_count;
    char saved_ssid[GUI_SETTINGS_SAVED][33];
    uint8_t saved_secured[GUI_SETTINGS_SAVED];
    uint8_t saved_has_psk[GUI_SETTINGS_SAVED];
    uint8_t saved_connected[GUI_SETTINGS_SAVED];
    /* 管理ページ。pass1_len / pass2_len は長さのみ。 */
    uint32_t adm_section;
    uint32_t adm_selected;
    uint32_t adm_form; /* 0=なし 1=FDE有効化 2=FDE無効化 */
    uint32_t adm_field;
    uint32_t pass1_len;
    uint32_t pass2_len;
    char adm_status[160];
    char adm_recovery[32];
    uint32_t fde_disk;
    uint32_t fde_present;
    uint32_t fde_unlocked;
    uint32_t fde_migration; /* 0=なし 1=有効化途中 2=解除途中 */
    uint32_t adm_scroll;    /* out: 本文のスクロール量 */
    uint32_t adm_body_top;  /* out: 本文の上端 (内容相対) */
    uint32_t adm_body_h;    /* out: 本文の高さ */
    uint32_t adm_snap_count;
    char adm_snap_names[GUI_SETTINGS_SNAPS][32];
    char adm_snap_ts[GUI_SETTINGS_SNAPS][20];
    uint32_t audit_sealed;
    int32_t audit_rc;
    uint32_t audit_total;
    uint32_t audit_line_count;
    char audit_lines[GUI_SETTINGS_AUDIT_LINES][104];
    uint32_t drv_count;
    char drv_rows[GUI_SETTINGS_DRV][40];
    uint8_t drv_disabled[GUI_SETTINGS_DRV];
    uint32_t fw_count;
    uint8_t fw_rules[GUI_SETTINGS_FW][4];
    char fw_ip[16]; /* 編集中の追加ルール文字列 */
    /* PIN ダイアログ (pin_len は長さのみ)。 */
    uint32_t pin_open;
    uint32_t pin_len;
    uint32_t pin_error;
} gui_settings_io;

/* 特殊キー (デスクトップの DESK_KEY_* と同じ値)。 */
/* GUI_BROWSER の操作番号。レイアウトは shell/compat.h の
 * compat_gui_browser と一致。 */
#define GUI_BROWSER_GET_STATE 0
#define GUI_BROWSER_GET_LINES 1
#define GUI_BROWSER_KEY 2
#define GUI_BROWSER_CLICK_TAB 3
#define GUI_BROWSER_CLICK_TOOL 4
#define GUI_BROWSER_CLICK_PANEL 5
#define GUI_BROWSER_CLICK_CONTENT 6
#define GUI_BROWSER_DRAW_IMAGE 7
#define GUI_BROWSER_GET_PANEL_ROW 8
#define GUI_BROWSER_GET_CTRL 9

#define GUI_BROWSER_TABS 5
#define GUI_BROWSER_IMAGES 4
#define GUI_BROWSER_LINES_MAX (64 * 1024)
typedef struct {
    uint32_t op;    /* in */
    int32_t index;  /* in */
    int32_t sub;    /* in */
    uint32_t code;  /* in: KEY のキーコード */
    int32_t x;      /* in */
    int32_t y;      /* in */
    uint64_t buf;   /* in: GET_LINES の受け渡し先 */
    uint32_t cap;   /* in: buf の容量 */
    uint32_t len;   /* out */
    uint32_t count; /* out */
    uint32_t exit_req; /* out */
    uint32_t drawn;    /* out */
    int32_t state;
    int32_t status;
    uint32_t zoom;
    uint32_t page_bg;
    uint32_t page_fg;
    int32_t scroll;
    int32_t line_count;
    int32_t focus;
    int32_t ctrl_focus;
    int32_t link_count;
    int32_t ctrl_count;
    int32_t hist_pos;
    int32_t hist_len;
    uint32_t bmk_on;
    char url[256];
    char title[96];
    char fetch_err[64];
    uint32_t find_mode;
    int32_t find_len;
    int32_t find_last;
    char find_buf[64];
    char focus_url[168];
    int32_t tab_count;
    int32_t tab_cur;
    char tab_titles[GUI_BROWSER_TABS][96];
    char tab_urls[GUI_BROWSER_TABS][256];
    int32_t img_disp_w[GUI_BROWSER_IMAGES];
    int32_t img_disp_h[GUI_BROWSER_IMAGES];
    uint8_t img_ok[GUI_BROWSER_IMAGES];
    int32_t panel;
    int32_t panel_sel;
    int32_t panel_top;
    int32_t panel_rows;
    uint32_t clear_mask;
    char row_title[96];
    char row_url[256];
    uint32_t ctrl_button;
    char ctrl_label[48];
    char ctrl_value[96];
} gui_browser_io;

/* GUI_TERMINAL の操作番号。レイアウトは shell/compat.h の
 * compat_gui_terminal と一致。端末は遠隔描画型: シェル
 * 保持のコンソールグリッドを DRAW_VIEW でサーフェスへ
 * 描いてもらい、キーは消費判定だけをシェルへ返す。 */
#define GUI_TERMINAL_GET_VIEW 0
#define GUI_TERMINAL_KEY 1
#define GUI_TERMINAL_DRAW_VIEW 2

typedef struct {
    uint32_t op;
    uint32_t code;     /* in: KEY のキーコード */
    uint32_t consumed; /* out: KEY の消費判定 */
    int32_t cols;
    int32_t rows;
    int32_t cursor_col;
    int32_t cursor_row;
    int32_t view_offset;
    int32_t hist_count;
    uint32_t gen;
    int32_t text_scale;
} gui_terminal_io;

/* インストーラの委譲 (GUI_INSTALLER)。レイアウトは
 * compat_gui_installer (shell/compat.h) と一致させる。 */
#define GUI_INSTALLER_GET_VIEW 0
#define GUI_INSTALLER_KEY      1

typedef struct {
    uint32_t op;
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    int32_t step;
    int32_t has_disk;
    int32_t kind;
    int32_t target;
    int32_t profile;
    char model[48];
    uint32_t sectors;
    int32_t part_count;
    uint32_t part_type[4];
    int32_t part_bootable[4];
    uint32_t part_start[4];
    uint32_t part_sectors[4];
    int32_t total_files;
    int32_t minimal_files;
    int32_t progress;
    int32_t verified;
    char profile_name[16];
    char phase[64];
    char error[96];
} gui_installer_io;

/* ポリシーエディターの委譲 (GUI_POLICY)。レイアウトは
 * compat_gui_policy (shell/compat.h) と一致させる。 */
#define GUI_POLICY_GET_VIEW 0
#define GUI_POLICY_KEY      1
#define GUI_POLICY_SAVE     2
#define GUI_POLICY_ROWS     8

typedef struct {
    uint32_t op;
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    uint32_t is_admin; /* GET_VIEW (out) */
    int32_t sel;
    int32_t pin_min_len;
    int32_t pin_require_digit;
    int32_t lockout_attempts;
    int32_t lockout_seconds;
    int32_t guest_login;
    int32_t store_admin_only;
    int32_t auto_security;
    int32_t usb_media;
    uint32_t dirty;
    uint32_t saved;    /* SAVE (out) */
    char status[128];
} gui_policy_io;

/* タスクマネージャーの委譲 (GUI_TASKMGR)。レイアウトは
 * compat_gui_taskmgr (shell/compat.h) と一致させる。 */
#define GUI_TASKMGR_GET_VIEW  0
#define GUI_TASKMGR_GET_ENTRY 1
#define GUI_TASKMGR_KEY       2
#define GUI_TASKMGR_KILL      3

typedef struct {
    uint32_t op;
    uint32_t index;    /* GET_ENTRY (in) */
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    uint32_t count;    /* GET_VIEW (out) */
    int32_t sel;       /* GET_VIEW (out) */
    uint32_t killed;   /* KILL (out) */
    uint64_t uptime_sec; /* GET_VIEW (out) */
    uint64_t mem_total;  /* GET_VIEW (out) */
    uint64_t mem_used;   /* GET_VIEW (out) */
    uint64_t heap_total; /* GET_VIEW (out) */
    uint64_t heap_used;  /* GET_VIEW (out) */
    int32_t app_id;      /* GET_ENTRY (out) */
    uint32_t is_self;    /* GET_ENTRY (out) */
    uint32_t surf_w;     /* GET_ENTRY (out) */
    uint32_t surf_h;     /* GET_ENTRY (out) */
    uint64_t surf_bytes; /* GET_ENTRY (out) */
    char name[32];       /* GET_ENTRY (out) */
    char status[128];    /* GET_VIEW / KILL (out) */
} gui_taskmgr_io;

/* 監査ログビューアーの委譲 (GUI_AUDITVIEW)。レイアウトは
 * compat_gui_auditview (shell/compat.h) と一致させる。
 * ログ本体 (audit.log) とハッシュチェーン検証はシェル側
 * に残り、ゲストは解析済みの 1 件分を受け取るだけ。 */
#define GUI_AUDITVIEW_GET_VIEW  0
#define GUI_AUDITVIEW_GET_ENTRY 1
#define GUI_AUDITVIEW_KEY       2
#define GUI_AUDITVIEW_VERIFY    3

typedef struct {
    uint32_t op;
    uint32_t index;    /* GET_ENTRY (in): 0 = 最古 */
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    uint32_t sealed;   /* GET_VIEW (out): 復号前で読めない */
    int32_t verify_rc; /* GET_VIEW / VERIFY (out):
                        * audit_verify の戻り値 */
    uint32_t total;    /* GET_VIEW (out): 件数 */
    int32_t bad_seq;   /* GET_VIEW (out): 最初に壊れた seq */
    int32_t sel;       /* GET_VIEW (out): 選択位置 */
    uint32_t seq;      /* GET_ENTRY (out) */
    char time[20];     /* GET_ENTRY (out) */
    char event[25];    /* GET_ENTRY (out) */
    char detail[49];   /* GET_ENTRY (out) */
    char hash[17];     /* GET_ENTRY (out): hash の先頭 16 桁 */
    char status[128];  /* GET_VIEW / VERIFY (out) */
} gui_auditview_io;

#define KEY_F1 0x81
#define KEY_F2 0x82
#define KEY_F3 0x83
#define KEY_F4 0x84
#define KEY_F5 0x85
#define KEY_F6 0x86
#define KEY_F7 0x87
#define KEY_F8 0x88
#define KEY_F9 0x89
#define KEY_F10 0x8A
#define KEY_F11 0x8B
#define KEY_F12 0x8C
#define KEY_UP 0x90
#define KEY_DOWN 0x91
#define KEY_RIGHT 0x92
#define KEY_LEFT 0x93
#define KEY_PGUP 0x94
#define KEY_PGDN 0x95

#endif /* PRISM_GUIABI_H */
