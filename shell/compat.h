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
/* TEXT_AA / TEXT_AA_W の px の最上位ビットは太字指定
 * (第 9 バッチで文書の太字区間と見出し 2 のために追加)。
 * 残りのビットがピクセル寸法 (1..128)。太字は描画の見た目
 * だけを変え、ポインタ検証や寸法の上限は従来どおり。 */
#define COMPAT_GUI_TEXT_AA_BOLD (1u << 31)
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
/* 第 6 バッチの分離アプリ (シューター) 用の追加呼び出し。
 * 直線をセッションのサーフェスへ描く (フックが無ければ
 * -ENOSYS)。座標はシェル側で絞ってから描く。 */
#define COMPAT_SYS_GUI_LINE 41 /* (x0, y0, x1, y1=r10,
                                * color=r8) -> 0 */
/* 第 7 バッチの分離アプリ (ファイル管理) 用の追加呼び出し。
 * 一覧・並べ替え・選択・描画はゲスト側、副作用のある
 * ファイル操作の実行と表示用の中身の変換と互換アプリの
 * 実行判定はシェル側に残す委譲型。名前を取る操作は
 * 振り分け側で保護ファイル検査を必ず通す (ゲスト経由で
 * 保護ファイルを読み書き・削除することはできない)。 */
#define COMPAT_SYS_GUI_FILES 42 /* (ptr compat_gui_files)
                                 * -> 0 / -EINVAL / -EACCES */
/* 第 8 バッチの分離アプリ (メモ / テキストエディタ) 用の
 * 追加呼び出し。日本語入力 (IME) は変換エンジンと状態を
 * シェル側に残す委譲型: ゲストはキーを 1 つ渡し、確定
 * 文字列と変換中の表示状態 (候補一覧を含む) を受け取る。
 * 候補の表示と選択はゲストのウィンドウ内で完結する。 */
#define COMPAT_SYS_GUI_IME 43 /* (ptr compat_gui_ime)
                               * -> 0 / -EINVAL */
/* テキストクリップボード (シェル保持) の読み書き。
 * コピー/切り取りの通知は内蔵版と同じ文でシェル側が
 * 出す (note フィールドで指定)。 */
#define COMPAT_SYS_GUI_TEXTCLIP 44 /* (ptr compat_gui_textclip)
                                    * -> 0 / -EINVAL */
/* 第 10 バッチの分離アプリ (ストア) 用の追加呼び出し。
 * カタログ取得 (ネットワーク)・パッケージ導入 (署名
 * 検証を含む)・削除・サーバー設定の保存・標準アプリの
 * 着脱はすべてシェル側に残す委譲型: ゲストはカタログの
 * 閲覧・選択・フォーム編集などの UI 状態だけを持ち、
 * 副作用のある操作はフックが内蔵版と同じ手順で実行
 * する。ゲストアカウントの拒否とサーバー保存の管理者
 * 判定もシェル側で行う (ゲストが GATE を呼ばなくても
 * 各操作で検査する)。 */
#define COMPAT_SYS_GUI_STORE 45 /* (ptr compat_gui_store)
                                 * -> 0 / -EINVAL */
/* 第 11 バッチの分離アプリ (メール) 用の追加呼び出し。
 * ネットワーク送受信 (POP3/IMAP/SMTP、TLS を含む)、
 * アカウント設定 mail.conf の読み書きとパスワードの
 * ラップ/復号、メッセージ実体の移動・削除・送信済み
 * 保存はすべてシェル側に残す委譲型: ゲストはフォルダ
 * 選択・一覧・閲覧・作成・設定フォームの編集などの
 * UI 状態だけを持ち、副作用のある操作はフックが内蔵
 * 版と同じ手順で実行する。パスワードはゲストへ渡さ
 * ない (設定取得では保存済みかどうかだけを返す)。 */
#define COMPAT_SYS_GUI_MAIL 46 /* (ptr compat_gui_mail)
                                * -> 0 / -EINVAL */
/* 第 12 バッチの分離アプリ (設定) 用の追加呼び出し。
 * すべての設定状態と権限判定 (管理者判定、PIN 確認、
 * FDE・ユーザー管理・セキュリティ設定・更新) はシェル
 * 側に残す委譲型: ゲストはページ描画と入力の受け渡し
 * だけを行い、状態の実体は内蔵版の静的変数をそのまま
 * 使う。GET_VIEW は描画に必要な状態一式 (スナップ
 * ショット) を返し、KEY / CLICK は内蔵版のキー処理・
 * クリック変換をシェル側でそのまま実行する。PIN や
 * パスフレーズ、Wi-Fi パスワードなどの秘密はゲストへ
 * 渡さない (長さだけを返す)。設定ファイル群は保護
 * 対象なので、ゲストは直接読まない。 */
#define COMPAT_SYS_GUI_SETTINGS 47 /* (ptr compat_gui_settings)
                                    * -> 0 / -EINVAL */
/* 第 13 バッチの分離アプリ (ブラウザ) 用の追加呼び出し。
 * ページ取得 (HTTP/HTTPS・TLS・証明書ピニング・Cookie
 * の送受信判定)・HTML の解析とレイアウト・スクリプト
 * 実行・タブ/履歴/ブックマーク/ダウンロード/データ
 * 消去の状態はすべてシェル側に残す委譲型 (遠隔描画):
 * ゲストは表示行のスナップショットを描き、キーと
 * クリック (意味単位に変換済み) を渡すだけ。Cookie の
 * 実値はゲストへ渡さない (送受信の判定もシェル側)。
 * 永続ファイル (bookmarks.txt / browser_history.txt /
 * cookies.txt / browser_pins.txt) はゲストから直接
 * 触れない。画像はデコード済みをシェルが保持し、
 * DRAW_IMAGE でサーフェスへ描く (カメラ/動画の
 * DRAW_FRAME と同じ考え方)。 */
#define COMPAT_SYS_GUI_BROWSER 48 /* (ptr compat_gui_browser)
                                   * -> 0 / -EINVAL */
/* アプリ分離の第 14 バッチ (端末)。端末はデスクトップの
 * 既定画面で、シェル本体 (コマンド実行・履歴・パイプ・
 * 環境変数) とコンソールグリッドはすべてシェル側に残す
 * 委譲型 (遠隔描画): ゲストは入力の受け渡しと表示だけを
 * 担い、グリッドは DRAW_VIEW でシェルがサーフェスへ
 * 直接描く (ブラウザの DRAW_IMAGE と同じ考え方)。
 * スクロールバック全量を渡すような設計にはしない。 */
#define COMPAT_SYS_GUI_TERMINAL 49 /* (ptr compat_gui_terminal)
                                    * -> 0 / -EINVAL */
/* アプリ分離の第 15 バッチ (インストーラ)。ディスクへの
 * 副作用 (パーティション作成・初期化・ファイルコピー・
 * 検証) とステップ進行の判定はすべてシェル側に残す
 * 委譲型 (遠隔描画): ゲストは画面遷移・対象/構成の選択・
 * ボタンのクリック分類などの UI 状態だけを持ち、キーと
 * クリック (キーへ変換済み) を渡すだけ。インストールの
 * 実行そのものは同期処理で進捗の再描画を伴うため、
 * ターンの中では行わず、キーを受けたターンが終わった
 * 後にシェル側が実行する (進捗表示もその間はシェル側が
 * 描く)。秘密 (初回アカウントの PIN 等) はこの画面には
 * 無く、構造体にも載らない。 */
#define COMPAT_SYS_GUI_INSTALLER 50 /* (ptr compat_gui_installer)
                                     * -> 0 / -EINVAL */
/* 110 本プログラム第 1 弾 (ポリシーエディター)。機械全体に
 * 適用する管理ポリシーを管理者だけが編集する委譲型
 * (遠隔描画): ポリシーの値・保存・権限判定はすべて
 * シェル側に残し、ゲストはスナップショットの描画と
 * キー/クリックの受け渡しだけを担う。値は settings.txt
 * のセキュリティ項目 (pin_min_len / pin_require_digit /
 * lockout_attempts / lockout_seconds / guest_login /
 * store_admin_only / auto_security / usb_media) で、
 * 保存は設定アプリと同じ合流保存
 * (save_shared_settings) を使う。秘密は構造体に載ら
 * ない。 */
#define COMPAT_SYS_GUI_POLICY 51 /* (ptr compat_gui_policy)
                                  * -> 0 / -EINVAL */
/* 110 本プログラム第 2 弾 (タスクマネージャー)。実行中の
 * 分離セッションの一覧と、物理メモリ・ヒープ・稼働時間の
 * 実測値を表示し、選択したセッションを終了できる委譲型
 * (遠隔描画): セッション台帳と実測値と終了の実行はすべて
 * シェル側に残し、ゲストはスナップショットの描画と
 * キー/クリックの受け渡しだけを担う。数値はすべて
 * カーネルが実際に数えた値 (PMM のページ数、ヒープの
 * バイト数、タイマ刻み) で、取得できない指標は構造体に
 * 載せない。自分自身のセッションは終了できない (実行中
 * のセッションを自分のターンで壊すとアドレス空間ごと
 * 消えるため、シェル側で拒否する)。 */
#define COMPAT_SYS_GUI_TASKMGR 52 /* (ptr compat_gui_taskmgr)
                                   * -> 0 / -EINVAL */
/* 110 本プログラム第 3 弾 (監査ログビューアー)。監査ログ
 * (audit.log) の全件をスクロール表示し、ハッシュチェーン
 * の検証結果を出す委譲型 (遠隔描画): ログ本体・連鎖検証・
 * 管理者判定はすべてシェル側に残し、ゲストは解析済みの
 * 1 件分と検証結果のスナップショットを描画するだけ。
 * 復号前 (sealed) のログは中身を渡さず、その旨だけ返す。 */
#define COMPAT_SYS_GUI_AUDITVIEW 53 /* (ptr compat_gui_auditview)
                                     * -> 0 / -EINVAL */
/* 110 本プログラム第 4 弾 (ディスク管理)。接続ディスク・
 * パーティション・ファイル使用量・復元ポイントの実測と
 * 同期の実行を出す委譲型 (遠隔描画): 実測と副作用は
 * すべてシェル側に残し、ゲストはスナップショットを
 * 描画するだけ。開けるのは管理者だけ。 */
#define COMPAT_SYS_GUI_DISKMGMT 54 /* (ptr compat_gui_diskmgmt)
                                    * -> 0 / -EINVAL */
/* 110 本プログラム第 5 弾 (デバイスマネージャー)。
 * 検出デバイスの実一覧と状態判定を出す委譲型
 * (遠隔描画): 列挙はすべてシェル側に残し、ゲストは
 * スナップショットを描画するだけ。読み取り専用の
 * 一覧のため一般ユーザーも開ける。 */
#define COMPAT_SYS_GUI_DEVMGR 55 /* (ptr compat_gui_devmgr)
                                    * -> 0 / -EINVAL */
/* 110 本プログラム第 6 弾 (パフォーマンスモニター)。
 * 実測値 (物理メモリ・カーネルヒープ・稼働時間・
 * セッション台帳) を出す委譲型 (遠隔描画): 取得は
 * すべてシェル側に残し、ゲストはスナップショットと
 * 自分で積んだ履歴を描画するだけ。読み取り専用の
 * ため一般ユーザーも開ける。CPU 使用率は測定機構が
 * 無いため出さない (推定値で埋めない)。 */
#define COMPAT_SYS_GUI_PERFMON 56 /* (ptr compat_gui_perfmon)
                                     * -> 0 / -EINVAL */
/* 110 本プログラム第 7 弾 (Prism Security)。完全性
 * スキャン (保護ファイルの SHA-256 と基準値の比較)、
 * 監査ログの振る舞い判定、ポリシー姿勢の判定、
 * ベースライン更新を出す委譲型 (遠隔描画): 実行と
 * 管理者判定はすべてシェル側に残し、ゲストは
 * スナップショットを描画するだけ。検出はルール
 * ベースで、機械学習は使わない。管理者限定。 */
#define COMPAT_SYS_GUI_PRISMSEC 57 /* (ptr compat_gui_prismsec)
                                      * -> 0 / -EINVAL */
/* 110 本プログラム第 9 弾 (バックアップ)。作成・
 * 復元・削除の実行と管理者判定を出す委譲型
 * (遠隔描画): 実行はすべてシェル側に残し、ゲストは
 * 一覧のスナップショットを描画するだけ。対象は
 * ユーザーファイルのみ。管理者限定。 */
#define COMPAT_SYS_GUI_BACKUP 58 /* (ptr compat_gui_backup)
                                      * -> 0 / -EINVAL */
/* 110 本プログラム第 10 弾 (Prism-V)。VM 本体と
 * 実行はすべてシェル側に残す委譲型 (遠隔描画)。 */
#define COMPAT_SYS_GUI_PRISMV 59 /* (ptr compat_gui_prismv)
                                      * -> 0 / -EINVAL */
/* 110 本プログラム第 11 弾 (アーカイブマネージャー)。
 * ZIP 操作の実行はすべてシェル側に残す委譲型。 */
#define COMPAT_SYS_GUI_ARCHIVE 60 /* (ptr compat_gui_archive)
                                       * -> 0 / -EINVAL */
