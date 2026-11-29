/* PrismOS — 互換レイヤー (他の OS 向けの実行ファイルを動かす)
 *
 * 対象は 64 ビット ELF 実行ファイル (ET_EXEC / ET_DYN)。
 * ローダーはヘッダとプログラムヘッダを解析し、PT_LOAD を
 * 載せる。動的リンク (PT_DYNAMIC) は小規模なゲスト向けに
 * 対応する: DT_NEEDED の共有ライブラリを VFS のファイル
 * から載せ、RELA 再配置 (RELATIVE / GLOB_DAT / JUMP_SLOT /
 * 64) を読み込み時にすべて解決し (遅延束縛はしない)、
 * ライブラリと本体の初期化関数 (DT_INIT / DT_INIT_ARRAY)
 * を入口の前に呼ぶ。対象外: TLS 再配置、COPY 再配置、
 * REL (加算なし) 形式、シンボルのバージョン管理、
 * dlopen 相当、実物の libc のような大規模ライブラリ
 * (初期化子がこの層の呼び出し範囲を超えるため)。
 *
 * 呼び出しの橋渡しは int $0x80 で行う。ゲストは eax に番号、
 * rdi/rsi/rdx/r10/r8/r9 に引数を入れて int $0x80 を呼ぶ。
 * 番号と対応表は下の COMPAT_SYS_*。対応していない番号は
 * -ENOSYS を返し、ログに残す (嘘の成功はしない)。
 *
 * このファイルは純粋ロジックで、カーネルとホストテストで
 * 同じソースを使う。入出力は compat_io のフック経由で、
 * カーネル側はシリアルと画面、ホストテスト側はバッファを
 * 渡す。実際に走らせる部分 (スタックの張り替えと int 0x80
 * の入口) はカーネル側のアセンブリ (compat_gate.S) にある。
 *
 * 隔離 (サンドボックス): ゲストはカーネル側のランナー
 * (kernel/compat_run.c + kernel/sandbox.c) が用意する
 * ゲスト専用のページテーブルでリング 3 で動く。ゲストの
 * メモリはイメージ・スタック・brk だけに限られ、カーネル
 * のメモリを触るとページフォルトでゲストだけが終わる。
 * 暴走したゲストはウォッチドッグが止める。ポインタ引数は
 * ここ (compat_ptr_ok) でも検証する (二重の守り)。
 * グラフィクスはゲスト専用の窓 (640x480) への矩形・
 * 画像・文字列描画、ネットワークは TCP クライアント
 * (接続・送受信・名前解決) に対応する。GUI ウィジェット
 * やサーバー側ソケットは未対応。組み込みアプリの分離は
 * GUI セッション (COMPAT_SYS_GUI_* と kernel/guisess.c)
 * が担う: 移行済みアプリはこの呼び出しでシェルと通信し、
 * 自分のアドレス空間で動く。未移行のアプリは従来通り
 * カーネルの一部として動く (移行状況はリリースノートに
 * 正直に記載)。
 */
#ifndef PRISM_COMPAT_H
#define PRISM_COMPAT_H

#include <stddef.h>
#include <stdint.h>

/* ---- 呼び出し番号 (このレイヤー独自の対応表) ---- */
#define COMPAT_SYS_EXIT 0
#define COMPAT_SYS_WRITE 1
#define COMPAT_SYS_READ 2
#define COMPAT_SYS_OPEN 3
#define COMPAT_SYS_CLOSE 4
#define COMPAT_SYS_FSTAT 5
#define COMPAT_SYS_BRK 6
#define COMPAT_SYS_GETPID 7
#define COMPAT_SYS_LSEEK 8
/* グラフィクス: ゲスト専用の窓 (COMPAT_FB_WIDTH x
 * COMPAT_FB_HEIGHT) への描画。座標は窓の内側 (0,0) 起点。
 * 描いた内容は FB_FLUSH で画面に出る。 */
#define COMPAT_SYS_FB_INFO 9    /* (ptr {u32 w, u32 h}) -> 0 */
#define COMPAT_SYS_FB_FILL 10   /* (x, y, w, h, color=r8) */
#define COMPAT_SYS_FB_BLIT 11   /* (x, y, w, h, ptr=r8: u32[]) */
#define COMPAT_SYS_FB_TEXT 12   /* (x, y, ptr str, color=r10) */
#define COMPAT_SYS_FB_FLUSH 13  /* () -> 0 */
/* ネットワーク: TCP クライアント (ホスト名解決つき)。
 * ハンドルはファイルとは別の名前空間 (0 始まり)。 */
