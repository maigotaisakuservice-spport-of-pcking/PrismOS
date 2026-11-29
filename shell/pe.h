/* PrismOS — PE (exe) ローダーと Win32 サブセット。
 *
 * 対象は 64 ビット PE (PE32+、x86-64)。コンソール系
 * (KERNEL32.dll) と、27H2 段階 3 で入れた GUI 系の最小
 * コア (USER32.dll / GDI32.dll) に対応する。パーサー
 * (pe_parse) は純粋ロジックで、セクション・インポート・
 * 再配置ディレクトリを読む。実際に載せて走らせるのは
 * カーネル側のランナー (kernel/compat_run.c) で、ELF
 * ゲストと同じサンドボックス (リング 3 + 専用ページ
 * テーブル) を使う。
 *
 * インポートは、ゲスト内に置いた小さなスタブ (int $0x80
 * の Win32 呼び出し番号 0x1000+連番) へ解決する。対応表に
 * 無いインポートは読み込み自体を失敗させる (知らない API
 * を成功に見せかけない)。
 *
 * GUI の仕組み: ゲストの窓は互換レイヤーのゲスト窓
 * サーフェス (640x480) の内側にクライアント領域だけを
 * 置く (枠とタイトルバーはシェル側のゲスト窓が担う)。
 * WndProc はゲスト側の関数なので、呼び出しが要る API
 * (DispatchMessage など) はディスパッチャが yield して
 * ランナーに頼み、ランナーが専用スタックで WndProc に
 * 入り直す (pe_gui_* の受け渡し手順)。GetMessage の
 * 待ちも yield で、入力はランナーが pe_gui_push_input
 * で渡す。描画は compat_ext_io の fb_* フック経由で
 * サーフェスへ出す (ELF ゲストの FB 呼び出しと同じ道)。
 *
 * 正直な制限:
 *   - ヒープ (HeapAlloc / VirtualAlloc) はイメージ直後の
 *     brk 領域 (互換トラック段階 C1 で 16 MB に拡大) の
 *     フリーリスト方式アロケータで、HeapFree は実解放
 *     する (再利用と隣接ブロックの併合あり)。HeapReAlloc
 *     と HeapSize にも対応する。VirtualAlloc は予約と
 *     コミットを区別せず即時にコミットする (予約だけの
 *     状態は無い)。VirtualFree はヒープブロックの先頭に
 *     対してだけ実解放し、それ以外のページ単位の解放は
 *     未実装で受け取るだけ。
 *   - TLS (段階 C1 で読み、段階 C2 で起動列を有効化):
 *     TLS ディレクトリを解析し、テンプレート複写と
 *     _tls_index の解決 (常にスロット 0)、最小 TEB /
 *     PEB の構築に対応する。TLS コールバックは段階 C2
 *     から、エントリの前に DLL_PROCESS_ATTACH (理由 1)
 *     で実際に呼ぶ (pe_startup_next の契約を参照)。
 *     コールバックはエントリと同じメインスタックで
 *     動き、内部で例外を起こせばゲストごと終了する
 *     (封じ込めは evil 系ゲストで検証済み)。例外処理
 *     (SEH) とスレッドは未対応。
 *   - msvcrt.dll (段階 C2): MinGW 系バイナリの最初の
 *     実ターゲットとして、CRT の中核サブセットを
 *     ホスト実装する (メモリ、文字列、stdio、起動・
 *     終了、時刻、変換)。対応関数は PE_CRT_FUNCS が
 *     実体で、表に無い関数はインポート時点で失敗する。
 *     データインポート (_fmode / _commode /
 *     __mb_cur_max / _environ / __initenv / _pgmptr /
 *     _iob) はローダー予約末尾の CRT データページ
 *     (PE_CRT_DATA_SIZE) の実体へ解決する。stdio の
 *     FILE は _iob の並び (20 件 x 48 バイト) をその
 *     まま使い、状態はホスト側の表で持つ。書式化の
 *     浮動小数点 (%f / %e / %g) はソフトフロートを
 *     使わず整数演算だけで変換する (丸めは最も近い
 *     偶数。10 進 17 桁まで正確、それを超える桁は
 *     切り捨て方向に誤差が出ることがある)。書式化の
 *     出力は 1 回の呼び出しにつき 64 KB のホスト側
 *     バッファに一旦溜めてから届ける (上限)。scanf
 *     系は未対応。浮動小数点を返す関数 (strtod /
 *     atof / difftime) は戻り値レジスタの経路が無い
 *     ため未対応で、インポート時点で失敗する。
 *     setvbuf は助言として受け取るだけ (バッファは
 *     ホスト側で持つ)。localtime はタイムゾーン
 *     データベースが無いため gmtime と同じ (UTC)。
 *   - 実行環境の補完 (段階 C2): ゲスト区間では CR4 の
 *     OSFXSR / OSXMMEXCPT を立て、実コンパイラ製
 *     バイナリの SSE 命令を使えるようにする (区間を
 *     出るときに元へ戻す。カーネル自体は SSE を使わ
 *     ないため xmm の退避はしない)。合成コールバック
 *     フレーム (TLS コールバック / WndProc / atexit
 *     等) は戻り番地の上に 32 バイトのホームスペース
 *     を確保する (可変長引数のプロローグと末尾呼び
 *     出しの実測で必要と判明)。TlsAlloc 等の TLS API
 *     は値の保持だけを行い、スレッド意味論は段階 C4。
 *     クリティカルセクションは単一スレッドの帳簿のみ。
 *     VirtualProtect はサンドボックス全体が一様な
 *     保護 (読み書き実行) のため、イメージとヒープの
 *     範囲では成功として報告するだけで実保護は変わら
 *     ない。VirtualQuery はイメージとヒープの範囲
 *     だけ答える。__C_specific_handler は段階 C5 で
 *     スコープ表を解釈する実体になった (下記の
 *     SEH の項)。
 *   - UCRT と動的解決 (段階 C3): ucrtbase.dll と
 *     api-ms-win-crt-* 群を、C2 の CRT 実装へのフォ
 *     ワーディングとして受ける。api-ms 名は分類
 *     (runtime / stdio / heap / string / convert /
 *     time / environment / locale / private /
 *     filesystem / process) ごとに、その分類へ実物が
 *     置く関数のうちこの層が実装するものだけを受ける
 *     (対応は PE_CRT_FUNCS のカテゴリが実体。分類に
 *     無い関数は api-ms 経由では受けず、msvcrt /
 *     ucrtbase 経由でのみ受けるものもある)。UCRT の
 *     起動列が使う __p___argc / __p___argv /
 *     __p___wargv / __p__environ / __p__wenviron /
 *     __p__fmode / __p__commode / __acrt_iob_func /
 *     __stdio_common_vfprintf /
 *     __stdio_common_vfwprintf /
 *     _configure_narrow_argv / _configure_wide_argv /
 *     _initialize_narrow_environment /
 *     _initialize_wide_environment / _crt_atexit /
 *     _crt_at_quick_exit /
 *     _set_invalid_parameter_handler / _fpreset /
 *     _set_new_mode / _tzset を実装する。__p__* が
 *     返す先は CRT データページ内の実体。
 *     _configure_*_argv は実物と同じくコマンドライン
 *     を解析して __argc / __argv (wide では __wargv
 *     も) の実体を埋める (モード 2 のときだけ
 *     ワイルドカード展開する)。__getmainargs 経由で
 *     解析した場合も同じ実体へ反映される。
 *     _initialize_*_environment は環境配列 (ナローと
 *     ワイド) を構築して _environ / _wenviron へ
 *     向ける。
 *     _crt_at_quick_exit の登録は保持するが、
 *     quick_exit 自体は未対応のため登録関数は実行
 *     されない (exit / _exit の列でも走らない)。
 *     _set_invalid_parameter_handler は保持のみで、
 *     この層には無効パラメータでハンドラを呼ぶ経路
 *     が無い。_fpreset は浮動小数点の制御状態を変える
 *     API をこの層が持たないため、状態は常時既定で
 *     あり戻す仕事が存在しない。_tzset は TZ を
 *     読むが、タイムゾーンデータベースが無いため
 *     UTC として扱う (名前だけは TZ の先頭名を
 *     _tzname へ採用する)。__stdio_common_
 *     vfwprintf はワイド書式をナローへ実変換して
 *     既存の書式化エンジンへ渡す (%s はワイド文字列、
 *     %S はナロー文字列として引数を変換する)。
 *     VCRUNTIME140.dll は非例外部分のみ受ける:
 *     メモリ・文字列関数、__security_cookie
 *     (データ実体)、__security_check_cookie (実体と
 *     照合し、不一致はゲスト終了)、
 *     __C_specific_handler (段階 C5 でスコープ表を
 *     解釈する実体になった)。MSVC 形式の C++ 例外系
 *     (_CxxThrowException 等) は受けない。ただし
 *     MinGW (libgcc) 形式の C++ throw/catch は
 *     SEH の配送 (RaiseException + RtlUnwindEx +
 *     TARGET_UNWIND の最終呼び出し) を通じて
 *     段階 C5 で成立を実証した (下記の SEH の項)。
 *   - LoadLibrary / GetProcAddress (段階 C3):
 *     ホスト実装済み DLL (KERNEL32 / USER32 / GDI32 /
 *     COMDLG32 / msvcrt / ucrtbase / api-ms-win-crt-*
 *     / VCRUNTIME140) に対してだけ動く。
 *     LoadLibraryA はファイル名部分で照合し、対応
 *     DLL なら安定した擬似ハンドルを返す。未対応名
 *     は NULL + エラー 126 で可視に失敗する。
 *     実ファイルの DLL は段階 C5 で対応した
 *     (アプリと同一フォルダのみ。下記の実ファイル
 *     DLL の項)。
 *     GetProcAddress は関数の場合は動的スタブページ
 *     内のトランポリン (インポートスタブと同じ
 *     int $0x80 形式) のアドレスを返し、呼び出しは
 *     インポート経由と完全に同じ経路を通る。データ
 *     の場合は CRT データページ内の実体アドレスを
 *     返す。序数による解決はしない (NULL + エラー
 *     127)。モジュールハンドル NULL (実行ファイル
 *     自身) はこの層に export の概念が無いため
 *     エラー 87 で失敗する。FreeLibrary は擬似
 *     ハンドルに対して成功を返す (ホスト DLL は
 *     常駐で、参照数えはしない)。GetModuleHandleA
 *     はホスト DLL 名にも擬似ハンドルを返し、
 *     GetModuleFileNameA は擬似ハンドルに対して
 *     その DLL 名を返す。
 *   - ファイル系 (段階 C2 で増強): 同時オープンは
 *     32 本まで。書き込みはゲストヒープ上の可変長
 *     バッファ (上限 1 MiB) に位置つきで溜め、閉じる /
 *     Flush のときに VFS へ一括で出すため、シーク
 *     しての上書きができる。読み書き両用 (r+ 相当) は
 *     既存内容をバッファへ写してから扱う。ファイル名
 *     の保持長は 255 文字へ広げ、PE 層での切り捨ては
 *     無くなった (ただし VFS 自体の名前上限は 31 文字
 *     で、それを超える名前は VFS が拒否して可視に
 *     失敗する)。
 *   - スタック (段階 C1): SizeOfStackReserve を読み、
 *     下限 16 KB・上限 8 MB で実スタックへ反映する。
 *     予約全量を読み込み時にコミットする (遅延コミット
 *     はせず、ガードページも無い: 予約を超える使用は
 *     ページフォルトでゲスト終了になる)。
 *   - TEB / PEB (段階 C1): ゲスト実行中は GS ベースが
 *     TEB を指す。TEB は Self (+0x30)、スタック範囲
 *     (+0x08 / +0x10)、TLS 配列 (+0x58)、PEB への参照
 *     (+0x60)、ClientId を持つ。PEB は ImageBase、
 *     プロセスヒープ、プロセスパラメータの最小形
 *     (ImagePathName と CommandLine の UNICODE_STRING、
 *     コマンドラインは 511 文字まで) を持ち、Ldr は
 *     ローダーデータが無いため 0。TEB 先頭の例外リスト
 *     も SEH 未対応のため 0。
 *   - GUI は単一スレッド。トップレベル窓と子窓 (段階 4)、
 *     ホスト実装の標準コントロール (BUTTON / STATIC /
 *     EDIT / LISTBOX / SCROLLBAR / COMBOBOX、チェックボックスの
 *     BM_GETCHECK / BM_SETCHECK 含む、段階 6 で
 *     LBN_DBLCLK、段階 8 で SCROLLBAR、段階 10 で
 *     COMBOBOX 追加)、
 *     MessageBoxA (MB_OK / MB_OKCANCEL のみ)、メニュー
 *     (段階 5: バーとポップアップ、TrackPopupMenu 含む。
 *     サブメニューは段階 6 で 2 段まで、段階 13 で
 *     8 階層まで)、共通ファイル
 *     ダイアログ (段階 5: GetOpenFileNameA /
 *     GetSaveFileNameA、VFS の一覧とフォルダ移動、
 *     フィルタは先頭のパターンだけ) に対応する。
 *     メニューバーはクライアント領域の上端 24px に
 *     重ねて描かれ、その帯のクリックはゲストへ届かない。
 *     共通ダイアログのフックとテンプレートは未対応で、
 *     対応しない API をインポートした時点で読み込みが
 *     失敗する。複数選択と上書き確認、存在フラグは
 *     段階 11 で対応した (下記)。
 *   - キー解放 (段階 6): WM_KEYUP を配送する。解放情報は
 *     PS/2 のブレークコードと USB HID レポートの差分か
 *     ら得る (シリアル入力には解放が無いので、そちらか
 *     らのキーでは WM_KEYUP は来ない)。WM_KEYUP の
 *     lParam は繰り返し回数 1 と前状態・遷移ビットを
 *     立てるが、スキャンコードのフィールドはこの層で
 *     追跡していないため 0。修飾キー単体はイベントに
 *     ならない (押下側の従来動作と同じ)。
 *   - カーソル (段階 6): LoadCursorA は標準 4 形状
 *     (IDC_ARROW / IDC_IBEAM / IDC_WAIT / IDC_CROSS) の
 *     リソース ID 形式だけに対応し、未知の ID と文字列
 *     名は 0 で失敗する。SetCursor で選んだ形状はランナ
 *     ーがゲスト窓の範囲だけに描く (保存/復元は fb の
 *     部分 flush で行い、待ち時間中に他コンテキストが
 *     シャドウへ描いた内容を画面へ出さない)。SetCursor
 *     (NULL) で隠れる。
 *   - 重なり合成 (段階 6): トップレベル窓同士は z 順序
 *     で合成する。描画は前面の窓に遮られた部分がクリッ
 *     プされ、前面の窓が閉じる/隠れると露出した窓へ
 *     WM_PAINT が届いて塗り直される。ただし窓ごとの
 *     バッキングストアは無いので、GetPixel 等は合成済み
 *     サーフェスの値を返し、露出の再描画はゲストの
 *     WM_PAINT 処理に依存する。クリックした窓が前面へ
 *     上がる。窓の移動と z 順序の変更は段階 7 で対応
 *     (下記)。なお表示側は、ランナーが PE ゲスト専用の
 *     画面サーフェスへ描いて flush のたびにゲスト窓の
 *     矩形だけを実画面へ合成する (共有 fb シャドウは
 *     デスクトップが描き直すため、複数回の flush に
 *     分けた描画が互いに消し合わないようにする)。
 *   - タイマー (段階 7): SetTimer / KillTimer に対応し、
 *     WM_TIMER は投稿キューと終了通知より後、
 *     WM_PAINT より前に合成される。TIMERPROC 形式は
 *     実物と同じく DispatchMessage がコールバックを
 *     直接呼ぶ (第 4 引数は現在 tick)。窓なしタイマー
 *     は proc が必須で ID は自動採番。時刻源は
 *     pe_io.tick_ms で、実機では RTC の秒 ×1000 のため
 *     分解能は 1 秒 (1 秒未満の間隔は次の秒境界で発火
 *     し、遅れは合体して間引かれる)。窓が消えると
 *     その窓のタイマーは止まる。同時に使えるタイマー
 *     は 8 個まで。
 *   - クリップボード (段階 7、CF_UNICODETEXT は
 *     段階 12): CF_TEXT と CF_UNICODETEXT に対応する。
 *     OpenClipboard で開いている間だけ
 *     SetClipboardData / EmptyClipboard ができ、
 *     SetClipboardData は中身をホスト側バッファ
 *     (1023 バイトまで) へ写す。GetClipboardData は
 *     呼び出しのたびにゲストヒープへ新しいコピーを
 *     作って返す (ゲストは解放しなくてよい: 解放しな
 *     ければプロセス終了までヒープに残る)。内容は同じ
 *     起動中のゲストを
 *     跨いで残る。内部の保持形式は CF_TEXT 側の
 *     バイト列 (UTF-8) で、どちらの形式で入れても
 *     もう一方の形式で取り出せる (実物の変換提供と
 *     同じ)。変換は UTF-8 と UTF-16LE の相互変換で、
 *     サロゲートペアにも対応する。UTF-8 として不正な
 *     バイト列、孤立サロゲート、変換先の文字集合で
 *     表現できない文字は '?' に置き換える。NULL
 *     ハンドル (遅延描画) は失敗を返す。
 *     段階 15 で CF_DIB (8) と CF_DIBV5 (17) を
 *     バイト列形式として追加した: SetClipboardData
 *     は BITMAPINFOHEADER を検証 (biSize、平面数 1、
 *     ビット数 1/4/8/16/24/32、圧縮は BI_RGB と
 *     BI_BITFIELDS のみ) してヘッダ・パレット・
 *     画素の全体をホスト側バッファ (上限 1 MiB)
 *     へ写し、GetClipboardData は呼び出しのたびに
 *     ゲストヒープへ新しいコピーを作って返す。
 *     CF_DIBV5 で入れた内容は CF_DIB でも取り出せ
 *     る (124 バイトヘッダを 40 バイトへ畳む実
 *     変換。BI_RGB のときだけ)。逆向き (DIB から
 *     DIBV5 の合成) はしない。テキストと DIB は
 *     同時に保持でき、EmptyClipboard で両方消える。
 *     段階 16 で CF_BITMAP (2) を検証済みバイト
 *     形式として追加した (詳細は段階 16 の項)。
 *     EnumClipboardFormats (段階 15 で追加) は
 *     CF_TEXT、CF_BITMAP、CF_DIB、CF_UNICODETEXT、
 *     CF_DIBV5 の順で、取り出せる形式だけを返す
 *     (合成で取り出せる形式も現れる)。その他の
 *     形式は失敗を返す。
 *   - 窓の配置 (段階 7): MoveWindow と SetWindowPos に
 *     対応する。座標と大きさは作成時と同じ規則で親
 *     (トップレベルではサーフェス) の内側に切り取ら
 *     れ、親の外に完全に出る指定は失敗する。子窓は
 *     親の移動に付いてくる。SetWindowPos の z 順序は
 *     HWND_TOP / HWND_BOTTOM / 特定の窓の直後ろに
 *     対応する。最前面バンドは段階 16 で実装した
 *     (下記の段階 16 の項): HWND_TOPMOST はバンドへ
 *     入れて絶対先頭へ、HWND_NOTOPMOST は通常
 *     バンドの先頭へ戻し、どちらも WS_EX_TOPMOST
 *     ビットを実状態として付け外しする。HWND_TOP /
 *     HWND_BOTTOM と特定の窓の直後ろは自分の
 *     バンドの中だけで動く。SetWindowPos は
 *     アクティブ化を行わない
 *     (SWP_NOACTIVATE の有無によらない)。
 *     SWP_NOREDRAW のときは消去と描き直しの予約を
 *     省く (次の InvalidateRect 等で追いつく)。
 *   - 複数行 EDIT (段階 7): ES_MULTILINE の EDIT は
 *     Enter で改行を入れ、上下左右キーでキャレットが
 *     行を跨いで動く。文字列は内部では '\n' 区切りで
 *     保持し、WM_GETTEXT / GetWindowTextA では
 *     "\r\n" へ広げて返す。文字数の上限は単一行と
 *     同じ 127 文字。EM_* 系のメッセージ (選択範囲や
 *     スクロール) は未対応。
 *   - スクロールバー (段階 8): ホスト実装コントロール
 *     "SCROLLBAR" (定義クラスアトム 0x84 でも可)。
 *     SBS_HORZ / SBS_VERT に対応し、範囲・位置・
 *     ページ量 (SetScrollInfo の SIF_RANGE / SIF_PAGE /
 *     SIF_POS) を持ち、つまみは範囲とページ量に比例
 *     して描かれる。SetScrollRange / GetScrollRange /
 *     SetScrollPos / GetScrollPos / SetScrollInfo /
 *     GetScrollInfo と、SBM_SETPOS / SBM_GETPOS /
 *     SBM_SETRANGE / SBM_GETRANGE / SBM_SETRANGEREDRAW /
 *     SBM_SETSCROLLINFO / SBM_GETSCROLLINFO の両方で
 *     同じ状態を触れる。対応はコントロール宛の
 *     SB_CTL だけで、窓自体のスクロールバー
 *     (SB_HORZ / SB_VERT) はこの層に無いので失敗を
 *     返す。矢印と軌道のクリックとつまみのドラッグ
 *     は親へ WM_HSCROLL / WM_VSCROLL (SB_LINEUP /
 *     LINEDOWN / PAGEUP / PAGEDOWN / THUMBTRACK /
 *     THUMBPOSITION / ENDSCROLL) を送るだけで、
 *     コントロール自身は位置を動かさない (実物と
 *     同じく、位置の変更はアプリが SetScrollPos で
 *     応答する)。自動繰り返しは無い (1 回の押下に
 *     1 回の通知)。フォーカス中のバーは方向キー・
 *     PageUp/PageDown・Home/End でも通知を送る。
 *     SIF_DISABLENOSCROLL は受け取るが自動無効化は
 *     しない。
 *   - ダイアログ補助 (段階 8): GetDlgItem /
 *     SetDlgItemTextA / GetDlgItemTextA /
 *     SetDlgItemInt / GetDlgItemInt に対応する。
 *     ID の探索は直下の子を先に、次に子孫をたどる。
 *     GetDlgItemInt は先行空白と符号を読み、数字が
 *     無ければ translated = 0 で 0 を返し、範囲を
 *     超えたら上限値に飽和させる。ダイアログ本体は
 *     段階 9 で対応した (下記)。
 *   - 有効/無効 (段階 8): EnableWindow /
 *     IsWindowEnabled に対応する。無効な窓とその
 *     子孫はクリックもキーも受けない (クリックは
 *     下の有効な窓が拾う)。ホスト実装コントロールは
 *     無効だと淡色で描かれる。ゲスト描画の窓は
 *     ホスト側で淡くできないので、入力の遮断だけが
 *     効く。WS_DISABLED で作った窓は無効で始まる。
 *   - 小物 (段階 8): GetWindowTextLengthA、
 *     IsWindowVisible (祖先を含む実物の意味)、
 *     GetParent、GetWindow に対応する。GetWindow は
 *     GW_HWNDFIRST / LAST / NEXT / PREV / CHILD に
 *     対応し、トップレベル窓は z 順序、子窓は作成
 *     連番で辿る。所有窓とポップアップの概念が無い
 *     ので GW_OWNER / GW_ENABLEDPOPUP は 0 を返す。
 *     GetTickCount はタイマーと同じ pe_io.tick_ms
 *     から返す (段階 7 で実装済み)。
 *   - ダイアログテンプレート (段階 9):
 *     DialogBoxParamA / DialogBoxIndirectParamA /
 *     CreateDialogParamA / CreateDialogIndirectParamA /
 *     EndDialog に対応する。この層には資源が無いので、
 *     テンプレートはどちらの名前でもメモリ上の
 *     DLGTEMPLATE へのポインタで渡す (資源名・ID が
 *     来たら -1 / 0 とエラー 1813 で失敗を返す)。
 *     古典形式に加え、段階 14 で DLGTEMPLATEEX
 *     (dlgVer 1 + 署名 0xFFFF) にも対応した
 *     (詳細は段階 14 の項)。
 *     テンプレートのメニューが資源を指していたら
 *     失敗を返す。クラス名は無し (標準) / 0x8002 /
 *     登録済みクラスを受け (中身は DlgProc が司る)、
 *     未登録の名前は失敗する。項目はホスト実装
 *     コントロールだけ: 定義アトム 0x80〜0x85
 *     (BUTTON / EDIT / STATIC / LISTBOX / SCROLLBAR /
 *     COMBOBOX、段階 10 で 0x85 追加) か標準名で、
 *     登録クラスの項目は失敗を返す。項目は最大 12、ダイアログは
 *     同時 4 つまで、窓表 (16) は通常の窓と共有する。
 *     項目のタイトルが資源参照 (0xFFFF + 序数) の
 *     ときは空文字として扱う。DS_SETFONT はポイント数
 *     と書体名を正しく読み飛ばす (描画は内蔵 1 書体の
 *     まま)。ダイアログ単位 → ピクセルはフォント
 *     高さ F から決める: F = DS_SETFONT のポイント数
 *     x2 (12〜64 に丸め)、無ければ 16。横 1 単位 =
 *     F/6 ピクセル、縦 1 単位 = F/8 ピクセル (F = 16
 *     でどちらも 2)。完全な画面外は失敗し、部分的に
 *     はみ出す子は内側に切り取る。
 *     WM_INITDIALOG は表示前に届く (wParam = 最初の
 *     フォーカス子、lParam = 初期化パラメータ)。
 *     コントロールの通知は WM_COMMAND /
 *     WM_HSCROLL / WM_VSCROLL で DlgProc へ届く。
 *     モーダルは MessageBox と同じ yield の仕組みで
 *     回し、入力はダイアログの系統だけに届ける。
 *     ダイアログの背景はホストが塗る (地色
 *     0xF0F0F0) ので WM_PAINT は DlgProc へ届けない。
 *     Tab キーによる項目移動と Enter / Esc の扱いは
 *     段階 10 で対応した (下記)。EndDialog は
 *     最も内側のモーダルダイアログにだけ効き、
 *     モードレスへは失敗を返す (そちらは
 *     DestroyWindow で閉じる)。DefDlgProcA は
 *     段階 10 で対応した (下記)。モードレスダイアログの
 *     メッセージは通常の GetMessage / DispatchMessage
 *     で DlgProc へ届く (IsDialogMessage は無い)。
 *   - EDIT メッセージ (段階 9): EM_GETSEL /
 *     EM_SETSEL / EM_REPLACESEL / EM_GETLINECOUNT /
 *     EM_LINEINDEX / EM_LINELENGTH /
 *     EM_SETLIMITTEXT / EM_GETLIMITTEXT /
 *     EM_SETREADONLY に対応する。選択は内部の文字
 *     位置で持ち、EM_GETSEL / EM_SETSEL では複数行の
 *     改行を 2 文字 (CRLF) として数える。選択範囲は
 *     色を変えて描く (文字セルの地色を変えられない
 *     ため反転ではない)。Shift キーによる選択の
 *     伸縮は段階 11 で対応した (下記)。
 *     EM_REPLACESEL は改行を正規化し、上限を超える
 *     分は切り捨て、変われば EN_CHANGE を送る。
 *     文字数上限は既定 127、EM_SETLIMITTEXT で
 *     最大 511 まで上げられる (窓の文字列バッファ
 *     自体も段階 9 で 512 へ広げた)。読み取り専用
 *     (ES_READONLY / EM_SETREADONLY) は入力と
 *     EM_REPLACESEL を受け付けないが、選択と読み
 *     出しはできる。EM_UNDO / EM_GETLINE /
 *     EM_GETMODIFY / EM_SETMODIFY / EM_CANUNDO /
 *     EM_SETPASSWORDCHAR / EM_GETPASSWORDCHAR は
 *     段階 11 で対応した (下記)。それ以外の EM_*
 *     (EM_GETFIRSTVISIBLELINE 等) は未対応で
 *     SendMessage は 0 を返して何もしない。
 *   - COMBOBOX (段階 10): ホスト実装コントロール
 *     "COMBOBOX" (定義クラスアトム 0x85 でも可、
 *     ダイアログテンプレートの項目にも使える)。
 *     種別は CBS_SIMPLE (編集部の下に一覧が常時
 *     出る) / CBS_DROPDOWN (編集部 + ドロップ
 *     一覧) / CBS_DROPDOWNLIST (編集不可 + ドロップ
 *     一覧)。項目の保管は LISTBOX と共用で上限も
 *     同じ (32 項目 x 48 文字)。CB_ADDSTRING /
 *     CB_INSERTSTRING / CB_DELETESTRING /
 *     CB_RESETCONTENT / CB_SETCURSEL / CB_GETCURSEL /
 *     CB_GETLBTEXT / CB_GETLBTEXTLEN / CB_GETCOUNT /
 *     CB_GETEDITSEL / CB_SETEDITSEL / CB_LIMITTEXT /
 *     CB_SHOWDROPDOWN / CB_GETDROPPEDSTATE に対応し、
 *     CBS_SORT では追加時に英字の大文字小文字を
 *     区別せず並べ替える。オーナードローは
 *     段階 14 で CBS_SIMPLE の
 *     CBS_OWNERDRAWFIXED に対応し、段階 16 で
 *     CBS_OWNERDRAWVARIABLE と DROPDOWN 系
 *     (FIXED / VARIABLE とも) へ広げた
 *     (詳細は段階 14・16 の項)。種別ビットが
 *     0 の作成は失敗を返す。
 *     ドロップ一覧は同時に 1 つだけ、サーフェス内に
 *     収まるよう下へ (収まらなければ上へ) 開き、
 *     開いている間は入力を独占する。開くとき
 *     CBN_DROPDOWN、項目の確定で CBN_SELCHANGE →
 *     CBN_SELENDOK → CBN_CLOSEUP、Esc や一覧の外の
 *     クリックでは CBN_SELENDCANCEL → CBN_CLOSEUP、
 *     CB_SHOWDROPDOWN での開閉は CBN_DROPDOWN /
 *     CBN_CLOSEUP のみ。編集部への打鍵は
 *     CBN_EDITCHANGE を送り選択は変えない。閉じた
 *     状態での上下キーは選択を動かして
 *     CBN_SELCHANGE を送り、F4 で開閉する。
 *     DROPDOWNLIST への WM_SETTEXT は一致する項目を
 *     選ぶ (項目が無い間は文字列を持つ)。作成時の
 *     窓の高さは閉じている間は編集部 (24px) しか
 *     描かず当たり判定もそこだけで、ドロップ時の
 *     一覧の高さの上限として使う。一覧の表示行数は
 *     最大 8 行で、それを超える項目は強調移動に
 *     合わせて表示先頭がずれる (スクロールバーは
 *     無い)。検索系メッセージと項目データは段階 12
 *     で対応した (下記)。ドロップ矩形の取得
 *     (CB_GETDROPPEDCONTROLRECT) は段階 13 で
 *     対応した (下記)。EM_* をコンボへ
 *     送っても 0 を返す (編集部の選択は CB_*EDITSEL
 *     で扱う)。
 *   - ダイアログのキー処理と DefDlgProcA (段階 10):
 *     Tab / Shift+Tab は WS_TABSTOP を持つコントロール
 *     の間を作成順 (テンプレート順) にフォーカスを
 *     移す。ダイアログと通常のトップレベル窓の両方で
 *     効き、見えない・無効なコントロールと STATIC は
 *     飛ばす。WS_TABSTOP の無いコントロールは対象外
 *     (実物のようにクラスごとの既定でタブストップに
 *     なることはしない: 付けるかどうかは作成側の
 *     指定どおり)。候補が無ければ Tab は従来どおり
 *     フォーカス先へ届く。Shift+Tab は PS/2 経由
 *     でのみ区別できる (USB HID とシリアルは通常の
 *     Tab として届く)。ダイアログでは Esc が
 *     IDCANCEL の WM_COMMAND に、Enter が既定ボタン
 *     の動作になる。既定ボタンは DM_SETDEFID で
 *     指定された ID (DM_GETDEFID で読み戻し可、
 *     上位ワード 0x534B 付き) が優先で、無ければ
 *     最初の BS_DEFPUSHBUTTON の子ボタン、それも
 *     無ければ IDOK の WM_COMMAND。ボタンに
 *     フォーカスがあるときの Enter はそのボタンの
 *     クリック、ES_WANTRETURN の複数行 EDIT では
 *     改行が優先する。フォーカスを得たホスト
 *     コントロールには段階 12 で点線のフォーカス
 *     矩形を描くようになった (下記)。
 *     IsDialogMessage API は無い (Tab 移動はホストの
 *     入力振り分けが担う。段階 11 で改めて検討し、
 *     ゲストが組み立てたメッセージへは真実に答え
 *     られないため、引き続きインポート時点で失敗
 *     させることにした。詳細は段階 11 の項)。DefDlgProcA は、この層で
 *     成立する既定動作だけを行う: ダイアログ宛の
 *     WM_INITDIALOG に TRUE を返し (フォーカスは
 *     ホストが wParam の子へ移し済み)、それ以外は
 *     FALSE を返す。実物と同じく IDOK / IDCANCEL の
 *     WM_COMMAND で自動では閉じない。オーナードロー
 *     の既定描画やコントロールの色など、この層に
 *     無い概念の既定処理は行わない。
 *   - 共通ファイルダイアログの仕上げ (段階 11):
 *     GetOpenFileNameA の OFN_ALLOWMULTISELECT に
 *     対応する。一覧のファイル行のクリックと、
 *     選択行での Space キーで印を付け外しでき、
 *     印の付いた行は色 (0x3A6EA5) と "* " の接頭辞
 *     で示す。Ctrl+クリックは入力経路が修飾状態を
 *     届けないため使わず、クリック自体が切り替え
 *     である。階層を移動すると印は解ける。確定時、
 *     印が 2 つ以上なら実物の複数選択形式
 *     「ディレクトリ NUL 名前 NUL ... NUL NUL」
 *     (ディレクトリは末尾の '/' 無し、ルートでは
 *     空文字列) を lpstrFile へ書き、nFileOffset は
 *     最初の名前の位置、nFileExtension は 0。印が
 *     1 つなら従来どおりフルパスの単一形式。名前欄
 *     の入力より印が優先する。結果が nMaxFile に
 *     入り切らない場合は部分書き込みをせず、
 *     ダイアログは FALSE を返し、
 *     CommDlgExtendedError (段階 11 で追加) が
 *     FNERR_BUFFERTOOSMALL (0x3003) を返す。ホスト
 *     側の結果バッファは 1024 バイトまでで、それを
 *     超える場合も同じ扱い。この層のダイアログは
 *     常に新しい形式 (OFN_EXPLORER 相当) で、旧式の
 *     形式 (空白区切り) は返さない。保存側は常に
 *     単一選択で、OFN_ALLOWMULTISELECT は無視する。
 *     OFN_FILEMUSTEXIST / OFN_PATHMUSTEXIST は
 *     Open で効く: 前者はファイルの実在、後者は
 *     パスのフォルダ部分 (接頭辞) の実在を確定の
 *     条件にする。段階 5 では実在を無条件に必須と
 *     していたが、段階 11 で実物の意味論に合わせ、
 *     フラグが無ければ実在しない名前でも確定
 *     できるようにした。GetSaveFileNameA の
 *     OFN_OVERWRITEPROMPT では、選んだ名前が実在
 *     するとき MessageBox と同じ見た目の確認小箱を
 *     ダイアログの内側に出し、Yes でのみ確定、
 *     No / Esc ではダイアログへ戻る (フラグが
 *     無ければ従来どおり即確定)。
 *     CommDlgExtendedError が返すのは
 *     FNERR_BUFFERTOOSMALL だけで、他の失敗は
 *     従来どおり GetLastError 相当の値で知らせる。
 *   - EDIT の仕上げ (段階 11): EM_UNDO /
 *     EM_CANUNDO は単一段の取り消し。本文と
 *     キャレットと選択のスナップショットを、変更
 *     の直前 (打鍵、Backspace、Enter の改行挿入、
 *     EM_REPLACESEL、WM_SETTEXT /
 *     SetWindowTextA / SetDlgItemTextA /
 *     SetDlgItemInt による設定) に取る。EM_UNDO は
 *     現在状態とスナップショットを交換するので、
 *     2 回目の EM_UNDO はやり直し相当になり、
 *     復元で EN_CHANGE を送る。失敗した挿入 (上限
 *     到達など) はスナップショットを取らない。
 *     EM_GETMODIFY / EM_SETMODIFY の変更フラグは、
 *     利用者の編集と EM_REPLACESEL と EM_UNDO で
 *     立ち、プログラムからの文字列設定では立たず
 *     0 に戻る。EM_GETLINE は wParam の行 (単一行
 *     では 0 行だけ有効、範囲外は 0 を返す) を、
 *     バッファ先頭の WORD が示す文字数まで写し、
 *     終端は付けない。EM_SETPASSWORDCHAR /
 *     EM_GETPASSWORDCHAR は描画だけを伏せ字にし
 *     (本文は変えず、GetWindowTextA は実文字列を
 *     返す)、0 で元に戻る。ES_PASSWORD スタイルで
 *     作った EDIT は '*' で始まる。Shift+矢印 /
 *     Home / End は選択のアンカー (選択の
 *     キャレットと反対側の端、無ければキャレット
 *     自身) を固定して選択を伸縮させ、Home / End
 *     単独でもキャレットが行頭・行末へ動く。
 *     コンボの編集部も同じ規則。Shift の区別は
 *     PS/2 経由でのみ届く (USB HID とシリアルは
 *     素の方向キーとして届き、選択は伸縮しない。
 *     Shift+Tab と同じ制限)。IsDialogMessageA は
 *     引き続き未対応: 移動キーの処理はホストの
 *     入力振り分けがメッセージ化の前に担うため、
 *     ゲストが組み立てた MSG に対して「ホストが
 *     消費したか」を真実に答える方法が無く、
 *     推測で TRUE / FALSE を返すとキーを落とす・
 *     二重処理する誤動作を招く。よってインポート
 *     時点で失敗させる (この層に無い概念を成功と
 *     偽らない方針どおり)。
 *   - 検索と項目データ (段階 12): LISTBOX /
 *     COMBOBOX の LB_FINDSTRING /
 *     LB_FINDSTRINGEXACT / LB_SELECTSTRING と
 *     CB_FINDSTRING / CB_FINDSTRINGEXACT /
 *     CB_SELECTSTRING に対応する。検索は開始
 *     インデックスの次から始め、末尾で先頭へ回る。
 *     FINDSTRING は前方一致、FINDSTRINGEXACT は
 *     完全一致で、どちらも英字の大文字小文字を
 *     区別しない。見つからなければ LB_ERR /
 *     CB_ERR。SELECTSTRING は見つけた項目を選択し、
 *     LISTBOX は LBN_SELCHANGE、COMBOBOX は
 *     CBN_SELCHANGE を親へ送る (一覧のクリックと
 *     同じ経路)。LB_SETITEMDATA / LB_GETITEMDATA /
 *     CB_SETITEMDATA / CB_GETITEMDATA は項目ごとの
 *     32 ビット値を文字列と並行して保持し、既定は
 *     0。挿入・削除・ソート (CBS_SORT と
 *     LBS_SORT) では値が項目と一緒に動く。
 *     LBS_SORT の LISTBOX では段階 12 から
 *     LB_ADDSTRING / LB_INSERTSTRING が並び順の
 *     位置へ入る (それまでは CBS_SORT だけが
 *     並べ替えていた)。項目ストアの上限
 *     (32 項目 x 48 文字) は従来どおり。
 *     CB_FINDSTRINGEXACT 等の検索は閉じたコンボ
 *     でも効き、ドロップ一覧の表示には影響しない。
 *   - フォーカス矩形 (段階 12): フォーカスを得た
 *     ホストコントロール (BUTTON / COMBOBOX /
 *     LISTBOX / EDIT / SCROLLBAR 等) の矩形の
 *     内側 2 ピクセルに、黒の点線 (横方向に 2 点
 *     描いて 2 点空けるパターンを四辺に繰り返す)
 *     を描く。反転描画ではなく単色の点なので、地色
 *     が黒いコントロールでは見えにくい。フォーカス
 *     が移る・対象が再描画されると古い矩形は消える
 *     (再描画のたびに現在のフォーカスへ描き直す)。
 *     ダイアログ内と通常のトップレベル窓の両方で
 *     効く。閉じた DROPDOWN / DROPDOWNLIST の
 *     コンボでは編集部の帯だけに描く。ゲストが
 *     自分で描く窓 (コントロールでない窓) には
 *     描かない。
 *   - フォント (段階 6、下線・取消線は段階 12):
 *     CreateFontA /
 *     CreateFontIndirectA は高さを em ピクセルとして
 *     12〜64 に丸め、太さ 600 以上を AA フォントの太字
 *     マスターへ写す。書体名は受け取るが描画は内蔵 AA
 *     フォント 1 書体のみ (フェイス名はすべて内蔵
 *     書体へ対応付ける)。斜体 (lfItalic) は段階 14 で
 *     AA 描画パスの合成シアーとして反映するように
 *     なった (詳細は段階 14 の項)。
 *     下線 (lfUnderline) と取消線 (lfStrikeOut) は
 *     段階 12 で反映するようになった: 選択中の
 *     フォントに指定があると、TextOutA が描いた
 *     文字列の範囲 (em 幅の見積もりと同じ長さ) に、
 *     下線は文字列の下端の内側へ、取消線は高さの
 *     半分の位置へ、太さ max(1, 高さ/16) ピクセルの
 *     線を文字色で引く。SelectObject でフォントを選ぶと
 *     以後の TextOutA がその大きさで描かれる (AA フッ
 *     クが無い環境ではビットマップ描画のまま)。AA 文字
 *     列は em 幅の見積もりで切り詰める。選択中のフォン
 *     トを DeleteObject すると以後の TextOutA はビット
 *     マップ描画へ戻る。DEFAULT_GUI_FONT は 16px 通常
 *     として返る。
 *   - サブメニューの深化 (段階 13): ポップアップは
 *     8 階層まで同時に開ける (バー経由と
 *     TrackPopupMenu 経由で共通。メニューのプールは
 *     16 個)。9 階層目を開こうとすると開かず、最後の
 *     エラーに 87 が残る (可視的な失敗)。より浅い
 *     階層の項目からサブメニューを開くときは、それ
 *     より深い階層を先に消す。Esc と Left は
 *     1 階層ずつ戻り、最後の階層の Esc は従来どおり
 *     全部閉じる (TrackPopupMenu は取り消しになる)。
 *     Right は強調中の項目がサブメニューなら開く。
 *     階層を戻したときの消去は従来の流儀 (黒で消し、
 *     窓を dirty にして描き直させる) に従い、ゲスト
 *     の再描画で残りの階層が消えないよう EndPaint
 *     でも開いている階層を描き直す。
 *   - メニューのニーモニック (段階 13): 項目テキスト
 *     の '&' は次の文字をニーモニックとして解釈する。
 *     表示では '&' を落とし、対象文字のセル下部に
 *     文字と同じ色で下線を引く (バーとポップアップ
 *     の両方)。"&&" は '&' 1 文字として表示し、
 *     ニーモニックにはならない。末尾の単独の '&' は
 *     表示しない。ニーモニックになるのは最初の単独
 *     '&' だけ。項目幅とポップアップ幅は表示形の
 *     長さで測る。Alt+文字キーはフォーカスの属する
 *     トップレベル窓のメニューバーで照合し、合う項目
 *     を開く / 実行する (コマンド項目は WM_COMMAND)。
 *     開いているポップアップの中では、文字キー
 *     (Alt の有無によらない) が最前面の階層の項目と
 *     照合される。WM_SYSKEYDOWN は無いので Alt+文字
 *     キーはゲストへ届けずホストが消費し、合う項目が
 *     無ければ何もしない。モーダルダイアログの最中は
 *     Alt+文字でメニューを開かない。Alt の判別は
 *     PS/2 経由でのみ可能 (キーボード層が Alt の押下
 *     状態を追い、専用コードで届ける)。USB HID と
 *     シリアルからは Alt の組み合わせが判別できず、
 *     素の文字として届く (従来動作のまま。モーダルの
 *     ホストダイアログ内でも Alt+文字は素の文字と
 *     して扱う)。
 *   - 小さなメッセージ (段階 13):
 *     CB_GETDROPPEDCONTROLRECT はドロップした状態の
 *     コンボ全体の矩形 (編集部とリスト部の和集合) を
 *     lParam の RECT へ返す。リスト部の配置はドロップ
 *     を開く処理と計算を共用するので、実際に開く矩形
 *     と一致する (開いている間は開いている矩形その
 *     もの)。CBS_SIMPLE では一覧が常時見えているので
 *     窓そのものの矩形を返す。対象がコンボでなければ
 *     CB_ERR、ポインタが不正なら 0 (最後のエラー
 *     998)。CB_GETITEMHEIGHT は wParam = -1 で編集部
 *     の高さ (24)、それ以外は項目の添字として行高
 *     を返し、範囲外は CB_ERR。LB_GETITEMHEIGHT
 *     は行高を返す (通常は 20、オーナードローでは
 *     WM_MEASUREITEM で決まった高さ。段階 14)。
 *     段階 16 の更新: OWNERDRAWVARIABLE では
 *     CB/LB_GETITEMHEIGHT とも項目ごとの高さを
 *     返し、LB_GETITEMHEIGHT の範囲外の添字は
 *     LB_ERR。LB_SETCARETINDEX /
 *     LB_GETCARETINDEX は段階 16 で実装した
 *     (下記の段階 16 の項: 選択と独立した実物の
 *     キャレット概念を導入したため)。
 *   - DLGTEMPLATEEX (段階 14): 先頭 WORD が 1 で
 *     次の WORD が 0xFFFF のテンプレートを EX 形式
 *     として読む。DialogBoxIndirectParamA /
 *     CreateDialogIndirectParamA の両経路で動き、
 *     古典形式と同じ項目・変換規則を使う。EX 固有
 *     フィールドの扱い: ダイアログと項目の ID は
 *     DWORD のまま受ける (項目 ID は符号付き 32
 *     ビットとして GetDlgItem 等で照合できる)。
 *     helpID (ダイアログ・項目とも) と exStyle
 *     (ダイアログ・項目とも)、EX のフォント指定の
 *     太さ・斜体・文字セットは、読みはするが反映
 *     しない: この層にはヘルプ文脈も拡張スタイル
 *     の概念も無く、フォントは内蔵 1 書体で太さ・
 *     斜体はホスト描画に使わないため、対応する
 *     意味が無い。黙って捨てず、ここに明記する。
 *     段階 15 の更新: helpID と exStyle は保持と
 *     取得の経路を持った (下記の段階 15 の項)。
 *     それでも EX フォントの太さ・斜体・文字
 *     セットは未反映のまま (理由は同じ)。
 *     DS_SHELLFONT は DS_SETFONT と同じ流儀で
 *     扱う (ポイント数からダイアログ単位の換算を
 *     決め、書体名は読み飛ばす)。
 *   - フォント斜体の合成 (段階 14): lfItalic の
 *     あるフォントを選んだ TextOutA は、AA 描画
 *     パスでグリフを斜行 (シアー) させて描く。
 *     行ごとに右へのずらしを変える合成で、最上行
 *     が約 em の 1/4 ずれ、最下行は ずれない。
 *     適用範囲は TextOutA の AA パスだけ
 *     (fb_blit / fb_get_pixel フックがある環境)。
 *     フックが無い環境では斜体は立たず通常の
 *     描画になる。ホスト実装コントロールの文字は
 *     ビットマップ描画パス (地色が固定) を使う
 *     ため斜体にならない。下線・取消線は斜行
 *     させず水平のまま引く。書体そのものは従来
 *     どおり内蔵 AA フォント 1 書体のみ。
 *   - オーナードロー項目 (段階 14): LISTBOX の
 *     LBS_OWNERDRAWFIXED と COMBOBOX
 *     (CBS_SIMPLE) の CBS_OWNERDRAWFIXED に対応
 *     する。項目の高さは WM_MEASUREITEM
 *     (MEASUREITEMSTRUCT は実物と同じ 32 バイト
 *     配置、CtlType は ODT_LISTBOX=2 /
 *     ODT_COMBOBOX=3、itemID は -1 の
 *     コントロール単位) で所有者 (ダイアログなら
 *     DlgProc、登録クラスの子なら親の WndProc) へ
 *     聞き、返された itemHeight (1〜512 に丸め) を
 *     行高として描画・当たり判定・スクロールに
 *     使う。描画は WM_DRAWITEM
 *     (DRAWITEMSTRUCT は実物と同じ 64 バイト
 *     配置) で所有者へ依頼し、ゲストは hDC
 *     (コントロール相対座標) へ rcItem の範囲に
 *     GDI で描ける。itemState には ODS_SELECTED /
 *     ODS_DISABLED / ODS_FOCUS を実物の意味で
 *     渡し、itemAction は ODA_DRAWENTIRE /
 *     ODA_SELECT / ODA_FOCUS。項目文字列は従来
 *     どおりホスト側にも保持する (LB_GETTEXT 等は
 *     そのまま効く)。配送はゲストを呼べる境界
 *     (API の戻り、コールバックの戻り、モーダル
 *     ダイアログの配送点) まで遅延する: 描画・
 *     入力・ランナーの文脈からはゲストを呼ばない
 *     ため、その場では印だけを付ける。コール
 *     バックの実行中にゲストが呼んだ API の
 *     戻り際では連鎖を始めない (ランナーは
 *     コールバックを取り出すときに yield の旗を
 *     落とすため、旗だけではネストと区別できず、
 *     コールスタックが空であることを条件にする。
 *     ネストした呼び出しで始めると、その戻り値が
 *     連鎖に奪われ、呼び出し枠の対応が壊れる)。
 *     構造体は、ランナー文脈 (カーネルのページ
 *     テーブル) から埋める場合があるため、
 *     pe_io の guest_write / guest_read フック
 *     (ゲストのページテーブルを辿る) 経由で
 *     読み書きする。
 *     オーナードローのコントロールにはホストの
 *     フォーカス矩形 (段階 12) を描かない
 *     (フォーカスは ODS_FOCUS でゲストが描く)。
 *     段階 16 の更新: OWNERDRAWVARIABLE と
 *     DROPDOWN / DROPDOWNLIST のオーナードローは
 *     対応した (下記の段階 16 の項)。段階 14 時点
 *     ではどちらも作成時点で失敗させていた
 *     (行高の一様性の前提と、ドロップ一覧が
 *     ゲストを呼べない文脈で描かれることが理由)。
 *     オーナードローのメニューは段階 15 で
 *     対応した (下記の段階 15 の項)。
 *   - オーナードローのメニュー項目 (段階 15):
 *     AppendMenuA の MF_OWNERDRAW に対応する。
 *     r9 は文字列ではなく項目データ (DWORD) と
 *     して受ける (MF_POPUP との併用でも同じ)。
 *     項目の大きさは WM_MEASUREITEM
 *     (CtlType = ODT_MENU = 1、CtlID = 0、
 *     itemID はコマンド項目では項目 ID、
 *     ポップアップ項目ではサブメニューの
 *     ハンドル、itemData は項目データ) で
 *     所有者へ聞く。測定はゲストを呼べる境界
 *     で行う: SetMenu の完了時、所有者が分かる
 *     AppendMenuA、TrackPopupMenu の開始時、
 *     メニュー付き窓の生成直後。返された
 *     itemWidth / itemHeight (幅 8〜画面幅、
 *     高さ 4〜200 に丸め) をポップアップの
 *     寸法・当たり判定・描画矩形に使う。バーの
 *     項目は幅だけを反映し、バーの帯の高さは
 *     24px のまま (バー項目の itemHeight は
 *     保持するが帯には反映しない)。
 *     描画は WM_DRAWITEM で所有者へ依頼する。
 *     ポップアップ項目の hDC はメニュー専用の
 *     DC (ハンドルは PE_HDC_BASE + 枠数 =
 *     0x6010、原点はポップアップの左上) で、
 *     ゲストは FillRect / TextOutA 等で項目を
 *     描ける。バー項目の hDC は所有者窓の DC
 *     で、rcItem は窓クライアント座標。itemState
 *     は ODS_SELECTED (強調中、またはその項目の
 *     ポップアップが開いている) / ODS_CHECKED
 *     (MF_CHECKED) / ODS_DISABLED / ODS_GRAYED
 *     を実物の意味で渡す。ODS_CHECKED (0x8) は
 *     この層の ODS_FOCUS (0x8) と値が重なるが、
 *     CtlType が違うため混同は起きない (実物の
 *     ODS_CHECKED は 0x10 で、この層の
 *     ODS_FOCUS が 0x8 なのは段階 12 以来の
 *     値であることもここに残す)。配送は段階 14
 *     と同じ遅延の枠組み: 描画・入力の文脈では
 *     印だけを付け、API の戻り際・コールバック
 *     の戻り際・モーダルダイアログの配送点・
 *     メニューを開いたままの待ち・ゲストの
 *     メッセージ待ちで届ける。文字列項目と
 *     混在でき、区切り (MF_SEPARATOR) が勝つ
 *     (区切りは従来どおりホストが描く)。
 *     対応しないもの: 項目ごとの高さが違う
 *     OWNERDRAWVARIABLE 相当の扱いはメニュー
 *     には無い (実物でもメニューは固定扱い)。
 *     チェックマークの差し替え (ビットマップ
 *     指定) はこの層にビットマップオブジェ
 *     クトが無いため未対応。
 *   - DLGTEMPLATEEX の helpID / exStyle の
 *     保持 (段階 15): EX テンプレートの
 *     helpID と exStyle (ダイアログ本体・項目
 *     とも) を窓に保持する。作成時の
 *     dwExStyle (CreateWindowExA の第 1 引数)
 *     も全ての窓に保持し、CREATESTRUCT の
 *     dwExStyle にも実値を入れる。取得経路は
 *     GetWindowContextHelpId /
 *     SetWindowContextHelpId (保持値の読み
 *     書き) と GetWindowLongA (段階 15 で追加。
 *     GWL_STYLE / GWL_EXSTYLE / GWL_ID /
 *     GWL_HWNDPARENT の 4 つだけを実状態から
 *     返し、それ以外はエラー 87 で 0)。
 *     SetWindowLongA は作らない: スタイルの
 *     実行時変更は有効・可視などの派生状態と
 *     ずれるため、推測の反映はしない。
 *     WS_EX_* のうち実際に効くのは
 *     WS_EX_TRANSPARENT (0x00020000): 持つ窓は
 *     マウスの当たり判定を素通りする
 *     (メニューバーの判定でも同様)。段階 16 で
 *     WS_EX_TOPMOST と WS_EX_NOACTIVATE にも
 *     本物の効果を持たせた (下記の段階 16 の項)。
 *     他の WS_EX_* ビットは保持と取得はできるが
 *     反映しない: ヘルプ表示の仕組みが無く、枠と
 *     タイトルバーはシェル側の窓が持つため、
 *     WS_EX_TOOLWINDOW 等には対応する意味が無い。
 *   - 可変高オーナードローとドロップダウン、
 *     CF_BITMAP、最前面バンド、キャレット
 *     (段階 16):
 *     OWNERDRAWVARIABLE (LISTBOX /
 *     COMBOBOX とも): 項目が追加・挿入される
 *     たびに、その項目の WM_MEASUREITEM
 *     (itemID = 添字、itemData = その時点の
 *     項目データ、itemHeight の初期値は現在の
 *     高さ) を所有者へ届け、返された高さ
 *     (1〜512 に丸め) を項目ごとに保持する。
 *     描画・当たり判定・スクロール・ドロップの
 *     寸法は全て項目ごとの高さの累積で計算し、
 *     DRAWITEMSTRUCT の rcItem も累積位置に
 *     なる。配送は固定高の描画と同じ遅延の
 *     枠組みで、描画より先に届ける (高さが
 *     決まらないと rcItem が定まらないため)。
 *     作成時点の測定は無い (項目がまだ無い)。
 *     DROPDOWN / DROPDOWNLIST のオーナー
 *     ドロー: 閉じた DROPDOWNLIST の表示部は
 *     ゲストが描く (WM_DRAWITEM、CtlType =
 *     ODT_COMBOBOX、itemID = 選択中項目、
 *     hDC はコンボ自身、rcItem はボタン部を
 *     除いた表示領域、itemState は ODS_FOCUS と
 *     ODS_DISABLED のみ)。DROPDOWN の編集部は
 *     実物と同じく編集コントロールとして
 *     ホストが描く。開いているドロップ一覧の
 *     項目はドロップ専用 DC (0x6011、原点は
 *     一覧の左上、メニュー DC と同じ流儀) で
 *     ゲストが描き、ODS_SELECTED は強調中の
 *     項目に付く。強調の移動では ODA_SELECT が
 *     旧・新の項目へ届く。ドロップ中の配送は
 *     ゲストのメッセージ待ち文脈から行う
 *     (待ちのたびに印を確認し、連鎖で届ける)。
 *     所有者窓の再描画が開いている一覧を
 *     上塗りしたときは、EndPaint の復旧
 *     (ポップアップ階層と同じ流儀) で背景と
 *     枠を描き直し、項目の印を立て直す
 *     (実機検証で見つけた不具合の修正)。
 *     CF_BITMAP: この層のバイト表現は 32 バイト
 *     のヘッダ + ビット列 (オフセット: bmType
 *     0、bmWidth 4、bmHeight 8、bmWidthBytes
 *     12、bmPlanes 16 (WORD)、bmBitsPixel 18
 *     (WORD)、予約 20、bmBits 24 (ポインタ))。
 *     SetClipboardData は bmType = 0、平面数 1、
 *     ビット深度 1/4/8/16/24/32、行バイト数が
 *     2 バイト境界か 4 バイト境界のストライド
 *     のどちらかであること、ビット列が読める
 *     ことを検証して丸ごと保持し (上限 1 MiB)、
 *     GetClipboardData はコピーを返して bmBits
 *     をコピーのビット列へ付け替える。DIB との
 *     相互変換: DIB からは全深度で合成できる
 *     (パレットは落とし、bmWidthBytes は DIB の
 *     行ストライドになる)。BITMAP から DIB は
 *     深度 1/16/24/32 のときだけ (行を 4 バイト
 *     境界へ詰め直し、1bpp は黒/白パレットを
 *     定義する)。4/8bpp の BITMAP は CF_DIB
 *     では取り出せない (パレットが無いため。
 *     CF_BITMAP としては取り出せる)。
 *     WS_EX_TOPMOST (0x00000008): トップレベル
 *     窓の Z 順に最前面バンドができた。作成時に
 *     ビットを持つ窓はバンドへ入り、クリックの
 *     手前上げもバンドの中でだけ起きる。
 *     SetWindowPos の HWND_TOPMOST /
 *     HWND_NOTOPMOST はビットの付け外しと
 *     バンド間の移動を同時に行う。子窓には
 *     バンドは無い (実物と同じ)。
 *     WS_EX_NOACTIVATE (0x08000000): その系統
 *     へのマウスクリックでは手前上げ・アクティブ
 *     化・フォーカス移動をしない (クリック自体
 *     の通知は届く。SetFocus API からの明示的な
 *     移動は従来どおり効く)。
 *     WS_EX_TOOLWINDOW は引き続き保持のみ:
 *     この層のトップレベル窓にはホスト描画の
 *     タイトルバーが無く (枠はシェル側の窓が
 *     持つ)、細いタイトルバーに変える対象が
 *     存在しないため、効果があるふりはしない。
 *     LB_SETCARETINDEX (0x0197) /
 *     LB_GETCARETINDEX (0x019F): 選択と独立した
 *     キャレット (フォーカス項目) を導入した。
 *     キャレットは最初の項目追加で 0 になり、
 *     クリックとキー操作で選択と一緒に動き、
 *     LB_SETCURSEL 等のプログラムからの選択
 *     変更では動かない。SETCARETINDEX は
 *     範囲外で LB_ERR、lParam != 0 でキャレットが
 *     見える位置までスクロールする。ホスト描画の
 *     LISTBOX はキャレット項目に点線のフォーカス
 *     矩形を描く (段階 12 のコントロール全体の
 *     矩形はキャレットがある間は描かない)。
 *     オーナードローの LISTBOX では従来どおり
 *     ODS_FOCUS の近似のまま (項目単位の
 *     フォーカス配送はしない)。項目が無いとき
 *     GETCARETINDEX は 0 を返す。
 *   - DestroyWindow は名前を指定した窓にだけ
 *     WM_DESTROY を届け、子窓は一緒に消える。
 *   - 引数の 5 番目以降はゲストスタックから読む
 *     (compat_gate.S のレジスタ保存並びに依存する)。
 *   - ファイル系 API は VFS のフラットな名前空間で動く
 *     (ディレクトリ実体は無い。GetFileAttributesA の
 *     ディレクトリ判定は接頭辞の有無による)。
 *   - GetSystemTime/GetLocalTime は UTC を返す
 *     (タイムゾーン補正なし)。GetComputerNameA は
 *     "PRISM"、GetUserNameA は "admin" を返す。
 */