/* 110 本プログラム第 27 弾 (APIクライアント)。
 * ネットワーク送信と TLS・証明書ピンはシェル側。 */
#define COMPAT_SYS_GUI_APICLIENT 61 /* (ptr compat_gui_apiclient)
                                       * -> 0 / -EINVAL */
/* 110 本プログラム第 31 弾 (スタートアップ管理)。状態と副作用は
 * すべてシェル側に残す委譲型。 */
#define COMPAT_SYS_GUI_STARTUP 62 /* (ptr compat_gui_startup)
                                    * -> 0 / -EINVAL */
/* 110 本プログラム第 32 弾 (アンインストーラー)。状態と副作用は
 * すべてシェル側に残す委譲型。 */
#define COMPAT_SYS_GUI_UNINSTALLER 63 /* (ptr compat_gui_uninstaller)
                                    * -> 0 / -EINVAL */
/* 110 本プログラム第 33 弾 (ディスク使用量)。状態と副作用は
 * すべてシェル側に残す委譲型。 */
#define COMPAT_SYS_GUI_DISKUSAGE 64 /* (ptr compat_gui_diskusage)
                                    * -> 0 / -EINVAL */
/* 110 本プログラム第 34 弾 (高速ファイル検索)。
 * 状態と副作用はすべてシェル側に残す委譲型。 */
#define COMPAT_SYS_GUI_FILESEARCH 65 /* (ptr compat_gui_filesearch)
                                    * -> 0 / -EINVAL */
/* 110 本プログラム第 35 弾 (重複ファイル検索)。
 * 状態と副作用はすべてシェル側に残す委譲型。 */
#define COMPAT_SYS_GUI_DUPFINDER 66 /* (ptr compat_gui_dupfinder)
                                    * -> 0 / -EINVAL */
/* 110 本プログラム第 36 弾 (ファイル完全消去)。
 * 状態と副作用はすべてシェル側に残す委譲型。 */
#define COMPAT_SYS_GUI_SHREDDER 67 /* (ptr compat_gui_shredder)
                                    * -> 0 / -EINVAL */
/* 第37弾 システム情報 (委譲型)。 */
#define COMPAT_SYS_GUI_SYSINFO 68
#define COMPAT_SYS_GUI_FONTMGR 69 /* フォント管理 (委譲型) */
#define COMPAT_SYS_GUI_SCHEDULER 70 /* タスクスケジューラ (委譲型) */
#define COMPAT_SYS_GUI_CLIPHIST 71 /* クリップボード履歴 (委譲型) */
#define COMPAT_SYS_GUI_VAULT 72 /* パスワードマネージャー (委譲型) */
#define COMPAT_SYS_GUI_PWGEN 73 /* パスワード生成器 (委譲型) */
#define COMPAT_SYS_GUI_FILECRYPT 74 /* ファイル暗号化 (委譲型) */
#define COMPAT_SYS_GUI_TOTPAPP 75 /* 認証アプリ (委譲型) */
#define COMPAT_SYS_GUI_CERTMGR 76 /* 証明書マネージャー (委譲型) */
#define COMPAT_SYS_GUI_FIREWALL 77 /* ファイアウォール管理 (委譲型) */
#define COMPAT_SYS_GUI_SECCHECK 78 /* セキュリティ診断 (委譲型) */
#define COMPAT_SYS_GUI_USBKEY 79 /* USB認証キー管理 (委譲型) */
#define COMPAT_SYS_GUI_AUDITREPORT 80 /* 監査レポート生成 (委譲型) */
#define COMPAT_SYS_GUI_SECNOTES 81 /* 秘密メモ (委譲型) */
#define COMPAT_SYS_GUI_VNC 82 /* リモートデスクトップ (委譲型) */
#define COMPAT_SYS_GUI_FTP 83 /* FTPクライアント (委譲型) */
#define COMPAT_SYS_GUI_SPEED 84 /* ネットワーク速度測定 (委譲型) */
#define COMPAT_SYS_GUI_PORTSCAN 85 /* ポートスキャナー (委譲型) */
#define COMPAT_SYS_GUI_DNSLOOK 86 /* DNSルックアップ (委譲型) */
#define COMPAT_SYS_GUI_WOL 87 /* Wake-on-LAN (委譲型) */
#define COMPAT_SYS_GUI_SHARE 88 /* 共有フォルダー (委譲型) */
#define COMPAT_SYS_GUI_TRAFFIC 89 /* 通信量モニター (委譲型) */
#define COMPAT_SYS_GUI_DOWNLOAD 90 /* ダウンロードマネージャー (委譲型) */
#define COMPAT_SYS_GUI_CONNLIST 91 /* ネットワーク接続一覧 (委譲型) */
#define COMPAT_SYS_GUI_SCREC 92 /* 画面録画 (委譲型) */
#define COMPAT_SYS_GUI_SHOTEDIT 93 /* スクリーンショット編集 (委譲型) */
#define COMPAT_SYS_GUI_A11Y 94 /* アクセシビリティ (委譲型) */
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
#define COMPAT_GUI_AUDIO_VOLUME 4
#define COMPAT_GUI_AUDIO_PLAY_AT 5 /* delta=開始サンプル位置 */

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
#define COMPAT_GUI_VIDEO_NEXT_CLIP 7  /* 次のクリップへ切替 */
#define COMPAT_GUI_VIDEO_LOAD_CLIP 8  /* name のクリップを開く */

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
    char clip[16];        /* out: 現在のクリップ接頭辞 */
} compat_gui_video;

/* GUI_FILES の操作番号。 */
#define COMPAT_GUI_FILES_GET_STATE 0  /* 状態 (件数・時計) */
#define COMPAT_GUI_FILES_GET_ENTRY 1  /* 一覧 1 件 (index) */
#define COMPAT_GUI_FILES_READ 2       /* 表示用読み取り */
#define COMPAT_GUI_FILES_CREATE 3     /* 新規ファイル */
#define COMPAT_GUI_FILES_MKDIR 4      /* 新規フォルダ */
#define COMPAT_GUI_FILES_RENAME 5     /* 改名 (name -> name2) */
#define COMPAT_GUI_FILES_COPY 6       /* 複写 (name -> name2) */
#define COMPAT_GUI_FILES_TRASH 7      /* ゴミ箱へ移動 */
#define COMPAT_GUI_FILES_RESTORE 8    /* ゴミ箱から復元 */
#define COMPAT_GUI_FILES_DELETE 9     /* 完全に削除 */
#define COMPAT_GUI_FILES_EMPTY_TRASH 10 /* ゴミ箱を空にする */
#define COMPAT_GUI_FILES_DELETE_DIR 11  /* 空フォルダの削除 */
#define COMPAT_GUI_FILES_RUN_APP 12     /* 互換アプリ実行予約 */
#define COMPAT_GUI_FILES_READ_RAW 13    /* 無変換の読み取り */
#define COMPAT_GUI_FILES_DRAG_BEGIN 14 /* ドラッグ開始 (name) */
#define COMPAT_GUI_FILES_DRAG_DROP 15  /* 落下 (name/index/cap/len/name2) */

/* GUI_FILES の受け渡し用。一覧・選択・描画はゲスト側、
 * 副作用のある操作の実行はシェル側 (フック) が内蔵版と
 * 同じ手順・同じログ・同じ通知で行う。READ は表示用で、
 * PDF のテキスト抽出と旧文字コードから UTF-8 への変換を
 * シェル側で行った結果を返す。RUN_APP は判定だけを行い
 * 予約を立てる (実際の実行はゲスト終了後にシェルが
 * セッションの外で行う)。 */
typedef struct {
    uint32_t op;    /* in */
    uint32_t index; /* in: GET_ENTRY の VFS 並び順 */
    uint64_t buf;   /* in: READ のゲストバッファ */
    uint32_t cap;   /* in: READ の容量 */
    uint32_t result; /* out: 0 = 成功、1 = 対象なし/失敗 */
    uint32_t count;  /* out: VFS のファイル総数 */
    uint64_t size;   /* out: GET_ENTRY の大きさ */
    uint32_t mtime;  /* out: GET_ENTRY の更新時刻 (epoch) */
    uint64_t now_ticks; /* out: GET_STATE の tick_counter */
    uint32_t ticks_per_sec; /* out: GET_STATE */
    uint32_t dblclick_ms;   /* out: GET_STATE */
    int32_t tz_offset;      /* out: GET_STATE (分) */
    uint32_t len;    /* out: READ で写した長さ */
    uint64_t total;  /* out: READ の変換後の全長 */
    char name[64];   /* in/out: 対象の名前 (フルパス) */
    char name2[64];  /* in: RENAME/COPY の行き先 /
                      * DRAG_DROP の宛先フォルダ */
    /* DRAG_DROP: index = 落下種別 (0 = Dock 座標、
     * 1 = フォルダ name2、2 = ゴミ箱)、cap/len =
     * 内容相対の落下座標 (int32 として読む)。 */
} compat_gui_files;

/* GUI_IME の操作番号。 */
#define COMPAT_GUI_IME_QUERY 0  /* 状態だけを得る */
#define COMPAT_GUI_IME_FEED 1   /* キー 1 つを入力する */
#define COMPAT_GUI_IME_TOGGLE 2 /* オン/オフを切り替える */
#define COMPAT_GUI_IME_CANCEL 3 /* 変換中なら取り消す */
#define COMPAT_GUI_IME_SELECT 4 /* 候補を番号で選ぶ */

/* GUI_IME の受け渡し用。変換エンジン (ローマ字→かな→
 * 候補) とその状態はシェル側 (内蔵アプリと共有の 1 つ)
 * に残し、ゲストは FEED でキーを渡して確定文字列と表示
 * 状態を受け取る。FEED の消費判定は内蔵版の共通処理
 * (候補が出ている間の数字キーと上下キーでの選択を
 * 含む) と同じ。候補は最大 5 件 (エンジン側の上限)。 */
#define COMPAT_GUI_IME_CAND_MAX 5
typedef struct {
    uint32_t op;    /* in */
    int32_t c;      /* in: FEED のキーコード */
    uint32_t index; /* in: SELECT の候補番号 */
    uint32_t consumed; /* out: FEED を IME が消費したか */
    uint32_t on;       /* out: IME がオンか */
    uint32_t active;   /* out: 変換中の文字列があるか */
    uint32_t cand_count; /* out: 候補の数 */
    uint32_t cand_index; /* out: 現在の候補番号 */
    char commit[192];  /* out: 確定文字列 (無ければ空) */
    char display[176]; /* out: 表示中の文字列 */
    char cand[COMPAT_GUI_IME_CAND_MAX][64]; /* out: 候補 */
} compat_gui_ime;

/* GUI_TEXTCLIP の操作番号。 */
#define COMPAT_GUI_TEXTCLIP_GET 0 /* 中身を得る */
#define COMPAT_GUI_TEXTCLIP_SET 1 /* 中身を置く */

/* GUI_TEXTCLIP の受け渡し用。クリップボード本体は
 * シェルが保持する (内蔵アプリと共有)。SET のとき
 * note が 1 なら「行をコピーしました」、2 なら「行を
 * 切り取りました」の通知をシェル側が内蔵版と同じに
 * 出す。容量は内蔵版の上限 (1023 バイト) と同じ。 */
#define COMPAT_GUI_TEXTCLIP_MAX 1023
typedef struct {
    uint32_t op;   /* in */
    uint32_t note; /* in: SET のときの通知指定 */
    uint32_t len;  /* out: GET の長さ */
    char text[COMPAT_GUI_TEXTCLIP_MAX + 1]; /* in/out */
} compat_gui_textclip;

/* GUI_STORE の操作番号。 */
#define COMPAT_GUI_STORE_GATE 0        /* 入口ゲート検査 */
#define COMPAT_GUI_STORE_GET_CATALOG 1 /* カタログ状態の取得 */
#define COMPAT_GUI_STORE_REFRESH 2     /* カタログ取得 (通信) */
#define COMPAT_GUI_STORE_INSTALL 3     /* index を導入 */
#define COMPAT_GUI_STORE_UNINSTALL 4   /* index を削除 */
#define COMPAT_GUI_STORE_SERVER_GET 5  /* サーバー設定を読む */
#define COMPAT_GUI_STORE_SERVER_SAVE 6 /* サーバー設定を保存 */
#define COMPAT_GUI_STORE_APP_LIST 7    /* 標準アプリ 1 件 */
#define COMPAT_GUI_STORE_APP_TOGGLE 8  /* 標準アプリの着脱 */

/* GUI_STORE の受け渡し用。カタログ本体・導入状態・
 * サーバー設定・標準アプリの着脱状態はシェルが保持
 * し、操作のたびに最新の状態が戻る。status は内蔵版の
 * 状態欄と同じ文 (シェル側が言語に合わせて作る)。
 * SERVER_SAVE の host/port/base は入力、SERVER_GET
 * では現在の設定が出力になる。APP_LIST / APP_TOGGLE
 * の index は標準アプリの並び順で、app_state は
 * 0 = システム (着脱不可)、1 = 導入済み、2 = 取り
 * 外し済み。close_pending は「今表示中のアプリ自身を
 * 取り外したのでターミナルへ戻る」合図で、実際の
 * 画面切り替えはターンが終わってからシェルが行う。 */
