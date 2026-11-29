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

/* 特殊キー (デスクトップの DESK_KEY_* と同じ値)。 */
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