#ifndef PRISM_PE_H
#define PRISM_PE_H

#include <stddef.h>
#include <stdint.h>

#include "compat.h"

#define PE_MAX_SECTIONS 16
/* インポートの上限 (段階 C1 で引き上げ)。実在バイナリは
 * 数百個のインポートを持ち、api-ms-win-crt-* の DLL 名は
 * 33 文字あるため、旧上限 (総数 64 / 名前 31 文字) では
 * パース自体が失敗していた。 */
#define PE_MAX_IMPORTS 1024
/* 動的スタブの上限 (段階 C3: GetProcAddress が割り
 * 当てるトランポリンの数)。ディスパッチ番号は
 * 0x1000 + PE_MAX_IMPORTS + 添字。 */
#define PE_DYN_STUBS 256
#define PE_MAX_IMPORT_DLLS 64
#define PE_MAX_THUNKS 1024 /* DLL ごとの thunk 上限 */
#define PE_IMPORT_NAME_LEN 64
#define PE_DLL_NAME_LEN 64
#define PE_MAX_TLS_CALLBACKS 16
/* PE ゲストのヒープ領域 (イメージ直後の brk 領域)。
 * ELF / Mach-O ゲストの COMPAT_BRK_SIZE とは別枠。 */
#define PE_HEAP_SIZE (16u * 1024 * 1024)
/* スタック予約 (SizeOfStackReserve) の反映上限。 */
#define PE_STACK_RESERVE_MAX (8u * 1024 * 1024)
/* TLS ブロック (テンプレート + ゼロ埋め) の上限。 */
#define PE_TLS_TOTAL_MAX (1024u * 1024)