#define COMPAT_GUI_STORE_MAX 16 /* 内蔵版 STORE_UI_MAX と同じ */
typedef struct {
    uint32_t op;    /* in */
    uint32_t index; /* in: INSTALL / UNINSTALL /
                     * APP_LIST / APP_TOGGLE の対象 */
    uint32_t refused; /* out: ゲストアカウントで拒否 */
    uint32_t count;   /* out: カタログ件数 */
    uint32_t configured; /* out: SERVER_GET で設定済みか */
    uint32_t saved;   /* out: SERVER_SAVE が保存できたか */
    uint32_t app_count;  /* out: APP_LIST の総数 */
    uint32_t app_state;  /* out: APP_LIST / APP_TOGGLE */
    uint32_t close_pending; /* out: APP_TOGGLE */
    char status[96];  /* out: 状態欄の文 */
    char host[64];    /* in/out: SERVER_GET / SAVE */
    char port[8];     /* in/out: SERVER_GET / SAVE */
    char base[64];    /* in/out: SERVER_GET / SAVE */
    char app_name[32]; /* out: APP_LIST / APP_TOGGLE */
    char names[COMPAT_GUI_STORE_MAX][32];  /* out */
    char vers[COMPAT_GUI_STORE_MAX][16];   /* out */
    uint8_t installed[COMPAT_GUI_STORE_MAX]; /* out */
} compat_gui_store;

/* GUI_MAIL の操作番号。 */
#define COMPAT_GUI_MAIL_GET_STATE 0  /* 設定状態とフォルダ一覧 */
#define COMPAT_GUI_MAIL_LIST 1       /* 一覧を再構築して件数 */
#define COMPAT_GUI_MAIL_GET_ENTRY 2  /* 一覧 1 件の見出し */
#define COMPAT_GUI_MAIL_GET_VIEW 3   /* 閲覧用テキスト (buf) */
#define COMPAT_GUI_MAIL_GET_PREVIEW 4 /* プレビュー (見出し+本文) */
#define COMPAT_GUI_MAIL_RECEIVE 5    /* 受信 (通信はシェル側) */
#define COMPAT_GUI_MAIL_SEND 6       /* 送信 (通信はシェル側) */
#define COMPAT_GUI_MAIL_REPLY 7      /* 返信/転送の作成データを用意 */
#define COMPAT_GUI_MAIL_MOVE 8       /* フォルダへ移動 */
#define COMPAT_GUI_MAIL_DELETE 9     /* ゴミ箱へ移動 / 削除 */
#define COMPAT_GUI_MAIL_SETUP_GET 10 /* 設定フォームの値 */
#define COMPAT_GUI_MAIL_SETUP_SAVE 11 /* 設定フォームの保存 */
#define COMPAT_GUI_MAIL_SETUP_CANCEL 12 /* 設定フォームを閉じる */

/* GUI_MAIL の受け渡し用。メッセージ実体・フォルダ
 * 対応表・設定 (mail.conf)・ネットワーク接続はシェル
 * が保持し、操作のたびに最新の状態が戻る。status は
 * 内蔵版の状態欄と同じ文 (シェル側が言語に合わせて
 * 作る)。一覧位置 (index) を取る操作は、folder と
 * filter でシェル側の一覧を再構築してから位置を解決
 * する (内蔵版の mail_rebuild と同じ並び)。
 * GET_VIEW / GET_PREVIEW / REPLY は表示用テキストを
 * buf (ゲストのバッファ) へ書き、SEND は本文を buf
 * から読む。容量の上限は内蔵版の表示バッファと同じ。
 * 設定フォーム: SETUP_GET ではパスワードを返さず、
 * 保存済みかどうか (pass_stored) だけを返す。
 * SETUP_SAVE で s_pass が空なら、保存済みパスワード
 * を保持する (内蔵版の保存作法と同じ)。tls は
 * bit0 = SMTP、bit1 = POP3、bit2 = IMAP。 */
#define COMPAT_GUI_MAIL_FOLDERS 8 /* 内蔵版のフォルダ上限 */
#define COMPAT_GUI_MAIL_TEXT_MAX (16384 + 512)
#define COMPAT_GUI_MAIL_BODY_MAX 4095 /* 内蔵版 mail_body の上限 */
typedef struct {
    uint32_t op;    /* in */
    uint32_t index; /* in: 一覧位置 (GET_ENTRY /
                     * GET_VIEW / GET_PREVIEW / REPLY /
                     * MOVE / DELETE) */
    uint32_t forward; /* in: REPLY で 1 なら転送 */
    uint32_t count;   /* out: LIST の件数、GET_STATE の
                       * フォルダ数 */
    uint32_t configured; /* out: GET_STATE / SETUP_SAVE */
    uint32_t setup_mode; /* out: GET_STATE (シェル側が
                          * 設定フォームを開いている) */
    uint32_t sent;    /* out: SEND が成功したか */
    uint32_t saved;   /* out: SETUP_SAVE が保存できたか */
    uint32_t pass_stored; /* out: SETUP_GET */
    uint32_t tls;     /* in/out: SETUP の TLS フラグ */
    uint32_t field;   /* out: REPLY の初期フィールド */
    uint64_t buf;     /* in: テキストの受け渡し先 */
    uint32_t cap;     /* in: buf の容量 */
    uint32_t len;     /* out: buf へ書いた長さ、
                       * in: SEND の本文の長さ */
    uint32_t total;   /* out: テキストの全長 */
    char status[96];  /* out: 状態欄の文 */
    char folder[24];  /* in: LIST / MOVE のフォルダ、
                       * out: GET_STATE の現在のフォルダ */
    char filter[48];  /* in: LIST の絞り込み */
    char name[64];    /* out: GET_VIEW のファイル名、
                       * in: MOVE の移動先フォルダ */
    char from[160];   /* out: GET_ENTRY / GET_PREVIEW
                       * (Sent フォルダでは宛先) */
    char subject[192]; /* out: GET_ENTRY / GET_PREVIEW /
                        * REPLY、in: SEND の件名 */
    char date[64];    /* out: GET_ENTRY / GET_PREVIEW */
    char to[96];      /* out: REPLY、in: SEND の宛先 */
    char attach[32];  /* in: SEND の添付ファイル名 */
    char folders[COMPAT_GUI_MAIL_FOLDERS][24]; /* out:
                        * GET_STATE のフォルダ名 */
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
} compat_gui_mail;

/* GUI_SETTINGS の操作番号。 */
#define COMPAT_GUI_SETTINGS_GET_VIEW 0 /* 描画用スナップショット */
#define COMPAT_GUI_SETTINGS_KEY 1      /* キー 1 つ (シェル側で処理) */
#define COMPAT_GUI_SETTINGS_CLICK_CARD 2 /* カード (id, sub) */
#define COMPAT_GUI_SETTINGS_CLICK_SIDEBAR 3 /* id: -1=検索 0..7=ページ */
#define COMPAT_GUI_SETTINGS_CLICK_PINBTN 4  /* id: 0=確認 1=中止 */
#define COMPAT_GUI_SETTINGS_CLICK_ADMTAB 5  /* id: 管理の分類 0..4 */

/* GUI_SETTINGS の受け渡し用。GET_VIEW では in は
 * content_h (ゲストが前回描いた内容の高さ。スクロール
 * の上限計算に内蔵版と同じ作法で使う) と page
 * (content_h が属するページ) だけで、残りはすべて
 * out (page には現在のページが戻る)。KEY では code がキーコード
 * (0x1B は Esc の作法: モーダルが開いていれば取り消し、
 * 無ければ exit_req を立ててゲストに終了を促す)。
 * CLICK 系は id / sub が対象。秘密情報は長さだけを
 * 返す (pin_len / pass1_len / pass2_len)。TOTP の秘密は
 * 表示モード (acct_mode = 3) のときだけ返す (内蔵版も
 * その画面でのみ表示する)。監査ログは表示行をシェル側
 * で切り出して渡す (audit.log は保護対象ファイル)。 */
#define COMPAT_GUI_SETTINGS_USERS 24
#define COMPAT_GUI_SETTINGS_SCAN 16
#define COMPAT_GUI_SETTINGS_SAVED 8
#define COMPAT_GUI_SETTINGS_SNAPS 4
#define COMPAT_GUI_SETTINGS_DRV 16
#define COMPAT_GUI_SETTINGS_FW 32
#define COMPAT_GUI_SETTINGS_AUDIT_LINES 32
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
    char user_names[COMPAT_GUI_SETTINGS_USERS][24];
    uint8_t user_is_admin[COMPAT_GUI_SETTINGS_USERS];
    uint8_t user_totp[COMPAT_GUI_SETTINGS_USERS];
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
    char upd_snaps[COMPAT_GUI_SETTINGS_SNAPS][32];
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
    char scan_ssid[COMPAT_GUI_SETTINGS_SCAN][33];
    uint8_t scan_signal[COMPAT_GUI_SETTINGS_SCAN];
    uint8_t scan_secured[COMPAT_GUI_SETTINGS_SCAN];
    uint8_t scan_connected[COMPAT_GUI_SETTINGS_SCAN];
    uint8_t scan_saved[COMPAT_GUI_SETTINGS_SCAN];
    uint32_t other_row;
    uint32_t saved_base;
    uint32_t saved_count;
    char saved_ssid[COMPAT_GUI_SETTINGS_SAVED][33];
    uint8_t saved_secured[COMPAT_GUI_SETTINGS_SAVED];
    uint8_t saved_has_psk[COMPAT_GUI_SETTINGS_SAVED];
    uint8_t saved_connected[COMPAT_GUI_SETTINGS_SAVED];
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
    char adm_snap_names[COMPAT_GUI_SETTINGS_SNAPS][32];
    char adm_snap_ts[COMPAT_GUI_SETTINGS_SNAPS][20];
    uint32_t audit_sealed;
    int32_t audit_rc;
    uint32_t audit_total;
    uint32_t audit_line_count;
    char audit_lines[COMPAT_GUI_SETTINGS_AUDIT_LINES][104];
    uint32_t drv_count;
    char drv_rows[COMPAT_GUI_SETTINGS_DRV][40];
    uint8_t drv_disabled[COMPAT_GUI_SETTINGS_DRV];
    uint32_t fw_count;
    char fw_lines[COMPAT_GUI_SETTINGS_FW][96];
    char fw_ip[16]; /* 編集中の追加ルール文字列 */
    /* PIN ダイアログ (pin_len は長さのみ)。 */
    uint32_t pin_open;
    uint32_t pin_len;
    uint32_t pin_error;
} compat_gui_settings;

/* GUI_BROWSER の操作番号。 */
#define COMPAT_GUI_BROWSER_GET_STATE 0 /* 描画用スナップショット */
#define COMPAT_GUI_BROWSER_GET_LINES 1 /* 表示行を buf へ (詰め込み形式) */
#define COMPAT_GUI_BROWSER_KEY 2       /* キー 1 つ (シェル側で処理) */
#define COMPAT_GUI_BROWSER_CLICK_TAB 3 /* index: タブ (sub=1 で閉じる、-1=新規) */
#define COMPAT_GUI_BROWSER_CLICK_TOOL 4 /* index: ツールバー 0..6 */
#define COMPAT_GUI_BROWSER_CLICK_PANEL 5 /* index: パネル行 (絶対位置、sub=1 で外側) */
#define COMPAT_GUI_BROWSER_CLICK_CONTENT 6 /* x, y: 本文クリック (内容相対) */
#define COMPAT_GUI_BROWSER_DRAW_IMAGE 7 /* index の画像を (x, y) へ描く */
#define COMPAT_GUI_BROWSER_GET_PANEL_ROW 8 /* index のパネル行 (題+URL) */
#define COMPAT_GUI_BROWSER_GET_CTRL 9 /* index のフォーム部品 */

/* GUI_BROWSER の受け渡し用。GET_STATE では in は無し、
 * すべて out (現在のタブと画面の状態)。GET_LINES は
 * index 行目から表示行を buf へ詰め込み形式で書き、
 * 書けた行数を count、使ったバイト数を len に返す。
 * 詰め込み形式 (すべてホスト順の固定長 + 可変長文字列):
 *   行: u32 h_px, i32 xoff, u32 heading, u32 color,
 *       u32 ncols, i32 colx[7], u32 nsegs,
 *       文字列 text (行の連結テキスト、NUL 終端)
 *   節: u32 color, i32 link, i32 img, i32 ctrl,
 *       i32 x, i32 w, 文字列 text (NUL 終端)
 * KEY では code がキーコード (0x1B は Esc の作法:
 * パネル/検索を閉じ、どちらでもなければ exit_req を
 * 立ててゲストに終了を促す)。CLICK_PANEL の index は
 * パネルの絶対位置 (top + 行)。DRAW_IMAGE はシェルが
 * 保持するデコード済み画像をサーフェスの (x, y) へ
 * 表示寸法で描き、描けたら drawn が 1 になる。
 * タブの題名/URL は表示用 (現在のタブは title/url と
 * 同じ)。パネル行とフォーム部品は件数が多いので
 * GET_PANEL_ROW / GET_CTRL で 1 件ずつ取る。 */