#define COMPAT_SYS_NET_RESOLVE 14 /* (ptr host, ptr out ip4) */
#define COMPAT_SYS_NET_CONNECT 15 /* (ptr host, port) -> handle */
#define COMPAT_SYS_NET_SEND 16    /* (handle, ptr, len) -> sent */
#define COMPAT_SYS_NET_RECV 17    /* (handle, ptr, cap) -> n */
#define COMPAT_SYS_NET_CLOSE 18   /* (handle) -> 0 */
/* GUI セッション (分離した組み込みアプリ) 用。セッションの
 * 文脈 (compat_io.gui が設定されているとき) でのみ有効で、
 * それ以外は -ENOSYS。アプリはサーフェスへ描き、シェルから
 * イベントを受けて動く (kernel/guisess.c)。 */
#define COMPAT_SYS_GUI_WAIT 19 /* () -> 1: イベントがメール
                                * ボックスにある。無ければ
                                * ゲストは yield する */
#define COMPAT_SYS_GUI_TIME 20 /* (ptr compat_gui_time) -> 0 */
#define COMPAT_SYS_GUI_TEXT_AA 21 /* (x, y, ptr str, fg=r10,
                                   * bg=r8 (-1 = 透明), px=r9)
                                   * -> 描画幅 */
#define COMPAT_SYS_GUI_TEXT_AA_W 22 /* (ptr str, px=r9) -> 幅 */
#define COMPAT_SYS_GUI_THEME 23 /* (ptr compat_gui_theme) -> 0 */
#define COMPAT_SYS_GUI_LOG 24   /* (ptr str) -> 0 (シリアル) */
#define COMPAT_SYS_GUI_FILL_ROUND 25 /* (x, y, w, h, r=r8,
                                      * color=r9) */
#define COMPAT_SYS_GUI_STROKE_ROUND 26 /* (x, y, w, h, r=r8,
                                        * color=r9) */
/* アラームとタイマー完了通知はシェル側のサービス (アプリが
 * 前景でなくても鳴らすため)。アプリは設定だけを渡す。 */
#define COMPAT_SYS_GUI_ALARM 27 /* (ptr compat_gui_alarm,
                                 * set=rsi: 0=読む 1=書く) */
#define COMPAT_SYS_GUI_TIMER_WATCH 28 /* (deadline=rdi: epoch
                                       * 秒、0 = 解除) */
/* ファイル書き込み (セッション専用)。互換ゲストの fd 経由
 * 書き込み (上限 4096 バイト) では足りないアプリの保存用。
 * 保護ファイルには書けない (dispatcher が検証する)。 */
#define COMPAT_SYS_GUI_FILE_WRITE 29 /* (ptr name, ptr data,
                                      * len) -> 0 */
#define COMPAT_GUI_FILE_MAX (256 * 1024)
/* 第 2 バッチの分離アプリ (連絡先・写真・音楽・通知履歴)
 * 用の追加呼び出し。どれもセッション文脈でのみ使える
 * (フックが無ければ -ENOSYS)。 */
#define COMPAT_SYS_GUI_FILE_LIST 31 /* (ptr compat_gui_file_ent)
                                     * -> 0 / -ENOENT */
#define COMPAT_SYS_GUI_FILE_READ 32 /* (ptr name, ptr buf,
                                     * cap) -> 読んだ長さ */
#define COMPAT_SYS_GUI_DRAW_IMAGE 33 /* (ptr compat_gui_image)
                                      * -> 0 / -EINVAL */
#define COMPAT_SYS_GUI_SET_WALLPAPER 34 /* (ptr name)
                                         * -> 0 / -EINVAL */
#define COMPAT_SYS_GUI_AUDIO 35 /* (ptr compat_gui_audio)
                                 * -> 0 / -EINVAL */
#define COMPAT_SYS_GUI_NOTIF 36 /* (ptr compat_gui_notif)
                                 * -> 0 / -EINVAL */