typedef struct {
    char name[9];
    uint32_t vsize;
    uint32_t vaddr; /* RVA */
    uint32_t raw_size;
    uint32_t raw_ptr;
    uint32_t chars;
} pe_section;

typedef struct {
    char dll[PE_DLL_NAME_LEN];
    char func[PE_IMPORT_NAME_LEN]; /* by_ordinal のとき空 */
    int by_ordinal;
    uint16_t ordinal;
    uint32_t iat_rva; /* この関数の IAT スロットの RVA */
} pe_import;

/* 注意: 段階 C1 で imports が 1024 件になったため、この
 * 構造体は約 150 KB ある。カーネル側のスタックに置いては
 * ならない (ランナーは静的領域に置く)。 */
typedef struct {
    uint64_t image_base;
    uint64_t entry_rva;
    uint32_t size_of_image;
    uint32_t size_of_headers;
    uint16_t subsystem; /* 2 = GUI, 3 = コンソール */
    int section_count;
    pe_section sections[PE_MAX_SECTIONS];
    int import_count;
    pe_import imports[PE_MAX_IMPORTS];
    uint32_t reloc_rva;
    uint32_t reloc_size;
    /* オプショナルヘッダの SizeOfStackReserve (段階 C1)。 */
    uint64_t size_of_stack_reserve;
    /* TLS ディレクトリ (データディレクトリ index 9、
     * 段階 C1)。tls_present が 0 のとき他はすべて 0。
     * アドレスはすべて RVA (イメージベース相対)。
     * コールバックは RVA の列として保持するだけで、
     * 呼び出しは段階 C2 で有効化する。 */
    int tls_present;
    uint32_t tls_template_rva;
    uint32_t tls_template_size;
    uint32_t tls_zero_fill;
    uint32_t tls_index_rva; /* _tls_index 変数の RVA */
    uint32_t tls_callbacks_rva; /* コールバック配列の RVA */
    int tls_callback_count;
    uint64_t tls_callbacks[PE_MAX_TLS_CALLBACKS];
    /* エクスポート (段階 C5)。export_rva が 0 なら
     * エクスポートは無い。 */
    uint32_t export_rva;
    uint32_t export_size;
    /* 例外ディレクトリ (.pdata、段階 C5)。 */
    uint32_t pdata_rva;
    uint32_t pdata_size;
    /* ファイルヘッダの IMAGE_FILE_DLL (0x2000)。 */
    int is_dll;
} pe_info;

