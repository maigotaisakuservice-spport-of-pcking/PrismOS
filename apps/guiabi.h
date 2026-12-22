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
/* 110 本プログラム第 4 弾 (ディスク管理、遠隔描画)。
 * ディスク・パーティションの実測と同期の実行は
 * すべてシェル側。 */
#define SYS_GUI_DISKMGMT 54    /* (ptr gui_diskmgmt_io)
                                * -> 0/-22 */
/* 110 本プログラム第 5 弾 (デバイスマネージャー、
 * 遠隔描画)。デバイス列挙と状態判定はすべて
 * シェル側。 */
#define SYS_GUI_DEVMGR 55      /* (ptr gui_devmgr_io)
                                * -> 0/-22 */
/* 110 本プログラム第 6 弾 (パフォーマンスモニター、
 * 遠隔描画)。実測値の取得はすべてシェル側。履歴は
 * ゲストが 1 秒ごとの TICK で積む。 */
#define SYS_GUI_PERFMON 56     /* (ptr gui_perfmon_io)
                                * -> 0/-22 */
/* 110 本プログラム第 7 弾 (Prism Security、遠隔描画)。
 * 完全性スキャン・監査ログの振る舞い判定・ベース
 * ライン更新はすべてシェル側。管理者限定。 */
#define SYS_GUI_PRISMSEC 57    /* (ptr gui_prismsec_io)
                                * -> 0/-22 */
/* 110 本プログラム第 9 弾 (バックアップ、遠隔描画)。
 * 作成・復元・削除の実行はすべてシェル側。
 * 管理者限定。 */
#define SYS_GUI_BACKUP 58      /* (ptr gui_backup_io)
                                * -> 0/-22 */
/* 110 本プログラム第 10 弾 (Prism-V、遠隔描画)。
 * VM 本体と実行はすべてシェル側。 */
#define SYS_GUI_PRISMV 59      /* (ptr gui_prismv_io)
                                * -> 0/-22 */
/* 110 本プログラム第 11 弾 (アーカイブマネージャー、
 * 遠隔描画)。ZIP 操作の実行はすべてシェル側。 */
#define SYS_GUI_ARCHIVE 60     /* (ptr gui_archive_io)
                                * -> 0/-22 */
/* 110 本プログラム第 27 弾 (APIクライアント)。
 * ネットワーク送信と TLS・証明書ピンはシェル側。
 * ゲストはリクエストを組み立てて渡し、生の
 * レスポンスを受け取る。 */
#define SYS_GUI_APICLIENT 61   /* (ptr gui_apiclient_io)
                                * -> 0/-22 */
/* 110 本プログラム第 31 弾 (スタートアップ管理、委譲型)。
 * 状態と副作用はシェル側。 */
#define SYS_GUI_STARTUP 62    /* (ptr gui_startup_io)
                                * -> 0/-22 */
/* 110 本プログラム第 32 弾 (アンインストーラー、委譲型)。
 * 状態と副作用はシェル側。 */
#define SYS_GUI_UNINSTALLER 63    /* (ptr gui_uninstaller_io)
                                * -> 0/-22 */
/* 110 本プログラム第 33 弾 (ディスク使用量、委譲型)。
 * 状態と副作用はシェル側。 */
#define SYS_GUI_DISKUSAGE 64    /* (ptr gui_diskusage_io)
                                * -> 0/-22 */
/* 110 本プログラム第 34 弾 (高速ファイル検索、委譲型)。
 * 状態と副作用はシェル側。 */
#define SYS_GUI_FILESEARCH 65   /* (ptr gui_filesearch_io)
                                * -> 0/-22 */
/* 110 本プログラム第 35 弾 (重複ファイル検索、委譲型)。
 * 状態と副作用はシェル側。 */
#define SYS_GUI_DUPFINDER 66    /* (ptr gui_dupfinder_io)
                                * -> 0/-22 */
/* 110 本プログラム第 36 弾 (ファイル完全消去、委譲型)。
 * 状態と副作用はシェル側。 */
#define SYS_GUI_SHREDDER 67     /* (ptr gui_shredder_io)
                                * -> 0/-22 */
/* 第37弾 システム情報 (委譲型)。 */
#define SYS_GUI_SYSINFO 68
#define SYS_GUI_FONTMGR 69 /* フォント管理 (委譲型) */
#define SYS_GUI_SCHEDULER 70 /* タスクスケジューラ (委譲型) */
#define SYS_GUI_CLIPHIST 71 /* クリップボード履歴 (委譲型) */
#define SYS_GUI_VAULT 72 /* パスワードマネージャー (委譲型) */
#define SYS_GUI_PWGEN 73 /* パスワード生成器 (委譲型) */
#define SYS_GUI_FILECRYPT 74 /* ファイル暗号化 (委譲型) */
#define SYS_GUI_TOTPAPP 75 /* 認証アプリ (委譲型) */
#define SYS_GUI_CERTMGR 76 /* 証明書マネージャー (委譲型) */
#define SYS_GUI_FIREWALL 77 /* ファイアウォール管理 (委譲型) */
#define SYS_GUI_SECCHECK 78 /* セキュリティ診断 (委譲型) */
#define SYS_GUI_USBKEY 79 /* USB認証キー管理 (委譲型) */
#define SYS_GUI_AUDITREPORT 80 /* 監査レポート生成 (委譲型) */
#define SYS_GUI_SECNOTES 81 /* 秘密メモ (委譲型) */
#define SYS_GUI_VNC 82 /* リモートデスクトップ (委譲型) */
#define SYS_GUI_FTP 83 /* FTPクライアント (委譲型) */
#define SYS_GUI_SPEED 84 /* ネットワーク速度測定 (委譲型) */
#define SYS_GUI_PORTSCAN 85 /* ポートスキャナー (委譲型) */
#define SYS_GUI_DNSLOOK 86 /* DNSルックアップ (委譲型) */
#define SYS_GUI_WOL 87 /* Wake-on-LAN (委譲型) */
#define SYS_GUI_SHARE 88 /* 共有フォルダー (委譲型) */
#define SYS_GUI_TRAFFIC 89 /* 通信量モニター (委譲型) */
#define SYS_GUI_DOWNLOAD 90 /* ダウンロードマネージャー (委譲型) */
#define SYS_GUI_CONNLIST 91 /* ネットワーク接続一覧 (委譲型) */
#define SYS_GUI_SCREC 92 /* 画面録画 (委譲型) */
#define SYS_GUI_SHOTEDIT 93 /* スクリーンショット編集 (委譲型) */
#define SYS_GUI_A11Y 94 /* アクセシビリティ (委譲型) */

/* スタートアップ管理の委譲 (GUI_STARTUP)。レイアウトは
 * compat_gui_startup (shell/compat.h) と一致させる。
 * 一覧・設定・保存・権限判定はシェル側。 */
#define GUI_STARTUP_GET_VIEW  0
#define GUI_STARTUP_GET_ENTRY 1
#define GUI_STARTUP_TOGGLE    2

typedef struct {
    uint32_t op;
    uint32_t index;         /* GET_ENTRY/TOGGLE (in) */
    uint32_t count;         /* GET_VIEW/TOGGLE (out) */
    uint32_t enabled_count; /* GET_VIEW/TOGGLE (out) */
    uint32_t corrupt;       /* GET_VIEW (out) */
    uint32_t result;        /* GET_ENTRY/TOGGLE (out) */
    uint32_t enabled;       /* GET_ENTRY/TOGGLE (out) */
    uint32_t visible;       /* GET_ENTRY (out) */
    uint32_t allowed;       /* GET_ENTRY (out) */
    uint32_t admin_only;    /* GET_ENTRY (out) */
    uint32_t is_admin;      /* GET_VIEW (out) */
    char name[64];          /* GET_ENTRY/TOGGLE (out) */
    char key[32];           /* GET_ENTRY/TOGGLE (out) */
    char status[128];       /* TOGGLE (out) */
} gui_startup_io;

/* アンインストーラーの委譲 (GUI_UNINSTALLER)。
 * レイアウトは compat_gui_uninstaller
 * (shell/compat.h) と一致させる。一覧・削除・
 * 権限判定はシェル側。 */
#define GUI_UNINSTALLER_GET_VIEW  0
#define GUI_UNINSTALLER_GET_ENTRY 1
#define GUI_UNINSTALLER_REMOVE    2

