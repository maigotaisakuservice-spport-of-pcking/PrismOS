/* PrismOS — QR コードの純粋ロジック
 * (110 本プログラム第 48 弾)。
 *
 * 符号化はバイトモード、バージョン 1〜6。復号は
 * format info の読み取り、マスク解除、ブロック
 * 分解、リードソロモン誤り訂正 (Berlekamp-Massey +
 * Chien 探索 + Forney) まで自前実装。 */
#include "qrcore.h"

/* バージョン 1〜6 の表。レベル順は L,M,Q,H。 */
static const int qr_total_cw[6] = {26, 44, 70, 100, 134, 172};
static const int qr_ec_per_block[6][4] = {
    {7, 10, 13, 17}, {10, 16, 22, 28}, {15, 26, 18, 22},
    {20, 18, 26, 16}, {26, 24, 18, 22}, {18, 16, 24, 28}};
static const int qr_g1_blocks[6][4] = {
    {1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 2, 2},
    {1, 2, 2, 4}, {1, 2, 2, 2}, {2, 4, 4, 4}};
static const int qr_g1_dc[6][4] = {
    {19, 16, 13, 9},   {34, 28, 22, 16}, {55, 44, 17, 13},
    {80, 32, 24, 9},   {108, 43, 15, 11}, {68, 27, 19, 15}};