/* PE を解析する。0 = 成功、負 = 理由 (pe_error で文に)。 */
int pe_parse(const uint8_t *data, size_t len, pe_info *out);
const char *pe_error(int rc);

/* RVA をファイル内オフセットへ直す。範囲外は -1。 */
int pe_rva_to_offset(const pe_info *info, const uint8_t *data,
                     size_t len, uint32_t rva, uint32_t *out_off);

/* TLS ブロックの総バイト数 (テンプレート + ゼロ埋め)。
 * TLS が無ければ 0。 */
uint32_t pe_tls_total_size(const pe_info *info);

/* TLS ブロックの組み立て (段階 C1): テンプレートを
 * block (pe_tls_total_size バイト) へ写し、残りをゼロで
 * 埋める。ランナーはこのブロックをゲストへ写し、
 * _tls_index (tls_index_rva) へ 0 を書き、TEB の TLS
 * 配列のスロット 0 をブロックへ向ける。0 = 成功、
 * 負 = テンプレートがファイル範囲外。 */
int pe_tls_build_block(const pe_info *info, const uint8_t *data,
                       size_t len, uint8_t *block);

/* このインポートが対応表にあるか (名前で判定)。 */
int pe_import_supported(const pe_import *imp);

/* DLL 名がホスト実装の DLL か (段階 C5: ランナーが
 * インポートをホスト / 実ファイルに振り分ける用)。 */