#define GUI_UNINSTALLER_STORE   0
#define GUI_UNINSTALLER_BUILTIN 1
#define GUI_UNINSTALLER_R_NONE    0
#define GUI_UNINSTALLER_R_BUILTIN 1
#define GUI_UNINSTALLER_R_UNSAFE  2
#define GUI_UNINSTALLER_R_POLICY  3
#define GUI_UNINSTALLER_R_GUEST   4

typedef struct {
    uint32_t op;
    uint32_t index;         /* GET_ENTRY/REMOVE (in) */
    uint32_t count;         /* GET_VIEW/REMOVE (out) */
    uint32_t store_count;   /* GET_VIEW (out) */
    uint32_t builtin_count; /* GET_VIEW (out) */
    uint32_t corrupt;       /* GET_VIEW (out) */
    uint32_t result;        /* GET_ENTRY/REMOVE (out) */
    uint32_t kind;          /* GET_ENTRY (out) */
    uint32_t removable;     /* GET_ENTRY (out) */
    uint32_t reason;        /* GET_ENTRY/REMOVE (out) */
    uint64_t size;          /* GET_ENTRY (out) */
    char name[64];          /* GET_ENTRY/REMOVE (out) */
    char detail[64];        /* GET_ENTRY (out) */
    char status[128];       /* REMOVE (out) */
} gui_uninstaller_io;

/* ディスク使用量アナライザーの委譲 (GUI_DISKUSAGE)。
 * レイアウトは compat_gui_diskusage
 * (shell/compat.h) と一致させる。集計はシェル側で、
 * ファイルの中身は読まない。 */
#define GUI_DISKUSAGE_GET_VIEW 0
#define GUI_DISKUSAGE_GET_BIG  1
#define GUI_DISKUSAGE_CATS     9

typedef struct {
    uint32_t op;
    uint32_t index;         /* GET_BIG (in) */
    uint32_t total_count;   /* GET_VIEW (out) */
    uint64_t total_bytes;   /* GET_VIEW (out) */
    uint32_t builtin_count; /* GET_VIEW (out) */
    uint64_t builtin_bytes; /* GET_VIEW (out) */
    uint32_t user_count;    /* GET_VIEW (out) */
    uint64_t user_bytes;    /* GET_VIEW (out) */
    uint32_t cat_count[GUI_DISKUSAGE_CATS];
    uint64_t cat_bytes[GUI_DISKUSAGE_CATS];
    uint32_t largest_count; /* GET_VIEW (out) */
    uint32_t result;        /* GET_BIG (out) */
    uint32_t cat;           /* GET_BIG (out) */
    uint64_t size;          /* GET_BIG (out) */
    char name[32];          /* GET_BIG (out) */
} gui_diskusage_io;

/* 高速ファイル検索の委譲 (GUI_FILESEARCH)。
 * レイアウトは compat_gui_filesearch
 * (shell/compat.h) と一致させる。検索はシェル側で、
 * ファイルの中身は読まず、保護ファイルは結果に
 * 出さない (除外件数だけ返す)。 */
#define GUI_FILESEARCH_QUERY 0
#define GUI_FILESEARCH_GET   1
#define GUI_FILESEARCH_OPEN  2
#define GUI_FILESEARCH_MAX   64

typedef struct {
    uint32_t op;
    uint32_t index;       /* GET/OPEN (in) */
    uint32_t size_filter; /* QUERY (in) */
    uint32_t total;       /* QUERY (out) */
    uint32_t shown;       /* QUERY (out) */
    uint32_t scanned;     /* QUERY (out) */
    uint32_t excluded;    /* QUERY (out) */
    uint32_t result;      /* GET/OPEN (out) */
    uint32_t builtin;     /* GET (out) */
    uint64_t size;        /* GET (out) */
    char query[64];       /* QUERY (in) */
    char ext[16];         /* QUERY (in) */
    char name[32];        /* GET (out) */
} gui_filesearch_io;

/* 重複ファイル検索の委譲 (GUI_DUPFINDER)。
 * レイアウトは compat_gui_dupfinder
 * (shell/compat.h) と一致させる。走査・ハッシュ・
 * 削除はシェル側。保護ファイルは対象外で名前も
 * 出さず、組み込みは削除不可として表示する。 */
#define GUI_DUPFINDER_SCAN   0
#define GUI_DUPFINDER_GET    1
#define GUI_DUPFINDER_DELETE 2

typedef struct {
    uint32_t op;
    uint32_t index;     /* GET/DELETE (in): 平坦化した行 */
    uint32_t groups;    /* SCAN (out) */
    uint32_t rows;      /* SCAN (out): 見出し+ファイル行 */
    uint32_t scanned;   /* SCAN (out) */
    uint32_t excluded;  /* SCAN (out): 保護ファイル数 */
    uint64_t waste;     /* SCAN/GET見出し (out) */
    uint32_t result;    /* GET/DELETE (out) */
    uint32_t kind;      /* GET (out): 0=見出し 1=ファイル */
    uint32_t count;     /* GET見出し (out): 部数 */
    uint32_t builtin;   /* GET (out) */
    uint64_t size;      /* GET (out) */
    char name[32];      /* GET (out) / DELETE (in: 照合) */
} gui_dupfinder_io;

/* ファイル完全消去の委譲 (GUI_SHREDDER)。レイアウトは
 * compat_gui_shredder (shell/compat.h) と一致させる。
 * 上書きと削除はシェル側。保護ファイルと組み込みは
 * 一覧に出さず、件数だけ返す。 */
#define GUI_SHREDDER_LIST  0
#define GUI_SHREDDER_GET   1
#define GUI_SHREDDER_SHRED 2

typedef struct {
    uint32_t op;
    uint32_t index;     /* GET/SHRED (in): 一覧の行 */
    uint32_t passes;    /* SHRED (in): 上書き回数 1-7 */
    uint32_t rows;      /* LIST (out) */
    uint32_t excluded;  /* LIST (out): 保護・組み込み数 */
    uint32_t result;    /* GET/SHRED (out) */
    uint32_t done_passes; /* SHRED (out): 実施した回数 */
    int32_t synced;     /* SHRED (out): 1=同期済 0=無し -1=失敗 */
    uint64_t size;      /* GET (out) */
    char name[32];      /* GET (out) / SHRED (in: 照合) */
} gui_shredder_io;

/* システム情報の委譲 (GUI_SYSINFO)。レイアウトは
 * compat_gui_sysinfo (shell/compat.h) と一致させる。 */
#define GUI_SYSINFO_LIST 0
#define GUI_SYSINFO_GET  1
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    char line[160];
} gui_sysinfo_io;

/* フォント管理の委譲 (GUI_FONTMGR)。レイアウトは compat_gui_fontmgr と一致。 */
#define GUI_FONTMGR_LIST 0
#define GUI_FONTMGR_GET  1
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    char line[160];
} gui_fontmgr_io;

/* タスクスケジューラの委譲 (GUI_SCHEDULER)。レイアウトは compat_gui_scheduler と一致。 */
#define GUI_SCHEDULER_LIST   0
#define GUI_SCHEDULER_GET    1
#define GUI_SCHEDULER_ADD    2
#define GUI_SCHEDULER_TOGGLE 3
#define GUI_SCHEDULER_DELETE 4
#define GUI_SCHEDULER_RUN    5
#define GUI_SCHEDULER_HIST   6
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t hist_rows;
    uint32_t result;
    uint32_t enabled;
    uint32_t kind;
    uint32_t hour;
    uint32_t minute;
    uint32_t interval;
    uint32_t action;
    uint32_t app;
    uint32_t next_epoch;
    uint32_t last_epoch;
    char name[32];
    char hist[96];
} gui_scheduler_io;

/* クリップボード履歴の委譲 (GUI_CLIPHIST)。レイアウトは compat_gui_cliphist と一致。 */
#define GUI_CLIPHIST_LIST   0
#define GUI_CLIPHIST_GET    1
#define GUI_CLIPHIST_RECOPY 2
#define GUI_CLIPHIST_PIN    3
#define GUI_CLIPHIST_DELETE 4
#define GUI_CLIPHIST_CLEAR  5
#define GUI_CLIPHIST_TOGGLE 6
#define GUI_CLIPHIST_MAX    7
#define GUI_CLIPHIST_EXPIRE 8
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t pinned;
    uint32_t len;
    uint32_t enabled;
    uint32_t max;
    uint32_t expire;
    char text[512];
} gui_cliphist_io;

