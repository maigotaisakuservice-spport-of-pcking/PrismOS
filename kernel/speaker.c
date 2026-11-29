/* PrismOS — PC スピーカー (PIT チャンネル 2 + ポート 0x61) */
#include "speaker.h"

#include "io.h"

#define PIT_CH0 0x40
#define PIT_CH2 0x42
#define PIT_CMD 0x43
#define SPEAKER_PORT 0x61
#define PIT_HZ 1193182u

uint16_t speaker_pit0_count(void) {
    /* ラッチコマンド (チャンネル 0、カウンタを止めずに読む)。 */
    prism_outb(PIT_CMD, 0x00);
    uint8_t lo = prism_inb(PIT_CH0);
    uint8_t hi = prism_inb(PIT_CH0);
    return (uint16_t)((uint16_t)hi << 8 | lo);
}

/* 現在の PIT チャンネル 0 リロード値。既定は分周なし
 * (65536)。ウォッチドッグ実行中は 11932 になる。 */
static uint32_t pit0_reload = 65536;

void speaker_pit0_set_reload(uint32_t reload) {
    pit0_reload = reload == 0 ? 65536 : reload;
}

void speaker_wait_ticks(uint32_t ticks) {
    /* カウンタの減少をポーリングで少しずつ累積して待つ。
     * 以前は「開始値からの差分」を 60000 ティック単位で
     * 見ていたが、ウォッチドッグが分周を 11932 に変えて
     * いる間はカウンタが 11932 未満しか下がらず、差分が
     * 60000 に永遠に届かず固まっていた (ゲストのターン内
     * から呼ばれると OS 全体が止まる)。累積方式なら、
     * 折り返しはリロード値で補正でき、どちらの分周でも
     * 同じ実時間だけ待てる。 */
    uint32_t waited = 0;
    uint16_t prev = speaker_pit0_count();
    while (waited < ticks) {
        uint16_t now = speaker_pit0_count();
        if (now == prev) {
            continue;
        }
        uint32_t d;
        if (now < prev) {
            d = (uint32_t)prev - (uint32_t)now;
        } else {
            /* リロードをまたいだ: 残り + 前回値を足す。 */
            d = (uint32_t)prev + (pit0_reload - (uint32_t)now);
        }
        /* 1 回のポーリング間隔で進むのは数カウントだけ。
         * 大きな飛びは読み取りの乱れとして数えない (待ちが
         * 短くなる方向には決して働かせない)。 */
        if (d <= 4096) {
            waited += d;
        }
        prev = now;
    }
}

void speaker_off(void) {
    uint8_t v = prism_inb(SPEAKER_PORT);
    prism_outb(SPEAKER_PORT, (uint8_t)(v & ~0x03));
}

void speaker_tone(uint32_t freq_hz, uint32_t ms) {
    if (freq_hz == 0 || ms == 0) {
        return;
    }
    uint32_t divisor = PIT_HZ / freq_hz;
    if (divisor == 0) {
        divisor = 1;
    }
    if (divisor > 65535) {
        divisor = 65535;
    }
    /* チャンネル 2、モード 3 (矩形波)、下位→上位の順で書く。 */
    prism_outb(PIT_CMD, 0xB6);
    prism_outb(PIT_CH2, (uint8_t)(divisor & 0xFF));
    prism_outb(PIT_CH2, (uint8_t)((divisor >> 8) & 0xFF));
    /* ビット 0 = タイマ 2 のゲート、ビット 1 = スピーカー有効。 */
    uint8_t v = prism_inb(SPEAKER_PORT);
    prism_outb(SPEAKER_PORT, (uint8_t)(v | 0x03));
    speaker_wait_ticks(ms * PIT_HZ / 1000);
    speaker_off();
}