/* 第 3 バッチの分離アプリ (レコーダー・カメラ・動画) 用の
 * 追加呼び出し。どれもセッション文脈でのみ使える (フック
 * が無ければ -ENOSYS)。デバイスと大きなバッファと再生・
 * 録画・撮影の状態はシェル側に保持し、ゲストは操作と
 * 状態取得と、自分のサーフェスへの描画指示だけを行う
 * (音声 (35) と同じ考え方)。 */
#define COMPAT_SYS_GUI_RECORDER 38 /* (ptr compat_gui_recorder)
                                    * -> 0 / -EINVAL */
#define COMPAT_SYS_GUI_CAMERA 39 /* (ptr compat_gui_camera)
                                  * -> 0 / -EINVAL */
#define COMPAT_SYS_GUI_VIDEO 40 /* (ptr compat_gui_video)
                                 * -> 0 / -EINVAL */
/* PE ゲストの WndProc 戻り (27H2 段階 3)。ランナーが
 * WndProc を呼ぶとき、戻り先スタブがこの番号を呼び、
 * WndProc の戻り値を r10 で渡す。振り分けは pe.c 側の
 * 状態機械が受け、ランナーへ yield する。PE の文脈が
 * 無ければ -ENOSYS。 */
#define COMPAT_SYS_WNDPROC_RET 30
/* スレッド開始ルーチンの戻り先スタブ (段階 C4)。
 * (r10 = 終了コード) -> 0。pe_thread_returned が受ける。 */
#define COMPAT_SYS_THREAD_RET 37

/* yield の戻りコード: ゲストが GUI_WAIT で止まり、文脈が
 * gui_saved_frame に保存されたことをランナーへ伝える。 */
#define COMPAT_YIELD (-2001)

/* 分離アプリのアドレス配置 (セッション専用 PML4 内)。
 * メールボックスはイベント受け渡し用、サーフェスは描画先
 * (シェルが合成する)。どちらもゲストから読み書きできる。 */
#define GUI_MAILBOX_VA 0x0000600000000000ULL
#define GUI_SURFACE_VA 0x0000600000100000ULL
#define GUI_SURFACE_MAX (64ULL * 1024 * 1024)

/* シェル → アプリのイベント (メールボックス先頭に置く)。 */
#define GUI_EV_NONE 0
#define GUI_EV_INIT 1   /* 起動直後: 初回描画せよ */
#define GUI_EV_KEY 2    /* code = キーコード (DESK_KEY_* 含む) */
#define GUI_EV_CLICK 3  /* 左ボタン押下: x, y (内容相対) */
#define GUI_EV_MOVE 4   /* 移動: x, y、code = ボタン状態 (bit0) */
#define GUI_EV_TICK 5   /* 約 1 秒周期 */
#define GUI_EV_RESIZE 6 /* w, h = 新しいサーフェス寸法 */
#define GUI_EV_REDRAW 7 /* テーマ変更など: 全面再描画せよ */
#define GUI_EV_CRASH 8  /* テスト専用: わざとフォルトせよ */

typedef struct {
    uint32_t type;
    uint32_t code;
    int32_t x;
    int32_t y;
    uint32_t w;
    uint32_t h;
} compat_gui_event;

/* GUI_TIME の結果。year は西暦 (2000+RTC 年)。 */
typedef struct {
    uint32_t year;
    uint32_t month;
    uint32_t day;
    uint32_t hour;
    uint32_t minute;
    uint32_t second;
    uint64_t epoch; /* 秒 (rtc_to_unix と同じ基準) */
} compat_gui_time;

/* GUI_ALARM の受け渡し用。 */
typedef struct {
    uint32_t hour;
    uint32_t minute;
    uint32_t on;
} compat_gui_alarm;

/* GUI_FILE_LIST の受け渡し用。suffix に一致する (末尾
 * 一致、大文字小文字は区別しない) ファイルのうち index
 * 番目 (VFS の並び順) の名前と大きさが返る。 */
typedef struct {
    char suffix[16]; /* in: ".bmp" など */
    uint32_t index;  /* in */
    char name[64];   /* out */
    uint32_t size;   /* out */
} compat_gui_file_ent;