int pe_import_dll_is_host(const char *dll);

/* ---- エクスポート解決 (段階 C5) ----
 * 名前 (name != NULL) または序数 (name == NULL で
 * ordinal が序数ベースからの値) でエクスポートを引く。
 * 戻り値: 0 = 成功 (*rva_out に RVA)、-1 = 無い、
 * -2 = フォワーダ (他 DLL への転送文字列。この層では
 * 解決しないので可視に失敗させる)。範囲検査は
 * pe_parse と同じ水準で行う。 */
int pe_export_find(const pe_info *info, const uint8_t *data,
                   size_t len, const char *name,
                   uint32_t ordinal, uint32_t *rva_out);

/* ---- CRT データページ (段階 C2) ----
 * msvcrt のデータインポート (_fmode 等の変数と _iob
 * 配列) の実体を置く 1 ページ。ランナーはローダー予約
 * (PEB / TEB / TLS 配列 / パラメータ / TLS ブロック) の
 * 末尾にこの大きさを足し、ヒープ (img.brk_base) の
 * ちょうど 1 ページ前がこのページになるよう配置する。
 * pe.c は g_heap_base - PE_CRT_DATA_SIZE をページ先頭
 * として触る (ディスパッチ文脈でのみ直接触ってよい。
 * 初期化は pe_crt_data_init でホスト側バッファに作り、
 * ランナーが guest_copy_in で写す)。 */