static const int qr_g2_blocks[6][4] = {
    {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
    {0, 0, 0, 0}, {0, 0, 2, 2}, {0, 0, 0, 0}};
static const int qr_align[6][2] = {
    {0, 0}, {6, 18}, {6, 22}, {6, 26}, {6, 30}, {6, 34}};
static const int qr_remainder_bits[6] = {0, 7, 7, 7, 7, 7};

static int qr_data_cw_total(int version, int ec) {
    int v = version - 1;
    return qr_g1_blocks[v][ec] * qr_g1_dc[v][ec] +
           qr_g2_blocks[v][ec] * (qr_g1_dc[v][ec] + 1);
}

int qr_byte_capacity(int version, int ec_level) {
    if (version < 1 || version > QR_MAX_VERSION ||
        ec_level < 0 || ec_level > 3) {
        return 0;
    }
    /* モード 4 ビット + 長さ 8 ビットを引く。 */
    return (qr_data_cw_total(version, ec_level) * 8 - 12) / 8;
}

/* ---- GF(256) ---- */
static uint8_t gf_exp[512];
static uint8_t gf_log[256];
static int gf_ready;

static void gf_init(void) {
    if (gf_ready) {
        return;
    }
    int x = 1;
    for (int i = 0; i < 255; i++) {
        gf_exp[i] = (uint8_t)x;
        gf_log[x] = (uint8_t)i;
        x <<= 1;
        if (x & 0x100) {
            x ^= 0x11D;
        }
    }
    for (int i = 255; i < 512; i++) {
        gf_exp[i] = gf_exp[i - 255];
    }
    gf_ready = 1;
}

static int gf_mul(int a, int b) {
    if (a == 0 || b == 0) {
        return 0;
    }
    return gf_exp[gf_log[a] + gf_log[b]];
}

static int gf_div(int a, int b) {
    if (a == 0) {
        return 0;
    }
    if (b == 0) {
        return 0;
    }
    return gf_exp[gf_log[a] - gf_log[b] + 255];
}

/* 生成多項式の係数 (最高次を除く) を求める。 */
static void rs_divisor(int degree, uint8_t *result) {
    for (int i = 0; i < degree; i++) {
        result[i] = 0;
    }
    result[degree - 1] = 1;
    int root = 1;
    for (int i = 0; i < degree; i++) {
        for (int j = 0; j < degree; j++) {
            result[j] = (uint8_t)gf_mul(result[j], root);
            if (j + 1 < degree) {
                result[j] ^= result[j + 1];
            }
        }
        root = gf_mul(root, 0x02);
    }
}

static void rs_compute_ec(const uint8_t *data, int data_len,
                          int ec_len, uint8_t *ec_out) {
    uint8_t divisor[32];
    rs_divisor(ec_len, divisor);
    for (int i = 0; i < ec_len; i++) {
        ec_out[i] = 0;
    }
    for (int i = 0; i < data_len; i++) {
        int factor = data[i] ^ ec_out[0];
        for (int j = 0; j < ec_len - 1; j++) {
            ec_out[j] = ec_out[j + 1];
        }
        ec_out[ec_len - 1] = 0;
        for (int j = 0; j < ec_len; j++) {
            ec_out[j] ^= (uint8_t)gf_mul(divisor[j], factor);
        }
    }
}

/* 多項式評価 (係数は最高次から)。 */
static int rs_poly_eval(const uint8_t *poly, int len, int x) {
    int y = 0;
    for (int i = 0; i < len; i++) {
        y = gf_mul(y, x) ^ poly[i];
    }
    return y;
}

/* 1 ブロック (データ+EC) を誤り訂正する。成功したら 0。 */
static int rs_correct(uint8_t *block, int total_len,
                      int ec_len) {
    uint8_t synd[32];
    int has_error = 0;
    for (int i = 0; i < ec_len; i++) {
        synd[i] = (uint8_t)rs_poly_eval(
            block, total_len, gf_exp[i]);
        if (synd[i] != 0) {
            has_error = 1;
        }
    }
    if (!has_error) {
        return 0;
    }
    /* Berlekamp-Massey で誤り位置多項式を求める。
     * synd は S0..S(ec-1) (根 alpha^0..)、係数は
     * 昇順 (err_loc[j] が x^j の係数)。 */
    uint8_t err_loc[33];
    uint8_t old_loc[33];
    for (int i = 0; i < 33; i++) {
        err_loc[i] = 0;
        old_loc[i] = 0;
    }
    err_loc[0] = 1;
    old_loc[0] = 1;
    int err_deg = 0;
    int m_shift = 1;
    int last_delta = 1;
    for (int n = 0; n < ec_len; n++) {
        int delta = synd[n];
        for (int j = 1; j <= err_deg; j++) {
            delta ^= gf_mul(err_loc[j], synd[n - j]);
        }
        if (delta == 0) {
            m_shift++;
            continue;
        }
        uint8_t saved[33];
        for (int j = 0; j < 33; j++) {
            saved[j] = err_loc[j];
        }
        int scale = gf_div(delta, last_delta);
        for (int j = 0; j + m_shift < 33; j++) {
            if (old_loc[j] != 0) {
                err_loc[j + m_shift] ^=
                    (uint8_t)gf_mul(scale, old_loc[j]);
            }
        }
        if (2 * err_deg <= n) {
            err_deg = n + 1 - err_deg;
            for (int j = 0; j < 33; j++) {
                old_loc[j] = saved[j];
            }
            last_delta = delta;
            m_shift = 1;
        } else {
            m_shift++;
        }
    }
    while (err_deg > 0 && err_loc[err_deg] == 0) {
        err_deg--;
    }
    if (err_deg == 0 || err_deg * 2 > ec_len) {
        return -1;
    }
    /* Chien 探索: 位置 p (先頭から) の誤りは
     * err_loc(alpha^-(total_len-1-p)) == 0 で検出。 */
    int err_pos[16];
    int err_count = 0;
    for (int p = 0; p < total_len; p++) {
        int exp = (total_len - 1 - p) % 255;
        int x_inv = gf_exp[(255 - exp) % 255];
        int y = 0;
        int x_pow = 1;
        for (int j = 0; j <= err_deg; j++) {
            y ^= gf_mul(err_loc[j], x_pow);
            x_pow = gf_mul(x_pow, x_inv);
        }
        if (y == 0) {
            if (err_count >= 16) {
                return -1;
            }
            err_pos[err_count++] = p;
        }
    }
    if (err_count != err_deg) {
        return -1;
    }
    /* Forney: 誤り評価多項式 Omega = S * err_loc mod x^ec。 */
    uint8_t omega[32];
    for (int i = 0; i < ec_len; i++) {
        int v = 0;
        for (int j = 0; j <= i && j <= err_deg; j++) {
            v ^= gf_mul(err_loc[j], synd[i - j]);
        }
        omega[i] = (uint8_t)v;
    }
    for (int e = 0; e < err_count; e++) {
        int p = err_pos[e];
        int exp = (total_len - 1 - p) % 255;
        int x = gf_exp[exp];            /* alpha^exp */
        int x_inv = gf_exp[(255 - exp) % 255];
        /* Omega(x_inv) */
        int ov = 0;
        int x_pow = 1;
        for (int j = 0; j < ec_len; j++) {
            ov ^= gf_mul(omega[j], x_pow);
            x_pow = gf_mul(x_pow, x_inv);
        }
        /* err_loc の形式的微分 (奇数次項のみ)。 */
        int dv = 0;
        x_pow = 1;
        for (int j = 1; j <= err_deg; j += 2) {
            dv ^= gf_mul(err_loc[j], x_pow);
            x_pow = gf_mul(x_pow, gf_mul(x_inv, x_inv));
        }
        if (dv == 0) {
            return -1;
        }
        int magnitude = gf_mul(x, gf_div(ov, dv));
        block[p] ^= (uint8_t)magnitude;
    }
    /* 訂正後のシンドローム確認。 */
    for (int i = 0; i < ec_len; i++) {
        if (rs_poly_eval(block, total_len, gf_exp[i]) != 0) {
            return -1;
        }
    }
    return 0;
}

/* ---- 行列構築 ---- */
static int qr_size_of(int version) {
    return 17 + 4 * version;
}

static void qr_set(uint8_t *modules, int size, int x, int y,
                   int dark) {
    modules[y * size + x] = (uint8_t)(dark ? 1 : 0);
}

/* 機能モジュールの地図と初期描画。modules は size*size。 */
static void qr_draw_function(uint8_t *modules, uint8_t *is_func,
                             int version) {
    int size = qr_size_of(version);
    for (int i = 0; i < size * size; i++) {
        modules[i] = 0;
        is_func[i] = 0;
    }
    /* タイミング。 */
    for (int i = 0; i < size; i++) {
        qr_set(modules, size, 6, i, i % 2 == 0);
        qr_set(modules, size, i, 6, i % 2 == 0);
        is_func[i * size + 6] = 1;
        is_func[6 * size + i] = 1;
    }
    /* ファインダー 3 箇所 (分離帯込み)。 */
    static const int corners[3][2] = {{0, 0}, {1, 0}, {0, 1}};
    for (int c = 0; c < 3; c++) {
        int cx = corners[c][0] ? size - 7 : 0;
        int cy = corners[c][1] ? size - 7 : 0;
        for (int dy = -1; dy <= 7; dy++) {
            for (int dx = -1; dx <= 7; dx++) {
                int x = cx + dx;
                int y = cy + dy;
                if (x < 0 || x >= size || y < 0 || y >= size) {
                    continue;
                }
                int dark;
                if (dx == -1 || dx == 7 || dy == -1 ||
                    dy == 7) {
                    dark = 0;
                } else if (dx == 0 || dx == 6 || dy == 0 ||
                           dy == 6) {
                    dark = 1;
                } else if (dx >= 2 && dx <= 4 && dy >= 2 &&
                           dy <= 4) {
                    dark = 1;
                } else {
                    dark = 0;
                }
                qr_set(modules, size, x, y, dark);
                is_func[y * size + x] = 1;
            }
        }
    }
    /* 位置合わせパターン。 */
    if (version >= 2) {
        int a = qr_align[version - 1][0];
        int b = qr_align[version - 1][1];
        static const int centers[4][2] = {{0, 0}, {0, 1},
                                          {1, 0}, {1, 1}};
        for (int c = 0; c < 4; c++) {
            int cx = centers[c][0] ? b : a;
            int cy = centers[c][1] ? b : a;
            /* ファインダーと重なる 3 箇所は描かない。 */
            if ((cx == a && cy == a) || (cx == b && cy == a) ||
                (cx == a && cy == b)) {
                continue;
            }
            for (int dy = -2; dy <= 2; dy++) {
                for (int dx = -2; dx <= 2; dx++) {
                    int dark = dx == -2 || dx == 2 ||
                               dy == -2 || dy == 2 ||
                               (dx == 0 && dy == 0);
                    qr_set(modules, size, cx + dx, cy + dy,
                           dark);
                    is_func[(cy + dy) * size + cx + dx] = 1;
                }
            }
        }
    }
    /* format info の予約領域 (値は後で書く)。 */
    for (int i = 0; i <= 5; i++) {
        is_func[i * size + 8] = 1;
    }
    is_func[7 * size + 8] = 1;
    is_func[8 * size + 8] = 1;
    is_func[8 * size + 7] = 1;
    for (int i = 9; i <= 14; i++) {
        is_func[8 * size + (14 - i)] = 1;
    }
    for (int i = 0; i <= 7; i++) {
        is_func[8 * size + (size - 1 - i)] = 1;
    }
    for (int i = 8; i <= 14; i++) {
        is_func[(size - 15 + i) * size + 8] = 1;
    }
    /* 暗モジュール。 */
    qr_set(modules, size, 8, size - 8, 1);
    is_func[(size - 8) * size + 8] = 1;
}

static int qr_format_bits(int ec_level, int mask) {
    static const int indicator[4] = {1, 0, 3, 2}; /* L M Q H */
    int data = (indicator[ec_level] << 3) | mask;
    int rem = data;
    for (int i = 0; i < 10; i++) {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    }
    return ((data << 10) | (rem & 0x3FF)) ^ 0x5412;
}

static void qr_draw_format(uint8_t *modules, int size,
                           int ec_level, int mask) {
    int bits = qr_format_bits(ec_level, mask);
    for (int i = 0; i <= 5; i++) {
        qr_set(modules, size, 8, i, (bits >> i) & 1);
    }
    qr_set(modules, size, 8, 7, (bits >> 6) & 1);
    qr_set(modules, size, 8, 8, (bits >> 7) & 1);
    qr_set(modules, size, 7, 8, (bits >> 8) & 1);
    for (int i = 9; i <= 14; i++) {
        qr_set(modules, size, 14 - i, 8, (bits >> i) & 1);
    }
    for (int i = 0; i <= 7; i++) {
        qr_set(modules, size, size - 1 - i, 8,
               (bits >> i) & 1);
    }
    for (int i = 8; i <= 14; i++) {
        qr_set(modules, size, 8, size - 15 + i,
               (bits >> i) & 1);
    }
    qr_set(modules, size, 8, size - 8, 1);
}

static int qr_mask_bit(int mask, int x, int y) {
    switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return (x * y) % 2 + (x * y) % 3 == 0;
    case 6: return ((x * y) % 2 + (x * y) % 3) % 2 == 0;
    default: return ((x + y) % 2 + (x * y) % 3) % 2 == 0;
    }
}