/* GUI_DRAW_IMAGE の受け渡し用。name の 24bit BMP を、
 * 回転 (rot: 0..3、90 度単位で時計回り) してから元画像
 * の (sx, sy, sw, sh) を切り出し、サーフェスの
 * (dx, dy, dw, dh) へ拡縮して描く。dw か dh が 0 の
 * ときは描かず、回転後の寸法だけを img_w/img_h に返す
 * (ゲストが切り出し範囲を決めるために使う)。 */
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
    uint32_t rot;  /* in */
    uint32_t img_w; /* out: 回転後の幅 */
    uint32_t img_h; /* out: 回転後の高さ */
} compat_gui_image;

/* GUI_AUDIO の操作番号。 */
#define COMPAT_GUI_AUDIO_GET_STATE 0
#define COMPAT_GUI_AUDIO_PLAY 1 /* name のファイルを再生 */
#define COMPAT_GUI_AUDIO_STOP 2
#define COMPAT_GUI_AUDIO_PAUSE 3 /* 一時停止/再開の切り替え */
#define COMPAT_GUI_AUDIO_VOLUME 4 /* delta だけ音量を変える */

/* GUI_AUDIO の受け渡し用。操作のたびに最新の状態が
 * out 欄へ戻る (シェルが音声デバイスと再生状態を保持
 * する。アラームと同じ考え方)。 */
typedef struct {
    uint32_t op;    /* in */
    int32_t delta;  /* in: VOLUME のとき */
    char name[64];  /* in: PLAY のとき */
    uint32_t play_state; /* out: 0 停止, 1 再生中, 2 一時停止 */
    int32_t state;  /* out: 0 通常, 1 再生済み, -1 失敗,
                     * -2 デバイスなし */
    uint32_t has_device; /* out */
    uint32_t checked;    /* out: デバイス確認済みか */
    uint32_t volume;     /* out: 0..100 */
    uint32_t rate;       /* out: サンプルレート */
    uint32_t total;      /* out: 総サンプル数 */
    uint32_t played;     /* out: 再生済みサンプル数 */
    char track[64];      /* out: 再生中のファイル名 */
} compat_gui_audio;

/* GUI_NOTIF の操作番号。 */
#define COMPAT_GUI_NOTIF_COUNT 0 /* 件数だけを得る */
#define COMPAT_GUI_NOTIF_GET 1 /* index (新しい順) を得る */
#define COMPAT_GUI_NOTIF_CLEAR 2 /* 履歴を全部消す */

/* GUI_NOTIF の受け渡し用。通知履歴はシェルが保持する
 * (新しい通知はアプリが前面でなくても届くため)。 */
typedef struct {
    uint32_t op;    /* in */
    uint32_t index; /* in: GET のとき (0 = 最新) */
    uint32_t count; /* out: 履歴の件数 */
    char time[8];   /* out: "HH:MM" (無ければ空) */
    char text[64];  /* out: 本文 */
} compat_gui_notif;

/* GUI_RECORDER の操作番号。 */
#define COMPAT_GUI_RECORDER_GET_STATE 0 /* 状態だけを得る */
#define COMPAT_GUI_RECORDER_RECORD 1 /* secs 秒録音して保存 */
#define COMPAT_GUI_RECORDER_PLAY 2   /* name を再生 */
#define COMPAT_GUI_RECORDER_STOP 3   /* 再生を止める */
#define COMPAT_GUI_RECORDER_DELETE 4 /* name を削除 */

/* GUI_RECORDER の受け渡し用。録音デバイスと採取・変換
 * バッファと再生状態と状態欄の文はシェルが保持する
 * (再生終了の検知もシェル側が続ける)。 */
typedef struct {
    uint32_t op;   /* in */
    uint32_t secs; /* in: RECORD のとき (1..3) */
    char name[64]; /* in: PLAY / DELETE、out: RECORD の保存名 */
    uint32_t has_device; /* out: 録音デバイスがあるか */
    uint32_t playing;    /* out: 再生中か */
    int32_t result; /* out: RECORD の結果 (0 = 保存した、
                     * 1 = デバイスなし、2 = 採取失敗、
                     * 3 = 保存失敗。それ以外は -1) */
    char status[96]; /* out: 状態欄の文 (シェル保持) */
} compat_gui_recorder;