#define COMPAT_GUI_BROWSER_TABS 5 /* 内蔵版 BR_MAX_TABS と同じ */
#define COMPAT_GUI_BROWSER_IMAGES 4 /* 内蔵版 BR_MAX_IMAGES と同じ */
#define COMPAT_GUI_BROWSER_LINES_MAX (64 * 1024)
typedef struct {
    uint32_t op;    /* in */
    int32_t index;  /* in: GET_LINES の開始行 / CLICK_TAB /
                     * CLICK_TOOL / CLICK_PANEL /
                     * DRAW_IMAGE / GET_PANEL_ROW /
                     * GET_CTRL の対象 */
    int32_t sub;    /* in: CLICK_TAB で 1 = 閉じる、
                     * CLICK_PANEL で 1 = パネルの外側 */
    uint32_t code;  /* in: KEY のキーコード */
    int32_t x;      /* in: CLICK_CONTENT / DRAW_IMAGE */
    int32_t y;      /* in: CLICK_CONTENT / DRAW_IMAGE */
    uint64_t buf;   /* in: GET_LINES の受け渡し先 */
    uint32_t cap;   /* in: buf の容量 */
    uint32_t len;   /* out: GET_LINES で使ったバイト数 */
    uint32_t count; /* out: GET_LINES で書けた行数 /
                     * GET_STATE のパネル件数 */
    uint32_t exit_req; /* out: KEY(Esc) で終了を促す */
    uint32_t drawn;    /* out: DRAW_IMAGE で描けたか */
    /* GET_STATE のスナップショット (すべて out)。 */
    int32_t state;     /* -1 = 失敗、0 = 未取得、1 = 表示中 */
    int32_t status;    /* HTTP 状態 (参考値) */
    uint32_t zoom;     /* 1..3 */
    uint32_t page_bg;  /* 0 = 既定 */
    uint32_t page_fg;  /* 0 = 既定 */
    int32_t scroll;    /* 先頭の表示行 */
    int32_t line_count;
    int32_t focus;     /* 焦点のリンク (-1 = なし) */
    int32_t ctrl_focus; /* 入力中の部品 (-1 = なし) */
    int32_t link_count;
    int32_t ctrl_count;
    int32_t hist_pos;
    int32_t hist_len;
    uint32_t bmk_on;   /* 現在のページが登録済みか */
    char url[256];     /* アドレス欄 */
    char title[96];    /* 現在のページ題名 */
    char fetch_err[64]; /* state = -1 のときの文 */
    /* 検索 (ページ内検索)。 */
    uint32_t find_mode;
    int32_t find_len;
    int32_t find_last; /* 最後に見つけた行 (-1 = なし) */
    char find_buf[64];
    char focus_url[168]; /* 焦点リンクの URL (フッター用) */
    /* タブ (表示用)。 */
    int32_t tab_count;
    int32_t tab_cur;
    char tab_titles[COMPAT_GUI_BROWSER_TABS][96];
    char tab_urls[COMPAT_GUI_BROWSER_TABS][256];
    /* 画像 (表示寸法と有無)。 */
    int32_t img_disp_w[COMPAT_GUI_BROWSER_IMAGES];
    int32_t img_disp_h[COMPAT_GUI_BROWSER_IMAGES];
    uint8_t img_ok[COMPAT_GUI_BROWSER_IMAGES];
    /* パネル (0=なし 1=ブックマーク 2=履歴 3=消去)。 */
    int32_t panel;
    int32_t panel_sel;
    int32_t panel_top;
    int32_t panel_rows; /* 見えている行数 */
    uint32_t clear_mask; /* panel = 3 の範囲ビット */
    /* GET_PANEL_ROW / GET_CTRL の結果 (out)。 */
    char row_title[96];
    char row_url[256];
    uint32_t ctrl_button; /* GET_CTRL: 1 = ボタン */
    char ctrl_label[48];  /* GET_CTRL: ボタンの文 */
    char ctrl_value[96];  /* GET_CTRL: 入力欄の値 */
} compat_gui_browser;

/* 端末の委譲 (GUI_TERMINAL)。端末はデスクトップの既定画面
 * であり、コマンド実行・履歴・パイプ・環境変数はすべて
 * シェル側に残る。ゲストは端末エミュレータ側 (表示と入力の
 * 受け渡し) だけを担う遠隔描画型で、シェル保持のコンソール
 * グリッドを DRAW_VIEW でサーフェスへ描いてもらう。 */
#define COMPAT_GUI_TERMINAL_GET_VIEW  0
#define COMPAT_GUI_TERMINAL_KEY       1
#define COMPAT_GUI_TERMINAL_DRAW_VIEW 2

typedef struct {
    uint32_t op;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 消費した (行入力へ渡さない)。 */
    uint32_t consumed;
    /* GET_VIEW (out): 表示状態のスナップショット。 */
    int32_t cols;
    int32_t rows;
    int32_t cursor_col;
    int32_t cursor_row;
    int32_t view_offset;
    int32_t hist_count;
    uint32_t gen;      /* コンソール世代 (出力のたびに進む) */
    int32_t text_scale;
} compat_gui_terminal;

/* インストーラの委譲 (GUI_INSTALLER)。ステップ・対象・
 * 構成・ディスク情報はすべてシェル側が保持し、GET_VIEW
 * が描画に必要なスナップショットを返す。KEY は内蔵版の
 * キー処理 (installer_key_dispatch) をシェル側でそのまま
 * 実行し、終了すべきときは exit_req で返す。ディスクの
 * 実体 (モデル名・容量・パーティション表) は表示用に
 * そのまま渡すが、書き込みは一切ゲストから行えない。 */
#define COMPAT_GUI_INSTALLER_GET_VIEW 0
#define COMPAT_GUI_INSTALLER_KEY      1

typedef struct {
    uint32_t op;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc で戻り先が無い)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 表示状態のスナップショット。 */
    int32_t step;       /* install_step の値 */
    int32_t has_disk;
    int32_t kind;       /* install_disk_kind の値 */
    int32_t target;     /* 0 = 自動、1 = データ、2 = 全体 */
    int32_t profile;    /* -1 = 未選択、0 = 標準、1 = 最小 */
    char model[48];     /* ディスクのモデル名 */
    uint32_t sectors;   /* ディスクの総セクタ数 */
    int32_t part_count;
    /* パーティション表 (最大数は install.h の
     * INSTALL_PARTITION_COUNT = 4 と一致させる)。 */
    uint32_t part_type[4];
    int32_t part_bootable[4];
    uint32_t part_start[4];
    uint32_t part_sectors[4];
    int32_t total_files;   /* 標準構成のファイル数 */
    int32_t minimal_files; /* 最小構成のファイル数 */
    int32_t progress;      /* 実行中 0-100 */
    int32_t verified;      /* 完了時の検証済みファイル数 */
    char profile_name[16]; /* 構成名 (表示用、そのまま) */
    char phase[64];        /* 実行中の段階名 (表示用) */
    char error[96];        /* エラー文 (表示用、そのまま) */
} compat_gui_installer;

/* ポリシーエディターの委譲 (GUI_POLICY)。値はすべて
 * シェル側の下書きで保持し、SAVE で設定ファイルへ
 * 書き込む。行の順序は固定: 0 pin_min_len、1
 * pin_require_digit、2 lockout_attempts、3
 * lockout_seconds、4 guest_login、5 store_admin_only、
 * 6 auto_security、7 usb_media。 */
#define COMPAT_GUI_POLICY_GET_VIEW 0
#define COMPAT_GUI_POLICY_KEY      1
#define COMPAT_GUI_POLICY_SAVE     2
#define COMPAT_GUI_POLICY_ROWS     8

typedef struct {
    uint32_t op;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc で戻り先が無い)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 1 = 管理者 (0 = 拒否表示)。 */
    uint32_t is_admin;
    /* GET_VIEW (out): 選択中の行 (0..7) と下書きの値。 */
    int32_t sel;
    int32_t pin_min_len;     /* 4..16 */
    int32_t pin_require_digit;
    int32_t lockout_attempts; /* 1..10 */
    int32_t lockout_seconds;  /* 0/60/300/900/3600 */
    int32_t guest_login;
    int32_t store_admin_only;
    int32_t auto_security;
    int32_t usb_media; /* 0 = 許可、1 = 禁止 */
    /* GET_VIEW (out): 未保存の変更がある。 */
    uint32_t dirty;
    /* SAVE (out): 1 = 保存した。 */
    uint32_t saved;
    /* GET_VIEW (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_policy;

/* タスクマネージャーの委譲 (GUI_TASKMGR)。一覧は
 * セッション台帳の実物で、並びはアプリ ID の昇順で
 * 固定する (GET_VIEW の count と GET_ENTRY の index が
 * ターンをまたいでも対応する)。GET_VIEW は機械全体の
 * 実測値と件数と選択位置を返し、GET_ENTRY は 1 件分の
 * 実測 (サーフェスの確保寸法とバイト数) を返す。KILL は
 * 選択中のセッションをシェル側が終了する。 */
#define COMPAT_GUI_TASKMGR_GET_VIEW  0
#define COMPAT_GUI_TASKMGR_GET_ENTRY 1
#define COMPAT_GUI_TASKMGR_KEY       2
#define COMPAT_GUI_TASKMGR_KILL      3