#define PE_CRT_DATA_SIZE 0x1000
#define PE_CRT_OFF_FMODE 0x00    /* int _fmode */
#define PE_CRT_OFF_COMMODE 0x08  /* int _commode */
#define PE_CRT_OFF_MBCURMAX 0x10 /* int __mb_cur_max */
#define PE_CRT_OFF_ENVIRON 0x18  /* char **_environ の実体 */
#define PE_CRT_OFF_INITENV 0x20  /* char **__initenv の実体 */
#define PE_CRT_OFF_PGMPTR 0x28   /* char *_pgmptr の実体 */
#define PE_CRT_OFF_EMPTYENV 0x30 /* 空の環境配列 (NULL 終端) */
#define PE_CRT_OFF_ERRNO 0x38    /* int errno の実体 */
#define PE_CRT_OFF_TM 0x40       /* struct tm の作業場 (9 x int) */
#define PE_CRT_OFF_LCCP 0x70     /* int __lc_codepage の実体 */
#define PE_CRT_OFF_PGMNAME 0x80  /* 実行ファイル名 (128 バイト) */
#define PE_CRT_OFF_IOB 0x100     /* FILE 配列 */
#define PE_CRT_OFF_LCONV 0x4C0   /* struct lconv の実体 */
#define PE_CRT_OFF_LCONV_STR 0x560 /* lconv の文字列置き場 */
/* 段階 C3 の追加実体 (UCRT の __p__* が返す先と時刻系
 * データ、VCRUNTIME140 の __security_cookie)。 */
#define PE_CRT_OFF_ARGC 0x600    /* int __argc の実体 */
#define PE_CRT_OFF_ARGVP 0x608   /* char **__argv の実体 */
#define PE_CRT_OFF_WARGVP 0x610  /* wchar_t **__wargv の実体 */
#define PE_CRT_OFF_WENVIRON 0x618 /* wchar_t **_wenviron の実体 */
#define PE_CRT_OFF_DAYLIGHT 0x620 /* int __daylight */
#define PE_CRT_OFF_TIMEZONE 0x628 /* long __timezone (秒) */
#define PE_CRT_OFF_TZNAME 0x630  /* char *_tzname[2] */
#define PE_CRT_OFF_TZNAME_STR 0x640 /* tzname の文字列 (64 x 2) */
#define PE_CRT_OFF_WEMPTYENV 0x6C0 /* 空のワイド環境配列 */
#define PE_CRT_OFF_SECCOOKIE 0x6C8 /* uint64 __security_cookie */
#define PE_CRT_IOB_COUNT 20
#define PE_CRT_IOB_SIZE 48

/* CRT データページの初期内容を host バッファ (PE_CRT_
 * DATA_SIZE バイト) へ作る。page_va はゲスト側のページ
 * 先頭アドレス (内部ポインタの計算用)。 */
void pe_crt_data_init(uint8_t *page, uint64_t page_va,
                      const char *image_name);

/* このインポートが CRT 系のデータインポートか
 * (msvcrt / ucrtbase / api-ms / VCRUNTIME140 の変数)。 */
int pe_import_is_data(const pe_import *imp);

/* データインポートの IAT に書くべきアドレス (CRT
 * データページ内の変数のアドレス)。データでなければ
 * 0。crtdata_va はページ先頭のゲストアドレス。 */
uint64_t pe_data_import_va(const pe_import *imp,
                           uint64_t crtdata_va);

/* ---- 起動列: TLS コールバック (段階 C2) ----
 * ランナーはエントリを走らせる前に、pe_startup_next
 * が 1 を返す間、返された関数を (hModule = イメージ
 * ベース、理由 = DLL_PROCESS_ATTACH (1)、予約 = 0)
 * で呼ぶ。呼び出しは WndProc と同じ戻り先スタブ
 * (COMPAT_SYS_WNDPROC_RET) で戻すこと: pe.c が
 * PE_GUI_Y_STARTUP_RET の保留を立てるので、ランナーは
 * yield ループでそれを見て次を取る。コールバックが
 * 例外・終了・割り込みで終わったら通常の終了経路に
 * 任せ、次は呼ばない。残りが無くなったら 0 を返す
 * ので、ランナーはエントリへ進む。 */
int pe_startup_next(uint64_t *fn, uint64_t args[4]);

/* ランナーが渡す文脈。sleep/tick は任意 (NULL なら
 * Sleep は即時復帰、GetTickCount は 0)。cmdline_va は
 * GetCommandLineA が返すゲスト側アドレス (0 なら
 * 空文字列のアドレスとして 0 を返す)。image_name は
 * GetModuleFileNameA が返す実行ファイル名 (NULL なら
 * 空)。unix_time は GetSystemTime/GetLocalTime 用の
 * Unix 秒 (NULL なら 0 = 1970-01-01)。 */
typedef struct {
    const compat_io *io;
    void (*sleep_ms)(uint32_t ms);
    uint32_t (*tick_ms)(void);
    uint64_t cmdline_va;
    const char *image_name;
    uint64_t (*unix_time)(void);
    /* ゲストメモリへの読み書き (任意、段階 14)。
     * オーナードローの構造体 (MEASUREITEMSTRUCT /
     * DRAWITEMSTRUCT) はランナー文脈 (カーネルの
     * ページテーブルで動く pe_gui_dialog_take) から
     * 埋める場合があるため、直接のポインタ参照では
     * なくこのフック経由で触る。カーネル側は
     * ゲストのページテーブルを辿る実装を渡す。
     * NULL なら同一アドレス空間の直接アクセス
     * (ホストテスト)。失敗は負を返す。 */
    int (*guest_write)(uint64_t va, const void *src,
                       size_t len);
    int (*guest_read)(uint64_t va, void *dst, size_t len);
    /* 動的解決用スタブページの先頭 (段階 C3)。GetProc
     * Address が関数ポインタとして返すトランポリンを
     * ここへ書く。ランナーが実行可能ページを 1 枚用意
     * して渡す。0 なら動的解決は可視に失敗する。 */
    uint64_t dyn_stub_va;
    /* SEH の受け渡し領域 (段階 C5)。EXCEPTION_RECORD /
     * CONTEXT / DISPATCHER_CONTEXT を置く 2 ページ。
     * ランナーがローダー予約に足して渡す。0 なら
     * SEH の配送はできない (未処理として終わる)。 */
    uint64_t seh_arena_va;
    /* 実行ファイルの置きフォルダ (段階 C5)。同梱 DLL
     * の解決に使う接頭辞 (末尾の '/' 込み、無ければ
     * 空文字列)。 */
    const char *exe_dir;
} pe_io;

void pe_set_context(const pe_info *info, const pe_io *io,
                    compat_image *img);
void pe_clear_context(void);

/* Win32 呼び出しの振り分け。index はインポート連番。
 * compat_syscall_dispatch_c から呼ばれる。 */
int64_t pe_win32_dispatch(uint32_t index, compat_regs *r);