/* GUI_CAMERA の操作番号。 */
#define COMPAT_GUI_CAMERA_GET_STATE 0 /* 状態だけを得る */
#define COMPAT_GUI_CAMERA_START 1     /* 配信開始 */
#define COMPAT_GUI_CAMERA_STOP 2      /* 配信停止 */
#define COMPAT_GUI_CAMERA_SET_FORMAT 3 /* delta 方向へ形式切替 */
#define COMPAT_GUI_CAMERA_CAPTURE 4   /* 現在フレームを撮影 */
#define COMPAT_GUI_CAMERA_DRAW_FRAME 5 /* 現在フレームを描く */

/* GUI_CAMERA の受け渡し用。カメラデバイスとフレーム
 * バッファと配信状態と状態欄の文はシェルが保持する。
 * DRAW_FRAME はサーフェスの (dx, dy, dw, dh) へ現在の
 * フレームを YUY2 から変換して拡縮描画し、描けたら
 * frame_drawn が 1 になる (描画先の差し替えはセッション
 * 側が行う。画像描画 (33) と同じ考え方)。 */
typedef struct {
    uint32_t op;    /* in */
    int32_t delta;  /* in: SET_FORMAT のとき */
    int32_t dx;     /* in: DRAW_FRAME のとき */
    int32_t dy;     /* in: DRAW_FRAME のとき */
    uint32_t dw;    /* in: DRAW_FRAME のとき */
    uint32_t dh;    /* in: DRAW_FRAME のとき */
    uint32_t present;    /* out: カメラがあるか */
    uint32_t streaming;  /* out: 配信中か */
    uint32_t have_frame; /* out: フレームが届いているか */
    uint32_t fmt_count;  /* out: 形式の総数 */
    uint32_t fmt_idx;    /* out: 現在の形式 */
    uint32_t fmt_w;      /* out: 現在の形式の幅 */
    uint32_t fmt_h;      /* out: 現在の形式の高さ */
    uint32_t fmt_mjpeg;  /* out: 現在の形式が MJPEG か */
    uint32_t frame_drawn; /* out: DRAW_FRAME で描けたか */
    char status[96];      /* out: 状態欄の文 (シェル保持) */
} compat_gui_camera;

/* GUI_VIDEO の操作番号。 */
#define COMPAT_GUI_VIDEO_GET_STATE 0 /* 状態だけを得る */
#define COMPAT_GUI_VIDEO_PLAY_PAUSE 1 /* 再生/一時停止 */
#define COMPAT_GUI_VIDEO_SEEK_REL 2 /* delta フレーム前後 */
#define COMPAT_GUI_VIDEO_SEEK_TO 3  /* frame へ移動 */
#define COMPAT_GUI_VIDEO_RESTART 4  /* 先頭へ戻る */
#define COMPAT_GUI_VIDEO_VOLUME 5   /* delta だけ音量変更 */
#define COMPAT_GUI_VIDEO_DRAW_FRAME 6 /* 現在フレームを描く */

/* GUI_VIDEO の受け渡し用。フレーム列とデコードバッファ
 * と再生位置・再生状態とフレーム進行 (4 fps の刻みと
 * フレーム音声) はシェルが保持する。DRAW_FRAME は PV1 の
 * 現在フレームをデコードしてサーフェスの (dx, dy, dw, dh)
 * へ描く。dw か dh が 0 のときは描かず、デコード後の
 * 寸法だけを img_w/img_h に返す (画像描画 (33) と同じ
 * 約束)。BMP 形式のフレーム列では DRAW_FRAME は何もせず
 * decode_ok が 0 になるので、ゲストは画像描画 (33) で
 * 描くこと。 */
typedef struct {
    uint32_t op;    /* in */
    int32_t delta;  /* in: SEEK_REL / VOLUME のとき */
    uint32_t frame; /* in: SEEK_TO、out: 現在フレーム */
    int32_t dx;     /* in: DRAW_FRAME のとき */
    int32_t dy;     /* in: DRAW_FRAME のとき */
    uint32_t dw;    /* in: DRAW_FRAME のとき */
    uint32_t dh;    /* in: DRAW_FRAME のとき */
    uint32_t frame_count; /* out: フレーム総数 */
    uint32_t playing;     /* out: 再生中か */
    uint32_t is_pv1;      /* out: PV1 形式か (0 = BMP 列) */
    uint32_t volume;      /* out: 0..100 */
    uint32_t img_w;       /* out: デコード済みフレームの幅 */
    uint32_t img_h;       /* out: デコード済みフレームの高さ */
    uint32_t loaded;      /* out: DRAW_FRAME で現在フレームを
                           * デコードできたか */
    uint32_t decode_ok;   /* out: DRAW_FRAME で描けたか */
    char name[64];        /* out: 現在フレームのファイル名 */
} compat_gui_video;