/* パスワードマネージャーの委譲 (GUI_VAULT)。レイアウトは compat_gui_vault と一致。
 * 秘密情報は含めない (シェル側のみで扱う)。 */
#define GUI_VAULT_LIST 0
#define GUI_VAULT_GET 1
#define GUI_VAULT_BEGIN_ADD 2
#define GUI_VAULT_BEGIN_EDIT 3
#define GUI_VAULT_DELETE 4
#define GUI_VAULT_REVEAL 5
#define GUI_VAULT_COPY 6
#define GUI_VAULT_LOCK 7
#define GUI_VAULT_SEARCH 8
#define GUI_VAULT_CLEAR_SEARCH 9
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t state;
    uint32_t input_len;
    uint32_t revealed;
    char service[48];
    char id[64];
    char memo[128];
    char status[160];
} gui_vault_io;

/* パスワード生成器の委譲 (GUI_PWGEN)。レイアウトは compat_gui_pwgen と一致。
 * 秘密情報は含めない (シェル側のみで扱う)。 */
#define GUI_PWGEN_STATE 0
#define GUI_PWGEN_GENERATE 1
#define GUI_PWGEN_COPY 2
#define GUI_PWGEN_SAVE_VAULT 3
#define GUI_PWGEN_SET_LEN 4
#define GUI_PWGEN_TOGGLE 5
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t len;
    uint32_t classes;
    uint32_t entropy_bits;
    uint32_t has_generated;
    uint32_t vault_state;
    char service[48];
    char id[64];
    char status[160];
} gui_pwgen_io;

/* ファイル暗号化の委譲 (GUI_FILECRYPT)。レイアウトは compat_gui_filecrypt と一致。
 * 秘密情報は含めない (シェル側のみで扱う)。 */
#define GUI_FILECRYPT_LIST 0
#define GUI_FILECRYPT_GET 1
#define GUI_FILECRYPT_SELECT 2
#define GUI_FILECRYPT_ENCRYPT 3
#define GUI_FILECRYPT_DECRYPT 4
#define GUI_FILECRYPT_CANCEL_PW 5
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t state;
    uint32_t input_len;
    uint32_t size;
    uint32_t is_encrypted;
    char name[64];
    char status[160];
} gui_filecrypt_io;

/* 認証アプリの委譲 (GUI_TOTPAPP)。レイアウトは compat_gui_totpapp と一致。
 * シークレットとコードは含めない (シェル側のみで扱い、
 * コード表示はシェルの重ね描き)。発行者/アカウントと
 * 残り秒だけを渡す。 */
#define GUI_TOTPAPP_LIST 0
#define GUI_TOTPAPP_GET 1
#define GUI_TOTPAPP_BEGIN_ADD 2 /* index: 0=手入力 1=URI */
#define GUI_TOTPAPP_COPY 3
#define GUI_TOTPAPP_DELETE 4
#define GUI_TOTPAPP_LOCK 5
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t state;
    uint32_t input_len;
    uint32_t digits;
    uint32_t period;
    uint32_t algo;
    uint32_t remaining;
    uint32_t field;
    char issuer[48];
    char account[64];
    char status[160];
} gui_totpapp_io;

/* 証明書マネージャーの委譲 (GUI_CERTMGR)。レイアウトは
 * compat_gui_certmgr と一致。秘密鍵の中身は含めない
 * (存在と用途だけ)。詳細は整形済みの行で渡す。 */
#define GUI_CERTMGR_LIST 0
#define GUI_CERTMGR_GET 1
#define GUI_CERTMGR_DETAIL 2 /* detail_line 行目を返す */
#define GUI_CERTMGR_BEGIN_DELETE 3
#define GUI_CERTMGR_CONFIRM_DELETE 4
#define GUI_CERTMGR_CANCEL_DELETE 5
#define GUI_CERTMGR_KIND_PIN 0      /* browser_pins.txt */
#define GUI_CERTMGR_KIND_MAILPIN 1  /* mail.conf cert_pin */
#define GUI_CERTMGR_KIND_PUBKEY 2
#define GUI_CERTMGR_KIND_PRIVKEY 3
#define GUI_CERTMGR_KIND_UPDATEKEY 4
#define GUI_CERTMGR_KIND_CERTFILE 5
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t kind;
    uint32_t state; /* 0 = 通常、1 = 削除確認中 */
    uint32_t is_admin;
    uint32_t can_delete;
    uint32_t detail_rows;
    uint32_t detail_line;
    char name[96];
    char summary[128];
    char text[192];
    char status[192];
} gui_certmgr_io;

/* ファイアウォール管理の委譲 (GUI_FIREWALL)。
 * レイアウトは compat_gui_firewall と一致。ルール
 * 評価・永続化・権限判定はシェル側で、このゲストは
 * 表示と入力だけを行う。管理者専用。 */
#define GUI_FIREWALL_LIST 0
#define GUI_FIREWALL_GET 1
#define GUI_FIREWALL_ADD 2
#define GUI_FIREWALL_DELETE 3
#define GUI_FIREWALL_TOGGLE 4
#define GUI_FIREWALL_SET_DEFAULT 5
#define GUI_FIREWALL_CLEAR 6
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result; /* 0=成功 1=不正 2=権限なし */
    uint32_t is_admin;
    uint32_t default_in;  /* 0=allow 1=deny */
    uint32_t default_out;
    uint32_t dir;    /* ADD/SET_DEFAULT 入力、GET 出力 */
    uint32_t action; /* 0=allow 1=deny */
    uint32_t proto;  /* 0=any 1=icmp 6=tcp 17=udp */
    uint32_t enabled;
    uint32_t hits;
    uint32_t default_hits_in;
    uint32_t default_hits_out;
    uint32_t established_hits;
    uint32_t exception_hits;
    char peer[24];     /* ADD 入力: "10.0.2.0/24"/"any"/空 */
    char port_text[8]; /* ADD 入力: "8080"/"any"/空 */
    char text[128];    /* GET 出力: 整形済みルール行 */
    char status[192];
} gui_firewall_io;

/* セキュリティ診断の委譲 (GUI_SECCHECK)。レイアウトは
 * compat_gui_seccheck と一致。実測・判定・保存・権限
 * 判定はシェル側で、このゲストは表示と入力だけを行う。
 * 管理者専用。秘密情報は渡らない。 */
#define GUI_SECCHECK_LIST 0
#define GUI_SECCHECK_GET 1
#define GUI_SECCHECK_SAVE 2
#define GUI_SECCHECK_OK 0
#define GUI_SECCHECK_WARN 1
#define GUI_SECCHECK_BAD 2
#define GUI_SECCHECK_UNKNOWN 3
typedef struct {
    uint32_t op;
    uint32_t index; /* GET: 項目番号 / LIST: 確認中か /
                     * SAVE: 1 = 上書き確認済み */
    uint32_t rows;
    uint32_t result; /* 0=成功 1=不正 2=権限なし
                      * 3=既存ファイル (要確認) */
    uint32_t is_admin;
    uint32_t grade; /* GET 出力 */
    uint32_t ok_count;
    uint32_t warn_count;
    uint32_t bad_count;
    uint32_t unknown_count;
    char title[96];  /* GET 出力: 項目名 */
    char text[224];  /* GET 出力: 理由と直し方 */
    char status[192];
} gui_seccheck_io;

/* USB認証キー管理の委譲 (GUI_USBKEY)。レイアウトは
 * compat_gui_usbkey と一致。登録・失効・方式変更・
 * 媒体の読み書き・権限判定はシェル側で、このゲストは
 * 表示と入力だけを行う。管理者専用。鍵の秘密・検証子・
 * 回復コード・管理者PINはゲストへ渡らない (PIN入力と
 * 回復コード表示はシェル側オーバーレイ)。 */