/* ---- 協調スレッドと同期 (段階 C4) ----
 *
 * CreateThread / _beginthreadex で作るスレッドは、真の
 * 並行実行 (SMP 上の同時実行) ではない。切り替わるのは
 * 待ちに入る呼び出し (WaitForSingleObject /
 * WaitForMultipleObjects、競合した EnterCriticalSection、
 * Sleep) と、スレッドの終了・開始ルーチンからの復帰の
 * ときだけという協調実行である。計算を回し続ける
 * スレッドは他のスレッドを飢えさせる (その場合は従来
 * どおりウォッチドッグがゲスト全体を止める)。タイミング
 * 依存の激しいアプリ、真の並行を前提にするアプリは
 * 対象外。
 *
 * 受け渡し手順 (GUI の yield と同じ形):
 *   待ちに入る API はディスパッチャが pe_thread_pending()
 *   を立てて (gui_yield_pending も立てる) 戻る。ゲートが
 *   文脈を gui_saved_frame へ保存して COMPAT_YIELD で
 *   ランナーへ戻すので、ランナーは GUI の保留より先に
 *   pe_thread_pending() を見て、次の手順を繰り返す:
 *     1. pe_thread_note_yield(gui_saved_frame): 終わった
 *        区間の文脈を取り込む (終了したスレッドの文脈は
 *        捨てる)。
 *     2. pe_thread_pick(): 次に動かすものを 1 つ得る。
 *        - PE_THR_PICK_RESUME: frame (rax に待ちの結果が
 *          入っている) を slot の TEB で再開する。
 *        - PE_THR_PICK_START: 新規スレッド。ランナーは
 *          slot 用のスタックと TEB・TLS を用意し、
 *          start_fn を rcx = start_arg で呼ぶ文脈を作る。
 *          戻り先はスレッド戻りスタブ (COMPAT_SYS_
 *          THREAD_RET、r10 = 開始ルーチンの戻り値) に
 *          すること。TEB は ClientId = (1, slot + 1)、
 *          TLS 配列のスロット 0 はそのスレッド専用の
 *          TLS ブロック複製を指すこと。
 *        - PE_THR_PICK_SLEEP: 動かせるスレッドが無いが、
 *          期限付きの待ちがある。sleep_ms だけ待って
 *          pe_thread_pick() を呼び直す (note_yield は
 *          呼ばない)。
 *        - PE_THR_PICK_DEADLOCK: 全スレッドが無期限の
 *          待ちに入った。ランナーはゲストをウォッチ
 *          ドッグ相当で終了させる。
 *        - PE_THR_PICK_ALL_DONE: 全スレッドが終了した。
 *          exit_code がプロセスの終了コード。
 *   スレッドのスタックはメインスレッドと同じコミット
 *   サイズ (SizeOfStackReserve の反映済み) を各スレッド
 *   に割り当てること。
 *
 * 同期オブジェクトのハンドルは PE_SYNC_HANDLE_BASE から
 * の連番で、ファイル (0x100 台) やモジュール擬似ハンドル
 * (0xC3000000 台) と衝突しない。CloseHandle で閉じても
 * スレッド自体は終わらない (実物と同じ)。イベントは
 * CreateEventA の手動/自動リセットと初期状態をそのまま
 * 反映する。ミューテックスは所有スレッドの再入を数え、
 * 放棄 (所有スレッドが解放せずに終了) は WAIT_ABANDONED
 * ではなく通常のシグナルとして扱う (簡略化を明記)。
 * CriticalSection はゲスト側の構造体 (LockCount /
 * RecursionCount / OwningThread) を実意味論で保ちながら
 * ホスト側でも所有表を持ち、競合時は待ちに入る。
 * TlsAlloc の値はスレッドごとに分かれる。CRT の内部
 * バッファ (gmtime の作業場や strtok の保存位置など) は
 * スレッド間で共有のままなので、複数スレッドが同じ
 * CRT 関数を交互に使うと内容が混ざることがある。
 * 待ちの期限はこの層の tick (カーネルでは RTC 由来で
 * 1 秒粒度) で評価するので、短いタイムアウトは最大で
 * 1 秒ほど長く待つことがある。
 * GUI コールバックの内側 (WndProc 実行中) で待ちに入る
 * ことは検証範囲外: 文脈は機械的には切り替わるが、
 * ワーカースレッドからの GUI 呼び出しを含め、GUI の
 * 状態はスレッド対応していない。 */
#define PE_MAX_THREADS 16
#define PE_SYNC_HANDLE_BASE 0x400
#define PE_MAX_SYNC_OBJS 64

#define PE_THR_NONE 0
#define PE_THR_SWITCH 1 /* 現スレッドが待ち/睡眠に入った */
#define PE_THR_EXITED 2 /* 現スレッドが終了した */

#define PE_THR_PICK_RESUME 1
#define PE_THR_PICK_START 2
#define PE_THR_PICK_SLEEP 3
#define PE_THR_PICK_DEADLOCK 4
#define PE_THR_PICK_ALL_DONE 5

typedef struct {
    int kind;          /* PE_THR_PICK_* */
    int slot;          /* 対象スレッドのスロット */
    uint64_t frame[20]; /* RESUME: 再開する文脈 */
    uint64_t start_fn; /* START: 開始ルーチン */
    uint64_t start_arg; /* START: 引数 */
    uint32_t sleep_ms; /* SLEEP: 待つ長さ */
    int exit_code;     /* ALL_DONE: 終了コード */
} pe_thread_pick_result;

int pe_thread_pending(void);
/* COMPAT_YIELD で戻ったときに、終わった区間の文脈を
 * 取り込む (スレッド保留のときだけ呼ぶ)。 */
void pe_thread_note_yield(const uint64_t *frame);
/* 次に動かすスレッド (または待ち/行き詰まり/全終了)
 * を 1 つ返す。 */
int pe_thread_pick(pe_thread_pick_result *out);
/* スレッド開始ルーチンの戻り先スタブからの呼び出し
 * (COMPAT_SYS_THREAD_RET)。終了コードは r10。 */
int64_t pe_thread_returned(compat_regs *r);

/* ---- モジュール登録と実ファイル DLL (段階 C5) ----
 *
 * 同梱 DLL は「アプリと同一フォルダの DLL のみ許可」
 * (ユーザー確定の設計判断 2026-11-29)。読み込みは
 * ランナーが行い (配置・再配置・インポート解決)、
 * pe.c は登録簿としてモジュール情報を保持する。
 * LoadLibrary に渡された名前にパス区切り ('/' /
 * '\\') や ".." が含まれていたら、その時点で拒否
 * する (フォルダ外参照の可視な失敗)。ハンドルは
 * 実ベースアドレスそのもの (ホスト DLL の擬似
 * ハンドルとは衝突しない範囲)。
 *
 * 登録時にランナーが渡す記述子 (pe_module_desc) は
 * pe_parse の結果から抜き出した最小限で、ファイル
 * バイト列 (data / len) は登録簿が借りて保持する
 * (.pdata とエクスポートの参照に使う。VFS の
 * バイト列はプロセス実行中は安定している)。
 *
 * DLL の TLS はスロットを EXE (0) の続きから割り
 * 当てる。DLL の DllMain (エントリ) は起動列
 * (pe_startup_next) が TLS コールバックの直後に
 * DLL_PROCESS_ATTACH で呼び、FALSE を返したら
 * 起動は失敗する。実行時の LoadLibrary / FreeLibrary
 * の実作業 (読み込みと DllMain 呼び出し) は
 * DLLSVC の受け渡し手順でランナーが担う。
 * FreeLibrary で参照数が 0 になったら
 * DLL_PROCESS_DETACH を呼んで登録を取り消すが、
 * ページの解放まではしない (アドレス空間は
 * プロセス終了まで残る。再度の LoadLibrary は
 * 同じベースへ ATTACH だけやり直す)。
 * プロセス終了時 (正常終了) は逆順に DETACH を
 * 呼ぶ。 */
#define PE_MAX_MODULES 9 /* EXE + DLL 8 本まで */
#define PE_DLL_STUBS 512 /* DLL のホストインポート用スタブ数 */

typedef struct {
    uint64_t entry_rva; /* DllMain (CRT 入口) の RVA */
    uint32_t size_of_image;
    uint32_t export_rva;
    uint32_t export_size;
    uint32_t pdata_rva;
    uint32_t pdata_size;
    int tls_present;
    uint32_t tls_index_rva;
    int tls_callback_count;
    uint64_t tls_callbacks[PE_MAX_TLS_CALLBACKS];
} pe_module_desc;

typedef struct {
    int used;
    int is_exe;
    char name[PE_DLL_NAME_LEN]; /* ファイル名部分のみ */
    uint64_t base;              /* 実ベース (ハンドル) */
    uint32_t size;              /* SizeOfImage */
    const uint8_t *data;        /* ファイルバイト列 */
    size_t len;
    pe_module_desc desc;
    int refcount;
    int detached; /* FreeLibrary で取り消し済み */
    int tls_slot; /* -1 = TLS なし */
} pe_module;

/* 登録簿を空にする (pe_set_context から呼ばれる)。 */
void pe_modules_reset(void);
/* EXE をモジュール 0 として登録する。 */
int pe_module_add_exe(const char *name, uint64_t base,
                      const uint8_t *data, size_t len,
                      const pe_module_desc *desc);
/* DLL を登録する。戻り値はモジュール添字、失敗は
 * -1。TLS があるモジュールにはスロットを割り当て、
 * *tls_slot_out (NULL 可) へ返す。 */
int pe_module_add_dll(const char *name, uint64_t base,
                      const uint8_t *data, size_t len,
                      const pe_module_desc *desc,
                      int *tls_slot_out);
int pe_module_count(void);
const pe_module *pe_module_at(int idx);
const pe_module *pe_module_by_base(uint64_t base);
const pe_module *pe_module_by_name(const char *name);
/* エクスポートを実アドレスで引く。0 = 成功、
 * -1 = 無い / 取り消し済み、-2 = フォワーダ。 */
int pe_module_export_va(int idx, const char *name,
                        uint32_t ordinal, uint64_t *va_out);
/* DLL 名の検証: パス区切り・".."・空・過長を拒否
 * する。0 = 受け付ける、-1 = 拒否。 */
int pe_dll_name_ok(const char *name);
/* DLL のホスト DLL インポートをディスパッチ表へ
 * 登録し、連番 (0 始まり) を返す。ディスパッチ番号は
 * 0x1000 + PE_MAX_IMPORTS + PE_DYN_STUBS + 連番。
 * 失敗は -1。 */
int pe_host_import_intern(const char *dll, const char *func);

/* ---- DLL サービスの受け渡し手順 (段階 C5) ----
 * LoadLibrary の実読み込みと、DllMain の ATTACH /
 * DETACH 呼び出しはランナーが担う。pe.c は状態機械
 * として pe_dllsvc_poll() で次の動作を 1 つずつ返す:
 *   PE_DLLSVC_LOAD: pe_dllsvc_load_name() の名前を
 *     ランナーが読み込んで配置し、結果を
 *     pe_dllsvc_loaded(base) (失敗は 0) で返す。
 *   PE_DLLSVC_CALL: (fn, args[4]) をディスパッチ
 *     スタックで呼ぶ (戻り先は WndProc と同じスタブ。
 *     pe_wndproc_returned が続きを進める)。
 *   PE_DLLSVC_DONE: pe_dllsvc_result() が API の
 *     戻り値。止まっていた文脈をそれで再開する。
 * プロセス終了時の DETACH 一括もこの手順で流す
 * (pe_dllsvc_begin_detach_all)。 */
#define PE_DLLSVC_NONE 0
#define PE_DLLSVC_LOAD 1
#define PE_DLLSVC_CALL 2
#define PE_DLLSVC_DONE 3

void pe_dllsvc_reset(void);
int pe_dllsvc_poll(uint64_t *fn, uint64_t args[4]);
void pe_dllsvc_load_name(char *out, size_t cap);
void pe_dllsvc_loaded(uint64_t base);
uint64_t pe_dllsvc_result(void);
void pe_dllsvc_begin_detach_all(void);
/* サービス中か (ランナーが文脈を保存すべきか)。 */
int pe_dllsvc_active(void);

/* 起動列で DllMain が FALSE を返したか (段階 C5)。
 * ランナーは STARTUP_RET のたびに確認し、立って
 * いたら起動を失敗させる。 */
int pe_startup_failed(void);