typedef struct {
    uint32_t op;
    /* GET_ENTRY (in): 一覧の位置 (0..count-1)。 */
    uint32_t index;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 生きているセッションの件数。 */
    uint32_t count;
    /* GET_VIEW (out): 選択中の位置。 */
    int32_t sel;
    /* KILL (out): 1 = 終了した、0 = 拒否/対象なし。 */
    uint32_t killed;
    /* GET_VIEW (out): 起動からの秒数 (タイマ刻みから
     * 実測。刻みが未確定なら 0)。 */
    uint64_t uptime_sec;
    /* GET_VIEW (out): 物理メモリの総量と使用量
     * (PMM のページ数 × ページ寸法)。 */
    uint64_t mem_total;
    uint64_t mem_used;
    /* GET_VIEW (out): カーネルヒープの総量と使用量
     * (バイト数)。 */
    uint64_t heap_total;
    uint64_t heap_used;
    /* GET_ENTRY (out): アプリ ID (デスクトップの並び)。 */
    int32_t app_id;
    /* GET_ENTRY (out): 1 = タスクマネージャー自身。 */
    uint32_t is_self;
    /* GET_ENTRY (out): サーフェスの表示寸法と、確保
     * 済みサーフェスのバイト数 (確保寸法 × 画素寸法)。 */
    uint32_t surf_w;
    uint32_t surf_h;
    uint64_t surf_bytes;
    /* GET_ENTRY (out): アプリ名 (現在の言語)。 */
    char name[32];
    /* GET_VIEW / KILL (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_taskmgr;

/* 監査ログビューアーの委譲 (GUI_AUDITVIEW)。GET_VIEW は
 * 件数・選択位置と audit_verify の実結果を返し、
 * GET_ENTRY は解析済みの 1 件分 (seq・時刻・イベント・
 * 詳細・hash 先頭 16 桁) を返す。並びは古い順で固定
 * (index 0 = 最古)。VERIFY は連鎖検証をその場で
 * やり直す。レイアウトは gui_auditview_io
 * (apps/guiabi.h) と一致させる。 */
#define COMPAT_GUI_AUDITVIEW_GET_VIEW  0
#define COMPAT_GUI_AUDITVIEW_GET_ENTRY 1
#define COMPAT_GUI_AUDITVIEW_KEY       2
#define COMPAT_GUI_AUDITVIEW_VERIFY    3

typedef struct {
    uint32_t op;
    /* GET_ENTRY (in): 一覧の位置 (0 = 最古)。 */
    uint32_t index;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 1 = 復号前で中身が読めない。 */
    uint32_t sealed;
    /* GET_VIEW / VERIFY (out): audit_verify の戻り値
     * (0 = 連鎖は正しい、-1 = 壊れている、
     * -2 = 形式が壊れている/読めない)。 */
    int32_t verify_rc;
    /* GET_VIEW (out): エントリの件数。 */
    uint32_t total;
    /* GET_VIEW (out): 最初に壊れていた seq (無ければ 0)。 */
    int32_t bad_seq;
    /* GET_VIEW (out): 選択中の位置。 */
    int32_t sel;
    /* GET_ENTRY (out): 通し番号。 */
    uint32_t seq;
    /* GET_ENTRY (out): "YYYY-MM-DD HH:MM:SS"。 */
    char time[20];
    /* GET_ENTRY (out): イベント名。 */
    char event[25];
    /* GET_ENTRY (out): 詳細。 */
    char detail[49];
    /* GET_ENTRY (out): hash の先頭 16 桁 (16 進)。 */
    char hash[17];
    /* GET_VIEW / VERIFY (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_auditview;

/* ディスク管理の委譲 (GUI_DISKMGMT)。GET_VIEW は接続
 * ディスク数・選択位置とシステムディスクの状態
 * (インストール済みか、暗号化、ファイル使用量、
 * 復元ポイント数) を返し、GET_DEV は接続ディスク
 * 1 台分、GET_PART は選択中ディスクのパーティション
 * 1 件分 (MBR をその場で読んで解析)、GET_SNAP は
 * 復元ポイント 1 件分を返す。SYNC はシェル側で
 * ディスクへの書き戻しをその場で実行する。
 * レイアウトは gui_diskmgmt_io (apps/guiabi.h) と
 * 一致させる。 */
#define COMPAT_GUI_DISKMGMT_GET_VIEW 0
#define COMPAT_GUI_DISKMGMT_GET_DEV  1
#define COMPAT_GUI_DISKMGMT_GET_PART 2
#define COMPAT_GUI_DISKMGMT_KEY      3
#define COMPAT_GUI_DISKMGMT_SYNC     4
#define COMPAT_GUI_DISKMGMT_GET_SNAP 5

typedef struct {
    uint32_t op;
    /* GET_DEV / GET_PART / GET_SNAP (in): 一覧の位置。 */
    uint32_t index;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 接続ディスク数。 */
    uint32_t dev_count;
    /* GET_VIEW (out): 選択中の位置。 */
    int32_t sel;
    /* GET_VIEW (out): 選択中ディスクのパーティション数。 */
    uint32_t part_count;
    /* GET_VIEW (out): システムディスクがあるか。 */
    uint32_t disk_present;
    /* GET_VIEW (out): インストール済みか。 */
    uint32_t installed;
    /* GET_VIEW (out): 0 = 暗号化オフ、1 = オン (解除済み)、
     * 2 = オン (ロック中)。 */
    uint32_t fde_state;
    /* GET_VIEW (out): データ領域パーティションがあるか。 */
    uint32_t data_part;
    /* GET_VIEW (out): VFS のファイル数。 */
    uint32_t file_count;
    /* GET_VIEW (out): 復元ポイント数。 */
    uint32_t snap_count;
    /* SYNC (out): persist_force_sync の戻り値
     * (1 = 同期した、0 = 対象なし、-1 = 失敗)。 */
    int32_t sync_rc;
    /* GET_VIEW (out): システムディスクの総セクタ数。 */
    uint64_t disk_sectors;
    /* GET_VIEW (out): VFS ファイルの総容量 (バイト)。 */
    uint64_t files_bytes;
    /* GET_DEV (out): 機器番号 (0 = システム)。 */
    uint32_t dev_index;
    /* GET_DEV (out): システムディスクかどうか。 */
    uint32_t is_system;
    /* GET_DEV (out): 総セクタ数。 */
    uint64_t sectors;
    /* GET_DEV (out): 種別 ("ata" / "usb" 等)。 */
    char kind[12];
    /* GET_DEV (out): モデル名 (システムのみ、他は空)。 */
    char model[48];
    /* GET_PART (out): パーティション種別バイト。 */
    uint32_t part_type;
    /* GET_PART (out): 起動フラグ。 */
    uint32_t part_bootable;
    /* GET_PART (out): 開始 LBA。 */
    uint32_t part_start;
    /* GET_PART (out): セクタ数。 */
    uint32_t part_sectors;
    /* GET_SNAP (out): 復元ポイント名。 */
    char snap_name[32];
    /* GET_SNAP (out): "YYYY-MM-DD HH:MM:SS"。 */
    char snap_time[20];
    /* GET_SNAP (out): 含まれるファイル数。 */
    uint32_t snap_files;
    /* GET_VIEW / SYNC (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_diskmgmt;

/* デバイスマネージャーの委譲 (GUI_DEVMGR)。GET_VIEW は
 * 一覧の件数・選択位置・先頭行と状態の内訳を返し、
 * GET_DEV は 1 件分 (分類・名前・状態・詳細) を返す。
 * 一覧は呼び出しのたびにシェル側で実列挙から組み直す
 * (CPU・メモリ・表示・ストレージ・ネットワーク・
 * 音声・入力・USB コントローラと接続機器・カメラ・
 * 時計・電源・乱数・読み込み済みドライバ・PCI 機能)。
 * 状態は 0 = 動作中、1 = 見つからない、
 * 2 = ドライバなし。レイアウトは gui_devmgr_io
 * (apps/guiabi.h) と一致させる。 */
#define COMPAT_GUI_DEVMGR_GET_VIEW 0
#define COMPAT_GUI_DEVMGR_GET_DEV  1
#define COMPAT_GUI_DEVMGR_KEY      2

#define COMPAT_GUI_DEVMGR_ST_WORKING  0
#define COMPAT_GUI_DEVMGR_ST_NOTFOUND 1
#define COMPAT_GUI_DEVMGR_ST_NODRIVER 2

typedef struct {
    uint32_t op;
    /* GET_DEV (in): 一覧の位置。 */
    uint32_t index;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 一覧の件数。 */
    uint32_t dev_count;
    /* GET_VIEW (out): 選択中の位置。 */
    int32_t sel;
    /* GET_VIEW (out): 表示先頭行。 */
    int32_t top;
    /* GET_VIEW (out): 動作中の件数。 */
    uint32_t working_count;
    /* GET_VIEW (out): ドライバなしの件数。 */
    uint32_t nodriver_count;
    /* GET_DEV (out): 状態 (上の定数)。 */
    uint32_t state;
    /* GET_DEV (out): 分類 (表示用)。 */
    char category[16];
    /* GET_DEV (out): 名前 (表示用)。 */
    char name[56];
    /* GET_DEV (out): 詳細 (表示用、そのまま)。 */
    char detail[128];
    /* GET_VIEW (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_devmgr;

/* パフォーマンスモニターの委譲 (GUI_PERFMON)。
 * GET_VIEW は実測値 (物理メモリ・カーネルヒープ・
 * 稼働時間・コア数・セッション台帳・表面メモリ合計)
 * を返す。すべて呼び出し時点の実測で、推定値は
 * 含めない。CPU 使用率は測定機構が無いため出さない。
 * 履歴グラフはゲストが 1 秒ごとの TICK で積む。
 * レイアウトは gui_perfmon_io (apps/guiabi.h) と
 * 一致させる。 */
#define COMPAT_GUI_PERFMON_GET_VIEW 0
#define COMPAT_GUI_PERFMON_KEY      1

typedef struct {
    uint32_t op;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 起動中のコア数。 */
    uint32_t cpu_count;
    /* GET_VIEW (out): 実行中ゲストセッション数。 */
    uint32_t session_count;
    /* GET_VIEW (out): タイマティック毎秒。 */
    uint32_t tick_rate;
    /* GET_VIEW (out): 稼働秒数。 */
    uint64_t uptime_sec;
    /* GET_VIEW (out): 物理メモリ総量 (バイト)。 */
    uint64_t mem_total;
    /* GET_VIEW (out): 物理メモリ使用量 (バイト)。 */
    uint64_t mem_used;
    /* GET_VIEW (out): 物理メモリ空き (バイト)。 */
    uint64_t mem_free;
    /* GET_VIEW (out): カーネルヒープ総量 (バイト)。 */
    uint64_t heap_total;
    /* GET_VIEW (out): カーネルヒープ使用量 (バイト)。 */
    uint64_t heap_used;
    /* GET_VIEW (out): カーネルヒープ空き (バイト)。 */
    uint64_t heap_free;
    /* GET_VIEW (out): ゲスト表面メモリ合計 (バイト)。 */
    uint64_t surf_bytes;
    /* GET_VIEW (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_perfmon;

/* Prism Security の委譲 (GUI_PRISMSEC)。完全性
 * スキャン・監査ログの振る舞い判定・ポリシー姿勢の
 * 判定・ベースライン更新はすべてシェル側に残り、
 * ゲストは GET_VIEW / GET_FINDING のスナップショット
 * を描画するだけ。秘密情報は渡さない (ファイル名と
 * 判定結果のみ)。レイアウトは gui_prismsec_io
 * (apps/guiabi.h) と一致させる。
 * severity: 0 = 情報、1 = 警告、2 = 高。
 * category: 0 = 完全性、1 = 振る舞い、2 = 姿勢、
 * 3 = 監査ログ。chain_rc: 0 = 正常、-1 = 破損、
 * -2 = 読めない、1 = 復号前。 */
#define COMPAT_GUI_PRISMSEC_GET_VIEW    0
#define COMPAT_GUI_PRISMSEC_GET_FINDING 1
#define COMPAT_GUI_PRISMSEC_KEY         2
#define COMPAT_GUI_PRISMSEC_SCAN        3
#define COMPAT_GUI_PRISMSEC_BASELINE    4

typedef struct {
    uint32_t op;
    /* GET_FINDING (in): 検出の番号。 */
    uint32_t index;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 選択位置。 */
    int32_t sel;
    /* GET_VIEW (out): 検出総数。 */
    uint32_t findings;
    /* GET_VIEW (out): 警告以上の件数。 */
    uint32_t warnings;
    /* GET_VIEW (out): 情報の件数。 */
    uint32_t infos;
    /* GET_VIEW (out): 基準値があるか。 */
    uint32_t baseline_exists;
    /* GET_VIEW (out): 基準値のファイル数。 */
    uint32_t baseline_files;
    /* GET_VIEW (out): 実測した保護ファイル数。 */
    uint32_t scanned_files;
    /* GET_VIEW (out): 監査ログ件数。 */
    uint32_t audit_entries;
    /* GET_VIEW (out): ハッシュチェーン検証結果。 */
    int32_t chain_rc;
    /* GET_VIEW (out): 許可リストで止めたアプリ数。 */
    uint32_t denied_apps;
    /* GET_VIEW (out): 実行中ゲストセッション数。 */
    uint32_t sessions;
    /* GET_FINDING (out): 深刻度。 */
    uint32_t severity;
    /* GET_FINDING (out): 分類。 */
    uint32_t category;
    /* GET_FINDING (out): 表示文 (そのまま)。 */
    char text[96];
    /* GET_VIEW (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_prismsec;

/* バックアップの委譲 (GUI_BACKUP)。作成・復元・
 * 削除の実行と管理者判定はすべてシェル側に残り、
 * ゲストは一覧のスナップショットを描画するだけ。
 * 対象はユーザーファイルのみで、保護ファイルと
 * 鍵は含めない (平文で鍵を複製しない)。形式は
 * ZIP (backup-YYYYMMDD-HHMMSS.zip)。管理者限定。
 * レイアウトは gui_backup_io (apps/guiabi.h) と
 * 一致させる。 */
#define COMPAT_GUI_BACKUP_GET_VIEW  0
#define COMPAT_GUI_BACKUP_GET_ENTRY 1
#define COMPAT_GUI_BACKUP_KEY       2
#define COMPAT_GUI_BACKUP_CREATE    3
#define COMPAT_GUI_BACKUP_RESTORE   4
#define COMPAT_GUI_BACKUP_DELETE    5

typedef struct {
    uint32_t op;
    /* GET_ENTRY (in): バックアップの番号。 */
    uint32_t index;
    /* KEY (in): デスクトップのキーコード。 */
    uint32_t code;
    /* KEY (out): 1 = 終了を促す (Esc)。 */
    uint32_t exit_req;
    /* GET_VIEW (out): 選択位置。 */
    int32_t sel;
    /* GET_VIEW (out): バックアップ数。 */
    uint32_t count;
    /* GET_VIEW (out): バックアップ対象のファイル数。 */
    uint32_t user_files;
    /* GET_VIEW (out): 対象ファイルの合計バイト数。 */
    uint64_t user_bytes;
    /* GET_ENTRY (out): 中のファイル数。 */
    uint32_t files;
    /* GET_ENTRY (out): アーカイブのバイト数。 */
    uint64_t size;
    /* GET_ENTRY (out): 中身の合計バイト数。 */
    uint64_t content_bytes;
    /* GET_ENTRY (out): アーカイブ名。 */
    char name[32];
    /* GET_VIEW (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_backup;

/* Prism-V の委譲 (GUI_PRISMV)。VM 本体・イメージ・
 * 実行はすべてシェル側に残り、ゲストは一覧と
 * コンソール画面を描画してキーを渡すだけ。
 * レイアウトは gui_prismv_io (apps/guiabi.h) と
 * 一致させる。 */
#define COMPAT_GUI_PRISMV_GET_VIEW   0
#define COMPAT_GUI_PRISMV_GET_ENTRY  1
#define COMPAT_GUI_PRISMV_GET_SCREEN 2
#define COMPAT_GUI_PRISMV_KEY        3
#define COMPAT_GUI_PRISMV_START      4
#define COMPAT_GUI_PRISMV_STOP       5
#define COMPAT_GUI_PRISMV_RESET      6
#define COMPAT_GUI_PRISMV_CREATE     7
#define COMPAT_GUI_PRISMV_SEND_KEY   8
#define COMPAT_GUI_PRISMV_CONSOLE    9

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
} compat_gui_prismv;

/* アーカイブマネージャーの委譲 (GUI_ARCHIVE)。
 * ZIP の作成・一覧・展開・プレビューの実行はすべて
 * シェル側に残り、ゲストは画面を描画してキーと
 * クリックを渡すだけ。対象はユーザーファイルのみで
 * 保護ファイルは含めないため管理者限定にはしない。
 * レイアウトは gui_archive_io (apps/guiabi.h) と
 * 一致させる。画面 (pane): 0 = ZIP 一覧、1 = 中身
 * 一覧、2 = 作成のファイル選択、3 = プレビュー。 */
#define COMPAT_GUI_ARCHIVE_GET_VIEW    0
#define COMPAT_GUI_ARCHIVE_GET_ROW     1
#define COMPAT_GUI_ARCHIVE_KEY         2
#define COMPAT_GUI_ARCHIVE_OPEN        3
#define COMPAT_GUI_ARCHIVE_CREATE_BEGIN 4
#define COMPAT_GUI_ARCHIVE_TOGGLE      5
#define COMPAT_GUI_ARCHIVE_SELECT_ALL  6
#define COMPAT_GUI_ARCHIVE_CREATE      7
#define COMPAT_GUI_ARCHIVE_EXTRACT     8
#define COMPAT_GUI_ARCHIVE_EXTRACT_ALL 9
#define COMPAT_GUI_ARCHIVE_PREVIEW     10
#define COMPAT_GUI_ARCHIVE_BACK        11
#define COMPAT_GUI_ARCHIVE_GET_PREVIEW 12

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
} compat_gui_archive;

/* APIクライアントの委譲 (COMPAT_GUI_APICLIENT)。
 * 送信の実行はシェル側に残る: 宛先 (host / port /
 * https) と組み立て済みリクエストを受け取り、
 * シェルが送信前検証 (メソッド・Host 一致・
 * Content-Length 一致) をしてから平文 TCP か
 * TLS 1.2 (証明書ピンニング、ブラウザとピン
 * ストア共有、初回は trust-on-first-use で保存)
 * で送り、生のレスポンスをゲストのバッファへ
 * 返す。シェル側の秘密 (Cookie・PIN 等) は
 * 一切渡さない。レイアウトは gui_apiclient_io
 * (apps/guiabi.h) と一致させる。 */
#define COMPAT_GUI_APICLIENT_SEND 0
#define COMPAT_GUI_APICLIENT_REPORT_MODE 1
#define COMPAT_GUI_APICLIENT_REQ_MAX 8192
#define COMPAT_GUI_APICLIENT_RESP_MAX 32768
/* result (out): 0 = 応答が届いた (状態コードは
 * ゲストが解析する)。 */
#define COMPAT_GUI_APICLIENT_OK          0
#define COMPAT_GUI_APICLIENT_ERR_CONNECT 1
#define COMPAT_GUI_APICLIENT_ERR_TLS     2
#define COMPAT_GUI_APICLIENT_ERR_TIMEOUT 3
#define COMPAT_GUI_APICLIENT_ERR_REFUSED 4
#define COMPAT_GUI_APICLIENT_ERR_SEND    5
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
    uint32_t result;   /* out: COMPAT_GUI_APICLIENT_* */
    uint32_t truncated; /* out: 上限・途中切断 */
    uint32_t pin_state; /* out */
    uint32_t mode;     /* REPORT_MODE (in): 画面
                        * モード 0=通常 1=一覧
                        * 2=保存名入力。Esc の転送
                        * 判定にシェルが使う */
    char host[128];    /* in */
    char error[128];   /* out: 失敗の理由 (表示用) */
} compat_gui_apiclient;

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
/* スタートアップ管理の委譲 (GUI_STARTUP)。GET_VIEW は
 * 件数と有効数、GET_ENTRY は 1 件分 (名前・キー・
 * 有効か・表示/許可/管理者限定の状態)、TOGGLE は
 * 指定位置の有効/無効を切り替えて startup.txt へ
 * 保存する。レイアウトは gui_startup_io
 * (apps/guiabi.h) と一致させる。 */
#define COMPAT_GUI_STARTUP_GET_VIEW  0
#define COMPAT_GUI_STARTUP_GET_ENTRY 1
#define COMPAT_GUI_STARTUP_TOGGLE    2

typedef struct {
    uint32_t op;
    /* GET_ENTRY / TOGGLE (in): 一覧の位置。 */
    uint32_t index;
    /* GET_VIEW / TOGGLE (out): 一覧の件数。 */
    uint32_t count;
    /* GET_VIEW / TOGGLE (out): 有効な件数。 */
    uint32_t enabled_count;
    /* GET_VIEW (out): 読めなかった行の数。 */
    uint32_t corrupt;
    /* GET_ENTRY / TOGGLE (out): 0 = 成功。 */
    uint32_t result;
    /* GET_ENTRY / TOGGLE (out): 有効か。 */
    uint32_t enabled;
    /* GET_ENTRY (out): 表示されているか (非表示でない)。 */
    uint32_t visible;
    /* GET_ENTRY (out): 許可リストで許可されているか。 */
    uint32_t allowed;
    /* GET_ENTRY (out): 管理者限定アプリか。 */
    uint32_t admin_only;
    /* GET_VIEW (out): 現在のユーザーが管理者か。 */
    uint32_t is_admin;
    /* GET_ENTRY / TOGGLE (out): アプリ名 (表示言語)。 */
    char name[64];
    /* GET_ENTRY / TOGGLE (out): アプリキー。 */
    char key[32];
    /* TOGGLE (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_startup;

/* アンインストーラーの委譲 (GUI_UNINSTALLER)。
 * GET_VIEW は件数の内訳、GET_ENTRY は 1 件分
 * (Store 導入分が先、組み込みが後)、REMOVE は
 * Store 導入分の実削除。組み込みは削除できず
 * 理由コードを返す。レイアウトは
 * gui_uninstaller_io (apps/guiabi.h) と一致させる。 */
#define COMPAT_GUI_UNINSTALLER_GET_VIEW  0
#define COMPAT_GUI_UNINSTALLER_GET_ENTRY 1
#define COMPAT_GUI_UNINSTALLER_REMOVE    2

/* 種別と削除できない理由。 */
#define COMPAT_GUI_UNINSTALLER_STORE   0
#define COMPAT_GUI_UNINSTALLER_BUILTIN 1
#define COMPAT_GUI_UNINSTALLER_R_NONE    0
#define COMPAT_GUI_UNINSTALLER_R_BUILTIN 1
#define COMPAT_GUI_UNINSTALLER_R_UNSAFE  2
#define COMPAT_GUI_UNINSTALLER_R_POLICY  3
#define COMPAT_GUI_UNINSTALLER_R_GUEST   4

typedef struct {
    uint32_t op;
    /* GET_ENTRY / REMOVE (in): 一覧の位置。 */
    uint32_t index;
    /* GET_VIEW / REMOVE (out): 一覧の総件数。 */
    uint32_t count;
    /* GET_VIEW (out): Store 導入分の件数。 */
    uint32_t store_count;
    /* GET_VIEW (out): 組み込みの件数。 */
    uint32_t builtin_count;
    /* GET_VIEW (out): 読めなかった記録行の数。 */
    uint32_t corrupt;
    /* GET_ENTRY / REMOVE (out): 0 = 成功。 */
    uint32_t result;
    /* GET_ENTRY (out): 種別 (STORE / BUILTIN)。 */
    uint32_t kind;
    /* GET_ENTRY (out): 実際に削除できるか。 */
    uint32_t removable;
    /* GET_ENTRY / REMOVE (out): 削除できない理由。 */
    uint32_t reason;
    /* GET_ENTRY (out): ファイルの実サイズ (組み込みは 0)。 */
    uint64_t size;
    /* GET_ENTRY / REMOVE (out): アプリ名。 */
    char name[64];
    /* GET_ENTRY (out): 版とファイル名、またはキー。 */
    char detail[64];
    /* REMOVE (out): 状態文 (表示用、そのまま)。 */
    char status[128];
} compat_gui_uninstaller;

/* ディスク使用量アナライザーの委譲 (GUI_DISKUSAGE)。
 * GET_VIEW は合計とカテゴリ別集計、GET_BIG は
 * 大きいファイル 1 件分。ファイルの中身は読まず、
 * 保護ファイルは合計にだけ数えて名前を出さない。
 * レイアウトは gui_diskusage_io (apps/guiabi.h)
 * と一致させる。 */
#define COMPAT_GUI_DISKUSAGE_GET_VIEW 0
#define COMPAT_GUI_DISKUSAGE_GET_BIG  1
#define COMPAT_GUI_DISKUSAGE_CATS     9

typedef struct {
    uint32_t op;
    /* GET_BIG (in): 大きい順の位置。 */
    uint32_t index;
    /* GET_VIEW (out): 全ファイル数と総バイト数。 */
    uint32_t total_count;
    uint64_t total_bytes;
    /* GET_VIEW (out): 組み込み / ユーザーファイル内訳。 */
    uint32_t builtin_count;
    uint64_t builtin_bytes;
    uint32_t user_count;
    uint64_t user_bytes;
    /* GET_VIEW (out): カテゴリ別 (diskcore.h の順)。 */
    uint32_t cat_count[COMPAT_GUI_DISKUSAGE_CATS];
    uint64_t cat_bytes[COMPAT_GUI_DISKUSAGE_CATS];
    /* GET_VIEW (out): 大きいファイル一覧の件数。 */
    uint32_t largest_count;
    /* GET_BIG (out): 0 = 成功。 */
    uint32_t result;
    /* GET_BIG (out): カテゴリと実サイズ。 */
    uint32_t cat;
    uint64_t size;
    /* GET_BIG (out): ファイル名 (保護ファイルは出ない)。 */
    char name[32];
} compat_gui_diskusage;

/* 高速ファイル検索の委譲 (COMPAT_GUI_FILESEARCH)。
 * レイアウトは gui_filesearch_io
 * (apps/guiabi.h) と一致させる。検索はシェル側で、
 * ファイルの中身は読まず、保護ファイルは結果に
 * 出さない (除外件数だけ返す)。 */
#define COMPAT_GUI_FILESEARCH_QUERY 0
#define COMPAT_GUI_FILESEARCH_GET   1
#define COMPAT_GUI_FILESEARCH_OPEN  2
#define COMPAT_GUI_FILESEARCH_MAX   64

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
} compat_gui_filesearch;

/* 重複ファイル検索の委譲 (COMPAT_GUI_DUPFINDER)。
 * レイアウトは gui_dupfinder_io
 * (apps/guiabi.h) と一致させる。走査・ハッシュ・
 * 削除はシェル側。保護ファイルは対象外で名前も
 * 出さず、組み込みは削除不可として表示する。 */
#define COMPAT_GUI_DUPFINDER_SCAN   0
#define COMPAT_GUI_DUPFINDER_GET    1
#define COMPAT_GUI_DUPFINDER_DELETE 2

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
} compat_gui_dupfinder;

/* ファイル完全消去の委譲 (COMPAT_GUI_SHREDDER)。レイアウトは
 * gui_shredder_io (apps/guiabi.h) と一致させる。
 * 上書きと削除はシェル側。保護ファイルと組み込みは
 * 一覧に出さず、件数だけ返す。 */
#define COMPAT_GUI_SHREDDER_LIST  0
#define COMPAT_GUI_SHREDDER_GET   1
#define COMPAT_GUI_SHREDDER_SHRED 2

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
} compat_gui_shredder;

/* システム情報の委譲。レイアウトは gui_sysinfo_io と一致。 */
#define COMPAT_GUI_SYSINFO_LIST 0
#define COMPAT_GUI_SYSINFO_GET  1
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    char line[160];
} compat_gui_sysinfo;

/* フォント管理の委譲。レイアウトは gui_fontmgr_io と一致。 */
#define COMPAT_GUI_FONTMGR_LIST 0
#define COMPAT_GUI_FONTMGR_GET  1
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    char line[160];
} compat_gui_fontmgr;