#define GUI_USBKEY_LIST 0
#define GUI_USBKEY_GET 1
#define GUI_USBKEY_REGISTER 2
#define GUI_USBKEY_REVOKE 3
#define GUI_USBKEY_SETMODE 4
/* medium: 媒体の状態 */
#define GUI_USBKEY_MED_NONE 0     /* USBストレージ無し */
#define GUI_USBKEY_MED_NOTFAT 1   /* FAT16でない */
#define GUI_USBKEY_MED_NOKEY 2    /* 鍵ファイル無し */
#define GUI_USBKEY_MED_KEY 3      /* 鍵ファイルあり */
typedef struct {
    uint32_t op;
    uint32_t index; /* GET/REVOKE: 番号 / SETMODE: 方式
                     * LIST: ゲストの画面状態 */
    uint32_t rows;
    uint32_t result; /* 0=成功 1=不正 2=権限なし
                      * 3=PIN確認待ち (シェル側) */
    uint32_t is_admin;
    uint32_t mode;        /* 0=off 1=alt 2=require */
    uint32_t medium;      /* GUI_USBKEY_MED_* */
    uint32_t media_blocked;
    uint32_t present;     /* 接続中の鍵が登録済みなら番号+1 */
    char label[32];       /* REGISTER 入力: ラベル */
    char title[96];       /* GET 出力: ラベルと id */
    char text[224];       /* GET 出力: 詳細 */
    char status[192];
} gui_usbkey_io;

/* 監査レポート生成の委譲 (GUI_AUDITREPORT)。レイアウトは
 * compat_gui_auditreport と一致。監査ログの集計・連鎖
 * 検証・保存・権限判定はシェル側で、このゲストは表示と
 * 入力だけを行う。管理者専用。生ログは渡らず、集計行と
 * セキュリティ関連イベントの抜粋だけが返る。復号前
 * (封印中) は中身が渡らない。 */
#define GUI_AUDITREPORT_LIST 0
#define GUI_AUDITREPORT_GET 1
#define GUI_AUDITREPORT_SAVE_TEXT 2
#define GUI_AUDITREPORT_SAVE_HTML 3
/* period: 期間の選び方 (auditreportcore と同じ並び) */
#define GUI_AUDITREPORT_TODAY 0
#define GUI_AUDITREPORT_LAST7 1
#define GUI_AUDITREPORT_ALL 2
#define GUI_AUDITREPORT_CUSTOM 3
typedef struct {
    uint32_t op;
    uint32_t index; /* GET: 行番号 / LIST: ゲストの画面状態
                     * SAVE: 1 = 上書き確認済み */
    uint32_t rows;
    uint32_t result; /* 0=成功 1=不正 2=権限なし
                      * 3=既存ファイル (要確認) 4=封印中 */
    uint32_t is_admin;
    uint32_t sealed;
    uint32_t period; /* 入力: GUI_AUDITREPORT_* */
    uint32_t total;
    uint32_t login_ok;
    uint32_t login_fail;
    uint32_t deny;
    uint32_t security_total;
    int32_t verify_rc; /* audit_verify の戻り値 */
    int32_t bad_seq;
    char range_text[32]; /* 入力: 指定期間
                          * "YYYY-MM-DD..YYYY-MM-DD" */
    char title[96];  /* GET 出力: 行の見出し */
    char text[224];  /* GET 出力: 行の内容 */
    char status[192];
} gui_auditreport_io;

/* 秘密メモの委譲 (GUI_SECNOTES)。レイアウトは
 * compat_gui_secnotes と一致。タイトルも本文も
 * マスターパスワードもゲストへは渡らない: 入力は
 * シェルが横取りし、表示はシェルが重ね描きする。
 * ゲストは件数・状態・入力長・状態文だけを受け取る。
 * 保管は保管庫と同じマスターパスワードで封じた
 * secnotes.dat (保護ファイル)。 */
#define GUI_SECNOTES_LIST 0
#define GUI_SECNOTES_BEGIN_ADD 1
#define GUI_SECNOTES_BEGIN_EDIT 2
#define GUI_SECNOTES_VIEW 3
#define GUI_SECNOTES_DELETE 4
#define GUI_SECNOTES_COPY 5
#define GUI_SECNOTES_LOCK 6
#define GUI_SECNOTES_SEARCH 7
#define GUI_SECNOTES_CLEAR_SEARCH 8
/* state: 0=作成 1=確認 2=ロック中 3=一覧 4=表示
 * 5=編集 6=検索 7=削除確認 */
typedef struct {
    uint32_t op;
    uint32_t index; /* 入力: 一覧の行番号 (絞り込み後)
                     * LIST: ゲスト表示の先頭行/表示行 */
    uint32_t rows;  /* 絞り込み後の件数 */
    uint32_t result; /* 0=成功 1=不正 */
    uint32_t state;
    uint32_t total;    /* 全件数 */
    uint32_t input_len; /* マスター/編集中の入力長 */
    uint32_t field;    /* 編集: 0=タイトル 1=本文 */
    uint32_t body_len; /* 表示中メモの本文バイト数 */
    uint32_t body_lines; /* 表示中メモの本文行数 */
    char status[192];
} gui_secnotes_io;

/* リモートデスクトップの委譲 (GUI_VNC)。レイアウトは
 * compat_gui_vnc (shell/compat.h) と一致。接続・認証・
 * フレームバッファ保持と描画はシェル側。パスワードは
 * シェルが入力を横取りして保持し、ゲストには長さ
 * (pw_len) だけが渡る。 */
#define GUI_VNC_STATUS 0
#define GUI_VNC_CONNECT 1
#define GUI_VNC_DISCONNECT 2
#define GUI_VNC_POLL 3
#define GUI_VNC_KEY 4
#define GUI_VNC_POINTER 5
#define GUI_VNC_SET_PWFOCUS 6
#define GUI_VNC_CLEAR_PW 7
typedef struct {
    uint32_t op;
    uint32_t result; /* out: 0=成功 1=失敗 2=更新なし */
    uint32_t state;  /* out: 0=未接続 1=接続中 */
    uint32_t pw_len; /* out: シェル保持パスワードの長さ */
    uint32_t remote_w; /* out: リモート画面の幅 */
    uint32_t remote_h; /* out: リモート画面の高さ */
    int32_t x;       /* POINTER (in): 表示領域内の座標 */
    int32_t y;
    uint32_t dw;     /* POINTER (in): 表示領域の寸法 */
    uint32_t dh;
    uint32_t mask;   /* POINTER (in): ボタンマスク */
    uint32_t key;    /* KEY (in): PrismOS キーコード */
    uint32_t flag;   /* SET_PWFOCUS (in): 1=入力中 */
    char target[96]; /* CONNECT (in): host[:port] */
    char name[64];   /* out: リモートのデスクトップ名 */
    char status[160]; /* out: 状態・失敗理由 */
} gui_vnc_io;

/* FTP クライアントの委譲 (GUI_FTP)。レイアウトは
 * compat_gui_ftp (shell/compat.h) と一致。接続・認証・
 * 転送とファイル保存はシェル側。パスワードはシェルが
 * 入力を横取りして保持し、ゲストには長さだけが渡る
 * (保存もしない)。SFTP は SSH 基盤が無いため未対応。 */
#define GUI_FTP_STATUS 0
#define GUI_FTP_CONNECT 1
#define GUI_FTP_DISCONNECT 2
#define GUI_FTP_LIST_REMOTE 3
#define GUI_FTP_LIST_LOCAL 4
#define GUI_FTP_GET_ROW 5
#define GUI_FTP_RETR 6
#define GUI_FTP_STOR 7
#define GUI_FTP_DELE 8
#define GUI_FTP_CWD 9
#define GUI_FTP_SET_PWFOCUS 10
#define GUI_FTP_CLEAR_PW 11
typedef struct {
    uint32_t op;
    uint32_t result; /* out: 0=成功 1=失敗 2=既存ファイル */
    uint32_t state;  /* out: 0=未接続 1=接続中 */
    uint32_t pw_len; /* out: シェル保持パスワードの長さ */
    uint32_t rows;   /* out: 一覧の行数 */
    uint32_t index;  /* GET_ROW (in) */
    uint32_t size;   /* GET_ROW (out) */
    uint32_t is_dir; /* GET_ROW (out) */
    uint32_t flag;   /* SET_PWFOCUS (in) / RETR・STOR 上書き許可 */
    char target[96]; /* CONNECT (in): host[:port] */
    char user[64];   /* CONNECT (in): ユーザー名 */
    char name[64];   /* in: 対象名 / GET_ROW (out): 行の名前 */
    char cwd[96];    /* out: リモートの現在位置 */
    char status[160]; /* out: 状態・失敗理由 */
} gui_ftp_io;

/* ネットワーク速度測定の委譲 (GUI_SPEED)。レイアウトは
 * compat_gui_speed (shell/compat.h) と一致。測定は
 * シェル側が既存の TCP スタックで行い、実測できた値
 * だけを返す (測れない項目は 0 / -1 で、表示しない)。 */