/* GUI_THEME の結果。色は 0xRRGGBB。セル寸法と AA 本文
 * サイズはデスクトップの現在の設定に一致する。マウス位置
 * は内容相対 (ホバー判定用)。 */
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
    int32_t mouse_x;
    int32_t mouse_y;
} compat_gui_theme;

#define COMPAT_FB_WIDTH 640
#define COMPAT_FB_HEIGHT 480
#define COMPAT_NET_MAX_STREAMS 2

/* ---- lseek の起点 ---- */
#define COMPAT_SEEK_SET 0
#define COMPAT_SEEK_CUR 1
#define COMPAT_SEEK_END 2

/* ---- 失敗の番号 (負の値で返す) ---- */
#define COMPAT_ENOENT 2
#define COMPAT_EBADF 9
#define COMPAT_EFAULT 14
#define COMPAT_EACCES 13
#define COMPAT_EINVAL 22
#define COMPAT_EMFILE 24
#define COMPAT_ENOSPC 28
#define COMPAT_ENOSYS 38

/* ---- open のフラグ (ゲスト側) ---- */
#define COMPAT_O_RDONLY 0
#define COMPAT_O_WRONLY 1
#define COMPAT_O_RDWR 2
#define COMPAT_O_CREAT 0x40
#define COMPAT_O_TRUNC 0x200

#define COMPAT_MAX_SEGMENTS 16
#define COMPAT_MAX_FDS 8
#define COMPAT_BRK_SIZE (64 * 1024)
#define COMPAT_STACK_SIZE (16 * 1024)
#define COMPAT_WRITE_BUF_MAX 4096

/* PT_LOAD 1 個分。 */
typedef struct {
    uint64_t vaddr;
    uint64_t offset;
    uint64_t filesz;
    uint64_t memsz;
    uint32_t flags;
} compat_segment;

#define COMPAT_MAX_NEEDED 4
#define COMPAT_NEEDED_NAME_LEN 32

/* 動的リンクの情報 (PT_DYNAMIC があるとき)。アドレス系は
 * ファイル内オフセットに直してある (DT_INIT と初期化配列の
 * 先頭だけは仮想アドレスも持つ: 呼ぶときに要るため)。 */
typedef struct {
    int present;
    int needed_count;
    char needed[COMPAT_MAX_NEEDED][COMPAT_NEEDED_NAME_LEN];
    uint64_t symtab_off;
    uint64_t strtab_off;
    uint64_t strsz;
    uint32_t sym_count;
    uint64_t rela_off;
    uint64_t rela_sz;
    uint64_t rel_off;
    uint64_t rel_sz;
    uint64_t jmprel_off;
    uint64_t jmprel_sz;
    int pltrel_is_rela; /* 1 = RELA, 0 = REL */
    uint64_t init_vaddr; /* DT_INIT (0 = なし) */
    uint64_t init_array_vaddr;
    uint64_t init_array_off;
    uint64_t init_array_sz;
} compat_dynamic_info;

typedef struct {
    uint64_t entry;
    int is_exec; /* 1 = ET_EXEC, 0 = ET_DYN */
    int seg_count;
    compat_segment segs[COMPAT_MAX_SEGMENTS];
    uint64_t min_vaddr;
    uint64_t max_vaddr;
    compat_dynamic_info dyn;
} compat_elf_info;

/* ELF の解析。0 = 成功、負 = 理由 (compat_elf_error で文にする)。 */
int compat_elf_parse(const uint8_t *data, size_t len, compat_elf_info *out);
const char *compat_elf_error(int rc);

/* 呼び出しの対応表。 */
const char *compat_syscall_name(uint64_t nr);
int compat_syscall_supported(uint64_t nr);

/* ゲストのレジスタ (int 0x80 の入口が積む順番と一致する)。 */
typedef struct {
    uint64_t rax, rcx, rdx, rbx, rbp, rsi, rdi;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
} compat_regs;