/* タスクスケジューラの委譲。レイアウトは gui_scheduler_io と一致。 */
#define COMPAT_GUI_SCHEDULER_LIST   0
#define COMPAT_GUI_SCHEDULER_GET    1
#define COMPAT_GUI_SCHEDULER_ADD    2
#define COMPAT_GUI_SCHEDULER_TOGGLE 3
#define COMPAT_GUI_SCHEDULER_DELETE 4
#define COMPAT_GUI_SCHEDULER_RUN    5
#define COMPAT_GUI_SCHEDULER_HIST   6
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
} compat_gui_scheduler;

/* クリップボード履歴の委譲。レイアウトは gui_cliphist_io と一致。 */
#define COMPAT_GUI_CLIPHIST_LIST   0
#define COMPAT_GUI_CLIPHIST_GET    1
#define COMPAT_GUI_CLIPHIST_RECOPY 2
#define COMPAT_GUI_CLIPHIST_PIN    3
#define COMPAT_GUI_CLIPHIST_DELETE 4
#define COMPAT_GUI_CLIPHIST_CLEAR  5
#define COMPAT_GUI_CLIPHIST_TOGGLE 6
#define COMPAT_GUI_CLIPHIST_MAX    7
#define COMPAT_GUI_CLIPHIST_EXPIRE 8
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
} compat_gui_cliphist;

/* パスワードマネージャーの委譲。レイアウトは gui_vault_io と一致。 */
#define COMPAT_GUI_VAULT_LIST 0
#define COMPAT_GUI_VAULT_GET 1
#define COMPAT_GUI_VAULT_BEGIN_ADD 2
#define COMPAT_GUI_VAULT_BEGIN_EDIT 3
#define COMPAT_GUI_VAULT_DELETE 4
#define COMPAT_GUI_VAULT_REVEAL 5
#define COMPAT_GUI_VAULT_COPY 6
#define COMPAT_GUI_VAULT_LOCK 7
#define COMPAT_GUI_VAULT_SEARCH 8
#define COMPAT_GUI_VAULT_CLEAR_SEARCH 9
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
} compat_gui_vault;