#define GUI_SPEED_STATUS 0
#define GUI_SPEED_RUN 1
typedef struct {
    uint32_t op;
    uint32_t result;      /* out: 0=測定完了 1=失敗 */
    int32_t ping_ms;      /* out: 平均往復時間 (-1=未測定) */
    int32_t connect_ms;   /* out: 接続時間 (-1=未測定) */
    uint32_t down_bytes;  /* out: 受信バイト数 */
    uint32_t down_ms;     /* out: 受信にかかった時間 */
    uint32_t up_bytes;    /* out: 送信バイト数 */
    uint32_t up_ms;       /* out: 送信にかかった時間 */
    char target[96];      /* RUN (in): host[:port] */
    char name[96];        /* RUN (in): HTTP パス */
    char status[160];     /* out: 状態・失敗理由 */
} gui_speed_io;

/* ポートスキャナーの委譲 (GUI_PORTSCAN)。レイアウトは
 * compat_gui_portscan (shell/compat.h) と一致。接続
 * 試行はシェル側が既存の TCP スタックで順次行い、
 * 開いていたポートの一覧だけを返す。 */
#define GUI_PORTSCAN_STATUS 0
#define GUI_PORTSCAN_SCAN 1
#define GUI_PORTSCAN_SAVE 2
#define GUI_PORTSCAN_COPY 3
typedef struct {
    uint32_t op;
    uint32_t result;  /* out: 0=成功 1=失敗 */
    uint32_t scanned; /* out: 試したポート数 */
    uint32_t open;    /* out: 開いていた数 */
    char target[96];  /* SCAN (in): ホスト */
    char name[96];    /* SCAN (in): 範囲 "lo-hi" */
    char text[2048];  /* out: 結果行 (改行区切り) */
    char status[160]; /* out: 状態・失敗理由 */
} gui_portscan_io;

/* DNS ルックアップの委譲 (GUI_DNSLOOK)。レイアウトは
 * compat_gui_dnslook (shell/compat.h) と一致。照会は
 * シェル側が既存の UDP 経路で行う。対応レコード:
 * A / AAAA / CNAME / MX / TXT / NS / PTR / SOA / SRV。 */
#define GUI_DNSLOOK_STATUS 0
#define GUI_DNSLOOK_QUERY 1
#define GUI_DNSLOOK_SAVE 2
#define GUI_DNSLOOK_COPY 3
typedef struct {
    uint32_t op;
    uint32_t result;  /* out: 0=成功 1=失敗 */
    uint32_t answers; /* out: 回答レコード数 */
    uint32_t rcode;   /* out: 応答コード */
    char target[96];  /* QUERY (in): 名前 (IP なら逆引き) */
    char name[96];    /* QUERY (in): "TYPE [server[:port]]" */
    char text[3072];  /* out: 結果行 (改行区切り) */
    char status[160]; /* out: 状態・失敗理由 */
} gui_dnslook_io;

/* Wake-on-LAN の委譲 (GUI_WOL)。レイアウトは
 * compat_gui_wol (shell/compat.h) と一致。登録機器は
 * 保護ファイル wol.txt にシェル側で保存し、マジック
 * パケット送信もシェル側が行う。 */
#define GUI_WOL_STATUS 0
#define GUI_WOL_SEND 1
#define GUI_WOL_ADD 2
#define GUI_WOL_DELETE 3
typedef struct {
    uint32_t op;
    uint32_t result;  /* out: 0=成功 1=失敗 */
    uint32_t devices; /* out: 登録機器数 */
    uint32_t sent;    /* out: この起動での送信回数 */
    char target[96];  /* in: 機器名 */
    char name[96];    /* in: "MAC [dest-ip[:port]]" */
    char text[2048];  /* out: 登録一覧と送信履歴 */
    char status[160]; /* out: 状態・失敗理由 */
} gui_wol_io;

/* 共有フォルダー管理の委譲 (GUI_SHARE)。レイアウトは
 * compat_gui_share (shell/compat.h) と一致。待ち受けと
 * 送信はシェル側。公開は指定 1 ファイルのみで、保護
 * ファイルは公開できない。既定は停止。 */
#define GUI_SHARE_STATUS 0
#define GUI_SHARE_START 1
#define GUI_SHARE_COPY 2
typedef struct {
    uint32_t op;
    uint32_t result;  /* out: 0=成功 1=失敗 */
    uint32_t served;  /* out: 応答したリクエスト数 */
    uint32_t denied;  /* out: 拒否したリクエスト数 */
    char target[96];  /* START (in): ファイル名 */
    char name[96];    /* START (in): "port [token]" */
    char text[1024];  /* out: 公開URLと結果 */
    char status[160]; /* out: 状態・失敗理由 */
} gui_share_io;

/* 通信量モニターの委譲 (GUI_TRAFFIC)。レイアウトは
 * compat_gui_traffic (shell/compat.h) と一致。カウンタは
 * シェル側が NIC 送受信の実経路で数えた実測値で、
 * ゲストは表示だけを行う。区分は 0=TCP 1=UDP 2=ICMP
 * 3=その他 (ARP 含む)。 */
#define GUI_TRAFFIC_SAMPLE 0
#define GUI_TRAFFIC_CLEAR 1
typedef struct {
    uint32_t op;
    uint32_t result;    /* out: 0=成功 1=失敗 */
    uint32_t have_rate; /* out: 速度が測れているか */
    uint32_t pad;
    uint64_t now_ms;    /* out: サンプル時刻 */
    uint64_t rx_bytes;  /* out: 累計受信 (表示分) */
    uint64_t tx_bytes;  /* out: 累計送信 (表示分) */
    uint64_t rx_pkts;
    uint64_t tx_pkts;
    uint64_t rx_bps;    /* out: 現在の受信速度 */
    uint64_t tx_bps;    /* out: 現在の送信速度 */
    uint64_t class_rx_bytes[4];
    uint64_t class_tx_bytes[4];
    uint64_t class_rx_pkts[4];
    uint64_t class_tx_pkts[4];
    char text[1024];    /* out: 整形済みの表示行 */
    char status[160];   /* out: 状態・失敗理由 */
} gui_traffic_io;

/* ダウンロードマネージャーの委譲 (GUI_DOWNLOAD)。
 * レイアウトは compat_gui_download (shell/compat.h)
 * と一致。キュー・転送・保存はすべてシェル側で、
 * ゲストは URL とファイル名の入力と表示だけを行う。
 * 認証情報は扱わない。 */
#define GUI_DOWNLOAD_STATUS 0
#define GUI_DOWNLOAD_ADD 1
#define GUI_DOWNLOAD_STEP 2
#define GUI_DOWNLOAD_PAUSE 3
#define GUI_DOWNLOAD_RESUME 4
#define GUI_DOWNLOAD_CANCEL 5
#define GUI_DOWNLOAD_REMOVE 6
#define GUI_DOWNLOAD_CLEAR_DONE 7
#define GUI_DOWNLOAD_OK 0
#define GUI_DOWNLOAD_ERR 1
#define GUI_DOWNLOAD_NEED_CONFIRM 2 /* 上書き確認が要る */
typedef struct {
    uint32_t op;
    uint32_t result;    /* out: GUI_DOWNLOAD_* */
    uint32_t index;     /* in: 対象のキュー番号 */
    uint32_t overwrite; /* in: ADD の上書き許可 */
    uint32_t count;     /* out: キュー件数 */
    int32_t active;     /* out: 転送中の番号 (-1 = 無し、
                           -2 = 待機中あり) */
    char url[512];      /* in: ADD の URL */
    char name[32];      /* in: ADD の保存ファイル名 */
    char text[3072];    /* out: 整形済みの一覧行 */
    char status[160];   /* out: 状態・失敗理由 */
} gui_download_io;

/* ネットワーク接続一覧の委譲 (GUI_CONNLIST)。
 * レイアウトは compat_gui_connlist (shell/compat.h)
 * と一致。現在の TCP 接続・直近の UDP 送受信先・
 * 終了済み履歴はシェル側が実台帳から写し、ゲストは
 * 表示と選択だけを行う。切断は管理者のみで、
 * 対象は相手アドレスと両ポートの組で指定する。
 * 行の proto は 0=TCP 1=UDP 2=見出し。 */
