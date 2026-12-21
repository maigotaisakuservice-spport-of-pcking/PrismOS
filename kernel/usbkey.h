/* PrismOS - USB認証キー (第40弾 48/110)
 *
 * USB マスストレージ (ブロック機器 1=UHCI / 4=EHCI /
 * 5=xHCI。列挙は起動時のみで、抜き差しの再検知は無い)
 * の FAT16 パーティションに置いた鍵ファイル
 * PRISMKEY.BIN を、ログインと画面ロックの要素にする。
 *
 * 本体側の登録簿 .usbkeys にはソルトと検証子だけを置き
 * (usbkeycore.h)、ログイン前に読めるよう平文で保存する
 * (.account / users.txt と同じ扱い。中身はハッシュだけ)。
 *
 * 方式:
 *   off     使わない
 *   alt     画面ロックは PIN か鍵 (ログインは PIN のみ。
 *           ディスク鍵は PIN から作るため鍵単独では
 *           ログインできない)
 *   require ログインと画面ロックで PIN+鍵。鍵を失くした
 *           場合は回復コードで開け、その時点で方式は
 *           off に戻る (締め出し回避)。ゲストログインは
 *           必須方式の間は拒否する。
 *
 * 外部メディア制限 (usb_media=block) の間は鍵の登録と
 * 方式の有効化を拒否し、照合も通さない。回復コードは
 * 制限中でも使える (締め出し回避を優先)。
 *
 * FAT16 でない媒体 (FAT32 等) には書かない。形式を
 * 壊してまで鍵を置くことはしない。
 */
#ifndef PRISM_USBKEY_H
#define PRISM_USBKEY_H

#include "usbkeycore.h"

#define PRISM_USBKEYS_FILE ".usbkeys"
#define PRISM_USBKEY_MEDIUM_FILE "/PRISMKEY.BIN"

/* 登録簿を読む。ファイルが無ければ空 (off) で 0。
 * 壊れていれば -1 (呼び出し側は off として扱い、
 * 監査に残すこと)。 */
int usbkey_load(usbkey_registry *reg);

/* 登録簿を保存してディスクへ書き戻す。0 = 成功。 */
int usbkey_save(const usbkey_registry *reg);

/* 接続中の USB ストレージ機器番号 (1/4/5)、無ければ -1。
 * 複数あれば若い番号を優先する。 */
int usbkey_medium_device(void);

/* 媒体の状態:
 *   0 = 鍵ファイルが読めた (id_out に id)
 *  -1 = USB ストレージが無い
 *  -2 = FAT16 ではない / 読めない
 *  -3 = 鍵ファイルが無い / 壊れている
 * 秘密は返さない (照合は usbkey_medium_check の中だけ)。 */
int usbkey_medium_status(char id_out[USBKEY_ID_LEN + 1]);

/* 媒体の鍵が登録簿のどれかに一致すればその番号、
 * 一致しなければ -1、媒体が読めなければ -2。 */
int usbkey_medium_check(const usbkey_registry *reg);

/* 媒体へ新しい鍵を書き、登録簿へ追加して保存する。
 * 既に鍵ファイルがある媒体では上書きしない。
 * 0 = 成功、負 = 理由:
 *  -1 ストレージ無し / -2 FAT16 でない / -3 既に鍵あり /
 *  -4 登録簿が満杯 / -5 ラベル不正 / -6 書き込み失敗 /
 *  -7 外部メディア制限中 */
int usbkey_register(const char *label,
                    char id_out[USBKEY_ID_LEN + 1]);

/* 登録を失効させる (媒体側のファイルは消さない。消すと
 * 別の本体で使っている鍵まで壊れるため。失効後は
 * 検証子が無いのでこの本体では通らない)。
 * 0 = 成功、-1 = その id が無い、-2 = 保存失敗。
 * 最後の 1 本を失効させると方式は off に戻る。 */
int usbkey_revoke(const char *id);

/* 方式を変更して保存する。require へ変えるときは
 * 回復コードを新規発行し、code_out に表示用
 * (XXXX-XXXX-XXXX-XXXX) を入れる。コードはこのとき
 * だけ見える (保存はハッシュのみ)。
 * 0 = 成功、負 = usbkey_mode_can_set の理由 / -4 保存失敗。 */
int usbkey_set_mode(int mode, char code_out[20]);

/* 回復コードで開けた後の後始末: 方式を off に戻し、
 * 回復コードを消して保存する。0 = 成功。 */
int usbkey_recovery_consume(void);

#endif /* PRISM_USBKEY_H */