/* パスワード生成器の委譲。レイアウトは gui_pwgen_io と一致。 */
#define COMPAT_GUI_PWGEN_STATE 0
#define COMPAT_GUI_PWGEN_GENERATE 1
#define COMPAT_GUI_PWGEN_COPY 2
#define COMPAT_GUI_PWGEN_SAVE_VAULT 3
#define COMPAT_GUI_PWGEN_SET_LEN 4
#define COMPAT_GUI_PWGEN_TOGGLE 5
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
} compat_gui_pwgen;

/* ファイル暗号化の委譲。レイアウトは gui_filecrypt_io と一致。 */
#define COMPAT_GUI_FILECRYPT_LIST 0
#define COMPAT_GUI_FILECRYPT_GET 1
#define COMPAT_GUI_FILECRYPT_SELECT 2
#define COMPAT_GUI_FILECRYPT_ENCRYPT 3
#define COMPAT_GUI_FILECRYPT_DECRYPT 4
#define COMPAT_GUI_FILECRYPT_CANCEL_PW 5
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
} compat_gui_filecrypt;

/* 認証アプリの委譲。レイアウトは gui_totpapp_io と一致。
 * シークレットとコードは含めない。 */
#define COMPAT_GUI_TOTPAPP_LIST 0
#define COMPAT_GUI_TOTPAPP_GET 1
#define COMPAT_GUI_TOTPAPP_BEGIN_ADD 2
#define COMPAT_GUI_TOTPAPP_COPY 3
#define COMPAT_GUI_TOTPAPP_DELETE 4
#define COMPAT_GUI_TOTPAPP_LOCK 5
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
} compat_gui_totpapp;

/* 証明書マネージャーの委譲。レイアウトは gui_certmgr_io
 * と一致。秘密鍵の中身は含めない。 */
#define COMPAT_GUI_CERTMGR_LIST 0
#define COMPAT_GUI_CERTMGR_GET 1
#define COMPAT_GUI_CERTMGR_DETAIL 2
#define COMPAT_GUI_CERTMGR_BEGIN_DELETE 3
#define COMPAT_GUI_CERTMGR_CONFIRM_DELETE 4
#define COMPAT_GUI_CERTMGR_CANCEL_DELETE 5
#define COMPAT_GUI_CERTMGR_KIND_PIN 0
#define COMPAT_GUI_CERTMGR_KIND_MAILPIN 1
#define COMPAT_GUI_CERTMGR_KIND_PUBKEY 2
#define COMPAT_GUI_CERTMGR_KIND_PRIVKEY 3
#define COMPAT_GUI_CERTMGR_KIND_UPDATEKEY 4
#define COMPAT_GUI_CERTMGR_KIND_CERTFILE 5
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t kind;
    uint32_t state;
    uint32_t is_admin;
    uint32_t can_delete;
    uint32_t detail_rows;
    uint32_t detail_line;
    char name[96];
    char summary[128];
    char text[192];
    char status[192];
} compat_gui_certmgr;

/* ファイアウォール管理の委譲。レイアウトは
 * gui_firewall_io と一致。管理者専用。 */
#define COMPAT_GUI_FIREWALL_LIST 0
#define COMPAT_GUI_FIREWALL_GET 1
#define COMPAT_GUI_FIREWALL_ADD 2
#define COMPAT_GUI_FIREWALL_DELETE 3
#define COMPAT_GUI_FIREWALL_TOGGLE 4
#define COMPAT_GUI_FIREWALL_SET_DEFAULT 5
#define COMPAT_GUI_FIREWALL_CLEAR 6
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t is_admin;
    uint32_t default_in;
    uint32_t default_out;
    uint32_t dir;
    uint32_t action;
    uint32_t proto;
    uint32_t enabled;
    uint32_t hits;
    uint32_t default_hits_in;
    uint32_t default_hits_out;
    uint32_t established_hits;
    uint32_t exception_hits;
    char peer[24];
    char port_text[8];
    char text[128];
    char status[192];
} compat_gui_firewall;

/* セキュリティ診断の委譲。レイアウトは gui_seccheck_io
 * と一致。管理者専用。 */
#define COMPAT_GUI_SECCHECK_LIST 0
#define COMPAT_GUI_SECCHECK_GET 1
#define COMPAT_GUI_SECCHECK_SAVE 2
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t is_admin;
    uint32_t grade;
    uint32_t ok_count;
    uint32_t warn_count;
    uint32_t bad_count;
    uint32_t unknown_count;
    char title[96];
    char text[224];
    char status[192];
} compat_gui_seccheck;

/* USB認証キー管理の委譲。レイアウトは gui_usbkey_io
 * と一致。管理者専用。 */
#define COMPAT_GUI_USBKEY_LIST 0
#define COMPAT_GUI_USBKEY_GET 1
#define COMPAT_GUI_USBKEY_REGISTER 2
#define COMPAT_GUI_USBKEY_REVOKE 3
#define COMPAT_GUI_USBKEY_SETMODE 4
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t is_admin;
    uint32_t mode;
    uint32_t medium;
    uint32_t media_blocked;
    uint32_t present;
    char label[32];
    char title[96];
    char text[224];
    char status[192];
} compat_gui_usbkey;

/* 監査レポート生成の委譲。レイアウトは
 * gui_auditreport_io と一致。管理者専用。 */
#define COMPAT_GUI_AUDITREPORT_LIST 0
#define COMPAT_GUI_AUDITREPORT_GET 1
#define COMPAT_GUI_AUDITREPORT_SAVE_TEXT 2
#define COMPAT_GUI_AUDITREPORT_SAVE_HTML 3
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t is_admin;
    uint32_t sealed;
    uint32_t period;
    uint32_t total;
    uint32_t login_ok;
    uint32_t login_fail;
    uint32_t deny;
    uint32_t security_total;
    int32_t verify_rc;
    int32_t bad_seq;
    char range_text[32];
    char title[96];
    char text[224];
    char status[192];
} compat_gui_auditreport;

/* 秘密メモの委譲。レイアウトは gui_secnotes_io と
 * 一致。平文は渡らない。 */
#define COMPAT_GUI_SECNOTES_LIST 0
#define COMPAT_GUI_SECNOTES_BEGIN_ADD 1
#define COMPAT_GUI_SECNOTES_BEGIN_EDIT 2
#define COMPAT_GUI_SECNOTES_VIEW 3
#define COMPAT_GUI_SECNOTES_DELETE 4
#define COMPAT_GUI_SECNOTES_COPY 5
#define COMPAT_GUI_SECNOTES_LOCK 6
#define COMPAT_GUI_SECNOTES_SEARCH 7
#define COMPAT_GUI_SECNOTES_CLEAR_SEARCH 8
typedef struct {
    uint32_t op;
    uint32_t index;
    uint32_t rows;
    uint32_t result;
    uint32_t state;
    uint32_t total;
    uint32_t input_len;
    uint32_t field;
    uint32_t body_len;
    uint32_t body_lines;
    char status[192];
} compat_gui_secnotes;

/* リモートデスクトップの委譲 (COMPAT_GUI_VNC)。
 * レイアウトは gui_vnc_io (apps/guiabi.h) と一致。
 * 接続・認証・フレームバッファ保持と描画はシェル側。
 * パスワードはシェルが入力を横取りして保持し、
 * ゲストには長さだけが渡る。 */
#define COMPAT_GUI_VNC_STATUS 0
#define COMPAT_GUI_VNC_CONNECT 1
#define COMPAT_GUI_VNC_DISCONNECT 2
#define COMPAT_GUI_VNC_POLL 3
#define COMPAT_GUI_VNC_KEY 4
#define COMPAT_GUI_VNC_POINTER 5
#define COMPAT_GUI_VNC_SET_PWFOCUS 6
#define COMPAT_GUI_VNC_CLEAR_PW 7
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
} compat_gui_vnc;

/* FTP クライアントの委譲 (COMPAT_GUI_FTP)。
 * レイアウトは gui_ftp_io (apps/guiabi.h) と一致。
 * 接続・認証・転送とファイル保存はシェル側。
 * パスワードはシェルが入力を横取りして保持し、
 * ゲストには長さだけが渡る (保存もしない)。
 * SFTP は SSH 基盤が無いため未対応。 */
#define COMPAT_GUI_FTP_STATUS 0
#define COMPAT_GUI_FTP_CONNECT 1
#define COMPAT_GUI_FTP_DISCONNECT 2
#define COMPAT_GUI_FTP_LIST_REMOTE 3
#define COMPAT_GUI_FTP_LIST_LOCAL 4
#define COMPAT_GUI_FTP_GET_ROW 5
#define COMPAT_GUI_FTP_RETR 6
#define COMPAT_GUI_FTP_STOR 7
#define COMPAT_GUI_FTP_DELE 8
#define COMPAT_GUI_FTP_CWD 9
#define COMPAT_GUI_FTP_SET_PWFOCUS 10
#define COMPAT_GUI_FTP_CLEAR_PW 11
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
} compat_gui_ftp;

/* ネットワーク速度測定の委譲 (COMPAT_GUI_SPEED)。
 * レイアウトは gui_speed_io (apps/guiabi.h) と一致。
 * 測定はシェル側が既存の TCP スタックで行い、実測
 * できた値だけを返す (測れない項目は 0 / -1 で、
 * 表示しない)。 */
#define COMPAT_GUI_SPEED_STATUS 0
#define COMPAT_GUI_SPEED_RUN 1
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
} compat_gui_speed;

/* ポートスキャナーの委譲 (COMPAT_GUI_PORTSCAN)。レイアウトは
 * gui_portscan_io (apps/guiabi.h) と一致。接続
 * 試行はシェル側が既存の TCP スタックで順次行い、
 * 開いていたポートの一覧だけを返す。 */
#define COMPAT_GUI_PORTSCAN_STATUS 0
#define COMPAT_GUI_PORTSCAN_SCAN 1
#define COMPAT_GUI_PORTSCAN_SAVE 2
#define COMPAT_GUI_PORTSCAN_COPY 3
typedef struct {
    uint32_t op;
    uint32_t result;  /* out: 0=成功 1=失敗 */
    uint32_t scanned; /* out: 試したポート数 */
    uint32_t open;    /* out: 開いていた数 */
    char target[96];  /* SCAN (in): ホスト */
    char name[96];    /* SCAN (in): 範囲 "lo-hi" */
    char text[2048];  /* out: 結果行 (改行区切り) */
    char status[160]; /* out: 状態・失敗理由 */
} compat_gui_portscan;

/* DNS ルックアップの委譲 (COMPAT_GUI_DNSLOOK)。レイアウトは
 * gui_dnslook_io (apps/guiabi.h) と一致。照会は
 * シェル側が既存の UDP 経路で行う。対応レコード:
 * A / AAAA / CNAME / MX / TXT / NS / PTR / SOA / SRV。 */
#define COMPAT_GUI_DNSLOOK_STATUS 0
#define COMPAT_GUI_DNSLOOK_QUERY 1
#define COMPAT_GUI_DNSLOOK_SAVE 2
#define COMPAT_GUI_DNSLOOK_COPY 3
typedef struct {
    uint32_t op;
    uint32_t result;  /* out: 0=成功 1=失敗 */
    uint32_t answers; /* out: 回答レコード数 */
    uint32_t rcode;   /* out: 応答コード */
    char target[96];  /* QUERY (in): 名前 (IP なら逆引き) */
    char name[96];    /* QUERY (in): "TYPE [server[:port]]" */
    char text[3072];  /* out: 結果行 (改行区切り) */
    char status[160]; /* out: 状態・失敗理由 */
} compat_gui_dnslook;

/* Wake-on-LAN の委譲 (COMPAT_GUI_WOL)。レイアウトは
 * gui_wol_io (apps/guiabi.h) と一致。登録機器は
 * 保護ファイル wol.txt にシェル側で保存し、マジック
 * パケット送信もシェル側が行う。 */
#define COMPAT_GUI_WOL_STATUS 0
#define COMPAT_GUI_WOL_SEND 1
#define COMPAT_GUI_WOL_ADD 2
#define COMPAT_GUI_WOL_DELETE 3
typedef struct {
    uint32_t op;
    uint32_t result;  /* out: 0=成功 1=失敗 */
    uint32_t devices; /* out: 登録機器数 */
    uint32_t sent;    /* out: この起動での送信回数 */
    char target[96];  /* in: 機器名 */
    char name[96];    /* in: "MAC [dest-ip[:port]]" */
    char text[2048];  /* out: 登録一覧と送信履歴 */
    char status[160]; /* out: 状態・失敗理由 */
} compat_gui_wol;

/* 共有フォルダー管理の委譲 (COMPAT_GUI_SHARE)。レイアウトは
 * gui_share_io (apps/guiabi.h) と一致。待ち受けと
 * 送信はシェル側。公開は指定 1 ファイルのみで、保護
 * ファイルは公開できない。既定は停止。 */