/* ---- SEH: 例外の配送 (段階 C5) ----
 *
 * ハードウェア例外は IDT が全レジスタを捕捉し、
 * ランナーが COMPAT_SEH_FAULT で区間を終える。
 * ランナーは pe_seh_fault_begin() を呼んで配送を
 * 始め、以降は GUI と同じ yield の枠組みで進める:
 *   - 言語ハンドラとフィルタの呼び出しは
 *     PE_GUI_Y_EXNCALL の保留で届ける (pe_exn_call
 *     が関数と引数 4 個と「止まっている文脈がある
 *     か」を返す)。戻りは WndProc と同じスタブで、
 *     pe_wndproc_returned が種別を見て続きを進める。
 *   - 配送が決着したら PE_GUI_Y_SEHRESUME (再開
 *     文脈は pe_seh_resume_frame) か
 *     PE_GUI_Y_SEHKILL (未処理: ランナーはゲストを
 *     COMPAT_KILL_FAULT で終わらせる) になる。
 *   - RaiseException のように API の文脈から始まる
 *     配送で「処理継続 (ContinueExecution)」に
 *     なったら、PE_GUI_Y_RET で API の文脈へ戻る
 *     (ランナーは EXNCALL の初回に保存した文脈を
 *     使う。pe_exn_call_api_origin が目印)。
 * 仮想アンワインドは UNWIND_INFO のコード解釈で
 * 行う (対応コードは PUSH_NONVOL / ALLOC_LARGE /
 * ALLOC_SMALL / SET_FPREG / SAVE_NONVOL /
 * SAVE_NONVOL_FAR / SAVE_XMM128 /
 * SAVE_XMM128_FAR / PUSH_MACHFRAME と連鎖情報)。
 * アンワインド段階でターゲットフレームへ到達したら、
 * そのフレームの言語ハンドラを EXCEPTION_TARGET_
 * UNWIND (0x20) 付きでもう一度呼ぶ (RtlUnwindEx の
 * 意味論)。libgcc の personality はこの呼び出しで
 * DISPATCHER_CONTEXT.ContextRecord へ着地点の
 * スイッチ値 (RDX) を書くため、これが無いと
 * MinGW の C++ throw/catch が着地できない。呼び出し
 * の戻りでは ContextRecord を読み直してから決着する。
 * 探索段階の DISPATCHER_CONTEXT.ContextRecord は
 * 例外の起点文脈、アンワインド段階では現在フレーム
 * の文脈を指す (実物の配送と同じ)。言語ハンドラの
 * 中から RtlUnwindEx が呼ばれたら配送はそちらへ
 * 引き継ぎ、ハンドラ本人の戻りは世代番号で見分けて
 * 配送に使わない。
 * 到達点 (段階 C5 で実証): __try/__except (AV と
 * ゼロ除算の捕捉と継続)、RaiseException からの
 * 配送、RtlUnwindEx による実アンワインド、そして
 * MinGW (libgcc) 形式の C++ throw/catch (int の
 * throw を catch して継続)。MSVC 形式の C++ 例外
 * (_CxxThrowException) は引き続き未対応。
 * 正直な制限:
 *   - __finally (スコープ表の JumpTarget = 0) は
 *     アンワインド中に呼び出さない。__C_specific_
 *     handler が EXCEPTION_UNWINDING で呼ばれたら
 *     継続探索を返す (MSVC 形式の __try/__finally
 *     はこの範囲外。MinGW の __try1 には finally
 *     が無い)。
 *   - 配送中の例外 (フィルタやハンドラの中での
 *     フォルト) は入れ子にせず未処理として
 *     ゲストを終わらせる。
 *   - フォルト時点の XMM レジスタは捕捉しない
 *     (CONTEXT には 0 を入れる。アンワインドで
 *     スタックから復元される分は実値になる)。 */
#define PE_GUI_Y_EXNCALL 10
#define PE_GUI_Y_SEHRESUME 11
#define PE_GUI_Y_SEHKILL 12
#define PE_GUI_Y_DLLSVC 13

/* 捕捉されたフォルトの文脈 (IDT が全レジスタを
 * 捕捉してランナー経由で渡す)。regs は
 * compat_gate.S の保存並び (汎用 15 + RIP/CS/
 * RFLAGS/RSP/SS)。 */
typedef struct {
    uint64_t regs[20];
    uint32_t vector;
    uint32_t error_code;
    uint64_t cr2;
} pe_seh_fault;

void pe_seh_reset(void);

/* 捕捉されたフォルトから配送を始める。0 = 開始
 * (最初の保留が立っている)、-1 = その場で未処理
 * (モジュール外など)。ランナー文脈で呼ぶ。 */
int pe_seh_fault_begin(const pe_seh_fault *f);
/* 配送中か。 */
int pe_seh_active(void);
/* PE_GUI_Y_EXNCALL の内容: 呼ぶ関数と引数 4 個。
 * *has_frame が 1 なら止まっている文脈を積む
 * (フィルタ呼び出し)、0 なら積まない (ハンドラ
 * 呼び出し)。*api_origin が 1 の間は、ランナーは
 * 最初の文脈を RET 決着用に保存しておく。 */
void pe_exn_call(uint64_t *fn, uint64_t args[4],
                 int *has_frame, int *api_origin);
/* PE_GUI_Y_SEHRESUME の再開文脈 (20 ワード、
 * compat_gate.S の保存並び)。 */
void pe_seh_resume_frame(uint64_t *frame);

/* ---- GUI の受け渡し手順 (ランナーとの契約) ----
 *
 * WndProc 呼び出しや GetMessage の待ちが必要な API は、
 * ディスパッチャが gui_yield_pending を立てて戻る。ゲート
 * がゲストの文脈を保存してランナーへ COMPAT_YIELD で
 * 戻すので、ランナーは pe_gui_pending() を見て次のどれか
 * を行う:
 *
 *   PE_GUI_Y_CALL: pe_gui_call() が返す (wndproc, 引数 4 個)
 *     を、ランナーが専用スタックで呼ぶ。WndProc の戻り先
 *     スタブが COMPAT_SYS_WNDPROC_RET を呼び、r10 に戻り値
 *     を入れて pe_wndproc_returned() に渡す。続けてもう
 *     1 回呼び出しが要る場合 (CreateWindow の WM_CREATE
 *     など) は再び PE_GUI_Y_CALL になり、終われば
 *     PE_GUI_Y_RET になる。
 *   PE_GUI_Y_RET: pe_gui_final_result() が止まっていた
 *     API の戻り値。ランナーは保存した文脈の rax にこれを
 *     入れて再開する。
 *   PE_GUI_Y_WAIT: GetMessage が入力待ち。ランナーは入力を
 *     pe_gui_push_input() で渡し、pe_gui_wait_take() が
 *     メッセージを取り出したら、その 48 バイトを
 *     guest_copy_in でゲストへ書き、戻り値を rax に入れて
 *     再開する (ランナー文脈ではゲストメモリに直接
 *     触らない)。
 *
 * 処理したら pe_gui_clear_pending() を呼ぶこと。 */
#define PE_GUI_Y_NONE 0
#define PE_GUI_Y_CALL 1
#define PE_GUI_Y_RET 2
#define PE_GUI_Y_WAIT 3
/* WndProc が戻った直後の続きの呼び出し (CreateWindow の
 * WM_CREATE など)。止まっている API の文脈は既に積んで
 * あるので、ランナーは新しい文脈を積まずに呼ぶ。 */
#define PE_GUI_Y_CALL_AGAIN 4
/* MessageBoxA のモーダル待ち。ランナーは入力を
 * pe_gui_push_input() で渡し、pe_gui_msgbox_take() が
 * 結果を取り出したら、その値を rax に入れて再開する。 */
#define PE_GUI_Y_MSGBOX 5
/* 共通ファイルダイアログのモーダル待ち。ランナーは
 * 入力を pe_gui_push_input() で渡し、
 * pe_gui_filedlg_take() が結果を取り出したら、確定した
 * パスを guest_copy_in で lpstrFile へ書き、オフセット
 * 4 バイトを OPENFILENAMEA + 104 へ書き、結果
 * (TRUE / FALSE) を rax に入れて再開する。 */
#define PE_GUI_Y_FILEDLG 6
/* TrackPopupMenu のモーダル待ち。結果は
 * pe_gui_popup_take() で取り出す (TPM_RETURNCMD の
 * ときは項目 ID、それ以外は TRUE / FALSE)。 */
#define PE_GUI_Y_POPUPMENU 7
/* モーダルダイアログ (DialogBox) の待ち。ランナーは
 * 入力を pe_gui_push_input() で渡し、
 * pe_gui_dialog_take() を繰り返し呼ぶ: ダイアログが
 * 終わっていれば結果 (EndDialog の値) を返して 1 に
 * なるので、その値を rax に入れて再開する。途中で
 * DlgProc 呼び出しが必要になると pending が
 * PE_GUI_Y_CALL_AGAIN に変わるので、ランナーは枠を
 * 積み直さずに pe_gui_call() の内容を呼ぶ。 */
#define PE_GUI_Y_DIALOGBOX 8
/* TLS コールバック 1 件の完了 (段階 C2)。ランナーは
 * pe_startup_next で次のコールバックを取り、無ければ
 * エントリへ進む。止まっていた API は無いので、
 * 保存した文脈は再開しない。 */
#define PE_GUI_Y_STARTUP_RET 9

int pe_gui_pending(void);
void pe_gui_clear_pending(void);
/* PE_GUI_Y_CALL の内容: WndProc のアドレスと引数
 * (hwnd, message, wParam, lParam)。 */
void pe_gui_call(uint64_t *wndproc, uint64_t args[4]);
/* 現在積まれているゲストコールバックの数
 * (pe_gui_call で取り出す呼び出しを含む)。
 * ランナーはコールバックの深さごとに別の
 * ディスパッチスタック領域を割り当てるために
 * 使う (段階 15)。 */
int pe_gui_call_depth(void);
/* 動いているコールバック連鎖が完了時に戻る
 * モーダル待ち (PE_GUI_Y_POPUPMENU /
 * PE_GUI_Y_WAIT)、無ければ 0 (段階 15)。 */
int pe_gui_chain_modal(void);
/* PE_GUI_Y_RET / WAIT 完了時の、止まっていた API の戻り値。 */
uint64_t pe_gui_final_result(void);
/* 待ち中の GetMessage へ届けるメッセージがあれば取り
 * 出し、書き込み先アドレスと MSG の 48 バイトと戻り値を
 * 返す (ゲストメモリへの書き込みはランナーが行う)。 */
int pe_gui_wait_take(uint64_t *out_ptr, uint8_t *buf,
                     uint64_t *result);
/* モーダル中の MessageBox が閉じられていれば結果
 * (IDOK / IDCANCEL) を返す。ランナー文脈から呼ぶ。 */
int pe_gui_msgbox_take(uint64_t *result);
/* モーダル中のファイルダイアログが終わっていれば、
 * lpstrFile の書き込み先とパス (NUL 込みの長さ)、
 * OPENFILENAMEA のアドレスとオフセット 4 バイト
 * (nFileOffset / nFileExtension)、結果を返す。
 * ゲストメモリへの書き込みはランナーが行う。 */
int pe_gui_filedlg_take(uint64_t *file_ptr, char *buf,
                        uint32_t buf_cap, uint32_t *out_len,
                        uint64_t *ofn_ptr, uint32_t *off_ext,
                        uint64_t *result);
/* TrackPopupMenu が終わっていれば結果を返す。 */
int pe_gui_popup_take(uint64_t *result);
/* モーダルダイアログが終わっていれば EndDialog の
 * 値を返す。DlgProc 呼び出しが必要になったら
 * pending を PE_GUI_Y_CALL_AGAIN に変えて 0 を返す
 * (ランナーはそのまま呼び出しをサービスする)。 */
int pe_gui_dialog_take(uint64_t *result);

/* WndProc の戻り先スタブからの呼び出し
 * (COMPAT_SYS_WNDPROC_RET)。戻り値は r10。 */
int64_t pe_wndproc_returned(compat_regs *r);

/* ランナーからの入力 1 件。kind は下の PE_IN_*。
 * キー: vk = 仮想キーコード、ch = 文字 (無ければ 0)、
 * up = 解放なら 1 (段階 6: WM_KEYUP 配送用。解放情報は
 * PS/2 のブレークコードと USB HID のレポート差分から
 * 得る。シリアル入力には解放が無い)。
 * shift = Shift を伴う押下なら 1 (段階 10: Shift+Tab
 * の区別用。段階 11 で Shift+矢印 / Home / End の
 * 選択拡張にも使う。PS/2 経由でのみ立つ — USB HID
 * とシリアルは修飾状態をこの層へ渡さないので素の
 * キーと区別できない)。
 * alt = Alt を伴う押下なら 1 (段階 13: メニューの
 * ニーモニック用)。shift と同じく PS/2 経由でのみ
 * 立つ。USB HID とシリアルからは Alt の組み合わせが
 * 判別できず、素の文字として届く (従来動作のまま)。
 * マウス: x, y はサーフェス内のクライアント座標、
 * buttons は現在のボタン状態 (bit0 = 左)。 */
#define PE_IN_KEY 1
#define PE_IN_MOUSE 2
typedef struct {
    uint32_t kind;
    uint32_t vk;
    uint32_t ch;
    uint32_t up;
    uint32_t shift;
    uint32_t alt;
    int32_t x;
    int32_t y;
    uint32_t buttons;
} pe_input_event;

void pe_gui_push_input(const pe_input_event *ev);

/* 現在のカーソル形状 (ランナーがゲスト窓の上に描く)。
 * 0 = 矢印、1 = I ビーム、2 = 砂時計、3 = 十字、
 * -1 = 非表示 (SetCursor(NULL) の後)。 */
int pe_gui_cursor_shape(void);

#endif /* PRISM_PE_H */
