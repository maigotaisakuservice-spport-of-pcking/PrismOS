/* PrismOS — ポインター支援の純粋ロジック (97/110)
 *
 * カーソル速度・加速度・滞留クリック・カーソル拡大の
 * 計算と設定値の検証だけを持つ。ハードウェアにも
 * ファイルにも触れないので、ホストテストで直接
 * 確かめられる。整数演算のみ (浮動小数点なし)。
 *
 * 設定値の範囲:
 *   speed:  カーソル速度 % (25-400、既定 100)。
 *           settings の mouse_speed と同じ値域。
 *   accel:  加速度 0 = 無効 / 1 = 有効。
 *   dwell:  滞留クリックまでの静止時間 ms。
 *           0 = 無効、有効時は 500-3000。
 *   cursor: カーソル拡大率 1-3 (1 = 従来の大きさ)。
 */
#ifndef PRISM_PTRASSISTCORE_H
#define PRISM_PTRASSISTCORE_H

#include <stddef.h>
#include <stdint.h>

#define PTR_SPEED_MIN 25
#define PTR_SPEED_MAX 400
#define PTR_SPEED_DEFAULT 100
#define PTR_DWELL_MIN_MS 500
#define PTR_DWELL_MAX_MS 3000
#define PTR_CURSOR_MIN 1
#define PTR_CURSOR_MAX 3
/* 滞留判定: アンカーからこの半径 (px) の中なら
 * 「静止している」とみなす。発火後は発火位置から
 * PTR_DWELL_REARM_PX より大きく離れるまで再発火
 * しない (同じ場所で繰り返しクリックしないため)。 */
#define PTR_DWELL_RADIUS_PX 6
#define PTR_DWELL_REARM_PX 24

/* 設定値一式が範囲内なら 1、そうでなければ 0。
 * dwell は 0 (無効) か PTR_DWELL_MIN_MS 以上
 * PTR_DWELL_MAX_MS 以下だけを許す。 */
int ptr_settings_valid(int speed, int accel, int dwell_ms,
                       int cursor_size);

/* 範囲外の値を範囲内へ寄せる (読み込み時の防御用。
 * 保存側は ptr_settings_valid で弾くこと)。dwell は
 * 0 か 500-3000 へ寄せる (1-499 は 500)。 */
int ptr_clamp_speed(int speed);
int ptr_clamp_dwell(int dwell_ms);
int ptr_clamp_cursor(int cursor_size);

/* 移動量の大きさ (1 回の報告での max(|dx|,|dy|) に
 * min の半分を足した近似) に対する加速度の倍率 %。
 * 小さい動き (大きさ 3 以下) は 100% のまま精密に、
 * 大きい動きほど最大 250% まで速くなる単調な曲線。 */
int ptr_accel_factor_pct(int magnitude);

/* 移動量へ加速度を適用する。enabled が 0 のときは
 * 入力をそのまま返す (従来動作と完全一致)。
 * out_dx/out_dy は NULL 可。 */
void ptr_accel_apply(int dx, int dy, int enabled,
                     int *out_dx, int *out_dy);

/* 滞留クリックの状態。アンカー位置と静止開始時刻、
 * 発火済みかどうかと発火位置を持つ。 */
typedef struct {
    int anchor_x;
    int anchor_y;
    uint64_t since_ms; /* アンカーに着いた時刻 */
    int fired;         /* この静止で発火済みか */
    int fire_x;
    int fire_y;
    int have_anchor;
} ptr_dwell_state;

void ptr_dwell_reset(ptr_dwell_state *st);

/* 現在位置と時刻を与えて滞留判定を進める。今この
 * 呼び出しでクリックを発火すべきなら 1、そうで
 * なければ 0 を返す。
 * - dwell_ms が 0 (無効) なら常に 0 で状態も初期化。
 * - blocked (ボタン押下中・ドラッグ中など) の間は
 *   発火せず、静止の計測もやり直す。
 * - アンカーから半径より離れたらアンカーを移して
 *   計測をやり直す。
 * - 発火後は発火位置から再武装距離より離れるまで
 *   再発火しない。 */
int ptr_dwell_update(ptr_dwell_state *st, int x, int y,
                     uint64_t now_ms, int dwell_ms,
                     int blocked);

/* 物理クリック直後に呼ぶ: その場所では滞留クリックを
 * 発火済み扱いにし、大きく動くまで再発火させない
 * (手動クリックの直後に滞留で二重に押さないため)。 */
void ptr_dwell_mark_fired(ptr_dwell_state *st, int x, int y,
                          uint64_t now_ms);

/* 設定値を "speed,accel,dwell,cursor" 形式へ書く
 * (ログ・監査用のシリアライズ)。書けたバイト数
 * (NUL 含まず) を返し、範囲外・容量不足は -1。 */
int ptr_serialize(int speed, int accel, int dwell_ms,
                  int cursor_size, char *buf, size_t cap);

/* ptr_serialize の形式を読む。成功したら 0 を返して
 * 各値を入れ、形式不正・範囲外は -1。 */
int ptr_parse(const char *text, int *speed, int *accel,
              int *dwell_ms, int *cursor_size);

#endif /* PRISM_PTRASSISTCORE_H */
