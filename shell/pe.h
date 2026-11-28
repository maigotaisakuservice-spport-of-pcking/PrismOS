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
 *     brk 領域からの切り出しで、解放はプロセス存続期間中
 *     の no-op (HeapFree / VirtualFree は成功を返すだけ)。
 *   - TLS コールバック、例外処理 (SEH)、スレッドは未対応。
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
 *     作って返す (ゲストは解放しなくてよい: この層の
 *     HeapFree は no-op)。内容は同じ起動中のゲストを
 *     跨いで残る。内部の保持形式は CF_TEXT 側の
 *     バイト列 (UTF-8) で、どちらの形式で入れても
 *     もう一方の形式で取り出せる (実物の変換提供と
 *     同じ)。変換は UTF-8 と UTF-16LE の相互変換で、
 *     サロゲートペアにも対応する。UTF-8 として不正な
 *     バイト列、孤立サロゲート、変換先の文字集合で
 *     表現できない文字は '?' に置き換える。CF_TEXT /
 *     CF_UNICODETEXT 以外の形式と、NULL ハンドル
 *     (遅延描画) は失敗を返す。
 *   - 窓の配置 (段階 7): MoveWindow と SetWindowPos に
 *     対応する。座標と大きさは作成時と同じ規則で親
 *     (トップレベルではサーフェス) の内側に切り取ら
 *     れ、親の外に完全に出る指定は失敗する。子窓は
 *     親の移動に付いてくる。SetWindowPos の z 順序は
 *     HWND_TOP / HWND_BOTTOM / 特定の窓の直後ろに対応
 *     し、最前面バンドは無いので HWND_TOPMOST は
 *     HWND_TOP と同じ扱い、HWND_NOTOPMOST は並べ替え
 *     ない。SetWindowPos はアクティブ化を行わない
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
 *     読めるのは古典形式だけ: DLGTEMPLATEEX
 *     (dlgVer 1 + 署名 0xFFFF) は失敗を返す。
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
 *     区別せず並べ替える。オーナードロー
 *     (CBS_OWNERDRAWFIXED / CBS_OWNERDRAWVARIABLE)
 *     と種別ビットが 0 の作成は失敗を返す。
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
 *     フォント 1 書体のみで、斜体は描画に反映されない。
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
 *     (20) を返し、範囲外は CB_ERR。LB_GETITEMHEIGHT
 *     は行高 (20) を返す (オーナードローでないので
 *     添字によらない)。LB_SETCARETINDEX /
 *     LB_GETCARETINDEX は未対応で 0 を返す: この層の
 *     LISTBOX には選択と独立したフォーカス項目
 *     (キャレット) の概念が無く、キー操作は選択その
 *     ものを動かし、描画も選択行だけを強調する。
 *     選択をそのまま返すと独立性があるように見える
 *     嘘になるため、作らない。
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
#define PE_MAX_IMPORTS 64
#define PE_IMPORT_NAME_LEN 64
#define PE_DLL_NAME_LEN 32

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
} pe_info;

/* PE を解析する。0 = 成功、負 = 理由 (pe_error で文に)。 */
int pe_parse(const uint8_t *data, size_t len, pe_info *out);
const char *pe_error(int rc);

/* RVA をファイル内オフセットへ直す。範囲外は -1。 */
int pe_rva_to_offset(const pe_info *info, const uint8_t *data,
                     size_t len, uint32_t rva, uint32_t *out_off);

/* このインポートが対応表にあるか (名前で判定)。 */
int pe_import_supported(const pe_import *imp);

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
} pe_io;

void pe_set_context(const pe_info *info, const pe_io *io,
                    compat_image *img);
void pe_clear_context(void);

/* Win32 呼び出しの振り分け。index はインポート連番。
 * compat_syscall_dispatch_c から呼ばれる。 */
int64_t pe_win32_dispatch(uint32_t index, compat_regs *r);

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

int pe_gui_pending(void);
void pe_gui_clear_pending(void);
/* PE_GUI_Y_CALL の内容: WndProc のアドレスと引数
 * (hwnd, message, wParam, lParam)。 */
void pe_gui_call(uint64_t *wndproc, uint64_t args[4]);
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