#define GUI_CONNLIST_SAMPLE 0
#define GUI_CONNLIST_DISCONNECT 1
#define GUI_CONNLIST_OK 0
#define GUI_CONNLIST_ERR 1
#define GUI_CONNLIST_NOT_FOUND 2
#define GUI_CONNLIST_NOT_ADMIN 3
#define GUI_CONNLIST_MAX 20
typedef struct {
    uint32_t proto;
    uint32_t v6;
    uint32_t state;
    uint32_t disconnectable;
    uint8_t peer[16];
    uint32_t peer_port;
    uint32_t local_port;
    uint64_t rx_bytes;
    uint64_t tx_bytes;
    char line[96]; /* out: 整形済みの表示行 */
} gui_connlist_row;
typedef struct {
    uint32_t op;
    uint32_t result; /* out: GUI_CONNLIST_* */
    uint32_t count;  /* out: 表示行数 (見出し含む) */
    uint32_t tcp_count;
    uint32_t udp_count;
    uint32_t hist_count;
    uint32_t is_admin; /* out: 切断できるか */
    uint32_t pad;
    /* in: DISCONNECT の対象キー */
    uint32_t key_v6;
    uint32_t key_peer_port;
    uint32_t key_local_port;
    uint8_t key_peer[16];
    gui_connlist_row rows[GUI_CONNLIST_MAX];
    char text[768];   /* out: 注意書き */
    char status[160]; /* out: 状態・失敗理由 */
} gui_connlist_io;

/* 画面録画の委譲 (GUI_SCREC)。レイアウトは
 * compat_gui_screc (shell/compat.h) と一致。
 * フレームバッファの取り込み・縮小・PV1 符号化・
 * rec-NN.pv1 保存はシェル側が行い、ゲストは
 * 開始/停止と状態表示だけを行う。音声は録らない。 */
#define GUI_SCREC_SAMPLE 0
#define GUI_SCREC_START 1
#define GUI_SCREC_STOP 2
#define GUI_SCREC_OK 0
#define GUI_SCREC_ERR 1
typedef struct {
    uint32_t op;
    uint32_t result; /* out: 0=OK 1=ERR */
    uint32_t recording; /* out: 録画中なら 1 */
    uint32_t frames; /* out: 保存済みフレーム数 */
    uint32_t max_frames; /* out: 上限 (32) */
    uint32_t width; /* out: 録画幅 (320) */
    uint32_t height; /* out: 録画高さ (200) */
    uint32_t fps; /* out: 4 */
    char status[160]; /* out: 状態・失敗理由 */
} gui_screc_io;

/* スクリーンショット編集のキャプチャ委譲 (GUI_SHOTEDIT)。
 * レイアウトは compat_gui_shotedit (shell/compat.h) と
 * 一致。フレームバッファの取り込み・320x200 への縮小・
 * shot-src.bmp 保存はシェル側が行い、注釈描画は
 * ゲスト側 (imgcore) が行う。 */
#define GUI_SHOTEDIT_SAMPLE 0
#define GUI_SHOTEDIT_CAPTURE 1
#define GUI_SHOTEDIT_OK 0
#define GUI_SHOTEDIT_ERR 1
typedef struct {
    uint32_t op;
    uint32_t result; /* out: 0=OK 1=ERR */
    uint32_t width;  /* out: 取り込み幅 (320) */
    uint32_t height; /* out: 取り込み高さ (200) */
    char status[160]; /* out: 状態・失敗理由 */
} gui_shotedit_io;

/* アクセシビリティ委譲 (GUI_A11Y)。レイアウトは
 * compat_gui_a11y (shell/compat.h) と一致。ナレーター
 * キャプションと画面キーボードの状態・キー注入は
 * シェル側が保持する。音声合成エンジンは無いため
 * SAY はキャプション表示と記録のみ (正直な限界)。 */
#define GUI_A11Y_GET 0
#define GUI_A11Y_TOGGLE_NARRATOR 1
#define GUI_A11Y_TOGGLE_OSK 2
#define GUI_A11Y_SAY 3
#define GUI_A11Y_INJECT 4
/* キーリマップ (95/110)。GET_REMAP で現在の表を
 * 取得、SET_REMAP で表全体を設定して保存、RESET_REMAP
 * で初期化して保存する。変更は管理者のみ。 */
#define GUI_A11Y_GET_REMAP 5
#define GUI_A11Y_SET_REMAP 6
#define GUI_A11Y_RESET_REMAP 7
#define GUI_A11Y_REMAP_OK 0
#define GUI_A11Y_REMAP_ERR_ADMIN 1
#define GUI_A11Y_REMAP_ERR_INVALID 2
#define GUI_A11Y_REMAP_ERR_SAVE 3
/* ポインター支援 (97/110)。GET_POINTER で現在値、
 * SET_POINTER で一式を設定して即時適用+保存する。
 * 変更は管理者のみ。値は ptrassistcore の範囲
 * (速度 25-400、加速度 0/1、滞留 0 か 500-3000、
 * カーソル 1-3)。 */
#define GUI_A11Y_GET_POINTER 8
#define GUI_A11Y_SET_POINTER 9
#define GUI_A11Y_PTR_OK 0
#define GUI_A11Y_PTR_ERR_ADMIN 1
#define GUI_A11Y_PTR_ERR_INVALID 2
#define GUI_A11Y_PTR_ERR_SAVE 3
/* ジェスチャー設定 (100/110)。GET_GESTURE で
 * 現在の表、SET_GESTURE で表全体を設定して保存、
 * RESET_GESTURE で既定に戻して保存する。
 * 変更は管理者のみ。 */
#define GUI_A11Y_GET_GESTURE 10
#define GUI_A11Y_SET_GESTURE 11
#define GUI_A11Y_RESET_GESTURE 12
#define GUI_A11Y_GEST_OK 0
#define GUI_A11Y_GEST_ERR_ADMIN 1
#define GUI_A11Y_GEST_ERR_INVALID 2
#define GUI_A11Y_GEST_ERR_SAVE 3
typedef struct {
    uint32_t op;
    int32_t code;      /* in: INJECT のキーコード */
    uint32_t narrator; /* out: ナレーター有効か */
    uint32_t osk;      /* out: 画面キーボード有効か */
    char text[128];    /* in: SAY の文 */
    /* キーリマップ。remap_count 対の from/to
     * (スキャンコード)。SET_REMAP では入力、
     * 他では現在の表が返る。 */
    uint32_t remap_count;
    uint32_t remap_is_admin; /* out: 変更できるか */
    uint32_t remap_result;   /* out: REMAP_OK / ERR_* */
    uint8_t remap_from[16];
    uint8_t remap_to[16];
    /* ポインター支援。SET_POINTER では入力、他では
     * 現在値が返る。 */
    uint32_t ptr_speed;
    uint32_t ptr_accel;
    uint32_t ptr_dwell_ms;
    uint32_t ptr_cursor_size;
    uint32_t ptr_is_admin; /* out: 変更できるか */
    uint32_t ptr_result;   /* out: PTR_OK / ERR_* */
    /* ジェスチャー設定。gestcore の "L=3,R=4" 形式。
     * SET_GESTURE では入力、他では現在の表が返る。 */
    char gest_text[160];
    uint32_t gest_is_admin; /* out: 変更できるか */
    uint32_t gest_result;   /* out: GEST_OK / ERR_* */
} gui_a11y_io;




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
#define GUI_AUDIO_PLAY_AT 5 /* delta=開始サンプル位置 */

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
#define GUI_VIDEO_NEXT_CLIP 7  /* 次のクリップへ切替 */
#define GUI_VIDEO_LOAD_CLIP 8  /* name のクリップを開く */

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
    char clip[16];        /* out: 現在のクリップ接頭辞 */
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
#define GUI_FILES_DRAG_BEGIN 14 /* ドラッグ開始 (name) */
#define GUI_FILES_DRAG_DROP 15  /* 落下 (name/index/cap/len/name2) */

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
    char name2[64];  /* in: RENAME/COPY の行き先 /
                      * DRAG_DROP の宛先フォルダ */
    /* DRAG_DROP: index = 落下種別 (0 = Dock 座標、
     * 1 = フォルダ name2、2 = ゴミ箱)、cap/len =
     * 内容相対の落下座標 (int32 として読む)。 */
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
#define GUI_SETTINGS_FW 32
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
    uint8_t binds[134]; /* out: ショートカット割り当て */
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
    uint8_t desk_allowed[134];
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
    char fw_lines[GUI_SETTINGS_FW][96];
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