/* ペナルティ評価 (規格の 4 規則)。 */
static int qr_penalty(const uint8_t *modules, int size) {
    int score = 0;
    /* 規則1: 同色の連なり。 */
    for (int y = 0; y < size; y++) {
        int run_color = -1;
        int run_len = 0;
        for (int x = 0; x < size; x++) {
            int c = modules[y * size + x];
            if (c == run_color) {
                run_len++;
                if (run_len == 5) score += 3;
                else if (run_len > 5) score += 1;
            } else {
                run_color = c;
                run_len = 1;
            }
        }
    }
    for (int x = 0; x < size; x++) {
        int run_color = -1;
        int run_len = 0;
        for (int y = 0; y < size; y++) {
            int c = modules[y * size + x];
            if (c == run_color) {
                run_len++;
                if (run_len == 5) score += 3;
                else if (run_len > 5) score += 1;
            } else {
                run_color = c;
                run_len = 1;
            }
        }
    }
    /* 規則2: 2x2 同色ブロック。 */
    for (int y = 0; y + 1 < size; y++) {
        for (int x = 0; x + 1 < size; x++) {
            int c = modules[y * size + x];
            if (c == modules[y * size + x + 1] &&
                c == modules[(y + 1) * size + x] &&
                c == modules[(y + 1) * size + x + 1]) {
                score += 3;
            }
        }
    }
    /* 規則3: ファインダー類似パターン。 */
    static const int pat1[11] = {1, 0, 1, 1, 1, 0, 1,
                                 0, 0, 0, 0};
    static const int pat2[11] = {0, 0, 0, 0, 1, 0, 1,
                                 1, 1, 0, 1};
    for (int y = 0; y < size; y++) {
        for (int x = 0; x + 11 <= size; x++) {
            int m1 = 1, m2 = 1;
            for (int i = 0; i < 11; i++) {
                int c = modules[y * size + x + i];
                if (c != pat1[i]) m1 = 0;
                if (c != pat2[i]) m2 = 0;
            }
            if (m1 || m2) score += 40;
        }
    }
    for (int x = 0; x < size; x++) {
        for (int y = 0; y + 11 <= size; y++) {
            int m1 = 1, m2 = 1;
            for (int i = 0; i < 11; i++) {
                int c = modules[(y + i) * size + x];
                if (c != pat1[i]) m1 = 0;
                if (c != pat2[i]) m2 = 0;
            }
            if (m1 || m2) score += 40;
        }
    }
    /* 規則4: 暗モジュール比率。 */
    int dark = 0;
    for (int i = 0; i < size * size; i++) {
        dark += modules[i] ? 1 : 0;
    }
    int total = size * size;
    int k = (dark * 20 - total * 10);
    if (k < 0) k = -k;
    k = (k + total - 1) / total - 1;
    if (k < 0) k = 0;
    score += k * 10;
    return score;
}

