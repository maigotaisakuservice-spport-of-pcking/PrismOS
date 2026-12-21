/* PrismOS — PS/2 キーボードドライバ (v0.2 フェーズ1)
 *
 * 割り込み駆動 (IRQ1)。押されたキーをスキャンコードセット1から
 * ASCII に変換し、リングバッファにためる。シェルは
 * keyboard_get_char() で 1 文字ずつ取り出す。
 * 画面出力はまだ無いため、タイプした文字の表示 (エコー) は
 * シェル側がシリアルに行う。
 *
 * 対応するキー: 英数字と主な記号、Space、Enter、Backspace、Tab、
 * Shift (左右)、CapsLock、Esc、F1〜F12、矢印キー (0xE0 付き)。
 * F1〜F12 と矢印キーは ASCII ではないため、0x80 以上の特別な
 * コードで返す。デスクトップがアプリの切り替えに使う。
 * Ctrl は単独では使わないが、Ctrl+O (表計算) と Ctrl+V (動画)、
 * Ctrl+I (インストーラー)、Ctrl+M (メール) はアプリ切り替えの
 * 特別なコードで返す。
 */
#define PRISM_KEY_F1 0x81
#define PRISM_KEY_F2 0x82
#define PRISM_KEY_F3 0x83
#define PRISM_KEY_F4 0x84
#define PRISM_KEY_F5 0x85
#define PRISM_KEY_F6 0x86
#define PRISM_KEY_F7 0x87
#define PRISM_KEY_F8 0x88
#define PRISM_KEY_F9 0x89
#define PRISM_KEY_F10 0x8A
#define PRISM_KEY_F11 0x8B
#define PRISM_KEY_F12 0x8C
#define PRISM_KEY_UP 0x90
#define PRISM_KEY_DOWN 0x91
#define PRISM_KEY_RIGHT 0x92
#define PRISM_KEY_LEFT 0x93
#define PRISM_KEY_PGUP 0x94
#define PRISM_KEY_PGDN 0x95
#define PRISM_KEY_SHIFT_TAB 0x96 /* Shift+Tab (段階 10) */
/* Home / End と Shift 付き方向キー (段階 11): PS/2 の
 * ドライバが付けるコード。Home / End の素のコードも
 * 段階 11 で新設した (従来は未解読だった)。Shift 付き
 * 方向キーは編集コントロールの選択拡張に使う。文字
 * バッファには素のコードが入るので、Shift の区別は
 * キーイベント列でだけ見える (Shift+Tab と同じ方式)。
 * USB HID とシリアルはシフトの区別を届けられないので、
 * これらのコードは PS/2 でのみ現れる。 */
#define PRISM_KEY_HOME        0x97
#define PRISM_KEY_END         0x98
#define PRISM_KEY_SHIFT_UP    0x99
#define PRISM_KEY_SHIFT_DOWN  0x9A
#define PRISM_KEY_SHIFT_RIGHT 0x9B
#define PRISM_KEY_SHIFT_LEFT  0x9C
#define PRISM_KEY_SHIFT_HOME  0x9D
#define PRISM_KEY_SHIFT_END   0x9E
#define PRISM_KEY_ZOOM_IN 0xD0  /* Ctrl + '+' */
#define PRISM_KEY_ZOOM_OUT 0xD1 /* Ctrl + '-' */
#define PRISM_KEY_CTRL_O 0xA1
#define PRISM_KEY_CTRL_V 0xA2
#define PRISM_KEY_CTRL_I 0xA3
#define PRISM_KEY_CTRL_M 0xA4
#define PRISM_KEY_CTRL_D 0xA5
#define PRISM_KEY_CTRL_P 0xA6
#define PRISM_KEY_CTRL_N 0xA7
#define PRISM_KEY_CTRL_E 0xA8
#define PRISM_KEY_CTRL_R 0xA9
/* 上のレガシーコードを持たない英字の Ctrl+英字は
 * PRISM_KEY_CTRL_LETTER_BASE + (英字 - 'a') で返す (0xB0..0xC9)。
 * ショートカットの割り当て変更で全ての Ctrl+英字を使えるように
 * するためのもの。レガシーコードのある英字 (o/v/i/m/d/p/n/e/r)
 * は従来のコードのまま。 */
#define PRISM_KEY_CTRL_LETTER_BASE 0xB0
/* Alt+英字は PRISM_KEY_ALT_LETTER_BASE + (英字 - 'a')
 * (0xD2..0xEB)、Alt+数字は PRISM_KEY_ALT_DIGIT_BASE +
 * (数字 - '0') (0xEC..0xF5) で返す (27H2 段階 13:
 * 互換レイヤーのメニューニーモニック用)。Alt の押下
 * 状態は PS/2 のメイク/ブレークコードでしか追えない
 * ので、これらのコードも PS/2 でのみ現れる (USB HID
 * とシリアルは修飾キーの組み合わせを届けられない)。
 * 文字バッファにも同じコードが入る (Ctrl の汎用コード
 * と同じ扱い)。 */
#define PRISM_KEY_ALT_LETTER_BASE 0xD2
#define PRISM_KEY_ALT_DIGIT_BASE 0xEC

#ifndef PRISM_KEYBOARD_H
#define PRISM_KEYBOARD_H

/* PS/2 コントローラを初期化する。割り込み許可 (sti) の前に呼ぶこと。 */
void keyboard_init(void);

/* バッファから 1 文字取り出す。空なら -1 を返す。
 * Enter は '\n'、Backspace は '\b' として返す。 */
int keyboard_get_char(void);
void keyboard_set_layout(int jis); /* 0=US, 1=JIS */

/* キーリピート (タイプラマチック) の設定。
 * preset: 0 = 遅い、1 = 標準、2 = 速い。
 * PS/2 キーボードへ 0xF3 コマンドで送る。 */
void keyboard_set_repeat(int preset);

/* キーリマップ (95/110): スキャンコードセット 1 の
 * 通常コード (E0 拡張でないもの) の置き換え表を
 * 設定する。pairs は remapcore.h の remap_pair 互換
 * (from/to の uint8_t 対)。count=0 で初期化。
 * 不正な表は受け付けず -1 を返す。適用は
 * decode_scancode の入口で、解放コードの 0x80
 * ビットを保つ。 */
int keyboard_set_remap(const void *pairs, int count);

/* 変換済みのキーコードを入力バッファへ入れる (USB HID
 * ドライバ用)。成功したら 0、満杯なら -1。 */
int keyboard_inject(int c);

/* ---- キーイベント列 (押下/解放) ----
 * 文字バッファとは別に、押下と解放を順序どおりに記録
 * した列。解放は PS/2 のブレークコードと USB HID の
 * レポート差分から得る (シリアル入力には解放が無い)。
 * 修飾キー単体は押下コードが無いためイベントも無い。 */
int keyboard_poll_key_event(int *code, int *up);
/* たまっているイベントを全部捨てる。 */
void keyboard_flush_key_events(void);
/* 文字バッファから 1 文字捨てる (イベント列の押下と
 * 対で消費する利用者が、文字側の残りを防ぐために使う)。 */
void keyboard_discard_char(void);
/* 解放だけをイベント列へ入れる (USB HID 用)。 */
int keyboard_inject_keyup(int c);

/* IRQ1 のハンドラ (IDT 経由で呼ばれる)。0x60 を読んで変換し、
 * バッファに入れてから EOI を送る。 */
void keyboard_irq_handler(void);

#endif /* PRISM_KEYBOARD_H */