/* ディスク管理の委譲 (GUI_DISKMGMT)。レイアウトは
 * compat_gui_diskmgmt (shell/compat.h) と一致させる。
 * ディスク・パーティションの実測、ファイル使用量、
 * 同期の実行はすべてシェル側に残り、ゲストは
 * スナップショットを描画するだけ。 */
#define GUI_DISKMGMT_GET_VIEW 0
#define GUI_DISKMGMT_GET_DEV  1
#define GUI_DISKMGMT_GET_PART 2
#define GUI_DISKMGMT_KEY      3
#define GUI_DISKMGMT_SYNC     4
#define GUI_DISKMGMT_GET_SNAP 5

typedef struct {
    uint32_t op;
    uint32_t index;    /* GET_DEV / GET_PART / GET_SNAP (in) */
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    uint32_t dev_count; /* GET_VIEW (out): 接続ディスク数 */
    int32_t sel;       /* GET_VIEW (out): 選択位置 */
    uint32_t part_count; /* GET_VIEW (out): 選択中ディスクの
                          * パーティション数 */
    uint32_t disk_present; /* GET_VIEW (out) */
    uint32_t installed;    /* GET_VIEW (out) */
    uint32_t fde_state;    /* GET_VIEW (out): 0=オフ
                            * 1=オン(解除済み) 2=オン(ロック中) */
    uint32_t data_part;    /* GET_VIEW (out): データ領域あり */
    uint32_t file_count;   /* GET_VIEW (out): VFS のファイル数 */
    uint32_t snap_count;   /* GET_VIEW (out): 復元ポイント数 */
    int32_t sync_rc;       /* SYNC (out): 1=同期した
                            * 0=対象なし -1=失敗 */
    uint64_t disk_sectors; /* GET_VIEW (out): システムディスク */
    uint64_t files_bytes;  /* GET_VIEW (out): ファイル総容量 */
    uint32_t dev_index;    /* GET_DEV (out): 機器番号 */
    uint32_t is_system;    /* GET_DEV (out) */
    uint64_t sectors;      /* GET_DEV (out) */
    char kind[12];         /* GET_DEV (out) */
    char model[48];        /* GET_DEV (out): システムのみ */
    uint32_t part_type;    /* GET_PART (out) */
    uint32_t part_bootable; /* GET_PART (out) */
    uint32_t part_start;   /* GET_PART (out) */
    uint32_t part_sectors; /* GET_PART (out) */
    char snap_name[32];    /* GET_SNAP (out) */
    char snap_time[20];    /* GET_SNAP (out) */
    uint32_t snap_files;   /* GET_SNAP (out) */
    char status[128];      /* GET_VIEW / SYNC (out) */
} gui_diskmgmt_io;

/* デバイスマネージャーの委譲 (GUI_DEVMGR)。
 * レイアウトは compat_gui_devmgr (shell/compat.h) と
 * 一致させる。デバイス列挙 (CPU・メモリ・表示・
 * ストレージ・ネットワーク・音声・入力・USB・
 * PCI 機能) と状態判定はすべてシェル側に残り、
 * ゲストはスナップショットを描画するだけ。
 * 状態: 0 = 動作中、1 = 見つからない、
 * 2 = ドライバなし。 */
#define GUI_DEVMGR_GET_VIEW 0
#define GUI_DEVMGR_GET_DEV  1
#define GUI_DEVMGR_KEY      2

#define GUI_DEVMGR_ST_WORKING  0
#define GUI_DEVMGR_ST_NOTFOUND 1
#define GUI_DEVMGR_ST_NODRIVER 2

typedef struct {
    uint32_t op;
    uint32_t index;    /* GET_DEV (in): 一覧の位置 */
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    uint32_t dev_count;     /* GET_VIEW (out): 一覧の件数 */
    int32_t sel;            /* GET_VIEW (out): 選択位置 */
    int32_t top;            /* GET_VIEW (out): 先頭行 */
    uint32_t working_count; /* GET_VIEW (out) */
    uint32_t nodriver_count; /* GET_VIEW (out) */
    uint32_t state;         /* GET_DEV (out): 状態 */
    char category[16];      /* GET_DEV (out) */
    char name[56];          /* GET_DEV (out) */
    char detail[128];       /* GET_DEV (out) */
    char status[128];       /* GET_VIEW (out) */
} gui_devmgr_io;

/* パフォーマンスモニターの委譲 (GUI_PERFMON)。
 * レイアウトは compat_gui_perfmon (shell/compat.h) と
 * 一致させる。実測値の取得はすべてシェル側に残り、
 * ゲストはスナップショットと、1 秒ごとの TICK で
 * 自分が積んだ履歴を描画するだけ。CPU 使用率は
 * 測定機構が無いため含めない。 */
#define GUI_PERFMON_GET_VIEW 0
#define GUI_PERFMON_KEY      1

typedef struct {
    uint32_t op;
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    uint32_t cpu_count;      /* GET_VIEW (out): 起動中コア数 */
    uint32_t session_count;  /* GET_VIEW (out): ゲスト数 */
    uint32_t tick_rate;      /* GET_VIEW (out): tick/秒 */
    uint64_t uptime_sec;     /* GET_VIEW (out) */
    uint64_t mem_total;      /* GET_VIEW (out): バイト */
    uint64_t mem_used;       /* GET_VIEW (out) */
    uint64_t mem_free;       /* GET_VIEW (out) */
    uint64_t heap_total;     /* GET_VIEW (out) */
    uint64_t heap_used;      /* GET_VIEW (out) */
    uint64_t heap_free;      /* GET_VIEW (out) */
    uint64_t surf_bytes;     /* GET_VIEW (out): 表面合計 */
    char status[128];        /* GET_VIEW (out) */
} gui_perfmon_io;

/* Prism Security の委譲 (GUI_PRISMSEC)。レイアウトは
 * compat_gui_prismsec (shell/compat.h) と一致させる。
 * 完全性スキャン (保護ファイルの SHA-256 と基準値の
 * 比較)、監査ログの振る舞い判定、ポリシー姿勢の
 * 判定、ベースライン更新はすべてシェル側に残り、
 * ゲストはスナップショットを描画するだけ。検出は
 * ルールベースで、機械学習は使わない。管理者限定。
 * severity: 0 = 情報、1 = 警告、2 = 高。
 * category: 0 = 完全性、1 = 振る舞い、2 = 姿勢、
 * 3 = 監査ログ。chain_rc: 0 = 正常、-1 = 破損、
 * -2 = 読めない、1 = 復号前。 */
#define GUI_PRISMSEC_GET_VIEW    0
#define GUI_PRISMSEC_GET_FINDING 1
#define GUI_PRISMSEC_KEY         2
#define GUI_PRISMSEC_SCAN        3
#define GUI_PRISMSEC_BASELINE    4

typedef struct {
    uint32_t op;
    uint32_t index;    /* GET_FINDING (in) */
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    int32_t sel;       /* GET_VIEW (out): 選択位置 */
    uint32_t findings; /* GET_VIEW (out): 検出総数 */
    uint32_t warnings; /* GET_VIEW (out): 警告以上 */
    uint32_t infos;    /* GET_VIEW (out): 情報 */
    uint32_t baseline_exists; /* GET_VIEW (out) */
    uint32_t baseline_files;  /* GET_VIEW (out) */
    uint32_t scanned_files;   /* GET_VIEW (out) */
    uint32_t audit_entries;   /* GET_VIEW (out) */
    int32_t chain_rc;         /* GET_VIEW (out) */
    uint32_t denied_apps;     /* GET_VIEW (out) */
    uint32_t sessions;        /* GET_VIEW (out) */
    uint32_t severity; /* GET_FINDING (out) */
    uint32_t category; /* GET_FINDING (out) */
    char text[96];     /* GET_FINDING (out) */
    char status[128];  /* GET_VIEW (out) */
} gui_prismsec_io;

/* バックアップの委譲 (GUI_BACKUP)。作成・復元・
 * 削除の実行と管理者判定はすべてシェル側に残り、
 * ゲストは一覧のスナップショットを描画するだけ。
 * 対象はユーザーファイルのみで、保護ファイルと
 * 鍵は含めない。管理者限定。レイアウトは
 * compat_gui_backup (shell/compat.h) と一致させる。 */
#define GUI_BACKUP_GET_VIEW  0
#define GUI_BACKUP_GET_ENTRY 1
#define GUI_BACKUP_KEY       2
#define GUI_BACKUP_CREATE    3
#define GUI_BACKUP_RESTORE   4
#define GUI_BACKUP_DELETE    5