int qr_encode(const char *text, int ec_level,
              uint8_t *modules, int *size_out,
              int *version_out) {
    if (text == NULL || modules == NULL || ec_level < 0 ||
        ec_level > 3) {
        return -1;
    }
    gf_init();
    size_t len = 0;
    while (text[len] != '\0') {
        len++;
    }
    int version = 0;
    for (int v = 1; v <= QR_MAX_VERSION; v++) {
        if ((int)len <= qr_byte_capacity(v, ec_level)) {
            version = v;
            break;
        }
    }
    if (version == 0) {
        return -1;
    }
    int dc_total = qr_data_cw_total(version, ec_level);
    uint8_t data_cw[160];
    int bitpos = 0;
    /* ビット列を data_cw へ詰める。 */
    for (int i = 0; i < dc_total; i++) {
        data_cw[i] = 0;
    }
    /* モード 0100、長さ 8 ビット、本文。 */
    {
        int bits_needed = 4 + 8 + (int)len * 8;
        int cap_bits = dc_total * 8;
        /* 終端子とパディングは後で入れる。 */
        int pos = 0;
        /* 書き込みヘルパをインライン展開する代わりに
         * 一時ビット列を作る。 */
        static uint8_t bitbuf[160 * 8];
        for (int i = 0; i < cap_bits; i++) {
            bitbuf[i] = 0;
        }
        int mode = 4; /* 0100 */
        for (int i = 3; i >= 0; i--) {
            bitbuf[pos++] = (uint8_t)((mode >> i) & 1);
        }
        for (int i = 7; i >= 0; i--) {
            bitbuf[pos++] = (uint8_t)(((int)len >> i) & 1);
        }
        for (size_t k = 0; k < len; k++) {
            for (int i = 7; i >= 0; i--) {
                bitbuf[pos++] =
                    (uint8_t)(((uint8_t)text[k] >> i) & 1);
            }
        }
        int term = cap_bits - pos;
        if (term > 4) term = 4;
        pos += term;
        while (pos % 8 != 0) {
            pos++;
        }
        int pad = 0xEC;
        while (pos < cap_bits) {
            for (int i = 7; i >= 0; i--) {
                bitbuf[pos++] = (uint8_t)((pad >> i) & 1);
            }
            pad ^= 0xEC ^ 0x11;
        }
        (void)bits_needed;
        for (int i = 0; i < cap_bits; i++) {
            if (bitbuf[i]) {
                data_cw[i / 8] |=
                    (uint8_t)(0x80 >> (i % 8));
            }
        }
        bitpos = cap_bits;
    }
    (void)bitpos;
    /* ブロック分割と EC、インターリーブ。 */
    int v = version - 1;
    int ec_len = qr_ec_per_block[v][ec_level];
    int g1b = qr_g1_blocks[v][ec_level];
    int g1dc = qr_g1_dc[v][ec_level];
    int g2b = qr_g2_blocks[v][ec_level];
    int blocks = g1b + g2b;
    uint8_t block_data[8][80];
    uint8_t block_ec[8][32];
    int block_dc[8];
    int offset = 0;
    for (int b = 0; b < blocks; b++) {
        int dc = b < g1b ? g1dc : g1dc + 1;
        block_dc[b] = dc;
        for (int i = 0; i < dc; i++) {
            block_data[b][i] = data_cw[offset++];
        }
        rs_compute_ec(block_data[b], dc, ec_len, block_ec[b]);
    }
    uint8_t codewords[200];
    int cw_pos = 0;
    int max_dc = g1dc + (g2b > 0 ? 1 : 0);
    for (int i = 0; i < max_dc; i++) {
        for (int b = 0; b < blocks; b++) {
            if (i < block_dc[b]) {
                codewords[cw_pos++] = block_data[b][i];
            }
        }
    }
    for (int i = 0; i < ec_len; i++) {
        for (int b = 0; b < blocks; b++) {
            codewords[cw_pos++] = block_ec[b][i];
        }
    }
    int size = qr_size_of(version);
    static uint8_t is_func[QR_MAX_SIZE * QR_MAX_SIZE];
    static uint8_t trial[QR_MAX_SIZE * QR_MAX_SIZE];
    int best_mask = 0;
    int best_score = -1;
    for (int mask = 0; mask < 8; mask++) {
        qr_draw_function(trial, is_func, version);
        /* データ配置 (右下から上へジグザグ)。 */
        int bit_idx = 0;
        int total_bits = cw_pos * 8 +
                         qr_remainder_bits[v];
        for (int right = size - 1; right >= 1; right -= 2) {
            if (right == 6) {
                right = 5;
            }
            for (int vert = 0; vert < size; vert++) {
                for (int j = 0; j < 2; j++) {
                    int x = right - j;
                    int upward = ((right + 1) & 2) == 0;
                    int y = upward ? size - 1 - vert : vert;
                    if (is_func[y * size + x]) {
                        continue;
                    }
                    int bit = 0;
                    if (bit_idx < cw_pos * 8) {
                        bit = (codewords[bit_idx / 8] >>
                               (7 - bit_idx % 8)) & 1;
                    }
                    if (qr_mask_bit(mask, x, y)) {
                        bit ^= 1;
                    }
                    qr_set(trial, size, x, y, bit);
                    bit_idx++;
                }
            }
        }
        (void)total_bits;
        qr_draw_format(trial, size, ec_level, mask);
        int score = qr_penalty(trial, size);
        if (best_score < 0 || score < best_score) {
            best_score = score;
            best_mask = mask;
            for (int i = 0; i < size * size; i++) {
                modules[i] = trial[i];
            }
        }
    }
    (void)best_mask;
    if (size_out != NULL) *size_out = size;
    if (version_out != NULL) *version_out = version;
    return 0;
}