/* 拡張フック: グラフィクスとネットワーク。カーネル側の
 * ランナーが実物 (フレームバッファと netstack) を渡す。
 * NULL の呼び出しは -ENOSYS になる (嘘の成功はしない)。
 * ポインタ引数はゲストのアドレスのまま渡る (呼び出し側が
 * compat_ptr_ok で検証済み)。 */
typedef struct {
    int (*fb_fill)(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                   uint32_t rgb);
    int (*fb_blit)(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                   const uint32_t *pixels);
    int (*fb_text)(uint32_t x, uint32_t y, const char *s,
                   uint32_t rgb);
    /* AA フォントで描く (PE ゲストのフォント選択用)。
     * x, y は文字列の左上、px は em サイズ (12..64)、
     * bold は太字マスターの選択。NULL のときフォント
     * 選択済みの TextOut は fb_text へ落ちる。 */
    int (*fb_text_aa)(uint32_t x, uint32_t y, const char *s,
                      uint32_t rgb, int32_t px, int bold);
    int (*fb_flush)(void);
    /* 1 画素を読む (PE ゲストの GetPixel 用)。失敗は負。
     * NULL のとき GetPixel は失敗を返す (嘘の成功はしない)。 */
    int (*fb_get_pixel)(uint32_t x, uint32_t y, uint32_t *rgb_out);
    int (*net_resolve)(const char *host, uint8_t ip_out[4]);
    int (*net_connect)(const char *host, uint16_t port);
    int (*net_send)(int handle, const uint8_t *data, size_t len);
    int (*net_recv)(int handle, uint8_t *buf, size_t cap);
    int (*net_close)(int handle);
    /* FB の境界 (0 なら COMPAT_FB_WIDTH/HEIGHT)。GUI
     * セッションがサーフェス寸法を渡すために使う。 */
    uint32_t fb_w;
    uint32_t fb_h;
} compat_ext_io;

/* GUI セッション用フック (分離アプリ)。カーネル側の
 * セッション層 (kernel/guisess.c) が実物を渡す。色は
 * 0xRRGGBB で受け渡し、画面形式への変換はフック側で行う。 */
typedef struct {
    /* イベントがメールボックスにあれば 1、無ければ 0
     * (0 のときゲストは yield する)。 */
    int (*wait_event)(void);
    int (*time)(compat_gui_time *out);
    /* AA テキストをサーフェスへ描く。bg < 0 で背景なし。
     * 戻り値は描画幅 (失敗は負)。 */
    int64_t (*text_aa)(uint32_t x, uint32_t y, const char *s,
                       uint32_t fg_rgb, int32_t bg_rgb, uint32_t px);
    uint64_t (*text_aa_width)(const char *s, uint32_t px);
    int (*theme)(compat_gui_theme *out);
    void (*log)(const char *s);
    int (*fill_round)(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                      uint32_t r, uint32_t rgb);
    int (*stroke_round)(uint32_t x, uint32_t y, uint32_t w,
                        uint32_t h, uint32_t r, uint32_t rgb);
    /* アラーム設定の読み書き (シェルが保持する)。 */
    int (*alarm)(int set, compat_gui_alarm *a);
    /* タイマー完了通知の予約 (epoch 秒、0 = 解除)。 */
    int (*timer_watch)(uint64_t deadline_epoch);
    /* ファイルへ書き出す (名前は検証済み、保護対象外)。 */
    int (*file_write)(const char *name, const uint8_t *data,
                      size_t len);
    /* 末尾一致でファイルを列挙する (VFS の並び順)。 */
    int (*file_list)(compat_gui_file_ent *ent);
    /* ファイルの中身をゲストのバッファへ読む。読んだ
     * 長さを返す (cap より大きいファイルは cap まで)。 */
    int64_t (*file_read)(const char *name, uint8_t *buf,
                         size_t cap);
    /* BMP 画像をサーフェスへ描く (シェル側で解釈する。
     * AA テキストと同じ考え方)。 */
    int (*draw_image)(compat_gui_image *req);
    /* 表示中の画像を壁紙にする (設定の保存までシェル側)。 */
    int (*set_wallpaper)(const char *name);
    /* 音声の再生状態の読み書き (シェルが保持する)。 */
    int (*audio)(compat_gui_audio *a);
    /* 通知履歴の読み取りと消去 (シェルが保持する)。 */
    int (*notif)(compat_gui_notif *n);
    /* レコーダー (録音デバイスと再生状態はシェル保持)。 */
    int (*recorder)(compat_gui_recorder *a);
    /* カメラ (デバイスとフレームはシェル保持)。
     * DRAW_FRAME の呼び出し中は描画先がサーフェスへ
     * 差し替わっている。 */
    int (*camera)(compat_gui_camera *a);
    /* 動画 (フレーム列とデコードと再生状態はシェル保持)。
     * DRAW_FRAME の呼び出し中は描画先がサーフェスへ
     * 差し替わっている。 */
    int (*video)(compat_gui_video *a);
} compat_gui_io;