typedef struct {
    uint32_t op;
    uint32_t index;    /* GET_ENTRY (in) */
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    int32_t sel;       /* GET_VIEW (out): 選択位置 */
    uint32_t count;    /* GET_VIEW (out): バックアップ数 */
    uint32_t user_files; /* GET_VIEW (out): 対象ファイル数 */
    uint64_t user_bytes; /* GET_VIEW (out): 対象の合計 */
    uint32_t files;    /* GET_ENTRY (out): 中の件数 */
    uint64_t size;     /* GET_ENTRY (out): アーカイブ容量 */
    uint64_t content_bytes; /* GET_ENTRY (out): 中身の合計 */
    char name[32];     /* GET_ENTRY (out) */
    char status[128];  /* GET_VIEW (out) */
} gui_backup_io;

/* Prism-V の委譲 (GUI_PRISMV)。VM 本体・イメージ・
 * 実行はシェル側に残り、ゲストは一覧とコンソール
 * 画面を描画してキーを渡すだけ。レイアウトは
 * compat_gui_prismv (shell/compat.h) と一致させる。 */
#define GUI_PRISMV_GET_VIEW   0
#define GUI_PRISMV_GET_ENTRY  1
#define GUI_PRISMV_GET_SCREEN 2
#define GUI_PRISMV_KEY        3
#define GUI_PRISMV_START      4
#define GUI_PRISMV_STOP       5
#define GUI_PRISMV_RESET      6
#define GUI_PRISMV_CREATE     7
#define GUI_PRISMV_SEND_KEY   8
#define GUI_PRISMV_CONSOLE    9

typedef struct {
    uint32_t op;
    /* GET_ENTRY / GET_SCREEN (in): 番号 / 行番号。 */
    uint32_t index;
    /* KEY / SEND_KEY (in): キーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 選択位置。 */
    int32_t sel;
    /* GET_VIEW (out): VM 数。 */
    uint32_t count;
    /* GET_VIEW (out): VM 状態 (prismv_state)。 */
    uint32_t vm_state;
    /* GET_VIEW (out): フォルト理由 (prismv_fault)。 */
    uint32_t vm_fault;
    /* GET_VIEW (out): 実行中 VM の番号 (無ければ
     * 0xFFFFFFFF)。 */
    uint32_t running_index;
    /* GET_VIEW (out): ハードウェア仮想化の実測結果。 */
    uint32_t hw_vmx;
    uint32_t hw_svm;
    /* GET_VIEW (out): ゲストメモリ容量 (MB)。 */
    uint32_t mem_mb;
    /* GET_VIEW (out): 待ち状態 (1 キー 2 HLT)。 */
    uint32_t blocked;
    /* GET_VIEW (out): 実行した命令数。 */
    uint64_t insns;
    /* GET_ENTRY (out): ディスクイメージのバイト数。 */
    uint64_t disk_size;
    /* GET_SCREEN (out): カーソル位置。 */
    uint32_t cursor_x;
    uint32_t cursor_y;
    /* GET_ENTRY (out): VM 名。 */
    char name[32];
    /* GET_SCREEN (out): コンソール 1 行 (80 桁)。 */
    char screen[84];
    /* GET_VIEW (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} gui_prismv_io;

/* アーカイブマネージャーの委譲 (GUI_ARCHIVE)。
 * ZIP の作成・一覧・展開・プレビューの実行はすべて
 * シェル側に残り、ゲストは画面を描画してキーと
 * クリックを渡すだけ。対象はユーザーファイルのみで
 * 保護ファイルは含めないため管理者限定にはしない。
 * レイアウトは compat_gui_archive (shell/compat.h) と
 * 一致させる。画面 (pane): 0 = ZIP 一覧、1 = 中身
 * 一覧、2 = 作成のファイル選択、3 = プレビュー。 */
#define GUI_ARCHIVE_GET_VIEW    0
#define GUI_ARCHIVE_GET_ROW     1
#define GUI_ARCHIVE_KEY         2
#define GUI_ARCHIVE_OPEN        3
#define GUI_ARCHIVE_CREATE_BEGIN 4
#define GUI_ARCHIVE_TOGGLE      5
#define GUI_ARCHIVE_SELECT_ALL  6
#define GUI_ARCHIVE_CREATE      7
#define GUI_ARCHIVE_EXTRACT     8
#define GUI_ARCHIVE_EXTRACT_ALL 9
#define GUI_ARCHIVE_PREVIEW     10
#define GUI_ARCHIVE_BACK        11
#define GUI_ARCHIVE_GET_PREVIEW 12

typedef struct {
    uint32_t op;
    uint32_t index;    /* GET_ROW / GET_PREVIEW (in) */
    uint32_t code;     /* KEY (in) */
    uint32_t exit_req; /* KEY (out) */
    int32_t sel;       /* GET_VIEW (out): 選択位置 */
    uint32_t pane;     /* GET_VIEW (out): 画面番号 */
    uint32_t count;    /* GET_VIEW (out): 表示行数 */
    uint32_t total;    /* GET_VIEW (out): 総件数 */
    uint32_t checked;  /* GET_VIEW (out): 選択済み件数 */
    uint64_t checked_bytes; /* GET_VIEW (out) */
    uint32_t preview_binary; /* GET_VIEW (out) */
    uint32_t preview_lines;  /* GET_VIEW (out) */
    uint32_t flags;    /* GET_ROW (out): 1 選択済み
                        * 2 展開不可 4 フォルダ */
    uint64_t size;     /* GET_ROW (out): 元の容量 */
    uint64_t comp_size; /* GET_ROW (out): 圧縮後 */
    char name[64];     /* GET_ROW (out) */
    char zip_name[32]; /* GET_VIEW (out): 開いている ZIP */
    char text[96];     /* GET_PREVIEW (out): 1 行 */
    char status[128];  /* GET_VIEW (out) */
} gui_archive_io;

/* APIクライアントの委譲 (GUI_APICLIENT)。
 * 送信の実行はシェル側に残る: 宛先 (host / port /
 * https) と組み立て済みリクエストを受け取り、
 * シェルが送信前検証 (メソッド・Host 一致・
 * Content-Length 一致) をしてから平文 TCP か
 * TLS 1.2 (証明書ピンニング、ブラウザとピン
 * ストア共有、初回は trust-on-first-use で保存)
 * で送り、生のレスポンスをゲストのバッファへ
 * 返す。シェル側の秘密 (Cookie・PIN 等) は
 * 一切渡さない。レイアウトは compat_gui_apiclient
 * (shell/compat.h) と一致させる。 */
#define GUI_APICLIENT_SEND 0
#define GUI_APICLIENT_REPORT_MODE 1
#define GUI_APICLIENT_REQ_MAX 8192
#define GUI_APICLIENT_RESP_MAX 32768
/* result (out): 0 = 応答が届いた (状態コードは
 * ゲストが解析する)。 */
#define GUI_APICLIENT_OK          0
#define GUI_APICLIENT_ERR_CONNECT 1
#define GUI_APICLIENT_ERR_TLS     2
#define GUI_APICLIENT_ERR_TIMEOUT 3
#define GUI_APICLIENT_ERR_REFUSED 4
#define GUI_APICLIENT_ERR_SEND    5
/* pin_state (out): 0 = 平文、1 = 既存ピンと一致、
 * 2 = 初回接続でピンを保存した。 */
typedef struct {
    uint32_t op;
    uint32_t https;   /* in: 0 = http、1 = https */
    uint32_t port;    /* in */
    uint32_t method;  /* in: 0=GET .. 6=OPTIONS */
    uint64_t req_buf; /* in: リクエストのゲスト VA */
    uint32_t req_len; /* in */
    uint64_t resp_buf; /* in: レスポンス受け先 VA */
    uint32_t resp_cap; /* in */
    uint32_t resp_len; /* out: 受け取ったバイト数 */
    uint32_t result;   /* out: GUI_APICLIENT_* */
    uint32_t truncated; /* out: 上限・途中切断 */
    uint32_t pin_state; /* out */
    uint32_t mode;     /* REPORT_MODE (in): 画面
                        * モード 0=通常 1=一覧
                        * 2=保存名入力。Esc の転送
                        * 判定にシェルが使う */
    char host[128];    /* in */
    char error[128];   /* out: 失敗の理由 (表示用) */
} gui_apiclient_io;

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