#define COMPAT_GUI_SHARE_STATUS 0
#define COMPAT_GUI_SHARE_START 1
#define COMPAT_GUI_SHARE_COPY 2
typedef struct {
    uint32_t op;
    uint32_t result;  /* out: 0=成功 1=失敗 */
    uint32_t served;  /* out: 応答したリクエスト数 */
    uint32_t denied;  /* out: 拒否したリクエスト数 */
    char target[96];  /* START (in): ファイル名 */
    char name[96];    /* START (in): "port [token]" */
    char text[1024];  /* out: 公開URLと結果 */
    char status[160]; /* out: 状態・失敗理由 */
} compat_gui_share;

/* 通信量モニターの委譲 (COMPAT_GUI_TRAFFIC)。レイアウトは
 * gui_traffic_io (apps/guiabi.h) と一致。カウンタは
 * シェル側が NIC 送受信の実経路で数えた実測値で、
 * ゲストは表示だけを行う。区分は 0=TCP 1=UDP 2=ICMP
 * 3=その他 (ARP 含む)。 */
#define COMPAT_GUI_TRAFFIC_SAMPLE 0
#define COMPAT_GUI_TRAFFIC_CLEAR 1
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
} compat_gui_traffic;

/* ダウンロードマネージャーの委譲
 * (COMPAT_GUI_DOWNLOAD)。レイアウトは
 * gui_download_io (apps/guiabi.h) と一致。
 * キュー・転送・保存はすべてシェル側で、ゲストは
 * URL とファイル名の入力と表示だけを行う。
 * 認証情報は扱わない。 */
#define COMPAT_GUI_DOWNLOAD_STATUS 0
#define COMPAT_GUI_DOWNLOAD_ADD 1
#define COMPAT_GUI_DOWNLOAD_STEP 2
#define COMPAT_GUI_DOWNLOAD_PAUSE 3
#define COMPAT_GUI_DOWNLOAD_RESUME 4
#define COMPAT_GUI_DOWNLOAD_CANCEL 5
#define COMPAT_GUI_DOWNLOAD_REMOVE 6
#define COMPAT_GUI_DOWNLOAD_CLEAR_DONE 7
#define COMPAT_GUI_DOWNLOAD_OK 0
#define COMPAT_GUI_DOWNLOAD_ERR 1
#define COMPAT_GUI_DOWNLOAD_NEED_CONFIRM 2
typedef struct {
    uint32_t op;
    uint32_t result;    /* out: COMPAT_GUI_DOWNLOAD_* */
    uint32_t index;     /* in: 対象のキュー番号 */
    uint32_t overwrite; /* in: ADD の上書き許可 */
    uint32_t count;     /* out: キュー件数 */
    int32_t active;     /* out: 転送中の番号 (-1 = 無し、
                           -2 = 待機中あり) */
    char url[512];      /* in: ADD の URL */
    char name[32];      /* in: ADD の保存ファイル名 */
    char text[3072];    /* out: 整形済みの一覧行 */
    char status[160];   /* out: 状態・失敗理由 */
} compat_gui_download;

/* ネットワーク接続一覧の委譲
 * (COMPAT_GUI_CONNLIST)。レイアウトは
 * gui_connlist_io (apps/guiabi.h) と一致。現在の
 * TCP 接続・直近の UDP 送受信先・終了済み履歴は
 * シェル側が実台帳から写し、ゲストは表示と選択
 * だけを行う。切断は管理者のみで、対象は相手
 * アドレスと両ポートの組で指定する。行の proto は
 * 0=TCP 1=UDP 2=見出し。 */
#define COMPAT_GUI_CONNLIST_SAMPLE 0
#define COMPAT_GUI_CONNLIST_DISCONNECT 1
#define COMPAT_GUI_CONNLIST_OK 0
#define COMPAT_GUI_CONNLIST_ERR 1
#define COMPAT_GUI_CONNLIST_NOT_FOUND 2
#define COMPAT_GUI_CONNLIST_NOT_ADMIN 3
#define COMPAT_GUI_CONNLIST_MAX 20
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
} compat_gui_connlist_row;
typedef struct {
    uint32_t op;
    uint32_t result; /* out: COMPAT_GUI_CONNLIST_* */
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
    compat_gui_connlist_row rows[COMPAT_GUI_CONNLIST_MAX];
    char text[768];   /* out: 注意書き */
    char status[160]; /* out: 状態・失敗理由 */
} compat_gui_connlist;

/* 画面録画の委譲 (COMPAT_GUI_SCREC)。レイアウトは
 * gui_screc_io (apps/guiabi.h) と一致。取り込み・
 * 縮小・符号化・保存はシェル側。 */
#define COMPAT_GUI_SCREC_SAMPLE 0
#define COMPAT_GUI_SCREC_START 1
#define COMPAT_GUI_SCREC_STOP 2
#define COMPAT_GUI_SCREC_OK 0
#define COMPAT_GUI_SCREC_ERR 1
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
} compat_gui_screc;

/* スクリーンショット編集のキャプチャ委譲
 * (COMPAT_GUI_SHOTEDIT)。レイアウトは gui_shotedit_io
 * (apps/guiabi.h) と一致。取り込み・縮小・保存は
 * シェル側。 */
#define COMPAT_GUI_SHOTEDIT_SAMPLE 0
#define COMPAT_GUI_SHOTEDIT_CAPTURE 1
#define COMPAT_GUI_SHOTEDIT_OK 0
#define COMPAT_GUI_SHOTEDIT_ERR 1
typedef struct {
    uint32_t op;
    uint32_t result; /* out: 0=OK 1=ERR */
    uint32_t width;  /* out: 取り込み幅 (320) */
    uint32_t height; /* out: 取り込み高さ (200) */
    char status[160]; /* out: 状態・失敗理由 */
} compat_gui_shotedit;

/* アクセシビリティ委譲 (COMPAT_GUI_A11Y)。レイアウトは
 * gui_a11y_io (apps/guiabi.h) と一致。ナレーター
 * キャプションと画面キーボードの状態・キー注入は
 * シェル側が保持する。音声合成エンジンは無いため
 * SAY はキャプション表示と記録のみ (正直な限界)。 */
#define COMPAT_GUI_A11Y_GET 0
#define COMPAT_GUI_A11Y_TOGGLE_NARRATOR 1
#define COMPAT_GUI_A11Y_TOGGLE_OSK 2
#define COMPAT_GUI_A11Y_SAY 3
#define COMPAT_GUI_A11Y_INJECT 4
/* キーリマップ (95/110)。GET_REMAP で現在の表を
 * 取得、SET_REMAP で表全体を設定して保存、RESET_REMAP
 * で初期化して保存する。変更は管理者のみ。 */
#define COMPAT_GUI_A11Y_GET_REMAP 5
#define COMPAT_GUI_A11Y_SET_REMAP 6
#define COMPAT_GUI_A11Y_RESET_REMAP 7
#define COMPAT_GUI_A11Y_REMAP_OK 0
#define COMPAT_GUI_A11Y_REMAP_ERR_ADMIN 1
#define COMPAT_GUI_A11Y_REMAP_ERR_INVALID 2
#define COMPAT_GUI_A11Y_REMAP_ERR_SAVE 3
/* ポインター支援 (97/110)。GET_POINTER で現在値、
 * SET_POINTER で一式を設定して即時適用+保存する。
 * 変更は管理者のみ。値は ptrassistcore の範囲
 * (速度 25-400、加速度 0/1、滞留 0 か 500-3000、
 * カーソル 1-3)。 */
#define COMPAT_GUI_A11Y_GET_POINTER 8
#define COMPAT_GUI_A11Y_SET_POINTER 9
#define COMPAT_GUI_A11Y_PTR_OK 0
#define COMPAT_GUI_A11Y_PTR_ERR_ADMIN 1
#define COMPAT_GUI_A11Y_PTR_ERR_INVALID 2
#define COMPAT_GUI_A11Y_PTR_ERR_SAVE 3
/* ジェスチャー設定 (100/110)。GET_GESTURE で
 * 現在の表、SET_GESTURE で表全体を設定して保存、
 * RESET_GESTURE で既定に戻して保存する。
 * 変更は管理者のみ。 */
#define COMPAT_GUI_A11Y_GET_GESTURE 10
#define COMPAT_GUI_A11Y_SET_GESTURE 11
#define COMPAT_GUI_A11Y_RESET_GESTURE 12
#define COMPAT_GUI_A11Y_GEST_OK 0
#define COMPAT_GUI_A11Y_GEST_ERR_ADMIN 1
#define COMPAT_GUI_A11Y_GEST_ERR_INVALID 2
#define COMPAT_GUI_A11Y_GEST_ERR_SAVE 3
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
} compat_gui_a11y;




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
    /* 直線をサーフェスへ描く (座標は検証・絞り込み済み)。 */
    int (*line)(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                uint32_t rgb);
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
    /* ファイル管理 (一覧のメタデータと表示用読み取りと、
     * 副作用のある操作の実行はシェル保持)。 */
    int (*files)(compat_gui_files *a);
    /* 日本語入力 (変換エンジンと状態はシェル保持)。 */
    int (*ime)(compat_gui_ime *a);
    /* テキストクリップボード (シェル保持)。 */
    int (*textclip)(compat_gui_textclip *a);
    /* ストア (カタログ・導入・設定・着脱はシェル保持)。 */
    int (*store)(compat_gui_store *a);
    /* メール (実体・設定・ネットワークはシェル保持)。 */
    int (*mail)(compat_gui_mail *a);
    /* 設定 (状態・権限判定・秘密はシェル保持)。 */
    int (*settings)(compat_gui_settings *a);
    /* ブラウザ (取得・解析・状態・Cookie はシェル保持)。
     * DRAW_IMAGE の呼び出し中は描画先がサーフェスへ
     * 差し替わっている。 */
    int (*browser)(compat_gui_browser *a);
    /* 端末 (グリッド・シェル状態はシェル保持)。DRAW_VIEW
     * の呼び出し中は描画先がサーフェスへ差し替わって
     * いる。 */
    int (*terminal)(compat_gui_terminal *a);
    int (*installer)(compat_gui_installer *a);
    /* ポリシーエディター (値・保存・権限判定はシェル保持)。 */
    int (*policy)(compat_gui_policy *a);
    /* タスクマネージャー (セッション台帳・実測値・終了の
     * 実行はシェル保持)。 */
    int (*taskmgr)(compat_gui_taskmgr *a);
    /* 監査ログビューアー (ログ本体・連鎖検証・権限判定は
     * シェル保持)。 */
    int (*auditview)(compat_gui_auditview *a);
    /* ディスク管理 (実測・同期の実行・権限判定は
     * シェル保持)。 */
    int (*diskmgmt)(compat_gui_diskmgmt *a);
    /* デバイスマネージャー (列挙・状態判定は
     * シェル保持)。 */
    int (*devmgr)(compat_gui_devmgr *a);
    /* パフォーマンスモニター (実測値の取得は
     * シェル保持)。 */
    int (*perfmon)(compat_gui_perfmon *a);
    /* Prism Security (スキャン・判定・権限判定は
     * シェル保持)。 */
    int (*prismsec)(compat_gui_prismsec *a);
    /* バックアップ (作成・復元・削除の実行と
     * 権限判定はシェル保持)。 */
    int (*backup)(compat_gui_backup *a);
    /* Prism-V (VM 本体・実行はシェル保持)。 */
    int (*prismv)(compat_gui_prismv *a);
    /* アーカイブマネージャー (ZIP 操作はシェル保持)。 */
    int (*archive)(compat_gui_archive *a);
    /* APIクライアント (送信・TLS・ピンはシェル保持)。 */
    int (*apiclient)(compat_gui_apiclient *a);
    int (*startup)(compat_gui_startup *a);
    int (*uninstaller)(compat_gui_uninstaller *a);
    int (*diskusage)(compat_gui_diskusage *a);
    int (*filesearch)(compat_gui_filesearch *a);
    int (*dupfinder)(compat_gui_dupfinder *a);
    int (*shredder)(compat_gui_shredder *a);
    int (*sysinfo)(compat_gui_sysinfo *a);
    int (*fontmgr)(compat_gui_fontmgr *a);
    int (*scheduler)(compat_gui_scheduler *a);
    int (*cliphist)(compat_gui_cliphist *a);
    int (*vault)(compat_gui_vault *a);
    int (*pwgen)(compat_gui_pwgen *a);
    int (*filecrypt)(compat_gui_filecrypt *a);
    int (*totpapp)(compat_gui_totpapp *a);
    int (*certmgr)(compat_gui_certmgr *a);
    int (*firewall)(compat_gui_firewall *a);
    int (*seccheck)(compat_gui_seccheck *a);
    int (*usbkey)(compat_gui_usbkey *a);
    int (*auditreport)(compat_gui_auditreport *a);
    int (*secnotes)(compat_gui_secnotes *a);
    int (*vnc)(compat_gui_vnc *a);
    int (*ftp)(compat_gui_ftp *a);
    int (*speed)(compat_gui_speed *a);
    int (*portscan)(compat_gui_portscan *a);
    int (*dnslook)(compat_gui_dnslook *a);
    int (*wol)(compat_gui_wol *a);
    int (*share)(compat_gui_share *a);
    int (*traffic)(compat_gui_traffic *a);
    int (*download)(compat_gui_download *a);
    int (*connlist)(compat_gui_connlist *a);
    int (*screc)(compat_gui_screc *a);
    int (*shotedit)(compat_gui_shotedit *a);
    int (*a11y)(compat_gui_a11y *a);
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