/* 入出力のフック。 */
typedef struct {
    void (*write_out)(const char *data, size_t len);
    int (*read_in)(char *buf, size_t len);
    void (*log_unsupported)(uint64_t nr);
    const compat_ext_io *ext; /* 任意 (NULL 可) */
    const compat_gui_io *gui; /* 任意 (NULL 可、セッション用) */
} compat_io;

typedef void *(*compat_alloc_fn)(size_t size);
typedef void (*compat_free_fn)(void *ptr);

/* 載せたイメージ: セグメントのコピーと brk の領域。 */
typedef struct {
    uint8_t *seg_base[COMPAT_MAX_SEGMENTS];
    uint64_t seg_vaddr[COMPAT_MAX_SEGMENTS];
    uint64_t seg_memsz[COMPAT_MAX_SEGMENTS];
    int seg_count;
    uint64_t entry; /* 載せ直した後の入口アドレス */
    uint64_t base;  /* いちばん低いセグメントのアドレス */
    uint8_t *brk_base;
    uint64_t brk_cur;
    /* brk 領域のバイト数。0 のときは COMPAT_BRK_SIZE と
     * みなす (PE ゲストは段階 C1 で PE_HEAP_SIZE を渡す)。 */
    uint64_t brk_size;
} compat_image;

int compat_load_image(const compat_elf_info *info, const uint8_t *data,
                      size_t len, compat_alloc_fn alloc, compat_image *out);
void compat_free_image(compat_image *img, compat_free_fn free_fn);

/* ゲストのポインタ検証: ランナーが有効な範囲を登録する。 */
void compat_set_ranges(const compat_image *img, const uint8_t *stack_base,
                       size_t stack_size);
/* 範囲を 1 つ追加する (PE の WndProc 用ディスパッチ
 * スタックなど、イメージと別枠の領域用)。 */
void compat_add_range(uint64_t base, size_t size);
void compat_clear_ranges(void);
int compat_ptr_ok(uint64_t ptr, size_t len);

/* 呼び出しの状態: 開いているファイルと終了の合図。 */
void compat_reset_state(void);
extern int compat_exit_pending;
extern int compat_exit_code;

/* GUI セッションの yield 合図: GUI_WAIT でイベントが無い
 * とき dispatcher が立て、ゲート (compat_gate.S) が文脈を
 * gui_saved_frame へ保存して COMPAT_YIELD で戻る。 */
extern int gui_yield_pending;
extern uint64_t gui_saved_frame[20];
/* gui_saved_frame の文脈でゲストを再開する (compat_gate.S)。
 * 戻り値は compat_call_entry と同じ (終了コード / YIELD /
 * COMPAT_KILL_*)。 */
int gui_resume_entry(const uint64_t *frame);

/* 呼び出しの入口が呼ぶ C の関数。フックとイメージは
 * compat_set_context で先に渡しておく。 */
void compat_set_context(const compat_io *io, compat_image *img,
                        compat_alloc_fn alloc, compat_free_fn free_fn);
int64_t compat_syscall_dispatch_c(compat_regs *r);

/* カーネル側のアセンブリ (compat_gate.S) が用意する。
 * entry に stack_top のスタックでジャンプする (本物の
 * プロセス起動と同じく、rsp は argc を指す)。ゲストが
 * exit の呼び出しで終わると、終了コードを返す。入口から
 * 戻ることは想定しない (ゲストは exit で終わること)。 */
int compat_call_entry(uint64_t entry, uint64_t stack_top);

#endif /* PRISM_COMPAT_H */