/* ---- 復号 ---- */
static int qr_dark_at(const uint8_t *rgb, int w, int x, int y) {
    const uint8_t *p = rgb + ((size_t)y * (size_t)w + x) * 3u;
    int lum = (p[0] * 3 + p[1] * 6 + p[2]) / 10;
    return lum < 128;
}

typedef struct {
    const uint8_t *bits;
    int total_bits;
    int pos;
} qr_bitreader;

static int qr_read_bits(qr_bitreader *br, int count) {
    if (br->pos + count > br->total_bits) {
        return -1;
    }
    int v = 0;
    for (int i = 0; i < count; i++) {
        int idx = br->pos + i;
        v = (v << 1) |
            ((br->bits[idx / 8] >> (7 - idx % 8)) & 1);
    }
    br->pos += count;
    return v;
}

int qr_decode_image(const uint8_t *rgb, int w, int h,
                    char *out, size_t cap, int *version_out,
                    int *ec_out) {
    if (rgb == NULL || out == NULL || cap < 2 || w <= 0 ||
        h <= 0) {
        return -1;
    }
    gf_init();
    /* 暗ピクセルの外接矩形。 */
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            if (qr_dark_at(rgb, w, x, y)) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
        }
    }
    if (x1 < 0) {
        return -1;
    }
    int bw = x1 - x0 + 1;
    int bh = y1 - y0 + 1;
    /* バージョン候補をファインダー形状で採点する。 */
    int best_version = 0;
    int best_score = -1;
    static uint8_t modules[QR_MAX_SIZE * QR_MAX_SIZE];
    static uint8_t best_modules[QR_MAX_SIZE * QR_MAX_SIZE];
    for (int version = 1; version <= QR_MAX_VERSION;
         version++) {
        int size = qr_size_of(version);
        if (bw < size || bh < size) {
            continue;
        }
        for (int my = 0; my < size; my++) {
            for (int mx = 0; mx < size; mx++) {
                int px = x0 + (2 * mx + 1) * bw / (2 * size);
                int py = y0 + (2 * my + 1) * bh / (2 * size);
                if (px >= w) px = w - 1;
                if (py >= h) py = h - 1;
                modules[my * size + mx] =
                    (uint8_t)qr_dark_at(rgb, w, px, py);
            }
        }
        /* ファインダー 3 箇所とタイミングの一致数。 */
        int score = 0;
        static const int corners[3][2] = {{0, 0}, {1, 0},
                                          {0, 1}};
        for (int c = 0; c < 3; c++) {
            int cx = corners[c][0] ? size - 7 : 0;
            int cy = corners[c][1] ? size - 7 : 0;
            for (int dy = 0; dy < 7; dy++) {
                for (int dx = 0; dx < 7; dx++) {
                    int expect;
                    if (dx == 0 || dx == 6 || dy == 0 ||
                        dy == 6) {
                        expect = 1;
                    } else if (dx >= 2 && dx <= 4 && dy >= 2 &&
                               dy <= 4) {
                        expect = 1;
                    } else {
                        expect = 0;
                    }
                    if (modules[(cy + dy) * size + cx + dx] ==
                        expect) {
                        score++;
                    }
                }
            }
        }
        for (int i = 8; i < size - 8; i++) {
            if (modules[6 * size + i] == (i % 2 == 0)) score++;
            if (modules[i * size + 6] == (i % 2 == 0)) score++;
        }
        if (score > best_score) {
            best_score = score;
            best_version = version;
            for (int i = 0; i < size * size; i++) {
                best_modules[i] = modules[i];
            }
        }
    }
    if (best_version == 0 || best_score < 100) {
        return -1;
    }
    int version = best_version;
    int size = qr_size_of(version);
    /* format info (第1コピー) を読む。 */
    int fmt = 0;
    for (int i = 0; i <= 5; i++) {
        fmt |= best_modules[i * size + 8] << i;
    }
    fmt |= best_modules[7 * size + 8] << 6;
    fmt |= best_modules[8 * size + 8] << 7;
    fmt |= best_modules[8 * size + 7] << 8;
    for (int i = 9; i <= 14; i++) {
        fmt |= best_modules[8 * size + (14 - i)] << i;
    }
    int ec_level = -1;
    int mask = -1;
    int best_dist = 16;
    for (int ec = 0; ec < 4; ec++) {
        for (int m = 0; m < 8; m++) {
            int cand = qr_format_bits(ec, m);
            int diff = cand ^ fmt;
            int dist = 0;
            for (int i = 0; i < 15; i++) {
                dist += (diff >> i) & 1;
            }
            if (dist < best_dist) {
                best_dist = dist;
                ec_level = ec;
                mask = m;
            }
        }
    }
    if (best_dist > 3) {
        return -1;
    }
    /* データモジュールをジグザグに読む。 */
    static uint8_t is_func[QR_MAX_SIZE * QR_MAX_SIZE];
    static uint8_t dummy[QR_MAX_SIZE * QR_MAX_SIZE];
    qr_draw_function(dummy, is_func, version);
    uint8_t codewords[200];
    int total_cw = qr_total_cw[version - 1];
    for (int i = 0; i < total_cw; i++) {
        codewords[i] = 0;
    }
    int bit_idx = 0;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) {
            right = 5;
        }
        for (int vert = 0; vert < size; vert++) {
            for (int j = 0; j < 2; j++) {
                int x = right - j;
                int upward = ((right + 1) & 2) == 0;
                int y = upward ? size - 1 - vert : vert;
                if (is_func[y * size + x]) {
                    continue;
                }
                if (bit_idx >= total_cw * 8) {
                    continue;
                }
                int bit = best_modules[y * size + x];
                if (qr_mask_bit(mask, x, y)) {
                    bit ^= 1;
                }
                if (bit) {
                    codewords[bit_idx / 8] |=
                        (uint8_t)(0x80 >> (bit_idx % 8));
                }
                bit_idx++;
            }
        }
    }
    /* ブロック分解と誤り訂正。 */
    int v = version - 1;
    int ec_len = qr_ec_per_block[v][ec_level];
    int g1b = qr_g1_blocks[v][ec_level];
    int g1dc = qr_g1_dc[v][ec_level];
    int g2b = qr_g2_blocks[v][ec_level];
    int blocks = g1b + g2b;
    uint8_t block_full[8][112];
    int block_dc[8];
    for (int b = 0; b < blocks; b++) {
        block_dc[b] = b < g1b ? g1dc : g1dc + 1;
    }
    int pos = 0;
    int max_dc = g1dc + (g2b > 0 ? 1 : 0);
    for (int i = 0; i < max_dc; i++) {
        for (int b = 0; b < blocks; b++) {
            if (i < block_dc[b]) {
                block_full[b][i] = codewords[pos++];
            }
        }
    }
    for (int i = 0; i < ec_len; i++) {
        for (int b = 0; b < blocks; b++) {
            block_full[b][block_dc[b] + i] = codewords[pos++];
        }
    }
    uint8_t data_cw[160];
    int data_pos = 0;
    for (int b = 0; b < blocks; b++) {
        if (rs_correct(block_full[b], block_dc[b] + ec_len,
                       ec_len) != 0) {
            return -1;
        }
        for (int i = 0; i < block_dc[b]; i++) {
            data_cw[data_pos++] = block_full[b][i];
        }
    }
    /* セグメント解析。 */
    qr_bitreader br;
    br.bits = data_cw;
    br.total_bits = data_pos * 8;
    br.pos = 0;
    size_t out_len = 0;
    static const char alnum[] =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
    for (;;) {
        if (br.total_bits - br.pos < 4) {
            break;
        }
        int mode = qr_read_bits(&br, 4);
        if (mode == 0) {
            break;
        }
        if (mode == 7) {
            /* ECI: 指示子を読み飛ばす。 */
            int first = qr_read_bits(&br, 8);
            if (first < 0) return -1;
            if ((first & 0x80) != 0) {
                if (qr_read_bits(&br, 8) < 0) return -1;
                if ((first & 0xC0) == 0xC0) {
                    if (qr_read_bits(&br, 8) < 0) return -1;
                }
            }
            continue;
        }
        int count_bits;
        if (mode == 1) count_bits = 10;      /* 数字 */
        else if (mode == 2) count_bits = 9;  /* 英数字 */
        else if (mode == 4) count_bits = 8;  /* バイト */
        else if (mode == 8) count_bits = 8;  /* 漢字 */
        else return -1;
        int count = qr_read_bits(&br, count_bits);
        if (count < 0) {
            return -1;
        }
        if (mode == 4) {
            for (int i = 0; i < count; i++) {
                int byte = qr_read_bits(&br, 8);
                if (byte < 0 || out_len + 1 >= cap) {
                    return -1;
                }
                out[out_len++] = (char)byte;
            }
        } else if (mode == 1) {
            int remain = count;
            while (remain >= 3) {
                int val = qr_read_bits(&br, 10);
                if (val < 0 || out_len + 3 >= cap) return -1;
                out[out_len++] = (char)('0' + val / 100);
                out[out_len++] = (char)('0' + val / 10 % 10);
                out[out_len++] = (char)('0' + val % 10);
                remain -= 3;
            }
            if (remain == 2) {
                int val = qr_read_bits(&br, 7);
                if (val < 0 || out_len + 2 >= cap) return -1;
                out[out_len++] = (char)('0' + val / 10);
                out[out_len++] = (char)('0' + val % 10);
            } else if (remain == 1) {
                int val = qr_read_bits(&br, 4);
                if (val < 0 || out_len + 1 >= cap) return -1;
                out[out_len++] = (char)('0' + val);
            }
        } else if (mode == 2) {
            int remain = count;
            while (remain >= 2) {
                int val = qr_read_bits(&br, 11);
                if (val < 0 || val >= 45 * 45 ||
                    out_len + 2 >= cap) {
                    return -1;
                }
                out[out_len++] = alnum[val / 45];
                out[out_len++] = alnum[val % 45];
                remain -= 2;
            }
            if (remain == 1) {
                int val = qr_read_bits(&br, 6);
                if (val < 0 || val >= 45 ||
                    out_len + 1 >= cap) {
                    return -1;
                }
                out[out_len++] = alnum[val];
            }
        } else {
            /* 漢字モードは未対応。 */
            return -1;
        }
    }
    out[out_len] = '\0';
    if (version_out != NULL) *version_out = version;
    if (ec_out != NULL) *ec_out = ec_level;
    return (int)out_len;
}
