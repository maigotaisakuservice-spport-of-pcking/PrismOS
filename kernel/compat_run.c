/* PrismOS — 互換レイヤーのランナー (compat_run.h を見ること)。
 *
 * ゲストはサンドボックスで動かす (kernel/sandbox.c):
 * ゲスト専用のページテーブルに、イメージ・スタック・brk
 * だけをユーザーページとして張り、リング 3 で実行する。
 * カーネルのメモリは管理者専用のまま共有されるので、
 * ゲストが触るとページフォルトになり、ゲストだけが
 * 終わる。ポインタ引数の検証 (compat_ptr_ok) は従来通り
 * ディスパッチャ側でも行う (二重の守り)。
 */
#include "compat_run.h"

#include "../shell/compat.h"
#include "../shell/macho.h"
#include "../shell/pe.h"
#include "../shell/vfs.h"
#include "aafont.h"
#include "desktop.h"
#include "fb.h"
#include "heap.h"
#include "keyboard.h"
#include "mouse.h"
#include "netstack.h"
#include "pmm.h"
#include "rtc.h"
#include "sandbox.h"
#include "serial.h"
#include "string.h"

/* ゲストのスタックを張るアドレス (ユーザー空間の高い方)。
 * 典型的な ELF の配置 (0x400000 付近) とは重ならない。 */
#define GUEST_STACK_VA COMPAT_GUEST_STACK_VA
/* 初期化関数の戻り先スタブを置くページ (スタックのすぐ下)。
 * イメージ + brk はこのアドレス未満でなければならない。 */
#define GUEST_STUB_VA (GUEST_STACK_VA - 0x1000ULL)
/* ET_DYN (PIE) を載せる基準アドレス。 */
#define GUEST_DYN_BASE 0x400000ULL

static uint64_t g_hhdm_offset;
extern uint64_t compat_guest_cr3; /* compat_gate.S の .bss */

void compat_set_hhdm(uint64_t hhdm_offset) {
    g_hhdm_offset = hhdm_offset;
    sandbox_init(hhdm_offset);
}

int compat_guest_addr_in_range(uint64_t addr) {
    return compat_ptr_ok(addr, 1);
}

/* ---- ゲストの入出力 (シリアル + 画面) ---- */

static void compat_write_out(const char *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        serial_write_char(data[i]);
        desktop_console_putc(data[i]);
    }
    desktop_refresh_console();
}

/* パイプから渡された標準入力 (compat_set_stdin で設定)。
 * 残っている間はキーボード/シリアルより先にこちらを返す。 */
static const char *g_stdin_buf;
static size_t g_stdin_len;
static size_t g_stdin_pos;

void compat_set_stdin(const char *data, size_t len) {
    g_stdin_buf = data;
    g_stdin_len = len;
    g_stdin_pos = 0;
}

static int compat_read_in(char *buf, size_t len) {
    if (g_stdin_buf != NULL && g_stdin_pos < g_stdin_len) {
        size_t n = g_stdin_len - g_stdin_pos;
        if (n > len) {
            n = len;
        }
        for (size_t i = 0; i < n; i++) {
            buf[i] = g_stdin_buf[g_stdin_pos + i];
        }
        g_stdin_pos += n;
        return (int)n;
    }
    size_t n = 0;
    while (n < len) {
        int c = keyboard_get_char();
        if (c < 0) {
            c = serial_try_read_char();
        }
        if (c < 0) {
            break;
        }
        buf[n++] = (char)c;
    }
    return (int)n;
}

static void print_u64_dec(uint64_t value) {
    char buf[21];
    int i = 0;
    if (value == 0) {
        serial_write_char('0');
        return;
    }
    while (value > 0) {
        buf[i++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (i > 0) {
        serial_write_char(buf[--i]);
    }
}

static void compat_log_unsupported(uint64_t nr) {
    serial_write("compat: syscall ");
    print_u64_dec(nr);
    serial_write_line(" is not supported (ENOSYS).");
}

/* ---- 拡張フック: グラフィクスとネットワーク ----
 *
 * グラフィクスはゲスト専用の窓 (タイトルバー + 640x480 の
 * 内側) をフレームバッファに描く。窓は最初の描画呼び出し
 * で現れ、FB_FLUSH で画面に反映される。ゲストが終わった
 * 後はデスクトップ側の再描画で上書きされる。
 * ネットワークは netstack の TCP ストリームを 2 本まで
 * ゲストに貸す。実行が終わるたびに全部閉じる。 */
#define GUEST_WIN_TITLE 24
#define GUEST_WIN_PAD 8

static int g_win_drawn;
static uint64_t g_win_x, g_win_y;

/* ---- PE ゲスト専用のプライベートサーフェス ----
 *
 * PE ゲストの描画は、共有 fb シャドウへ直接出さず、
 * 画面と同じ寸法・ピクセル形式の専用サーフェスへ向け
 * る。デスクトップは共有シャドウを自分の場面で継続的
 * に描き直すため、ゲストが複数回の flush に分けて描く
 * と、先に描いた窓がデスクトップの再描画で消えた状態
 * が画面へ出てしまう (段階 6 で 2 窓ゲストを入れて
 * 顕在化した)。専用サーフェスなら他コンテキストに
 * 触られず、flush のたびにゲスト窓の矩形だけを実
 * シャドウへ合成 (fb_blit_from) してから部分 flush
 * で画面へ出す。描画呼び出しの間だけ fb_redirect で
 * 向きを変える (分離アプリと同じ流儀)。ELF ゲストは
 * 従来通り直接描画で、これは run_pe の間だけ有効。 */
static uint8_t *g_pe_surf;
static uint64_t g_pe_surf_phys;
static uint64_t g_pe_surf_pages;
static uint64_t g_pe_surf_pitch;
static int g_pe_surf_on;

static void pe_surf_begin(void) {
    if (g_pe_surf_on && g_pe_surf != NULL) {
        fb_redirect_begin(g_pe_surf, fb_width(), fb_height(),
                          g_pe_surf_pitch);
    }
}

static void pe_surf_end(void) {
    if (g_pe_surf_on && g_pe_surf != NULL) {
        fb_redirect_end();
    }
}

/* サーフェスの矩形を実シャドウへ合成して画面へ出す。 */
static void pe_surf_present_rect(uint64_t x, uint64_t y,
                                 uint64_t w, uint64_t h) {
    if (!g_pe_surf_on || g_pe_surf == NULL || !fb_ready()) {
        return;
    }
    const uint8_t *src = g_pe_surf + y * g_pe_surf_pitch +
                         x * 4;
    fb_blit_from(src, g_pe_surf_pitch, x, y, w, h);
    fb_flush_region(x, y, w, h);
}

/* ゲスト窓の矩形全体を画面へ出す。 */
static void pe_surf_present(void) {
    if (!g_win_drawn) {
        return;
    }
    uint64_t ow = COMPAT_FB_WIDTH + GUEST_WIN_PAD * 2;
    uint64_t oh = COMPAT_FB_HEIGHT + GUEST_WIN_TITLE +
                  GUEST_WIN_PAD;
    pe_surf_present_rect(g_win_x, g_win_y, ow, oh);
}

static void guest_win_prepare(void) {
    if (g_win_drawn || !fb_ready()) {
        return;
    }
    uint64_t fw = fb_width(), fh = fb_height();
    uint64_t ow = COMPAT_FB_WIDTH + GUEST_WIN_PAD * 2;
    uint64_t oh = COMPAT_FB_HEIGHT + GUEST_WIN_TITLE +
                  GUEST_WIN_PAD;
    g_win_x = (fw > ow) ? (fw - ow) / 2 : 0;
    g_win_y = (fh > oh) ? (fh - oh) / 2 : 0;
    fb_fill_rect(g_win_x, g_win_y, ow, oh, 0x202028);
    fb_fill_rect(g_win_x, g_win_y, ow, GUEST_WIN_TITLE,
                 0x2456A6);
    fb_draw_text(g_win_x + 10, g_win_y + 4, "Guest graphics",
                 0xFFFFFF, 0x2456A6, 2);
    fb_fill_rect(g_win_x + GUEST_WIN_PAD,
                 g_win_y + GUEST_WIN_TITLE, COMPAT_FB_WIDTH,
                 COMPAT_FB_HEIGHT, 0x000000);
    g_win_drawn = 1;
}

static uint64_t guest_cx(uint32_t x) {
    return g_win_x + GUEST_WIN_PAD + x;
}

static uint64_t guest_cy(uint32_t y) {
    return g_win_y + GUEST_WIN_TITLE + y;
}

static int ext_fb_fill(uint32_t x, uint32_t y, uint32_t w,
                       uint32_t h, uint32_t rgb) {
    if (!fb_ready()) {
        return -1;
    }
    pe_surf_begin();
    guest_win_prepare();
    fb_fill_rect(guest_cx(x), guest_cy(y), w, h, rgb);
    pe_surf_end();
    return 0;
}

static int ext_fb_blit(uint32_t x, uint32_t y, uint32_t w,
                       uint32_t h, const uint32_t *pixels) {
    if (!fb_ready()) {
        return -1;
    }
    pe_surf_begin();
    guest_win_prepare();
    for (uint32_t row = 0; row < h; row++) {
        for (uint32_t col = 0; col < w; col++) {
            fb_put_pixel(guest_cx(x + col), guest_cy(y + row),
                         pixels[row * w + col]);
        }
    }
    pe_surf_end();
    return 0;
}

static int ext_fb_text(uint32_t x, uint32_t y, const char *s,
                       uint32_t rgb) {
    if (!fb_ready()) {
        return -1;
    }
    pe_surf_begin();
    guest_win_prepare();
    fb_draw_text(guest_cx(x), guest_cy(y), s, rgb, 0x000000, 2);
    pe_surf_end();
    return 0;
}

/* AA フォント描画 (フォント選択済み TextOut 用)。y は
 * 文字列の上端なので、AA 側のベースラインへ直す。
 * 背景は透明 (下地に馴染ませる)。 */
static int ext_fb_text_aa(uint32_t x, uint32_t y, const char *s,
                          uint32_t rgb, int32_t px, int bold) {
    if (!fb_ready()) {
        return -1;
    }
    pe_surf_begin();
    guest_win_prepare();
    if (px < 12) {
        px = 12;
    }
    if (px > 64) {
        px = 64;
    }
    int asc = 0, desc = 0;
    fb_aa_line_metrics((int)px, bold, &asc, &desc);
    fb_draw_text_aa((int64_t)guest_cx(x), (int64_t)guest_cy(y) + asc,
                    s, rgb, -1, (int)px, bold);
    pe_surf_end();
    return 0;
}

static int ext_fb_flush(void) {
    if (!fb_ready()) {
        return -1;
    }
    if (g_pe_surf_on) {
        pe_surf_begin();
        guest_win_prepare();
        pe_surf_end();
        pe_surf_present();
        return 0;
    }
    guest_win_prepare();
    fb_flush();
    return 0;
}

static int ext_fb_get_pixel(uint32_t x, uint32_t y,
                            uint32_t *rgb_out) {
    if (!fb_ready()) {
        return -1;
    }
    pe_surf_begin();
    guest_win_prepare();
    *rgb_out = fb_get_pixel_rgb(guest_cx(x), guest_cy(y));
    pe_surf_end();
    return 0;
}

static net_tcp_stream g_streams[COMPAT_NET_MAX_STREAMS];
static int g_stream_used[COMPAT_NET_MAX_STREAMS];

static int ext_net_resolve(const char *host, uint8_t ip_out[4]) {
    if (net_ensure() != 0) {
        return -1;
    }
    return net_resolve(host, ip_out);
}

static int ext_net_connect(const char *host, uint16_t port) {
    if (net_ensure() != 0) {
        return -1;
    }
    for (int i = 0; i < COMPAT_NET_MAX_STREAMS; i++) {
        if (g_stream_used[i]) {
            continue;
        }
        if (net_tcp_open(host, port, &g_streams[i]) != 0) {
            return -1;
        }
        g_stream_used[i] = 1;
        return i;
    }
    return -1;
}

static int ext_net_send(int handle, const uint8_t *data,
                        size_t len) {
    if (handle < 0 || handle >= COMPAT_NET_MAX_STREAMS ||
        !g_stream_used[handle]) {
        return -1;
    }
    if (net_tcp_send(&g_streams[handle], (const char *)data,
                     len) != 0) {
        return -1;
    }
    return (int)len;
}

static int ext_net_recv(int handle, uint8_t *buf, size_t cap) {
    if (handle < 0 || handle >= COMPAT_NET_MAX_STREAMS ||
        !g_stream_used[handle]) {
        return -1;
    }
    return net_tcp_recv(&g_streams[handle], buf, cap, 5);
}

static int ext_net_close(int handle) {
    if (handle < 0 || handle >= COMPAT_NET_MAX_STREAMS ||
        !g_stream_used[handle]) {
        return -1;
    }
    net_tcp_close(&g_streams[handle]);
    g_stream_used[handle] = 0;
    return 0;
}

/* 実行の前後片付け: 窓を未描画に戻し、開いたままの
 * ストリームを全部閉じる。 */
static void compat_ext_reset(void) {
    g_win_drawn = 0;
    for (int i = 0; i < COMPAT_NET_MAX_STREAMS; i++) {
        if (g_stream_used[i]) {
            net_tcp_close(&g_streams[i]);
            g_stream_used[i] = 0;
        }
    }
}

static const compat_ext_io g_kernel_ext = {
    .fb_fill = ext_fb_fill,
    .fb_blit = ext_fb_blit,
    .fb_text = ext_fb_text,
    .fb_text_aa = ext_fb_text_aa,
    .fb_flush = ext_fb_flush,
    .fb_get_pixel = ext_fb_get_pixel,
    .net_resolve = ext_net_resolve,
    .net_connect = ext_net_connect,
    .net_send = ext_net_send,
    .net_recv = ext_net_recv,
    .net_close = ext_net_close,
};

static const compat_io g_kernel_io = {
    .write_out = compat_write_out,
    .read_in = compat_read_in,
    .log_unsupported = compat_log_unsupported,
    .ext = &g_kernel_ext,
};

/* ---- スタック組み立て ---- */

/* argc/argv/envp/auxv をスタックに並べる。SysV の並び:
 * argc, argv[0..n-1], NULL, envp(NULL), auxv(AT_NULL)。
 * スタックは 16 バイトにそろえる (envp に NULL を 1 個
 * 余分に入れて調整する。空の envp は NULL が 2 個でも同じ)。
 * メモリへの書き込みは stack_base (カーネルから見える別名)
 * で行うが、積むポインタ値は ptr_bias を足したものにする
 * (ゲストから見えるアドレスにするため)。戻り値も
 * バイアス後の rsp。 */
static uint64_t build_stack(const char *name, const char *const *args,
                            int nargs, uint8_t *stack_base,
                            size_t stack_size, uint64_t ptr_bias) {
    uint8_t *sp = stack_base + stack_size;
    int total = nargs + 1; /* argv[0] = ファイル名 */
    if (total > 16) {
        total = 16;
    }
    uint64_t ptrs[16];
    for (int i = total - 1; i >= 0; i--) {
        const char *s = (i == 0) ? name : args[i - 1];
        size_t n = strlen(s) + 1;
        sp -= n;
        memcpy(sp, s, n);
        ptrs[i] = (uint64_t)sp + ptr_bias;
    }
    sp = (uint8_t *)((uintptr_t)sp & ~15ULL);
    /* auxv: AT_NULL (type 0, value 0)。 */
    sp -= 16;
    *(uint64_t *)sp = 0;
    *(uint64_t *)(sp + 8) = 0;
    /* envp: NULL。total が偶数のときはもう 1 個 NULL を入れて
     * 16 バイトにそろえる。 */
    sp -= 8;
    *(uint64_t *)sp = 0;
    if ((total & 1) == 0) {
        sp -= 8;
        *(uint64_t *)sp = 0;
    }
    /* argv の終わりの NULL。 */
    sp -= 8;
    *(uint64_t *)sp = 0;
    for (int i = total - 1; i >= 0; i--) {
        sp -= 8;
        *(uint64_t *)sp = ptrs[i];
    }
    /* argc。 */
    sp -= 8;
    *(uint64_t *)sp = (uint64_t)total;
    return (uint64_t)sp + ptr_bias;
}

/* ---- サンドボックスへの載せ込み ---- */

/* ゲストのメモリへ書き込む (ページ単位で HHDM 経由に直す)。 */
static int guest_copy_in(uint64_t pml4, uint64_t dst_va,
                         const uint8_t *src, size_t len) {
    while (len > 0) {
        uint64_t phys = sandbox_lookup(pml4, dst_va & ~0xFFFULL);
        if (phys == 0) {
            return -1;
        }
        size_t off = (size_t)(dst_va & 0xFFF);
        size_t chunk = 4096 - off;
        if (chunk > len) {
            chunk = len;
        }
        memcpy((uint8_t *)(uintptr_t)(phys + g_hhdm_offset + off),
               src, chunk);
        dst_va += chunk;
        src += chunk;
        len -= chunk;
    }
    return 0;
}

/* ゲストのメモリから読み出す (guest_copy_in の逆)。 */
static int guest_copy_out(uint64_t pml4, uint64_t src_va,
                          uint8_t *dst, size_t len) {
    while (len > 0) {
        uint64_t phys = sandbox_lookup(pml4, src_va & ~0xFFFULL);
        if (phys == 0) {
            return -1;
        }
        size_t off = (size_t)(src_va & 0xFFF);
        size_t chunk = 4096 - off;
        if (chunk > len) {
            chunk = len;
        }
        memcpy(dst, (const uint8_t *)(uintptr_t)(phys +
                                                 g_hhdm_offset + off),
               chunk);
        src_va += chunk;
        dst += chunk;
        len -= chunk;
    }
    return 0;
}

static void img_init(compat_image *img) {
    for (int i = 0; i < COMPAT_MAX_SEGMENTS; i++) {
        img->seg_base[i] = NULL;
        img->seg_vaddr[i] = 0;
        img->seg_memsz[i] = 0;
    }
    img->seg_count = 0;
    img->entry = 0;
    img->base = 0;
    img->brk_base = NULL;
    img->brk_cur = 0;
    img->brk_size = 0;
}

/* 1 つのオブジェクトの PT_LOAD を pml4 に張り、img に積む。
 * bias は va = vaddr + bias の加算値。 */
static int map_segments(uint64_t pml4, const compat_elf_info *info,
                        const uint8_t *data, uint64_t bias,
                        compat_image *img) {
    for (int i = 0; i < info->seg_count; i++) {
        const compat_segment *s = &info->segs[i];
        uint64_t va = s->vaddr + bias;
        int writable = (s->flags & 2) != 0;   /* PF_W */
        int executable = (s->flags & 1) != 0; /* PF_X */
        uint64_t first = va & ~0xFFFULL;
        uint64_t last = (va + s->memsz + 0xFFFULL) & ~0xFFFULL;
        for (uint64_t p = first; p < last; p += 4096) {
            if (sandbox_map_new(pml4, p, writable, executable,
                                NULL) != 0) {
                return -1;
            }
        }
        if (s->filesz > 0 &&
            guest_copy_in(pml4, va, data + s->offset,
                          (size_t)s->filesz) != 0) {
            return -1;
        }
        if (img != NULL) {
            if (img->seg_count >= COMPAT_MAX_SEGMENTS) {
                return -1;
            }
            int slot = img->seg_count++;
            img->seg_base[slot] = (uint8_t *)(uintptr_t)va;
            img->seg_vaddr[slot] = s->vaddr;
            img->seg_memsz[slot] = s->memsz;
            if (img->base == 0 || va < img->base) {
                img->base = va;
            }
        }
    }
    return 0;
}

/* ELF をゲストのページテーブルへ載せる。img の各フィールドは
 * ゲスト側のアドレス (ポインタ値) で埋める。成功したら 0、
 * *out_pml4 に PML4 の物理アドレス、*out_stack_phys に
 * スタックの物理アドレス (連続 4 ページ) を返す。 */
static int sandbox_load(const compat_elf_info *info,
                        const uint8_t *data, uint64_t *out_pml4,
                        uint64_t *out_stack_phys,
                        compat_image *img) {
    uint64_t reloc = 0;
    if (!info->is_exec) {
        reloc = GUEST_DYN_BASE - (info->min_vaddr & ~0xFFFULL);
    }
    uint64_t pml4 = sandbox_create();
    if (pml4 == 0) {
        return -1;
    }
    img_init(img);
    if (map_segments(pml4, info, data, reloc, img) != 0) {
        sandbox_destroy(pml4);
        return -1;
    }
    img->entry = info->entry + reloc;

    /* brk: イメージの直後 (ページ境界) に 64KB。 */
    uint64_t brk_va =
        (info->max_vaddr + reloc + 0xFFFULL) & ~0xFFFULL;
    if (brk_va + COMPAT_BRK_SIZE > GUEST_STUB_VA) {
        serial_write_line(
            "run: image collides with the guest stack area");
        sandbox_destroy(pml4);
        return -1;
    }
    for (uint64_t p = 0; p < COMPAT_BRK_SIZE; p += 4096) {
        if (sandbox_map_new(pml4, brk_va + p, 1, 0, NULL) != 0) {
            sandbox_destroy(pml4);
            return -1;
        }
    }
    img->brk_base = (uint8_t *)(uintptr_t)brk_va;
    img->brk_cur = brk_va;

    /* スタック: 連続した物理ページに張る (カーネル側から
     * HHDM 経由で連続に見える必要があるため)。 */
    uint64_t stack_phys =
        pmm_alloc_pages(COMPAT_STACK_SIZE / 4096);
    if (stack_phys == 0) {
        sandbox_destroy(pml4);
        return -1;
    }
    for (uint64_t p = 0; p < COMPAT_STACK_SIZE; p += 4096) {
        if (sandbox_map(pml4, GUEST_STACK_VA + p, stack_phys + p,
                        1, 0) != 0) {
            /* 張れた分は sandbox_destroy が解放する。張れて
             * いない残りだけをここで返す。 */
            pmm_free_pages(stack_phys + p,
                           (COMPAT_STACK_SIZE - p) / 4096);
            sandbox_destroy(pml4);
            return -1;
        }
    }
    *out_pml4 = pml4;
    *out_stack_phys = stack_phys;
    return 0;
}

/* ---- GUI セッション向けの公開ラッパ (compat_run.h) ---- */

int compat_guest_copy_in(uint64_t pml4, uint64_t dst_va,
                         const uint8_t *src, size_t len) {
    return guest_copy_in(pml4, dst_va, src, len);
}

int compat_guest_copy_out(uint64_t pml4, uint64_t src_va, uint8_t *dst,
                          size_t len) {
    return guest_copy_out(pml4, src_va, dst, len);
}

void compat_sandbox_unload(uint64_t pml4) {
    sandbox_destroy(pml4);
}

int compat_sandbox_load_static(const uint8_t *data, size_t len,
                               uint64_t *out_pml4,
                               uint64_t *out_stack_phys,
                               compat_image *img) {
    compat_elf_info info;
    int rc = compat_elf_parse(data, len, &info);
    if (rc != 0) {
        serial_write("guisess: not an ELF: ");
        serial_write_line(compat_elf_error(rc));
        return -2;
    }
    if (info.dyn.present) {
        serial_write_line(
            "guisess: dynamic ELF is not supported for sessions");
        return -2;
    }
    if (sandbox_load(&info, data, out_pml4, out_stack_phys, img) != 0) {
        return -3;
    }
    return 0;
}

/* ---- 動的リンク ---- */

/* ライブラリを載せる基準アドレス (本体は GUEST_DYN_BASE、
 * ライブラリはここから 16MB ずつずらす)。 */
#define GUEST_LIB_BASE 0x1000000ULL
#define GUEST_LIB_STRIDE 0x1000000ULL
#define DYN_MAX_OBJECTS (1 + COMPAT_MAX_NEEDED)

typedef struct {
    const uint8_t *data;
    compat_elf_info info;
    uint64_t bias; /* va = vaddr + bias */
    char name[COMPAT_NEEDED_NAME_LEN];
} dyn_object;

static dyn_object g_dyn_objs[DYN_MAX_OBJECTS];
static int g_dyn_count;

static uint16_t rd16le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64le(const uint8_t *p) {
    return (uint64_t)rd32le(p) | ((uint64_t)rd32le(p + 4) << 32);
}

/* 名前から定義済みシンボルを探す (読み込み順 = 検索順)。
 * 見つかれば 1、無ければ 0。 */
static int dyn_lookup(const char *name, uint64_t *out_value) {
    for (int o = 0; o < g_dyn_count; o++) {
        const dyn_object *obj = &g_dyn_objs[o];
        const compat_dynamic_info *d = &obj->info.dyn;
        if (!d->present) {
            continue;
        }
        for (uint32_t i = 0; i < d->sym_count; i++) {
            const uint8_t *sym = obj->data + d->symtab_off +
                                 (uint64_t)i * 24;
            uint32_t st_name = rd32le(sym);
            uint16_t st_shndx = rd16le(sym + 6);
            if (st_shndx == 0 || st_name >= d->strsz) {
                continue; /* 未定義か壊れた名前 */
            }
            const char *sname =
                (const char *)obj->data + d->strtab_off + st_name;
            if (strcmp(sname, name) == 0) {
                *out_value = obj->bias + rd64le(sym + 8);
                return 1;
            }
        }
    }
    return 0;
}

/* 再配置 1 本分を処理する。未対応の型・見つからない
 * シンボルは理由を出して -1。 */
static int dyn_apply_rela(uint64_t pml4, const dyn_object *obj,
                          const uint8_t *rela, const char *obj_name) {
    uint64_t r_offset = rd64le(rela);
    uint64_t r_info = rd64le(rela + 8);
    int64_t r_addend = (int64_t)rd64le(rela + 16);
    uint32_t type = (uint32_t)(r_info & 0xFFFFFFFFULL);
    uint32_t symidx = (uint32_t)(r_info >> 32);
    const compat_dynamic_info *d = &obj->info.dyn;
    uint64_t value;
    switch (type) {
    case 0: /* R_X86_64_NONE */
        return 0;
    case 8: /* R_X86_64_RELATIVE */
        value = obj->bias + (uint64_t)r_addend;
        break;
    case 1:  /* R_X86_64_64 */
    case 6:  /* R_X86_64_GLOB_DAT */
    case 7: { /* R_X86_64_JUMP_SLOT */
        if (symidx >= d->sym_count) {
            serial_write_line("run: relocation symbol index out of range");
            return -1;
        }
        const uint8_t *sym = obj->data + d->symtab_off +
                             (uint64_t)symidx * 24;
        uint32_t st_name = rd32le(sym);
        uint8_t st_info = sym[4];
        if (st_name >= d->strsz) {
            serial_write_line("run: relocation symbol name out of range");
            return -1;
        }
        const char *name =
            (const char *)obj->data + d->strtab_off + st_name;
        uint64_t sv;
        if (dyn_lookup(name, &sv)) {
            value = sv + (uint64_t)r_addend;
        } else if ((st_info >> 4) == 2) {
            value = 0; /* 弱い未定義は 0 (仕様通り) */
        } else {
            serial_write("run: ");
            serial_write(obj_name);
            serial_write(": undefined symbol: ");
            serial_write_line(name);
            return -1;
        }
        break;
    }
    default:
        serial_write("run: ");
        serial_write(obj_name);
        serial_write(": unsupported relocation type ");
        print_u64_dec(type);
        serial_write_line("");
        return -1;
    }
    uint64_t dst = obj->bias + r_offset;
    if (dst < obj->bias + obj->info.min_vaddr ||
        dst + 8 > obj->bias + obj->info.max_vaddr) {
        serial_write_line("run: relocation target outside the object");
        return -1;
    }
    if (guest_copy_in(pml4, dst, (const uint8_t *)&value, 8) != 0) {
        serial_write_line("run: relocation write failed");
        return -1;
    }
    return 0;
}

static int dyn_relocate_object(uint64_t pml4,
                               const dyn_object *obj) {
    const compat_dynamic_info *d = &obj->info.dyn;
    if (d->rel_sz > 0) {
        serial_write("run: ");
        serial_write(obj->name);
        serial_write_line(": REL relocations are not supported");
        return -1;
    }
    for (uint64_t off = 0; off + 24 <= d->rela_sz; off += 24) {
        if (dyn_apply_rela(pml4, obj, obj->data + d->rela_off + off,
                           obj->name) != 0) {
            return -1;
        }
    }
    if (d->jmprel_sz > 0) {
        if (!d->pltrel_is_rela) {
            serial_write("run: ");
            serial_write(obj->name);
            serial_write_line(": REL PLT relocations are not supported");
            return -1;
        }
        for (uint64_t off = 0; off + 24 <= d->jmprel_sz; off += 24) {
            if (dyn_apply_rela(pml4, obj,
                               obj->data + d->jmprel_off + off,
                               obj->name) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

/* 初期化関数を 1 つ呼ぶ。スタックの先頭にスタブへの
 * 戻りアドレスを置くので、関数は普通に ret でき、戻ると
 * exit(0) が走って呼び出しが返る。 */
static int dyn_call_init(uint64_t pml4, uint64_t stack_phys,
                         uint64_t addr) {
    static const uint8_t stub[] = {
        0xB8, 0x00, 0x00, 0x00, 0x00, /* mov eax, 0 (exit) */
        0x31, 0xFF,                   /* xor edi, edi */
        0xCD, 0x80,                   /* int 0x80 */
        0xF4                          /* hlt */
    };
    if (guest_copy_in(pml4, GUEST_STUB_VA, stub, sizeof(stub)) != 0) {
        return -1;
    }
    uint8_t *stack_alias =
        (uint8_t *)(uintptr_t)(stack_phys + g_hhdm_offset);
    uint64_t stub_va = GUEST_STUB_VA;
    memcpy(stack_alias + COMPAT_STACK_SIZE - 8, &stub_va, 8);
    uint64_t sp_guest = GUEST_STACK_VA + COMPAT_STACK_SIZE - 8;
    compat_reset_state();
    compat_ext_reset();
    compat_guest_cr3 = pml4;
    compat_guest_active = 1;
    sandbox_watchdog_start();
    int code = compat_call_entry(addr, sp_guest);
    sandbox_watchdog_stop();
    compat_guest_active = 0;
    compat_guest_cr3 = 0;
    return (compat_exit_pending && code == 0) ? 0 : -1;
}

/* 本体と DT_NEEDED のライブラリを全部載せ、再配置まで
 * 済ませる。初期化関数の呼び出しは呼び出し側 (文脈を
 * 用意してから)。 */
static int sandbox_load_dynamic(const compat_elf_info *info,
                                const uint8_t *data,
                                const char *name, uint64_t *out_pml4,
                                uint64_t *out_stack_phys,
                                compat_image *img) {
    uint64_t pml4 = sandbox_create();
    if (pml4 == 0) {
        return -1;
    }
    img_init(img);
    g_dyn_count = 0;
    /* 本体。 */
    dyn_object *main_obj = &g_dyn_objs[0];
    main_obj->data = data;
    main_obj->info = *info;
    main_obj->bias = info->is_exec
                         ? 0
                         : GUEST_DYN_BASE - (info->min_vaddr & ~0xFFFULL);
    size_t nn = 0;
    while (name[nn] != '\0' && nn + 1 < sizeof(main_obj->name)) {
        main_obj->name[nn] = name[nn];
        nn++;
    }
    main_obj->name[nn] = '\0';
    g_dyn_count = 1;
    /* 依存を幅優先で集める。 */
    for (int o = 0; o < g_dyn_count; o++) {
        const compat_dynamic_info *d = &g_dyn_objs[o].info.dyn;
        for (int k = 0; k < d->needed_count; k++) {
            const char *need = d->needed[k];
            int already = 0;
            for (int q = 0; q < g_dyn_count; q++) {
                if (strcmp(g_dyn_objs[q].name, need) == 0) {
                    already = 1;
                    break;
                }
            }
            if (already) {
                continue;
            }
            if (g_dyn_count >= DYN_MAX_OBJECTS) {
                serial_write_line("run: too many libraries");
                sandbox_destroy(pml4);
                return -1;
            }
            size_t llen = 0;
            const char *ldata = vfs_read_ptr(need, &llen);
            if (ldata == NULL) {
                serial_write("run: ");
                serial_write(name);
                serial_write(": cannot open shared library: ");
                serial_write_line(need);
                sandbox_destroy(pml4);
                return -1;
            }
            dyn_object *lib = &g_dyn_objs[g_dyn_count];
            lib->data = (const uint8_t *)ldata;
            int rc = compat_elf_parse(lib->data, llen, &lib->info);
            if (rc != 0) {
                serial_write("run: ");
                serial_write(need);
                serial_write(": ");
                serial_write_line(compat_elf_error(rc));
                sandbox_destroy(pml4);
                return -1;
            }
            if (lib->info.is_exec) {
                serial_write("run: ");
                serial_write(need);
                serial_write_line(": not a shared library (ET_DYN required)");
                sandbox_destroy(pml4);
                return -1;
            }
            uint64_t base = GUEST_LIB_BASE +
                            (uint64_t)(g_dyn_count - 1) * GUEST_LIB_STRIDE;
            lib->bias = base - (lib->info.min_vaddr & ~0xFFFULL);
            nn = 0;
            while (need[nn] != '\0' && nn + 1 < sizeof(lib->name)) {
                lib->name[nn] = need[nn];
                nn++;
            }
            lib->name[nn] = '\0';
            g_dyn_count++;
        }
    }
    /* 全部のオブジェクトを同じページテーブルに張る。 */
    for (int o = 0; o < g_dyn_count; o++) {
        if (map_segments(pml4, &g_dyn_objs[o].info, g_dyn_objs[o].data,
                         g_dyn_objs[o].bias, img) != 0) {
            serial_write_line("run: out of memory (or too many segments)");
            sandbox_destroy(pml4);
            return -1;
        }
    }
    img->entry = info->entry + main_obj->bias;
    /* スタブのページ (実行のみ)。 */
    if (sandbox_map_new(pml4, GUEST_STUB_VA, 0, 1, NULL) != 0) {
        sandbox_destroy(pml4);
        return -1;
    }
    /* brk: 本体の直後 (ページ境界) に 64KB。 */
    uint64_t brk_va = (info->max_vaddr + main_obj->bias + 0xFFFULL) &
                      ~0xFFFULL;
    if (brk_va + COMPAT_BRK_SIZE > GUEST_STUB_VA) {
        serial_write_line(
            "run: image collides with the guest stack area");
        sandbox_destroy(pml4);
        return -1;
    }
    for (uint64_t p = 0; p < COMPAT_BRK_SIZE; p += 4096) {
        if (sandbox_map_new(pml4, brk_va + p, 1, 0, NULL) != 0) {
            sandbox_destroy(pml4);
            return -1;
        }
    }
    img->brk_base = (uint8_t *)(uintptr_t)brk_va;
    img->brk_cur = brk_va;
    /* スタック (sandbox_load と同じ)。 */
    uint64_t stack_phys = pmm_alloc_pages(COMPAT_STACK_SIZE / 4096);
    if (stack_phys == 0) {
        sandbox_destroy(pml4);
        return -1;
    }
    for (uint64_t p = 0; p < COMPAT_STACK_SIZE; p += 4096) {
        if (sandbox_map(pml4, GUEST_STACK_VA + p, stack_phys + p,
                        1, 0) != 0) {
            pmm_free_pages(stack_phys + p,
                           (COMPAT_STACK_SIZE - p) / 4096);
            sandbox_destroy(pml4);
            return -1;
        }
    }
    /* 再配置 (全部を読み込み時に解決する)。 */
    for (int o = 0; o < g_dyn_count; o++) {
        if (dyn_relocate_object(pml4, &g_dyn_objs[o]) != 0) {
            sandbox_destroy(pml4);
            return -1;
        }
    }
    *out_pml4 = pml4;
    *out_stack_phys = stack_phys;
    return 0;
}

/* ライブラリ → 本体の順に初期化関数を呼ぶ。 */
static int dyn_run_inits(uint64_t pml4, uint64_t stack_phys) {
    for (int o = g_dyn_count - 1; o >= 0; o--) {
        const dyn_object *obj = &g_dyn_objs[o];
        const compat_dynamic_info *d = &obj->info.dyn;
        if (d->init_vaddr != 0) {
            if (dyn_call_init(pml4, stack_phys,
                              obj->bias + d->init_vaddr) != 0) {
                serial_write("run: ");
                serial_write(obj->name);
                serial_write_line(": DT_INIT failed");
                return -1;
            }
        }
        for (uint64_t off = 0; off + 8 <= d->init_array_sz; off += 8) {
            uint64_t fn = 0;
            /* 再配置後の値をゲスト側から読む。 */
            if (guest_copy_out(pml4,
                               obj->bias + d->init_array_vaddr + off,
                               (uint8_t *)&fn, 8) != 0 ||
                fn == 0) {
                serial_write("run: ");
                serial_write(obj->name);
                serial_write_line(": bad init array entry");
                return -1;
            }
            if (dyn_call_init(pml4, stack_phys, fn) != 0) {
                serial_write("run: ");
                serial_write(obj->name);
                serial_write_line(": init function failed");
                return -1;
            }
        }
    }
    return 0;
}

/* ---- 実行 ---- */

/* ---- PE (exe) ゲスト ----
 *
 * ELF と同じサンドボックスに PE を載せる。インポートは
 * スタブページの小さなトランポリン (int $0x80 の Win32
 * 番号) へ解決し、対応表に無いものは実行前に断る。
 * GUI ゲスト (27H2 段階 3) は yield でランナーに戻り、
 * ランナーが WndProc 呼び出しと入力待ちを処理して
 * 再開する (guisess のターン実行と同じ形)。WndProc は
 * 専用のディスパッチスタックで呼ぶ。 */
#define WIN32_STUB_VA (GUEST_STUB_VA - 0x1000ULL)
/* ディスパッチスタックはコールバックの深さごとに
 * 1 領域 (16 KB) を割り当てる (段階 15 で拡張)。
 * コールバックの中からモーダルな API を呼んで
 * 別のコールバックが始まっても、外側の
 * コールバックのスタックを潰さないため。
 * 領域数は pe.c の PE_CALL_DEPTH (同時に生きる
 * コールバックの上限) に合わせる。 */
#define PE_DISPATCH_STACK_DEPTH 4
#define PE_DISPATCH_STACK_SIZE 0x4000ULL
#define PE_DISPATCH_STACK_VA \
    (WIN32_STUB_VA - PE_DISPATCH_STACK_SIZE * \
     PE_DISPATCH_STACK_DEPTH)
/* 深さ depth のコールバックの初期 RSP
 * (戻り番地の置き場)。戻り番地の上に 32 バイトの
 * ホームスペースも確保する: 実コンパイラ製の関数は
 * 可変長引数のプロローグで呼び出し元のホーム
 * スペースへ引数レジスタを退避する (末尾呼び出しで
 * 直接入ってくることもある) ため、置き場の上端が
 * 領域の末尾だと最初の退避で落ちる (段階 C2 で実測:
 * MinGW の atexit ハンドラ → printf)。 */
#define PE_DISPATCH_STACK_TOP(depth) \
    (WIN32_STUB_VA - (uint64_t)(depth) * \
     PE_DISPATCH_STACK_SIZE - 8 - 0x20)
#define PE_WNDPROC_RET_VA (WIN32_STUB_VA + 3072)
/* 動的スタブページ (段階 C3): GetProcAddress が返す
 * トランポリンの置き場。ディスパッチスタックの直下
 * 1 ページ (16 バイト x 256 本)。 */
#define PE_DYN_STUB_VA (PE_DISPATCH_STACK_VA - 0x1000ULL)

static uint32_t pe_tick_ms(void) {
    prism_rtc_time t;
    if (rtc_read(&t) != 0) {
        return 0;
    }
    return rtc_to_unix(&t) * 1000u;
}

/* pe_io のゲストメモリフック (段階 14): ランナー
 * 文脈はカーネルのページテーブルで動くので、
 * オーナードローの構造体はゲストのページテーブル
 * を辿って読み書きする。 */
static int pe_guest_mem_write(uint64_t va, const void *src,
                              size_t len) {
    if (compat_guest_cr3 == 0) {
        return -1;
    }
    return guest_copy_in(compat_guest_cr3, va,
                         (const uint8_t *)src, len);
}

static int pe_guest_mem_read(uint64_t va, void *dst,
                             size_t len) {
    if (compat_guest_cr3 == 0) {
        return -1;
    }
    return guest_copy_out(compat_guest_cr3, va,
                          (uint8_t *)dst, len);
}

/* プロセスパラメータの UNICODE_STRING を 1 つ書く
 * (段階 C1)。src を ASCII として UTF-16LE へ広げ、
 * max_chars で切り取る。構造体は Length (u16) /
 * MaximumLength (u16) / 予約 (u32) / Buffer (u64)。 */
static void pe_write_us(uint64_t pml4, uint64_t struct_va,
                        uint64_t buf_va, const char *src,
                        size_t max_chars) {
    size_t n = 0;
    while (src[n] != '\0' && n < max_chars) {
        n++;
    }
    uint16_t len16 = (uint16_t)(n * 2);
    uint16_t max16 = (uint16_t)(n * 2 + 2);
    guest_copy_in(pml4, struct_va, (const uint8_t *)&len16, 2);
    guest_copy_in(pml4, struct_va + 2, (const uint8_t *)&max16,
                  2);
    guest_copy_in(pml4, struct_va + 8, (const uint8_t *)&buf_va,
                  8);
    for (size_t i = 0; i < n; i++) {
        uint16_t ch = (uint16_t)(uint8_t)src[i];
        guest_copy_in(pml4, buf_va + i * 2,
                      (const uint8_t *)&ch, 2);
    }
}

static uint64_t pe_unix_time(void) {
    prism_rtc_time t;
    if (rtc_read(&t) != 0) {
        return 0;
    }
    return (uint64_t)rtc_to_unix(&t);
}

static void pe_sleep_ms(uint32_t ms) {
    /* 概算のビジーウェイト (Sleep のための実用上の待ち)。
     * 秒単位は RTC で待ち、端数は pause ループで待つ。 */
    while (ms >= 1000) {
        uint32_t start = pe_tick_ms();
        while (pe_tick_ms() - start < 1000) {
            __asm__ volatile("pause");
        }
        ms -= 1000;
    }
    for (uint32_t i = 0; i < ms * 200000u; i++) {
        __asm__ volatile("pause");
    }
}

/* ---- GUI ゲストの入力 (ランナーがポーリングする) ---- */

static int g_pe_interrupted;

/* キーボード/マウスを 1 回見て、あれば pe_gui_push_input
 * へ 1 件渡す。渡したら 1。Ctrl+C は割り込みとして記録
 * する (待ちで固まったゲストをシェルから止める手段)。
 * キーはイベント列 (押下/解放) から取る。押下は文字
 * バッファにも入っているので、対で 1 文字捨ててシェル
 * 側へ漏らさない。解放が無いシリアル入力は押下だけ
 * 渡す (従来どおりフォールバック)。 */
static int pe_poll_input_once(void) {
    int c = -1;
    int up = 0;
    int ev_code = 0, ev_up = 0;
    if (keyboard_poll_key_event(&ev_code, &ev_up)) {
        c = ev_code;
        up = ev_up;
        if (!up) {
            keyboard_discard_char();
        }
    } else {
        c = serial_try_read_char();
    }
    if (c >= 0) {
        if (!up &&
            (c == 0x03 ||
             c == PRISM_KEY_CTRL_LETTER_BASE + ('c' - 'a'))) {
            g_pe_interrupted = 1;
            return 1;
        }
        pe_input_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.kind = PE_IN_KEY;
        ev.up = (uint32_t)up;
        if (c >= PRISM_KEY_F1 && c <= PRISM_KEY_F12) {
            ev.vk = 0x70 + (uint32_t)(c - PRISM_KEY_F1);
        } else if (c == PRISM_KEY_UP) {
            ev.vk = 0x26;
        } else if (c == PRISM_KEY_DOWN) {
            ev.vk = 0x28;
        } else if (c == PRISM_KEY_RIGHT) {
            ev.vk = 0x27;
        } else if (c == PRISM_KEY_LEFT) {
            ev.vk = 0x25;
        } else if (c == '\n' || c == '\r') {
            ev.vk = 0x0D;
            ev.ch = '\r';
        } else if (c == '\b') {
            ev.vk = 0x08;
            ev.ch = 0x08;
        } else if (c == 0x1B) {
            ev.vk = 0x1B;
        } else if (c == '\t') {
            ev.vk = 0x09;
            ev.ch = '\t';
        } else if (c >= PRISM_KEY_ALT_LETTER_BASE &&
                   c < PRISM_KEY_ALT_LETTER_BASE + 26) {
            /* Alt+英字 (段階 13): vk は英字、ch は小文字、
             * alt フラグで区別する (メニューのニーモニック
             * 用。PS/2 でのみ現れる)。 */
            ev.vk = (uint32_t)('A' + (c - PRISM_KEY_ALT_LETTER_BASE));
            ev.ch = (uint32_t)('a' + (c - PRISM_KEY_ALT_LETTER_BASE));
            ev.alt = 1;
        } else if (c >= PRISM_KEY_ALT_DIGIT_BASE &&
                   c < PRISM_KEY_ALT_DIGIT_BASE + 10) {
            /* Alt+数字 (段階 13)。 */
            ev.vk = (uint32_t)('0' + (c - PRISM_KEY_ALT_DIGIT_BASE));
            ev.ch = (uint32_t)('0' + (c - PRISM_KEY_ALT_DIGIT_BASE));
            ev.alt = 1;
        } else if (c == PRISM_KEY_SHIFT_TAB) {
            /* Shift+Tab (段階 10): vk は Tab と同じで、
             * shift フラグで区別する。 */
            ev.vk = 0x09;
            ev.ch = '\t';
            ev.shift = 1;
        } else if (c == PRISM_KEY_HOME) {
            ev.vk = 0x24;
        } else if (c == PRISM_KEY_END) {
            ev.vk = 0x23;
        } else if (c == PRISM_KEY_SHIFT_UP ||
                   c == PRISM_KEY_SHIFT_DOWN ||
                   c == PRISM_KEY_SHIFT_RIGHT ||
                   c == PRISM_KEY_SHIFT_LEFT ||
                   c == PRISM_KEY_SHIFT_HOME ||
                   c == PRISM_KEY_SHIFT_END) {
            /* Shift 付き方向キー (段階 11): vk は素の
             * 方向キーと同じで、shift フラグで区別する
             * (編集コントロールの選択拡張に使う)。 */
            ev.vk = (c == PRISM_KEY_SHIFT_UP) ? 0x26
                  : (c == PRISM_KEY_SHIFT_DOWN) ? 0x28
                  : (c == PRISM_KEY_SHIFT_RIGHT) ? 0x27
                  : (c == PRISM_KEY_SHIFT_LEFT) ? 0x25
                  : (c == PRISM_KEY_SHIFT_HOME) ? 0x24
                  : 0x23;
            ev.shift = 1;
        } else {
            ev.ch = (uint32_t)(uint8_t)c;
            ev.vk = (c >= 'a' && c <= 'z')
                        ? (uint32_t)(c - 'a' + 'A')
                        : (uint32_t)(uint8_t)c;
        }
        pe_gui_push_input(&ev);
        return 1;
    }
    int dx, dy, buttons;
    if (mouse_poll(&dx, &dy, &buttons)) {
        (void)dx;
        (void)dy;
        if (g_win_drawn) {
            int mx, my;
            mouse_position(&mx, &my);
            pe_input_event ev;
            memset(&ev, 0, sizeof(ev));
            ev.kind = PE_IN_MOUSE;
            ev.x = mx - (int)(g_win_x + GUEST_WIN_PAD);
            ev.y = my - (int)(g_win_y + GUEST_WIN_TITLE);
            ev.buttons = (uint32_t)buttons;
            pe_gui_push_input(&ev);
            return 1;
        }
    }
    return 0;
}

/* yield で退避した文脈のスタック (WndProc の入れ子用)。
 * ゲストの実行は直列なので静的に持つ。 */
#define PE_FRAME_DEPTH 5
static uint64_t g_pe_frames[PE_FRAME_DEPTH][20];
static int g_pe_fdepth;

/* ---- ゲスト窓の上のソフトウェアカーソル ----
 *
 * デスクトップのカーソルはメインループが描くが、PE
 * ゲストの実行中はそのループが止まっているため、ゲスト
 * 窓の範囲だけランナーが自前で描く。形状はゲストの
 * SetCursor が決める (pe_gui_cursor_shape)。描画先は
 * fb のシャドウで、下にあったピクセルは箱ごと保存して
 * 戻す。ゲストが走る区間の前では消し、止まったら出し
 * 直す (ゲストの描画と競合しないための古典的な流儀)。 */
#define PE_CUR_BOX_W 16
#define PE_CUR_BOX_H 18
static const char *const PE_CUR_ARROW[PE_CUR_BOX_H] = {
    "X               ", "XX              ", "X.X             ",
    "X..X            ", "X...X           ", "X....X          ",
    "X.....X         ", "X......X        ", "X.......X       ",
    "X....X          ", "X.X..X          ", "X..X..X         ",
    "X...X..X        ", "X....X..X       ", "X.....XX        ",
    "X               ", "                ", "                ",
};
static const char *const PE_CUR_IBEAM[PE_CUR_BOX_H] = {
    "     XXXXX      ", "       X        ", "       X        ",
    "       X        ", "       X        ", "       X        ",
    "       X        ", "       X        ", "       X        ",
    "       X        ", "       X        ", "       X        ",
    "       X        ", "       X        ", "       X        ",
    "       X        ", "     XXXXX      ", "                ",
};
static const char *const PE_CUR_CROSS[PE_CUR_BOX_H] = {
    "       X        ", "       X        ", "       X        ",
    "       X        ", "       X        ", "       X        ",
    "       X        ", "   XXXXXXXX     ", "       X        ",
    "       X        ", "       X        ", "       X        ",
    "       X        ", "       X        ", "       X        ",
    "       X        ", "                ", "                ",
};
static const char *const PE_CUR_WAIT[PE_CUR_BOX_H] = {
    "   XXXXXXXXX    ", "    X.....X     ", "    X.....X     ",
    "     X...X      ", "      X.X       ", "       X        ",
    "      X.X       ", "     X...X      ", "    X.....X     ",
    "    X.......X   ", "   XXXXXXXXX    ", "                ",
    "                ", "                ", "                ",
    "                ", "                ", "                ",
};

static int g_cur_shown;
static int g_cur_bx, g_cur_by; /* 保存した箱の左上 (画面座標) */
static uint32_t g_cur_save[PE_CUR_BOX_H][PE_CUR_BOX_W];

static const char *const *pe_cur_rows(int shape) {
    switch (shape) {
    case 1: return PE_CUR_IBEAM;
    case 2: return PE_CUR_WAIT;
    case 3: return PE_CUR_CROSS;
    default: return PE_CUR_ARROW;
    }
}

/* 形状ごとのホットスポット (箱の中の位置)。 */
static void pe_cur_hotspot(int shape, int *hx, int *hy) {
    switch (shape) {
    case 1: *hx = 7; *hy = 8; return;  /* I ビーム中央 */
    case 2: *hx = 7; *hy = 5; return;  /* 砂時計中央 */
    case 3: *hx = 7; *hy = 7; return;  /* 十字中央 */
    default: *hx = 0; *hy = 0; return; /* 矢印の先端 */
    }
}

static void pe_cursor_hide(void) {
    if (!g_cur_shown) {
        return;
    }
    g_cur_shown = 0;
    if (!fb_ready()) {
        return;
    }
    /* 復元はサーフェスへ (PE ゲスト時)。画面へは箱の
     * 矩形だけを出す。全体 flush は、待ち時間中に
     * デスクトップ側がシャドウへ描いた内容まで画面へ
     * 出してゲスト窓を覆ってしまうため使わない。 */
    pe_surf_begin();
    for (int row = 0; row < PE_CUR_BOX_H; row++) {
        for (int col = 0; col < PE_CUR_BOX_W; col++) {
            fb_put_pixel((uint64_t)(g_cur_bx + col),
                         (uint64_t)(g_cur_by + row),
                         g_cur_save[row][col]);
        }
    }
    pe_surf_end();
    uint64_t bx = (uint64_t)(g_cur_bx < 0 ? 0 : g_cur_bx);
    uint64_t by = (uint64_t)(g_cur_by < 0 ? 0 : g_cur_by);
    if (g_pe_surf_on) {
        pe_surf_present_rect(bx, by, (uint64_t)PE_CUR_BOX_W,
                             (uint64_t)PE_CUR_BOX_H);
    } else {
        fb_flush_region(bx, by, (uint64_t)PE_CUR_BOX_W,
                        (uint64_t)PE_CUR_BOX_H);
    }
}

static void pe_cursor_show(void) {
    if (g_cur_shown || !g_win_drawn || !fb_ready()) {
        return;
    }
    int shape = pe_gui_cursor_shape();
    if (shape < 0) {
        return; /* SetCursor(NULL): 隠したまま */
    }
    int mx, my;
    mouse_position(&mx, &my);
    uint64_t ow = COMPAT_FB_WIDTH + GUEST_WIN_PAD * 2;
    uint64_t oh = COMPAT_FB_HEIGHT + GUEST_WIN_TITLE +
                  GUEST_WIN_PAD;
    if (mx < (int)g_win_x || mx >= (int)(g_win_x + ow) ||
        my < (int)g_win_y || my >= (int)(g_win_y + oh)) {
        return; /* ゲスト窓の外は描かない */
    }
    int hx, hy;
    pe_cur_hotspot(shape, &hx, &hy);
    g_cur_bx = mx - hx;
    g_cur_by = my - hy;
    const char *const *rows = pe_cur_rows(shape);
    pe_surf_begin();
    for (int row = 0; row < PE_CUR_BOX_H; row++) {
        for (int col = 0; col < PE_CUR_BOX_W; col++) {
            g_cur_save[row][col] =
                fb_get_pixel_rgb((uint64_t)(g_cur_bx + col),
                                 (uint64_t)(g_cur_by + row));
        }
    }
    /* 影 (右下に 1px ずらした黒) → 本体 (白) の順で描く。 */
    for (int pass = 0; pass < 2; pass++) {
        uint32_t colour = pass == 0 ? 0x000000 : 0xFFFFFF;
        int off = pass == 0 ? 1 : 0;
        for (int row = 0; row < PE_CUR_BOX_H; row++) {
            for (int col = 0; col < PE_CUR_BOX_W; col++) {
                char ch = rows[row][col];
                if (ch == 'X' || (pass == 1 && ch == '.')) {
                    fb_put_pixel(
                        (uint64_t)(g_cur_bx + col + off),
                        (uint64_t)(g_cur_by + row + off),
                        pass == 1 && ch == '.' ? 0x000000
                                               : colour);
                }
            }
        }
    }
    pe_surf_end();
    g_cur_shown = 1;
    /* カーソルの矩形だけを画面へ出す (理由は hide 側と
     * 同じ)。 */
    uint64_t bx = (uint64_t)(g_cur_bx < 0 ? 0 : g_cur_bx);
    uint64_t by = (uint64_t)(g_cur_by < 0 ? 0 : g_cur_by);
    if (g_pe_surf_on) {
        pe_surf_present_rect(bx, by, (uint64_t)PE_CUR_BOX_W,
                             (uint64_t)PE_CUR_BOX_H);
    } else {
        fb_flush_region(bx, by, (uint64_t)PE_CUR_BOX_W,
                        (uint64_t)PE_CUR_BOX_H);
    }
}

/* 段階 C1: PE ゲスト実行中の GS ベース (TEB の VA)。
 * 0 のときは切り替えない。カーネル側は GS 相対のアドレ
 * ス指定を使わない (GDT のセレクタ設定のみ) ため、ゲスト
 * 実行中だけ TEB へ差し替えても、割り込みハンドラや
 * int $0x80 のディスパッチャは影響を受けない。区間を
 * 出るときに必ず元の値へ戻す。 */
static uint64_t g_pe_teb_va;

#define PE_MSR_GS_BASE 0xC0000101u

static uint64_t pe_rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static void pe_wrmsr(uint32_t msr, uint64_t v) {
    __asm__ volatile("wrmsr" : : "c"(msr),
                     "a"((uint32_t)v),
                     "d"((uint32_t)(v >> 32)));
}

/* CR4 の読み書き (段階 C2)。PE ゲストの区間では
 * OSFXSR / OSXMMEXCPT を立てる: 実コンパイラ製の
 * バイナリは SSE 命令 (pxor / movsd 等) を前提にして
 * おり、立てないと最初の SSE 命令で #UD になる
 * (crt-pe.exe の探査で実測)。カーネル自体は SSE を
 * 使わない (-mno-sse) ので、xmm の退避は要らない。 */
static uint64_t pe_rd_cr4(void) {
    uint64_t v;
    __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    return v;
}

static void pe_wr_cr4(uint64_t v) {
    __asm__ volatile("mov %0, %%cr4" : : "r"(v) : "memory");
}

#define PE_CR4_SSE_ON ((1ULL << 9) | (1ULL << 10))

/* ゲストを 1 区間だけ動かす (ウォッチドッグと active
 * フラグの付け外しをまとめる)。カーソルは区間の前で
 * 消し、終わったら出し直す。 */
static int pe_run_segment(uint64_t entry, uint64_t sp) {
    pe_cursor_hide();
    compat_guest_active = 1;
    sandbox_watchdog_start();
    uint64_t saved_gs = 0;
    if (g_pe_teb_va != 0) {
        saved_gs = pe_rdmsr(PE_MSR_GS_BASE);
        pe_wrmsr(PE_MSR_GS_BASE, g_pe_teb_va);
    }
    uint64_t saved_cr4 = pe_rd_cr4();
    pe_wr_cr4(saved_cr4 | PE_CR4_SSE_ON);
    int code = compat_call_entry(entry, sp);
    pe_wr_cr4(saved_cr4);
    if (g_pe_teb_va != 0) {
        pe_wrmsr(PE_MSR_GS_BASE, saved_gs);
    }
    sandbox_watchdog_stop();
    compat_guest_active = 0;
    pe_cursor_show();
    return code;
}

static int pe_resume_segment(const uint64_t *frame) {
    pe_cursor_hide();
    compat_guest_active = 1;
    sandbox_watchdog_start();
    uint64_t saved_gs = 0;
    if (g_pe_teb_va != 0) {
        saved_gs = pe_rdmsr(PE_MSR_GS_BASE);
        pe_wrmsr(PE_MSR_GS_BASE, g_pe_teb_va);
    }
    uint64_t saved_cr4 = pe_rd_cr4();
    pe_wr_cr4(saved_cr4 | PE_CR4_SSE_ON);
    int code = gui_resume_entry(frame);
    pe_wr_cr4(saved_cr4);
    if (g_pe_teb_va != 0) {
        pe_wrmsr(PE_MSR_GS_BASE, saved_gs);
    }
    sandbox_watchdog_stop();
    compat_guest_active = 0;
    pe_cursor_show();
    return code;
}

/* 段階 C4: ワーカースレッドの開始文脈を組み立てる。
 * スロット領域 (slot_base) に TEB / TLS 配列 / TLS
 * ブロック / スタックを用意し、開始ルーチンを
 * rcx = 引数で呼ぶフレームを wf に作る。戻り先は
 * スレッド戻りスタブ (COMPAT_SYS_THREAD_RET)。
 * 成功で 0、TEB の VA を *teb_out へ。 */
#define PE_THREAD_RET_OFF 0x40
typedef struct {
    int used;
    int loading; /* 循環参照の検出 */
    int registered;
    char name[PE_DLL_NAME_LEN];
    uint64_t base;
    uint64_t span; /* イメージ + スタブページ */
    const uint8_t *data;
    size_t len;
    int tls_present;
    uint32_t tls_total;
    int tls_slot;
    uint64_t tls_block_va; /* メインスレッド用 */
    uint32_t stub_count;
    pe_module_desc desc;
} rundll_rec;

#define RUNDLL_MAX (PE_MAX_MODULES - 1)
static rundll_rec g_recs[RUNDLL_MAX];
static int g_rec_count;
static pe_info g_dll_scratch;  /* 読み込み作業用 */
static pe_info g_dll_scratch2; /* エクスポート解決用 */
static char g_rundll_exe_dir[128];
static uint64_t g_rundll_pml4;
static uint64_t g_rundll_crt_va;
static uint64_t g_rundll_tlsarr_va;
static uint64_t g_rt_tls_next, g_rt_tls_end;
static uint64_t g_dll_cursor;
static int g_rundll_ranges_live;
static uint64_t g_span_exe_lo, g_span_exe_hi;
static uint64_t g_span_brk_lo, g_span_brk_hi;

/* SEH の捕捉先と武装印 (compat_run.h)。 */
compat_seh_ctx g_compat_seh_ctx;
volatile int compat_seh_armed;

static int pe_thread_build_start(
    uint64_t pml4, const pe_info *info, const uint8_t *data,
    size_t len, uint64_t slot_base, uint64_t low_size,
    uint64_t stack_size, uint64_t peb_va, uint64_t start_fn,
    uint64_t start_arg, int slot, uint64_t *wf,
    uint64_t *teb_out) {
    for (uint64_t p = 0; p < low_size; p += 4096) {
        if (sandbox_map_new(pml4, slot_base + p, 1, 0,
                            NULL) != 0) {
            return -1;
        }
    }
    uint64_t stack_phys = pmm_alloc_pages(stack_size / 4096);
    if (stack_phys == 0) {
        return -1;
    }
    for (uint64_t p = 0; p < stack_size; p += 4096) {
        if (sandbox_map(pml4, slot_base + low_size + p,
                        stack_phys + p, 1, 0) != 0) {
            return -1;
        }
    }
    uint64_t teb_va = slot_base;
    uint64_t tlsarr_va = slot_base + 0x1000;
    uint64_t tlsblk_va = slot_base + 0x2000;
    uint64_t stack_top = slot_base + low_size + stack_size;
    uint64_t stack_limit = slot_base + low_size;
    guest_copy_in(pml4, teb_va + 0x08,
                  (const uint8_t *)&stack_top, 8);
    guest_copy_in(pml4, teb_va + 0x10,
                  (const uint8_t *)&stack_limit, 8);
    guest_copy_in(pml4, teb_va + 0x30,
                  (const uint8_t *)&teb_va, 8);
    uint64_t one64 = 1;
    uint64_t tid64 = (uint64_t)(slot + 1);
    guest_copy_in(pml4, teb_va + 0x40, (const uint8_t *)&one64,
                  8);
    guest_copy_in(pml4, teb_va + 0x48, (const uint8_t *)&tid64,
                  8);
    guest_copy_in(pml4, teb_va + 0x58,
                  (const uint8_t *)&tlsarr_va, 8);
    guest_copy_in(pml4, teb_va + 0x60,
                  (const uint8_t *)&peb_va, 8);
    /* TLS ブロックはこのスレッド専用の複製 (C1 の
     * テンプレートから組み立てる)。 */
    if (info->tls_present) {
        uint32_t tls_total = pe_tls_total_size(info);
        if (tls_total > 0) {
            uint8_t *blk = kmalloc(tls_total);
            if (blk != NULL &&
                pe_tls_build_block(info, data, len, blk) == 0) {
                guest_copy_in(pml4, tlsblk_va, blk, tls_total);
            }
            if (blk != NULL) {
                kfree(blk);
            }
            guest_copy_in(pml4, tlsarr_va,
                          (const uint8_t *)&tlsblk_va, 8);
        }
    }
    /* 段階 C5: 起動時 DLL の TLS ブロックも複製する。
     * 相対配置はメインスレッドと同じ (ブロック領域
     * 先頭 + EXE の TLS ページ数 + 累積)。実行時に
     * 読み込まれた DLL の TLS はワーカーへは行き
     * 渡らない (pe.h に明記)。 */
    {
        uint64_t exe_pages =
            ((uint64_t)pe_tls_total_size(info) + 0xFFFULL) &
            ~0xFFFULL;
        uint64_t cum = 0;
        for (int i = 0; i < g_rec_count; i++) {
            rundll_rec *rec = &g_recs[i];
            if (!rec->used || !rec->tls_present ||
                rec->tls_total == 0) {
                continue;
            }
            uint64_t blk_va = tlsblk_va + exe_pages + cum;
            cum += ((uint64_t)rec->tls_total + 15) & ~15ULL;
            if (!rec->registered || rec->tls_slot < 0) {
                continue;
            }
            if (pe_parse(rec->data, rec->len,
                         &g_dll_scratch) != 0) {
                continue;
            }
            uint8_t *blk = kmalloc(rec->tls_total);
            if (blk != NULL) {
                if (pe_tls_build_block(&g_dll_scratch,
                                       rec->data, rec->len,
                                       blk) == 0) {
                    guest_copy_in(pml4, blk_va, blk,
                                  rec->tls_total);
                    guest_copy_in(
                        pml4,
                        tlsarr_va +
                            (uint64_t)rec->tls_slot * 8,
                        (const uint8_t *)&blk_va, 8);
                }
                kfree(blk);
            }
        }
    }
    memset(wf, 0, 20 * sizeof(uint64_t));
    wf[1] = start_arg;  /* rcx = 引数 */
    wf[15] = start_fn;  /* RIP */
    wf[16] = 0x43;      /* ユーザーコード */
    wf[17] = 0x202;     /* RFLAGS (IF=1) */
    wf[19] = 0x3B;      /* ユーザーデータ */
    /* 戻りアドレス + シャドウ領域 (0x20) の分を引く
     * (実コンパイラの関数は引数レジスタをホーム領域へ
     * 退避する)。 */
    uint64_t rsp = stack_top - 8 - 0x20;
    wf[18] = rsp;
    uint64_t retva = GUEST_STUB_VA + PE_THREAD_RET_OFF;
    if (guest_copy_in(pml4, rsp, (const uint8_t *)&retva, 8) !=
        0) {
        return -1;
    }
    *teb_out = teb_va;
    return 0;
}

/* ================================================================
 * 実ファイル DLL の読み込み (段階 C5)
 *
 * 同梱 DLL はアプリと同一フォルダからのみ読む
 * (ユーザー確定の設計判断)。読み込みはここ (配置・
 * 再配置・検証範囲の登録) と pe.c の登録簿
 * (モジュール登録・IAT のディスパッチ登録) に
 * 分かれる。起動時の読み込みは pe_set_context の
 * 前に配置だけ済ませ、登録と IAT 充填は文脈設定の
 * 直後にまとめて行う。実行時 (LoadLibrary) は
 * その場で全部行う。
 * ================================================================ */
static void rundll_desc_from(const pe_info *info,
                             pe_module_desc *d) {
    memset(d, 0, sizeof(*d));
    d->entry_rva = info->entry_rva;
    d->size_of_image = info->size_of_image;
    d->export_rva = info->export_rva;
    d->export_size = info->export_size;
    d->pdata_rva = info->pdata_rva;
    d->pdata_size = info->pdata_size;
    d->tls_present = info->tls_present;
    d->tls_index_rva = info->tls_index_rva;
    d->tls_callback_count = info->tls_callback_count;
    for (int i = 0; i < info->tls_callback_count &&
                    i < PE_MAX_TLS_CALLBACKS;
         i++) {
        d->tls_callbacks[i] = info->tls_callbacks[i];
    }
}

static int rundll_span_free(uint64_t lo, uint64_t hi) {
    if (lo < g_span_exe_hi && hi > g_span_exe_lo) {
        return 0;
    }
    if (lo < g_span_brk_hi && hi > g_span_brk_lo) {
        return 0;
    }
    for (int i = 0; i < g_rec_count; i++) {
        if (!g_recs[i].used) {
            continue;
        }
        uint64_t rlo = g_recs[i].base;
        uint64_t rhi = rlo + g_recs[i].span;
        if (lo < rhi && hi > rlo) {
            return 0;
        }
    }
    return 1;
}

static uint64_t rundll_pick_base(uint64_t preferred,
                                 uint64_t span) {
    if (preferred >= 0x10000 &&
        preferred + span < 0x00007E0000000000ULL &&
        rundll_span_free(preferred, preferred + span)) {
        return preferred;
    }
    uint64_t cur = g_dll_cursor;
    for (int tries = 0; tries < 65536; tries++) {
        if (cur + span >= 0x00007E0000000000ULL) {
            return 0;
        }
        if (rundll_span_free(cur, cur + span)) {
            g_dll_cursor = cur + span;
            return cur;
        }
        cur += 0x10000;
    }
    return 0;
}

/* イメージ (ヘッダ + セクション) を配置する。 */
static int rundll_map_image(uint64_t pml4,
                            const pe_info *info,
                            const uint8_t *data,
                            uint64_t base) {
    uint64_t hdr_end =
        (info->size_of_headers + 0xFFFULL) & ~0xFFFULL;
    for (uint64_t p = 0; p < hdr_end; p += 4096) {
        if (sandbox_map_new(pml4, base + p, 0, 0, NULL) != 0) {
            return -1;
        }
    }
    if (hdr_end > 0 &&
        guest_copy_in(pml4, base, data,
                      info->size_of_headers) != 0) {
        return -1;
    }
    for (int i = 0; i < info->section_count; i++) {
        const pe_section *s = &info->sections[i];
        uint64_t va = base + s->vaddr;
        uint64_t span = s->vsize > s->raw_size ? s->vsize
                                              : s->raw_size;
        uint64_t first = va & ~0xFFFULL;
        uint64_t last = (va + span + 0xFFFULL) & ~0xFFFULL;
        int writable = (s->chars & 0x80000000u) != 0;
        int executable = (s->chars & 0x20000000u) != 0;
        for (uint64_t p = first; p < last; p += 4096) {
            if (sandbox_map_new(pml4, p, writable, executable,
                                NULL) != 0) {
                return -1;
            }
        }
        if (s->raw_size > 0 &&
            guest_copy_in(pml4, va, data + s->raw_ptr,
                          s->raw_size) != 0) {
            return -1;
        }
    }
    return 0;
}

/* DIR64 再配置を適用する (EXE の従来処理と同じ)。 */
static int rundll_apply_relocs(uint64_t pml4,
                               const pe_info *info,
                               const uint8_t *data, size_t len,
                               uint64_t base, uint64_t bias) {
    if (bias == 0) {
        return 0;
    }
    if (info->reloc_rva == 0) {
        return -1;
    }
    uint32_t off = 0;
    if (pe_rva_to_offset(info, data, len, info->reloc_rva,
                         &off) != 0) {
        return -1;
    }
    uint32_t done = 0;
    while (done < info->reloc_size) {
        uint32_t page_rva, block_size;
        if (off + done + 8 > len) {
            return -1;
        }
        memcpy(&page_rva, data + off + done, 4);
        memcpy(&block_size, data + off + done + 4, 4);
        /* block_size は 32 ビットのため done + block_size
         * の加算は桁あふれする。差で比べ、ブロック全体が
         * ファイル内に収まることも見る (範囲外の読み取り
         * と無限ループを防ぐ)。 */
        if (block_size < 8 ||
            block_size > info->reloc_size - done ||
            (uint64_t)off + done + block_size > len) {
            return -1;
        }
        int entries = (int)(block_size - 8) / 2;
        for (int e = 0; e < entries; e++) {
            uint16_t ent;
            memcpy(&ent, data + off + done + 8 +
                           (size_t)e * 2,
                   2);
            if ((ent >> 12) == 10) { /* DIR64 */
                uint64_t va = base + page_rva + (ent & 0xFFF);
                uint64_t val;
                if (guest_copy_out(pml4, va, (uint8_t *)&val,
                                   8) != 0) {
                    return -1;
                }
                val += bias;
                if (guest_copy_in(pml4, va,
                                  (const uint8_t *)&val,
                                  8) != 0) {
                    return -1;
                }
            }
        }
        done += block_size;
    }
    return 0;
}

static int rundll_find(const char *base_name) {
    for (int i = 0; i < g_rec_count; i++) {
        if (g_recs[i].used) {
            /* 大文字小文字を無視して照合する。 */
            const char *a = g_recs[i].name;
            const char *b = base_name;
            int eq = 1;
            while (*a != '\0' && *b != '\0') {
                char ca = *a, cb = *b;
                if (ca >= 'a' && ca <= 'z') {
                    ca = (char)(ca - 'a' + 'A');
                }
                if (cb >= 'a' && cb <= 'z') {
                    cb = (char)(cb - 'a' + 'A');
                }
                if (ca != cb) {
                    eq = 0;
                    break;
                }
                a++;
                b++;
            }
            if (eq && *a == '\0' && *b == '\0') {
                return i;
            }
        }
    }
    return -1;
}

/* DLL を読み込んで配置する (登録と IAT は別)。
 * 戻り値: レコード添字、失敗は -1。 */
static int rundll_load_rec(uint64_t pml4,
                           const char *base_name, int depth) {
    int existing = rundll_find(base_name);
    if (existing >= 0) {
        return existing;
    }
    if (depth > 4 || g_rec_count >= RUNDLL_MAX) {
        return -1;
    }
    char path[192];
    size_t dl = strlen(g_rundll_exe_dir);
    size_t nl = strlen(base_name);
    if (dl + nl + 1 > sizeof(path)) {
        return -1;
    }
    memcpy(path, g_rundll_exe_dir, dl);
    memcpy(path + dl, base_name, nl + 1);
    size_t len = 0;
    const uint8_t *data =
        (const uint8_t *)vfs_read_ptr(path, &len);
    if (data == NULL) {
        serial_write("run: bundled DLL not found: ");
        serial_write_line(path);
        return -1;
    }
    pe_info *info = &g_dll_scratch;
    if (pe_parse(data, len, info) != 0 || !info->is_dll) {
        serial_write("run: bundled file is not a DLL: ");
        serial_write_line(path);
        return -1;
    }
    uint64_t span =
        ((uint64_t)info->size_of_image + 0xFFFULL) &
        ~0xFFFULL;
    span += 0x1000; /* ホストインポート用スタブページ */
    uint64_t base = rundll_pick_base(info->image_base, span);
    if (base == 0) {
        serial_write_line("run: no room for bundled DLL");
        return -1;
    }
    rundll_rec *rec = &g_recs[g_rec_count];
    memset(rec, 0, sizeof(*rec));
    rec->used = 1;
    rec->loading = 1;
    size_t nn = strlen(base_name);
    if (nn >= sizeof(rec->name)) {
        nn = sizeof(rec->name) - 1;
    }
    memcpy(rec->name, base_name, nn);
    rec->name[nn] = '\0';
    rec->base = base;
    rec->span = span;
    rec->data = data;
    rec->len = len;
    rec->tls_present = info->tls_present;
    rec->tls_total = pe_tls_total_size(info);
    rec->tls_slot = -1;
    rundll_desc_from(info, &rec->desc);
    g_rec_count++;
    int self = g_rec_count - 1;
    (void)self;
    /* 依存 (実ファイル DLL) の名前を先に集める
     * (再帰読み込みで scratch が上書きされるため、
     * インポート表を直接たどりながら再帰しない)。 */
    {
        char deps[RUNDLL_MAX][PE_DLL_NAME_LEN];
        int ndeps = 0;
        for (int i = 0; i < info->import_count; i++) {
            const pe_import *imp = &info->imports[i];
            if (pe_import_dll_is_host(imp->dll)) {
                continue;
            }
            if (pe_dll_name_ok(imp->dll) != 0) {
                serial_write("run: DLL ");
                serial_write(rec->name);
                serial_write(": bad dependency name ");
                serial_write_line(imp->dll);
                return -1;
            }
            int seen = 0;
            for (int j = 0; j < ndeps; j++) {
                if (strcmp(deps[j], imp->dll) == 0) {
                    seen = 1;
                    break;
                }
            }
            if (!seen) {
                if (ndeps >= RUNDLL_MAX) {
                    return -1;
                }
                size_t dn = strlen(imp->dll);
                if (dn >= PE_DLL_NAME_LEN) {
                    return -1;
                }
                memcpy(deps[ndeps], imp->dll, dn + 1);
                ndeps++;
            }
        }
        for (int j = 0; j < ndeps; j++) {
            if (rundll_load_rec(pml4, deps[j], depth + 1) <
                0) {
                serial_write("run: DLL ");
                serial_write(rec->name);
                serial_write(": cannot load dependency ");
                serial_write_line(deps[j]);
                return -1;
            }
        }
    }
    /* scratch は依存読み込みで上書きされているので、
     * 自分を解析し直してから配置する。ホスト
     * インポートの対応検査もここで行う。 */
    if (pe_parse(data, len, info) != 0) {
        return -1;
    }
    for (int i = 0; i < info->import_count; i++) {
        const pe_import *imp = &info->imports[i];
        if (pe_import_dll_is_host(imp->dll) &&
            !pe_import_supported(imp)) {
            serial_write("run: DLL ");
            serial_write(rec->name);
            serial_write(": unsupported import ");
            serial_write(imp->dll);
            serial_write("!");
            serial_write_line(imp->func);
            return -1;
        }
    }
    if (rundll_map_image(pml4, info, data, base) != 0) {
        return -1;
    }
    uint64_t stub_va = base + span - 0x1000;
    if (sandbox_map_new(pml4, stub_va, 0, 1, NULL) != 0) {
        return -1;
    }
    if (rundll_apply_relocs(pml4, info, data, len, base,
                            base - info->image_base) != 0) {
        serial_write("run: DLL relocation failed: ");
        serial_write_line(rec->name);
        return -1;
    }
    if (g_rundll_ranges_live) {
        compat_add_range(base, span);
    }
    rec->loading = 0;
    return self;
}

/* 登録 + IAT 充填 + TLS ブロック (メインスレッド)。
 * tls_block_va は呼び出し側が割り当てた置き場所
 * (TLS の無い DLL では無視)。失敗は -1。 */
static int rundll_fill_iat(uint64_t pml4, int ri,
                           uint64_t tls_block_va) {
    rundll_rec *rec = &g_recs[ri];
    pe_info *info = &g_dll_scratch;
    if (pe_parse(rec->data, rec->len, info) != 0) {
        return -1;
    }
    if (!rec->registered) {
        int slot = -1;
        if (pe_module_add_dll(rec->name, rec->base, rec->data,
                              rec->len, &rec->desc, &slot) < 0) {
            return -1;
        }
        rec->registered = 1;
        rec->tls_slot = slot;
    }
    uint64_t stub_page = rec->base + rec->span - 0x1000;
    for (int i = 0; i < info->import_count; i++) {
        const pe_import *imp = &info->imports[i];
        uint64_t iat_val = 0;
        if (pe_import_dll_is_host(imp->dll)) {
            if (pe_import_is_data(imp)) {
                iat_val = pe_data_import_va(
                    imp, g_rundll_crt_va);
                if (iat_val == 0) {
                    return -1;
                }
            } else {
                int gi = pe_host_import_intern(imp->dll,
                                               imp->func);
                if (gi < 0 || rec->stub_count >= 256) {
                    return -1;
                }
                uint32_t nr = 0x1000 + PE_MAX_IMPORTS +
                              PE_DYN_STUBS + (uint32_t)gi;
                uint8_t stub[16];
                memset(stub, 0, sizeof(stub));
                stub[0] = 0xB8;
                stub[1] = (uint8_t)(nr & 0xFF);
                stub[2] = (uint8_t)((nr >> 8) & 0xFF);
                stub[3] = (uint8_t)((nr >> 16) & 0xFF);
                stub[4] = (uint8_t)((nr >> 24) & 0xFF);
                stub[5] = 0xCD;
                stub[6] = 0x80;
                stub[7] = 0xC3;
                uint64_t sva =
                    stub_page + (uint64_t)rec->stub_count * 16;
                if (guest_copy_in(pml4, sva, stub,
                                  sizeof(stub)) != 0) {
                    return -1;
                }
                rec->stub_count++;
                iat_val = sva;
            }
        } else {
            int di = rundll_find(imp->dll);
            if (di < 0) {
                return -1;
            }
            rundll_rec *dep = &g_recs[di];
            pe_info *dinfo = &g_dll_scratch2;
            if (pe_parse(dep->data, dep->len, dinfo) != 0) {
                return -1;
            }
            uint32_t rva = 0;
            int er;
            if (imp->by_ordinal) {
                er = pe_export_find(dinfo, dep->data, dep->len,
                                    NULL, imp->ordinal, &rva);
            } else {
                er = pe_export_find(dinfo, dep->data, dep->len,
                                    imp->func, 0, &rva);
            }
            if (er != 0) {
                serial_write("run: DLL ");
                serial_write(rec->name);
                serial_write(": import not found in ");
                serial_write(dep->name);
                serial_write(": ");
                serial_write_line(imp->func);
                return -1;
            }
            iat_val = dep->base + rva;
        }
        if (guest_copy_in(pml4, rec->base + imp->iat_rva,
                          (const uint8_t *)&iat_val, 8) != 0) {
            return -1;
        }
    }
    if (rec->tls_present && rec->tls_slot >= 0 &&
        rec->tls_total > 0) {
        uint8_t *blk = kmalloc(rec->tls_total);
        if (blk == NULL) {
            return -1;
        }
        int ok = pe_tls_build_block(info, rec->data, rec->len,
                                    blk) == 0 &&
                 guest_copy_in(pml4, tls_block_va, blk,
                               rec->tls_total) == 0;
        kfree(blk);
        if (!ok) {
            return -1;
        }
        rec->tls_block_va = tls_block_va;
        uint32_t slot32 = (uint32_t)rec->tls_slot;
        if (guest_copy_in(pml4,
                          rec->base + info->tls_index_rva,
                          (const uint8_t *)&slot32, 4) != 0) {
            return -1;
        }
        if (guest_copy_in(pml4,
                          g_rundll_tlsarr_va +
                              (uint64_t)rec->tls_slot * 8,
                          (const uint8_t *)&tls_block_va,
                          8) != 0) {
            return -1;
        }
    }
    return 0;
}

/* 実行時 LoadLibrary の入口 (段階 C5)。成功は
 * ベース、失敗は 0。 */
static uint64_t rundll_load_runtime(const char *base_name) {
    int ri = rundll_load_rec(g_rundll_pml4, base_name, 0);
    if (ri < 0) {
        return 0;
    }
    rundll_rec *rec = &g_recs[ri];
    if (rec->registered) {
        return rec->base;
    }
    uint64_t block_va = 0;
    if (rec->tls_present && rec->tls_total > 0) {
        uint64_t need =
            ((uint64_t)rec->tls_total + 15) & ~15ULL;
        if (g_rt_tls_next + need > g_rt_tls_end) {
            serial_write_line(
                "run: runtime DLL TLS area exhausted");
            return 0;
        }
        block_va = g_rt_tls_next;
        g_rt_tls_next += need;
    }
    if (rundll_fill_iat(g_rundll_pml4, ri, block_va) != 0) {
        return 0;
    }
    return rec->base;
}

static int run_pe(const char *name, const uint8_t *data, size_t len,
                  const char *const *args, int nargs,
                  int *exit_code) {
    /* 段階 C1 で pe_info は約 150 KB になったため、カーネル
     * スタックには置かず静的領域に置く (PE ゲストの実行は
     * 直列なので競合しない)。 */
    static pe_info info;
    int rc = pe_parse(data, len, &info);
    if (rc != 0) {
        serial_write("run: ");
        serial_write(name);
        serial_write(": ");
        serial_write_line(pe_error(rc));
        return -2;
    }
    if (info.subsystem != 2 && info.subsystem != 3) {
        serial_write("run: ");
        serial_write(name);
        serial_write_line(
            ": unsupported PE subsystem (not console or GUI)");
        return -2;
    }
    /* 段階 C5: DLL 読み込み状態を初期化し、実行
     * ファイルのフォルダ (同梱 DLL の接頭辞) を求める。 */
    g_rec_count = 0;
    g_dll_cursor = 0x0000000100000000ULL;
    g_rt_tls_next = 0;
    g_rt_tls_end = 0;
    compat_seh_armed = 0;
    {
        size_t nn = strlen(name);
        size_t slash = 0;
        int has_slash = 0;
        for (size_t i = 0; i < nn; i++) {
            if (name[i] == '/') {
                slash = i + 1;
                has_slash = 1;
            }
        }
        if (has_slash && slash < sizeof(g_rundll_exe_dir)) {
            memcpy(g_rundll_exe_dir, name, slash);
            g_rundll_exe_dir[slash] = '\0';
        } else {
            g_rundll_exe_dir[0] = '\0';
        }
    }
    /* インポートの分類: ホスト DLL は対応表で判定
     * (従来どおり)。実ファイル DLL は同一フォルダ
     * からの読み込みを後段で試す。それ以外 (パス
     * 形式の名前など) は従来どおり可視に拒否する。 */
    for (int i = 0; i < info.import_count; i++) {
        if (pe_import_supported(&info.imports[i])) {
            continue;
        }
        if (!pe_import_dll_is_host(info.imports[i].dll) &&
            pe_dll_name_ok(info.imports[i].dll) == 0) {
            continue; /* 実ファイル DLL として後で読む */
        }
        serial_write("run: ");
        serial_write(name);
        serial_write(": unsupported import ");
        serial_write(info.imports[i].dll);
        serial_write("!");
        if (info.imports[i].by_ordinal) {
            serial_write("(ordinal)");
        } else {
            serial_write(info.imports[i].func);
        }
        serial_write_line("");
        return -2;
    }
    /* 載せる場所: 希望ベースが空いていればそこ、駄目なら
     * 0x400000 へ再配置する (再配置表が無ければ断る)。 */
    uint64_t load = info.image_base;
    uint64_t bias = 0;
    int collide = load < 0x10000 ||
                  load + info.size_of_image > WIN32_STUB_VA;
    if (collide) {
        load = GUEST_DYN_BASE;
        bias = load - info.image_base;
        if (info.reloc_rva == 0) {
            serial_write_line(
                "run: image base collides and no .reloc present");
            return -2;
        }
    }
    uint64_t pml4 = sandbox_create();
    if (pml4 == 0) {
        return -3;
    }
    compat_image img;
    img_init(&img);
    img.base = load;
    img.entry = load + info.entry_rva;
    int fail = 0;
    /* ヘッダ。 */
    uint64_t hdr_end =
        (info.size_of_headers + 0xFFFULL) & ~0xFFFULL;
    for (uint64_t p = 0; p < hdr_end && !fail; p += 4096) {
        fail = sandbox_map_new(pml4, load + p, 0, 0, NULL) != 0;
    }
    if (!fail && hdr_end > 0) {
        fail = guest_copy_in(pml4, load, data,
                             info.size_of_headers) != 0;
    }
    /* セクション。 */
    for (int i = 0; i < info.section_count && !fail; i++) {
        const pe_section *s = &info.sections[i];
        uint64_t va = load + s->vaddr;
        uint64_t span = s->vsize > s->raw_size ? s->vsize
                                               : s->raw_size;
        uint64_t first = va & ~0xFFFULL;
        uint64_t last = (va + span + 0xFFFULL) & ~0xFFFULL;
        int writable = (s->chars & 0x80000000u) != 0;
        int executable = (s->chars & 0x20000000u) != 0;
        for (uint64_t p = first; p < last && !fail; p += 4096) {
            fail = sandbox_map_new(pml4, p, writable, executable,
                                   NULL) != 0;
        }
        if (!fail && s->raw_size > 0) {
            fail = guest_copy_in(pml4, va, data + s->raw_ptr,
                                 s->raw_size) != 0;
        }
        if (!fail && img.seg_count < COMPAT_MAX_SEGMENTS) {
            int slot = img.seg_count++;
            img.seg_base[slot] = (uint8_t *)(uintptr_t)va;
            img.seg_vaddr[slot] = s->vaddr;
            img.seg_memsz[slot] = last - first;
        }
    }
    /* 再配置 (DIR64 のみ)。 */
    if (!fail && bias != 0) {
        uint32_t off = 0;
        if (pe_rva_to_offset(&info, data, len, info.reloc_rva,
                             &off) != 0) {
            fail = 1;
        }
        uint32_t done = 0;
        while (!fail && done < info.reloc_size) {
            uint32_t page_rva, block_size;
            if (off + done + 8 > len) {
                fail = 1;
                break;
            }
            memcpy(&page_rva, data + off + done, 4);
            memcpy(&block_size, data + off + done + 4, 4);
            /* block_size は 32 ビットのため done + block_size
             * の加算は桁あふれする。差で比べ、ブロック全体が
             * ファイル内に収まることも見る (範囲外の読み取り
             * と無限ループを防ぐ)。 */
            if (block_size < 8 ||
                block_size > info.reloc_size - done ||
                (uint64_t)off + done + block_size > len) {
                fail = 1;
                break;
            }
            int entries = (int)(block_size - 8) / 2;
            for (int e = 0; e < entries && !fail; e++) {
                uint16_t ent;
                memcpy(&ent, data + off + done + 8 +
                               (size_t)e * 2,
                       2);
                if ((ent >> 12) == 10) { /* DIR64 */
                    uint64_t va = load + page_rva +
                                  (ent & 0xFFF);
                    uint64_t val;
                    if (guest_copy_out(pml4, va,
                                       (uint8_t *)&val, 8) != 0) {
                        fail = 1;
                        break;
                    }
                    val += bias;
                    fail = guest_copy_in(pml4, va,
                                         (const uint8_t *)&val,
                                         8) != 0;
                }
            }
            done += block_size;
        }
    }
    /* 段階 C5: 同梱 DLL を EXE と同じサンドボックス
     * へ配置する (登録と IAT は文脈設定の後)。
     * DLL の TLS 合計は brk 予約に要るのでここで
     * 読み切る。 */
    g_span_exe_lo = load;
    g_span_exe_hi = load + info.size_of_image;
    {
        uint64_t brk_guess =
            (load + info.size_of_image + 0xFFFULL) &
            ~0xFFFULL;
        g_span_brk_lo = brk_guess;
        g_span_brk_hi = brk_guess + 0x3000 +
                        ((uint64_t)pe_tls_total_size(&info) +
                         0xFFFULL & ~0xFFFULL) +
                        0x100000 + 0x2000 + 0x4000 +
                        PE_CRT_DATA_SIZE + PE_HEAP_SIZE;
    }
    if (!fail) {
        /* EXE が参照する実ファイル DLL を集めて読む。 */
        char deps[RUNDLL_MAX][PE_DLL_NAME_LEN];
        int ndeps = 0;
        for (int i = 0; i < info.import_count && !fail; i++) {
            const pe_import *imp = &info.imports[i];
            if (pe_import_dll_is_host(imp->dll)) {
                continue;
            }
            int seen = 0;
            for (int j = 0; j < ndeps; j++) {
                if (strcmp(deps[j], imp->dll) == 0) {
                    seen = 1;
                    break;
                }
            }
            if (!seen) {
                if (ndeps >= RUNDLL_MAX ||
                    strlen(imp->dll) >= PE_DLL_NAME_LEN) {
                    fail = 1;
                    break;
                }
                strcpy(deps[ndeps], imp->dll);
                ndeps++;
            }
        }
        for (int j = 0; j < ndeps && !fail; j++) {
            if (rundll_load_rec(pml4, deps[j], 0) < 0) {
                serial_write("run: ");
                serial_write(name);
                serial_write(": cannot load bundled DLL ");
                serial_write_line(deps[j]);
                fail = 1;
            }
        }
    }
    uint64_t dll_tls_bytes = 0;
    for (int i = 0; i < g_rec_count; i++) {
        if (g_recs[i].used && g_recs[i].tls_present) {
            dll_tls_bytes +=
                ((uint64_t)g_recs[i].tls_total + 15) &
                ~15ULL;
        }
    }
    uint64_t dll_tls_pages =
        (dll_tls_bytes + 0xFFFULL) & ~0xFFFULL;
    /* brk 領域 (段階 C1): 先頭の数ページはローダーの
     * 構造体に使い、残り PE_HEAP_SIZE がゲストヒープ。
     *   +0x0000 PEB、+0x1000 TEB、+0x2000 TLS 配列、
     *   +0x2800 プロセスパラメータ、+0x3000 TLS ブロック
     * 段階 C5 で DLL の TLS ブロック、SEH 領域
     * (2 ページ)、実行時 DLL の TLS 予約 (16 KB) が
     * ヒープの前に増えた。末尾の 1 ページは CRT
     * データページ (段階 C2: ヒープ直前、
     * crtdata_va = ヒープ先頭 - 0x1000)。
     * (構造体の中身は compat_set_ranges の直前で埋める)。 */
    uint64_t brk_va =
        (load + info.size_of_image + 0xFFFULL) & ~0xFFFULL;
    uint32_t tls_total = pe_tls_total_size(&info);
    uint64_t tls_pages =
        ((uint64_t)tls_total + 0xFFFULL) & ~0xFFFULL;
    uint64_t loader_reserve =
        0x3000 + tls_pages + dll_tls_pages + 0x2000 +
        0x4000 + PE_CRT_DATA_SIZE;
    uint64_t crt_va = brk_va + loader_reserve - PE_CRT_DATA_SIZE;
    uint64_t brk_total = loader_reserve + PE_HEAP_SIZE;
    g_span_brk_lo = brk_va;
    g_span_brk_hi = brk_va + brk_total;
    uint64_t seh_arena_va =
        brk_va + 0x3000 + tls_pages + dll_tls_pages;
    uint64_t rt_tls_va = seh_arena_va + 0x2000;
    if (!fail && brk_va + brk_total > PE_DYN_STUB_VA) {
        serial_write_line("run: image collides with the stub area");
        fail = 1;
    }
    for (uint64_t p = 0; p < brk_total && !fail; p += 4096) {
        fail = sandbox_map_new(pml4, brk_va + p, 1, 0, NULL) != 0;
    }
    if (!fail) {
        img.brk_base =
            (uint8_t *)(uintptr_t)(brk_va + loader_reserve);
        img.brk_cur = brk_va + loader_reserve;
        img.brk_size = PE_HEAP_SIZE;
    }
    /* スタブページ 3 枚 (Win32 トランポリン + 終了
     * スタブ + 動的スタブ)。 */
    if (!fail) {
        fail = sandbox_map_new(pml4, WIN32_STUB_VA, 0, 1, NULL) != 0 ||
               sandbox_map_new(pml4, GUEST_STUB_VA, 0, 1, NULL) != 0 ||
               sandbox_map_new(pml4, PE_DYN_STUB_VA, 0, 1, NULL) != 0;
    }
    uint64_t cmdline_va = WIN32_STUB_VA + 2048;
    if (!fail) {
        for (int i = 0; i < info.import_count && !fail; i++) {
            uint8_t stub[16];
            uint32_t nr = 0x1000 + (uint32_t)i;
            memset(stub, 0, sizeof(stub));
            stub[0] = 0xB8; /* mov eax, nr */
            stub[1] = (uint8_t)(nr & 0xFF);
            stub[2] = (uint8_t)((nr >> 8) & 0xFF);
            stub[3] = (uint8_t)((nr >> 16) & 0xFF);
            stub[4] = (uint8_t)((nr >> 24) & 0xFF);
            stub[5] = 0xCD; /* int 0x80 */
            stub[6] = 0x80;
            stub[7] = 0xC3; /* ret */
            fail = guest_copy_in(pml4,
                                 WIN32_STUB_VA + (uint64_t)i * 16,
                                 stub, sizeof(stub)) != 0;
            uint64_t stub_va = WIN32_STUB_VA + (uint64_t)i * 16;
            if (!fail) {
                /* データインポート (段階 C2: msvcrt の
                 * _iob 等) はスタブではなく CRT データ
                 * ページ内の実体アドレスを IAT へ書く。
                 * 実ファイル DLL からのインポート
                 * (段階 C5) はエクスポートの実アドレス
                 * を書く。 */
                uint64_t iat_val = stub_va;
                if (!pe_import_dll_is_host(
                        info.imports[i].dll)) {
                    int di = rundll_find(info.imports[i].dll);
                    uint32_t rva = 0;
                    int er = -1;
                    if (di >= 0) {
                        rundll_rec *dep = &g_recs[di];
                        if (pe_parse(dep->data, dep->len,
                                     &g_dll_scratch2) == 0) {
                            if (info.imports[i].by_ordinal) {
                                er = pe_export_find(
                                    &g_dll_scratch2, dep->data,
                                    dep->len, NULL,
                                    info.imports[i].ordinal,
                                    &rva);
                            } else {
                                er = pe_export_find(
                                    &g_dll_scratch2, dep->data,
                                    dep->len,
                                    info.imports[i].func, 0,
                                    &rva);
                            }
                        }
                    }
                    if (er != 0) {
                        serial_write("run: ");
                        serial_write(name);
                        serial_write(": import not found: ");
                        serial_write(info.imports[i].dll);
                        serial_write("!");
                        serial_write_line(
                            info.imports[i].func);
                        fail = 1;
                    } else {
                        iat_val = g_recs[di].base + rva;
                    }
                } else if (pe_import_is_data(
                               &info.imports[i])) {
                    iat_val = pe_data_import_va(
                        &info.imports[i], crt_va);
                }
                if (!fail) {
                    fail = guest_copy_in(
                               pml4,
                               load + info.imports[i].iat_rva,
                               (const uint8_t *)&iat_val,
                               8) != 0;
                }
            }
        }
    }
    if (!fail) {
        static const uint8_t exit_stub[] = {
            0xB8, 0x00, 0x00, 0x00, 0x00, /* mov eax, 0 (exit) */
            0x31, 0xFF,                   /* xor edi, edi */
            0xCD, 0x80,                   /* int 0x80 */
            0xF4                          /* hlt */
        };
        fail = guest_copy_in(pml4, GUEST_STUB_VA, exit_stub,
                             sizeof(exit_stub)) != 0;
    }
    if (!fail) {
        /* スレッド開始ルーチンの戻り先スタブ (段階 C4):
         * 戻り値を r10 へ移して COMPAT_SYS_THREAD_RET
         * を呼ぶ。 */
        static const uint8_t thrret_stub[] = {
            0x49, 0x89, 0xC2, /* mov r10, rax */
            0xB8, COMPAT_SYS_THREAD_RET, 0x00, 0x00, 0x00,
            0xCD, 0x80, /* int 0x80 */
            0xF4        /* hlt */
        };
        fail = guest_copy_in(pml4,
                             GUEST_STUB_VA + PE_THREAD_RET_OFF,
                             thrret_stub, sizeof(thrret_stub)) != 0;
    }
    if (!fail) {
        /* WndProc の戻り先スタブ: 戻り値を r10 へ移して
         * COMPAT_SYS_WNDPROC_RET を呼ぶ。 */
        static const uint8_t wpret_stub[] = {
            0x49, 0x89, 0xC2, /* mov r10, rax */
            0xB8, COMPAT_SYS_WNDPROC_RET, 0x00, 0x00, 0x00,
            0xCD, 0x80,       /* int 0x80 */
            0xF4              /* hlt */
        };
        fail = guest_copy_in(pml4, PE_WNDPROC_RET_VA, wpret_stub,
                             sizeof(wpret_stub)) != 0;
    }
    if (!fail) {
        /* コマンドライン文字列 (名前 + 引数)。 */
        char cmd[1000];
        size_t cp = 0;
        const char *parts[17];
        parts[0] = name;
        int np = 1;
        for (int i = 0; i < nargs && np < 17; i++) {
            parts[np++] = args[i];
        }
        for (int i = 0; i < np; i++) {
            if (i > 0 && cp + 1 < sizeof(cmd)) {
                cmd[cp++] = ' ';
            }
            const char *s = parts[i];
            while (*s != '\0' && cp + 1 < sizeof(cmd)) {
                cmd[cp++] = *s++;
            }
        }
        cmd[cp] = '\0';
        fail = guest_copy_in(pml4, cmdline_va,
                             (const uint8_t *)cmd, cp + 1) != 0;
    }
    /* スタック。段階 C1: SizeOfStackReserve を読み、
     * 従来の 16 KB を下限、PE_STACK_RESERVE_MAX を上限に
     * 反映する。全量を読み込み時にコミットする (遅延
     * コミットやガードページは無い — pe.h に明記)。 */
    uint64_t stack_size = COMPAT_STACK_SIZE;
    if (info.size_of_stack_reserve > stack_size) {
        stack_size = info.size_of_stack_reserve;
    }
    stack_size = (stack_size + 0xFFFULL) & ~0xFFFULL;
    if (stack_size > PE_STACK_RESERVE_MAX) {
        stack_size = PE_STACK_RESERVE_MAX;
    }
    uint64_t stack_phys = 0;
    if (!fail) {
        stack_phys = pmm_alloc_pages(stack_size / 4096);
        if (stack_phys == 0) {
            fail = 1;
        }
    }
    for (uint64_t p = 0; p < stack_size && !fail; p += 4096) {
        fail = sandbox_map(pml4, GUEST_STACK_VA + p,
                           stack_phys + p, 1, 0) != 0;
    }
    /* WndProc 呼び出し用のディスパッチスタック。 */
    uint64_t dstack_phys = 0;
    if (!fail) {
        dstack_phys = pmm_alloc_pages(
            PE_DISPATCH_STACK_SIZE *
            PE_DISPATCH_STACK_DEPTH / 4096);
        if (dstack_phys == 0) {
            fail = 1;
        }
    }
    for (uint64_t p = 0;
         p < PE_DISPATCH_STACK_SIZE *
                 PE_DISPATCH_STACK_DEPTH &&
             !fail;
         p += 4096) {
        fail = sandbox_map(pml4, PE_DISPATCH_STACK_VA + p,
                           dstack_phys + p, 1, 0) != 0;
    }
    if (fail) {
        sandbox_destroy(pml4);
        serial_write_line("run: out of memory");
        return -3;
    }
    uint8_t *stack_alias =
        (uint8_t *)(uintptr_t)(stack_phys + g_hhdm_offset);
    /* 戻り先 = 終了スタブ (入口が ret したら exit する)。 */
    uint64_t stub_va = GUEST_STUB_VA;
    memcpy(stack_alias + stack_size - 8, &stub_va, 8);
    uint64_t sp_guest = GUEST_STACK_VA + stack_size - 8;
    compat_set_context(&g_kernel_io, &img, kmalloc, kfree);
    compat_set_ranges(&img, (const uint8_t *)(uintptr_t)GUEST_STACK_VA,
                      stack_size);
    /* WndProc の中ではスタック引数もローカル変数も
     * ディスパッチスタックの上にあるので、検証範囲に
     * 入れておく。 */
    compat_add_range(PE_DISPATCH_STACK_VA,
                     PE_DISPATCH_STACK_SIZE *
                         PE_DISPATCH_STACK_DEPTH);
    /* ローダーの構造体 (PEB / TEB / TLS) を埋める
     * (段階 C1)。ローダー予約ページも検証範囲に入れる。
     * ページは sandbox_map_new がゼロ初期化済みなので、
     * 0 でないフィールドだけ書く。 */
    compat_add_range(brk_va, loader_reserve);
    /* スレッドアリーナ (段階 C4): ワーカースレッド
     * ごとの領域を動的スタブページの下に取る (VA の
     * 予約だけで、物理ページはスレッド開始時に割り
     * 当てる)。スロット = TEB / TLS 配列 / TLS
     * ブロック + メインと同じサイズのスタック。 */
    uint64_t thr_low = 0x2000 + tls_pages + dll_tls_pages;
    uint64_t thr_stride = thr_low + stack_size;
    uint64_t thr_arena_size = thr_stride * PE_MAX_THREADS;
    uint64_t thr_arena_va = PE_DYN_STUB_VA - thr_arena_size;
    compat_add_range(thr_arena_va, thr_arena_size);
    /* 段階 C5: 起動時に読んだ DLL の範囲を検証範囲へ
     * (読み込み時点では set_ranges 前だったため)。 */
    g_rundll_ranges_live = 1;
    for (int i = 0; i < g_rec_count; i++) {
        if (g_recs[i].used) {
            compat_add_range(g_recs[i].base, g_recs[i].span);
        }
    }
    uint64_t thr_teb[PE_MAX_THREADS];
    memset(thr_teb, 0, sizeof(thr_teb));
    uint64_t peb_va = brk_va;
    uint64_t teb_va = brk_va + 0x1000;
    uint64_t tlsarr_va = brk_va + 0x2000;
    uint64_t params_va = brk_va + 0x2800;
    uint64_t tlsblk_va = brk_va + 0x3000;
    /* TLS: ブロックを組み立てて写し、_tls_index へ 0
     * (スロット 0) を書く。コールバックはエントリ直前の
     * 起動列 (段階 C2) で実際に呼ぶ。 */
    if (info.tls_present) {
        if (tls_total > 0) {
            uint8_t *blk = kmalloc(tls_total);
            if (blk != NULL &&
                pe_tls_build_block(&info, data, len, blk) == 0) {
                guest_copy_in(pml4, tlsblk_va, blk, tls_total);
            }
            if (blk != NULL) {
                kfree(blk);
            }
            guest_copy_in(pml4, tlsarr_va,
                          (const uint8_t *)&tlsblk_va, 8);
        }
        uint32_t zero32 = 0;
        guest_copy_in(pml4, load + info.tls_index_rva,
                      (const uint8_t *)&zero32, 4);
    }
    /* PEB: ImageBase、プロセスパラメータへの参照、
     * プロセスヒープ (ヒープ領域の先頭)。Ldr はこの層に
     * ローダーデータが無いため 0 のまま (pe.h に明記)。 */
    guest_copy_in(pml4, peb_va + 0x10, (const uint8_t *)&load, 8);
    guest_copy_in(pml4, peb_va + 0x20,
                  (const uint8_t *)&params_va, 8);
    uint64_t heap_va = brk_va + loader_reserve;
    guest_copy_in(pml4, peb_va + 0x30, (const uint8_t *)&heap_va,
                  8);
    /* プロセスパラメータの最小形: 長さと、ImagePathName
     * (+0x60) と CommandLine (+0x70) の UNICODE_STRING
     * だけ埋める。文字列本体はパラメータページの後ろに
     * 置く (コマンドラインはバッファの都合で 511 文字
     * まで。GetCommandLineA の完全な文字列とは別)。 */
    uint32_t params_len = 0x90;
    guest_copy_in(pml4, params_va, (const uint8_t *)&params_len,
                  4);
    guest_copy_in(pml4, params_va + 4,
                  (const uint8_t *)&params_len, 4);
    pe_write_us(pml4, params_va + 0x60, params_va + 0x200, name,
                127);
    {
        char pcmd[1000];
        size_t pp = 0;
        const char *pparts[17];
        pparts[0] = name;
        int pnp = 1;
        for (int i = 0; i < nargs && pnp < 17; i++) {
            pparts[pnp++] = args[i];
        }
        for (int i = 0; i < pnp; i++) {
            if (i > 0 && pp + 1 < sizeof(pcmd)) {
                pcmd[pp++] = ' ';
            }
            const char *s = pparts[i];
            while (*s != '\0' && pp + 1 < sizeof(pcmd)) {
                pcmd[pp++] = *s++;
            }
        }
        pcmd[pp] = '\0';
        pe_write_us(pml4, params_va + 0x70, params_va + 0x400,
                    pcmd, 511);
    }
    /* TEB: スタック範囲、Self (+0x30)、ClientId (プロセス
     * 1 / スレッド 1)、TLS 配列 (+0x58)、PEB への参照
     * (+0x60)。先頭の例外リストは SEH 未対応のため 0。 */
    uint64_t stack_base = GUEST_STACK_VA + stack_size;
    guest_copy_in(pml4, teb_va + 0x08,
                  (const uint8_t *)&stack_base, 8);
    uint64_t stack_limit = GUEST_STACK_VA;
    guest_copy_in(pml4, teb_va + 0x10,
                  (const uint8_t *)&stack_limit, 8);
    guest_copy_in(pml4, teb_va + 0x30, (const uint8_t *)&teb_va,
                  8);
    uint64_t one64 = 1;
    guest_copy_in(pml4, teb_va + 0x40, (const uint8_t *)&one64, 8);
    guest_copy_in(pml4, teb_va + 0x48, (const uint8_t *)&one64, 8);
    guest_copy_in(pml4, teb_va + 0x58,
                  (const uint8_t *)&tlsarr_va, 8);
    guest_copy_in(pml4, teb_va + 0x60, (const uint8_t *)&peb_va,
                  8);
    g_pe_teb_va = teb_va;
    thr_teb[0] = teb_va;
    compat_reset_state();
    compat_ext_reset();
    pe_io pio;
    pio.io = &g_kernel_io;
    pio.sleep_ms = pe_sleep_ms;
    pio.tick_ms = pe_tick_ms;
    pio.cmdline_va = cmdline_va;
    pio.image_name = name;
    pio.unix_time = pe_unix_time;
    pio.guest_write = pe_guest_mem_write;
    pio.guest_read = pe_guest_mem_read;
    pio.dyn_stub_va = PE_DYN_STUB_VA;
    pio.seh_arena_va = seh_arena_va;
    pio.exe_dir = g_rundll_exe_dir;
    pe_set_context(&info, &pio, &img);
    /* 段階 C5: モジュール登録 (EXE + 起動時 DLL) と
     * DLL の IAT / TLS を仕上げる。 */
    g_rundll_pml4 = pml4;
    g_rundll_crt_va = crt_va;
    g_rundll_tlsarr_va = tlsarr_va;
    g_rt_tls_next = rt_tls_va;
    g_rt_tls_end = rt_tls_va + 0x4000;
    {
        pe_module_desc edesc;
        rundll_desc_from(&info, &edesc);
        pe_module_add_exe(name, load, data, len, &edesc);
        uint64_t cum = 0;
        int reg_fail = 0;
        for (int i = 0; i < g_rec_count && !reg_fail; i++) {
            if (!g_recs[i].used) {
                continue;
            }
            uint64_t block_va = 0;
            if (g_recs[i].tls_present &&
                g_recs[i].tls_total > 0) {
                block_va = brk_va + 0x3000 + tls_pages + cum;
                cum += ((uint64_t)g_recs[i].tls_total + 15) &
                       ~15ULL;
            }
            if (rundll_fill_iat(pml4, i, block_va) != 0) {
                serial_write("run: ");
                serial_write(name);
                serial_write(
                    ": bundled DLL setup failed: ");
                serial_write_line(g_recs[i].name);
                reg_fail = 1;
            }
        }
        if (reg_fail) {
            pe_clear_context();
            compat_guest_cr3 = 0;
            sandbox_destroy(pml4);
            return -2;
        }
    }
    compat_seh_armed = 1;
    /* CRT データページ (段階 C2) を組み立てて写す:
     * _fmode / _environ / _iob 等の実体。 */
    {
        uint8_t *page = kmalloc(PE_CRT_DATA_SIZE);
        if (page != NULL) {
            pe_crt_data_init(page, crt_va, name);
            guest_copy_in(pml4, crt_va, page,
                          PE_CRT_DATA_SIZE);
            kfree(page);
        }
    }
    compat_guest_cr3 = pml4;
    g_pe_interrupted = 0;
    g_pe_fdepth = 0;
    g_cur_shown = 0;
    /* キーイベント列の残り (シェル操作中の分) は捨てる。 */
    keyboard_flush_key_events();
    /* PE ゲスト専用サーフェスを確保する (画面と同寸法)。
     * 確保できなければ従来の直接描画に落ちる。 */
    g_pe_surf_on = 0;
    g_pe_surf = NULL;
    if (fb_ready()) {
        uint64_t bytes = fb_width() * fb_height() * 4;
        g_pe_surf_pages = (bytes + 4095) / 4096;
        g_pe_surf_phys = pmm_alloc_pages(g_pe_surf_pages);
        if (g_pe_surf_phys != 0) {
            g_pe_surf = (uint8_t *)(uintptr_t)(
                g_pe_surf_phys + g_hhdm_offset);
            g_pe_surf_pitch = fb_width() * 4;
            memset(g_pe_surf, 0, (size_t)(g_pe_surf_pages * 4096));
            g_pe_surf_on = 1;
        }
    }
    /* 起動列 (段階 C2): TLS コールバックをエントリ前に
     * 本物のスタックで呼ぶ。戻り先は WndProc と同じ
     * スタブで、戻ると pe.c が PE_GUI_Y_STARTUP_RET を
     * 立てるので、続きは yield ループ側で取る。
     * コールバックが例外で死ねば区間は異常終了コードで
     * 戻り、ループに入らず封じ込められる。 */
    uint64_t sfn = 0;
    uint64_t sargs[4] = {0, 0, 0, 0};
    int code;
    if (pe_startup_next(&sfn, sargs)) {
        uint64_t wf[20];
        memset(wf, 0, sizeof(wf));
        wf[1] = sargs[0]; /* rcx = hModule */
        wf[2] = sargs[1]; /* rdx = DLL_PROCESS_ATTACH */
        wf[7] = sargs[2]; /* r8 = reserved */
        wf[15] = sfn;     /* RIP */
        wf[16] = 0x43;    /* ユーザーコード */
        wf[17] = 0x202;   /* RFLAGS (IF=1) */
        wf[19] = 0x3B;    /* ユーザーデータ */
        wf[18] = sp_guest - 8; /* RSP (戻り先の置き場) */
        uint64_t retva = PE_WNDPROC_RET_VA;
        if (guest_copy_in(pml4, sp_guest - 8,
                          (const uint8_t *)&retva, 8) != 0) {
            code = COMPAT_KILL_FAULT;
        } else {
            code = pe_resume_segment(wf);
        }
    } else {
        code = pe_run_segment(img.entry, sp_guest);
    }
    /* GUI の yield ループ: WndProc 呼び出し (CALL)、その
     * 完了 (RET)、GetMessage の入力待ち (WAIT) を処理して
     * ゲストを再開する。コンソールゲストは yield しない
     * ので、このループには入らない。 */
    /* モーダル待ち (WAIT / POPUPMENU) の再開フレームの
     * 保存 (段階 15): 待ちの途中でオーナードローの
     * コールバック連鎖が割り込むと、gui_saved_frame は
     * 最後のコールバックのゲートフレームに上書きされる。
     * 待ちが完了するときに再開すべきは、待ちに入った
     * 本人のゲートフレームなので、最初の入場時に
     * ここへ写しておき、完了まで差し替えない。 */
    uint64_t modal_frame[20];
    int modal_valid = 0;
    int modal_for = 0;
    /* 段階 C5: DLL サービスと SEH の API 起点配送で
     * 止まっている文脈の保存。 */
    uint64_t dllsvc_frame[20];
    int dllsvc_frame_saved = 0;
    int dllsvc_fdepth_mark = 0;
    uint64_t seh_api_frame[20];
    int seh_api_saved = 0;
    int seh_mark_fdepth = 0;
    /* 段階 C4: 全スレッド終了 (ALL_DONE) の受け皿。 */
    int thr_all_done = 0;
    int thr_exit_code = 0;
    while ((code == COMPAT_YIELD ||
            code == COMPAT_SEH_FAULT) &&
           !compat_exit_pending && !g_pe_interrupted) {
        /* 段階 C5: 捕捉されたフォルトは SEH 配送へ。 */
        if (code == COMPAT_SEH_FAULT) {
            pe_seh_fault f;
            memset(&f, 0, sizeof(f));
            for (int i = 0; i < 20; i++) {
                f.regs[i] = g_compat_seh_ctx.regs[i];
            }
            f.vector = g_compat_seh_ctx.vector;
            f.error_code = g_compat_seh_ctx.error_code;
            f.cr2 = g_compat_seh_ctx.cr2;
            seh_mark_fdepth = g_pe_fdepth;
            if (pe_seh_fault_begin(&f) != 0) {
                code = COMPAT_KILL_FAULT;
                break;
            }
            code = COMPAT_YIELD;
        }
        /* スレッドの保留は GUI の保留より先に処理する
         * (pe.h の契約)。 */
        if (pe_thread_pending() != PE_THR_NONE) {
            pe_thread_note_yield(gui_saved_frame);
            int thr_handled = 0;
            while (!thr_handled) {
                if (g_pe_interrupted) {
                    code = COMPAT_KILL_WATCHDOG;
                    thr_handled = 1;
                    break;
                }
                pe_thread_pick_result pk;
                int pk_kind = pe_thread_pick(&pk);
                if (pk_kind == PE_THR_PICK_RESUME) {
                    g_pe_teb_va = thr_teb[pk.slot];
                    code = pe_resume_segment(pk.frame);
                    thr_handled = 1;
                } else if (pk_kind == PE_THR_PICK_START) {
                    uint64_t wf[20];
                    uint64_t new_teb = 0;
                    uint64_t slot_base = thr_arena_va +
                        thr_stride * (uint64_t)pk.slot;
                    if (pe_thread_build_start(
                            pml4, &info, data, len, slot_base,
                            thr_low, stack_size, peb_va,
                            pk.start_fn, pk.start_arg, pk.slot,
                            wf, &new_teb) != 0) {
                        code = COMPAT_KILL_FAULT;
                        thr_handled = 1;
                        break;
                    }
                    thr_teb[pk.slot] = new_teb;
                    g_pe_teb_va = new_teb;
                    code = pe_resume_segment(wf);
                    thr_handled = 1;
                } else if (pk_kind == PE_THR_PICK_SLEEP) {
                    pe_sleep_ms(pk.sleep_ms);
                } else if (pk_kind == PE_THR_PICK_DEADLOCK) {
                    serial_write("run: ");
                    serial_write(name);
                    serial_write_line(
                        ": guest killed (thread deadlock, "
                        "sandbox)");
                    code = COMPAT_KILL_WATCHDOG;
                    thr_handled = 1;
                } else { /* PE_THR_PICK_ALL_DONE */
                    thr_all_done = 1;
                    thr_exit_code = pk.exit_code;
                    code = 0;
                    thr_handled = 1;
                }
            }
            if (thr_all_done) {
                break;
            }
            continue;
        }
        uint64_t frame[20];
        memcpy(frame, gui_saved_frame, sizeof(frame));
        int pend = pe_gui_pending();
        if (modal_valid && pend == modal_for) {
            memcpy(frame, modal_frame, sizeof(frame));
        }
        if (pend == PE_GUI_Y_CALL ||
            pend == PE_GUI_Y_CALL_AGAIN) {
            /* 連鎖がモーダル待ちへ戻る場合 (例:
             * TrackPopupMenu の測定連鎖) は、連鎖の
             * yield に上書きされる前に、待ち本人の
             * ゲートフレームを保存しておく。 */
            int chain_modal = pe_gui_chain_modal();
            if (chain_modal != 0 && !modal_valid) {
                memcpy(modal_frame, gui_saved_frame,
                       sizeof(modal_frame));
                modal_valid = 1;
                modal_for = chain_modal;
            }
            if (pend == PE_GUI_Y_CALL) {
                if (g_pe_fdepth >= PE_FRAME_DEPTH) {
                    code = COMPAT_KILL_FAULT;
                    break;
                }
                memcpy(g_pe_frames[g_pe_fdepth], frame,
                       sizeof(frame));
                g_pe_fdepth++;
            }
            uint64_t wndproc, wargs[4];
            pe_gui_call(&wndproc, wargs);
            pe_gui_clear_pending();
            uint64_t wf[20];
            memset(wf, 0, sizeof(wf));
            wf[1] = wargs[0];  /* rcx = hwnd */
            wf[2] = wargs[1];  /* rdx = message */
            wf[7] = wargs[2];  /* r8 = wParam */
            wf[8] = wargs[3];  /* r9 = lParam */
            wf[15] = wndproc;  /* RIP */
            wf[16] = 0x43;     /* ユーザーコード */
            wf[17] = 0x202;    /* RFLAGS (IF=1) */
            wf[19] = 0x3B;     /* ユーザーデータ */
            /* コールバックの深さごとに別の領域を
             * 使う: この呼び出しは pe.c のコール
             * スタックで (深さ - 1) 番目に当たる。
             * 深さ 0 は従来と同じ一番上の領域。 */
            int cdepth = pe_gui_call_depth() - 1;
            if (cdepth < 0) {
                cdepth = 0;
            }
            if (cdepth >= PE_DISPATCH_STACK_DEPTH) {
                code = COMPAT_KILL_FAULT;
                break;
            }
            uint64_t dsp = PE_DISPATCH_STACK_TOP(cdepth);
            wf[18] = dsp; /* RSP: 戻りアドレスの置き場 */
            uint64_t retva = PE_WNDPROC_RET_VA;
            if (guest_copy_in(pml4, dsp,
                              (const uint8_t *)&retva, 8) != 0) {
                code = COMPAT_KILL_FAULT;
                break;
            }
            code = pe_resume_segment(wf);
        } else if (pend == PE_GUI_Y_RET) {
            if (dllsvc_frame_saved &&
                g_pe_fdepth == dllsvc_fdepth_mark) {
                /* 段階 C5: DLL サービスの完了。 */
                memcpy(frame, dllsvc_frame, sizeof(frame));
                dllsvc_frame_saved = 0;
                frame[0] = pe_gui_final_result();
                pe_gui_clear_pending();
                code = pe_resume_segment(frame);
            } else if (seh_api_saved &&
                       g_pe_fdepth == seh_mark_fdepth) {
                /* 段階 C5: RaiseException の処理継続。 */
                memcpy(frame, seh_api_frame, sizeof(frame));
                seh_api_saved = 0;
                frame[0] = pe_gui_final_result();
                pe_gui_clear_pending();
                code = pe_resume_segment(frame);
            } else if (g_pe_fdepth <= 0) {
                code = COMPAT_KILL_FAULT;
                break;
            } else {
                g_pe_fdepth--;
                memcpy(frame, g_pe_frames[g_pe_fdepth],
                       sizeof(frame));
                frame[0] = pe_gui_final_result();
                pe_gui_clear_pending();
                code = pe_resume_segment(frame);
            }
        } else if (pend == PE_GUI_Y_DLLSVC) {
            /* 段階 C5: DLL サービス (読み込み / DllMain
             * 呼び出し) を 1 手ずつ進める。 */
            if (!dllsvc_frame_saved) {
                memcpy(dllsvc_frame, frame,
                       sizeof(dllsvc_frame));
                dllsvc_frame_saved = 1;
                dllsvc_fdepth_mark = g_pe_fdepth;
            }
            uint64_t dfn = 0;
            uint64_t dargs[4] = {0, 0, 0, 0};
            int dact = pe_dllsvc_poll(&dfn, dargs);
            if (dact == PE_DLLSVC_LOAD) {
                char dname[PE_DLL_NAME_LEN];
                pe_dllsvc_load_name(dname, sizeof(dname));
                uint64_t nb = rundll_load_runtime(dname);
                pe_dllsvc_loaded(nb);
                code = COMPAT_YIELD;
            } else if (dact == PE_DLLSVC_CALL) {
                uint64_t wf[20];
                memset(wf, 0, sizeof(wf));
                wf[1] = dargs[0];
                wf[2] = dargs[1];
                wf[7] = dargs[2];
                wf[8] = dargs[3];
                wf[15] = dfn;
                wf[16] = 0x43;
                wf[17] = 0x202;
                wf[19] = 0x3B;
                int cdepth = g_pe_fdepth;
                if (cdepth >= PE_DISPATCH_STACK_DEPTH) {
                    cdepth = PE_DISPATCH_STACK_DEPTH - 1;
                }
                uint64_t dsp =
                    PE_DISPATCH_STACK_TOP(cdepth);
                wf[18] = dsp;
                uint64_t retva = PE_WNDPROC_RET_VA;
                pe_gui_clear_pending();
                if (guest_copy_in(
                        pml4, dsp, (const uint8_t *)&retva,
                        8) != 0) {
                    code = COMPAT_KILL_FAULT;
                    break;
                }
                code = pe_resume_segment(wf);
            } else if (dact == PE_DLLSVC_DONE) {
                memcpy(frame, dllsvc_frame, sizeof(frame));
                dllsvc_frame_saved = 0;
                frame[0] = pe_dllsvc_result();
                pe_gui_clear_pending();
                code = pe_resume_segment(frame);
            } else {
                code = COMPAT_KILL_FAULT;
                break;
            }
        } else if (pend == PE_GUI_Y_EXNCALL) {
            /* 段階 C5: SEH の言語ハンドラ / フィルタ
             * 呼び出し。 */
            uint64_t efn = 0;
            uint64_t eargs[4] = {0, 0, 0, 0};
            int has_frame = 0, api_origin = 0;
            pe_exn_call(&efn, eargs, &has_frame, &api_origin);
            if (api_origin && !seh_api_saved) {
                memcpy(seh_api_frame, frame,
                       sizeof(seh_api_frame));
                seh_api_saved = 1;
                seh_mark_fdepth = g_pe_fdepth;
            }
            if (has_frame) {
                if (g_pe_fdepth >= PE_FRAME_DEPTH) {
                    code = COMPAT_KILL_FAULT;
                    break;
                }
                memcpy(g_pe_frames[g_pe_fdepth], frame,
                       sizeof(frame));
                g_pe_fdepth++;
            }
            uint64_t wf[20];
            memset(wf, 0, sizeof(wf));
            wf[1] = eargs[0];
            wf[2] = eargs[1];
            wf[7] = eargs[2];
            wf[8] = eargs[3];
            wf[15] = efn;
            wf[16] = 0x43;
            wf[17] = 0x202;
            wf[19] = 0x3B;
            int cdepth = g_pe_fdepth;
            if (cdepth >= PE_DISPATCH_STACK_DEPTH) {
                cdepth = PE_DISPATCH_STACK_DEPTH - 1;
            }
            uint64_t dsp = PE_DISPATCH_STACK_TOP(cdepth);
            wf[18] = dsp;
            uint64_t retva = PE_WNDPROC_RET_VA;
            pe_gui_clear_pending();
            if (guest_copy_in(pml4, dsp,
                              (const uint8_t *)&retva,
                              8) != 0) {
                code = COMPAT_KILL_FAULT;
                break;
            }
            code = pe_resume_segment(wf);
        } else if (pend == PE_GUI_Y_SEHRESUME) {
            /* 段階 C5: 配送の決着した文脈へ跳ぶ。 */
            uint64_t rf[20];
            pe_seh_resume_frame(rf);
            seh_api_saved = 0;
            if (g_pe_fdepth > seh_mark_fdepth) {
                g_pe_fdepth = seh_mark_fdepth;
            }
            pe_gui_clear_pending();
            code = pe_resume_segment(rf);
        } else if (pend == PE_GUI_Y_SEHKILL) {
            /* 段階 C5: 未処理例外。未処理フィルタが
             * 実行を望んだ場合は終了手続きへ乗せる。 */
            pe_gui_clear_pending();
            if (compat_exit_pending) {
                code = COMPAT_YIELD;
            } else {
                code = COMPAT_KILL_FAULT;
            }
            break;
        } else if (pend == PE_GUI_Y_STARTUP_RET) {
            /* TLS コールバックが戻った (段階 C2): 次の
             * コールバックがあれば呼び、無ければ
             * エントリへ進む。 */
            pe_gui_clear_pending();
            if (pe_startup_next(&sfn, sargs)) {
                uint64_t wf[20];
                memset(wf, 0, sizeof(wf));
                wf[1] = sargs[0];
                wf[2] = sargs[1];
                wf[7] = sargs[2];
                wf[15] = sfn;
                wf[16] = 0x43;
                wf[17] = 0x202;
                wf[19] = 0x3B;
                /* 戻り番地 + ホームスペース 32 バイト
                 * (ディスパッチスタックと同じ理由)。 */
                wf[18] = sp_guest - 8 - 0x20;
                uint64_t retva = PE_WNDPROC_RET_VA;
                if (guest_copy_in(
                        pml4, sp_guest - 8 - 0x20,
                        (const uint8_t *)&retva, 8) != 0) {
                    code = COMPAT_KILL_FAULT;
                    break;
                }
                code = pe_resume_segment(wf);
            } else if (pe_startup_failed()) {
                /* 段階 C5: DllMain が FALSE を返した。
                 * 起動を失敗させる。 */
                serial_write("run: ");
                serial_write(name);
                serial_write_line(
                    ": startup failed (DllMain returned "
                    "FALSE)");
                code = COMPAT_KILL_FAULT;
                break;
            } else {
                code = pe_run_segment(img.entry, sp_guest);
            }
        } else if (pend == PE_GUI_Y_WAIT) {
            /* 入力が来るまで待つ。ゲストは動いていない
             * のでウォッチドッグは止めたまま。MSG の
             * 書き込みは guest_copy_in 経由 (この文脈は
             * カーネルのページテーブルなので、ゲストの
             * アドレスを直接触ってはいけない)。 */
            if (!modal_valid) {
                memcpy(modal_frame, gui_saved_frame,
                       sizeof(modal_frame));
                modal_valid = 1;
                modal_for = PE_GUI_Y_WAIT;
            }
            uint64_t out_ptr = 0;
            uint64_t res = 0;
            uint8_t mbuf[48];
            int have = 0;
            int again = 0;
            while (!g_pe_interrupted) {
                if (pe_gui_wait_take(&out_ptr, mbuf, &res)) {
                    have = 1;
                    break;
                }
                /* メニューのオーナードロー描画待ちが
                 * あれば、wait_take が pending を
                 * CALL_AGAIN に変える (段階 15、
                 * DIALOGBOX と同じ流儀)。 */
                if (pe_gui_pending() != PE_GUI_Y_WAIT) {
                    again = 1;
                    break;
                }
                if (pe_poll_input_once()) {
                    /* 入力でマウスが動いたかもしれない:
                     * カーソルを出し直す。 */
                    pe_cursor_hide();
                    pe_cursor_show();
                } else {
                    for (volatile int i = 0; i < 20000; i++) {
                        __asm__ volatile("pause");
                    }
                }
            }
            if (!again) {
                if (!have) {
                    break;
                }
                guest_copy_in(pml4, out_ptr, mbuf,
                              sizeof(mbuf));
                frame[0] = res;
                modal_valid = 0;
                modal_for = 0;
                pe_gui_clear_pending();
                code = pe_resume_segment(frame);
            }
        } else if (pend == PE_GUI_Y_MSGBOX) {
            /* MessageBoxA のモーダル待ち: 入力を渡し続け、
             * 箱が閉じられたら結果 (IDOK/IDCANCEL) を
             * 戻り値にして再開する。 */
            uint64_t res = 0;
            int have = 0;
            while (!g_pe_interrupted) {
                if (pe_gui_msgbox_take(&res)) {
                    have = 1;
                    break;
                }
                if (pe_poll_input_once()) {
                    /* 入力でマウスが動いたかもしれない:
                     * カーソルを出し直す。 */
                    pe_cursor_hide();
                    pe_cursor_show();
                } else {
                    for (volatile int i = 0; i < 20000; i++) {
                        __asm__ volatile("pause");
                    }
                }
            }
            if (!have) {
                break;
            }
            frame[0] = res;
            pe_gui_clear_pending();
            code = pe_resume_segment(frame);
        } else if (pend == PE_GUI_Y_FILEDLG) {
            /* 共通ファイルダイアログのモーダル待ち: 入力を
             * 渡し続け、確定したらパスを guest_copy_in で
             * lpstrFile へ書き、結果を戻り値にして再開
             * する。 */
            uint64_t file_ptr = 0, ofn_ptr = 0, res = 0;
            uint32_t off_ext = 0, len = 0;
            /* 複数選択 (段階 11) の結果は「ディレクトリ
             * + NUL 区切りの名前列」で長くなるため、
             * 受け渡しバッファは 1024 バイトに広げた。
             * ゲスト実行は直列なので static でよい。 */
            static char pbuf[1024];
            int have = 0;
            while (!g_pe_interrupted) {
                if (pe_gui_filedlg_take(&file_ptr, pbuf,
                                        sizeof(pbuf), &len,
                                        &ofn_ptr, &off_ext,
                                        &res)) {
                    have = 1;
                    break;
                }
                if (pe_poll_input_once()) {
                    /* 入力でマウスが動いたかもしれない:
                     * カーソルを出し直す。 */
                    pe_cursor_hide();
                    pe_cursor_show();
                } else {
                    for (volatile int i = 0; i < 20000; i++) {
                        __asm__ volatile("pause");
                    }
                }
            }
            if (!have) {
                break;
            }
            if (res == 1 && len > 0) {
                guest_copy_in(pml4, file_ptr,
                              (const uint8_t *)pbuf, len);
                if (ofn_ptr != 0) {
                    guest_copy_in(pml4, ofn_ptr + 104,
                                  (const uint8_t *)&off_ext, 4);
                }
            }
            frame[0] = res;
            pe_gui_clear_pending();
            code = pe_resume_segment(frame);
        } else if (pend == PE_GUI_Y_POPUPMENU) {
            /* TrackPopupMenu のモーダル待ち: 項目が選ば
             * れるか取り消されたら結果を戻り値にして
             * 再開する。 */
            if (!modal_valid) {
                memcpy(modal_frame, gui_saved_frame,
                       sizeof(modal_frame));
                modal_valid = 1;
                modal_for = PE_GUI_Y_POPUPMENU;
            }
            uint64_t res = 0;
            int have = 0;
            int again = 0;
            while (!g_pe_interrupted) {
                if (pe_gui_popup_take(&res)) {
                    have = 1;
                    break;
                }
                /* メニューのオーナードロー描画待ちが
                 * あれば、popup_take が pending を
                 * CALL_AGAIN に変える (段階 15、
                 * DIALOGBOX と同じ流儀)。 */
                if (pe_gui_pending() != PE_GUI_Y_POPUPMENU) {
                    again = 1;
                    break;
                }
                if (pe_poll_input_once()) {
                    /* 入力でマウスが動いたかもしれない:
                     * カーソルを出し直す。 */
                    pe_cursor_hide();
                    pe_cursor_show();
                } else {
                    for (volatile int i = 0; i < 20000; i++) {
                        __asm__ volatile("pause");
                    }
                }
            }
            if (!again) {
                if (!have) {
                    break;
                }
                frame[0] = res;
                modal_valid = 0;
                modal_for = 0;
                pe_gui_clear_pending();
                code = pe_resume_segment(frame);
            }
        } else if (pend == PE_GUI_Y_DIALOGBOX) {
            /* モーダルダイアログ (DialogBox) の待ち
             * (段階 9): 入力を渡し続け、通知があれば
             * pe_gui_dialog_take が pending を
             * PE_GUI_Y_CALL_AGAIN に変えるので、何も
             * 再開せずにループの頭へ戻り、DlgProc が
             * 呼ばれる。ダイアログが終われば、積んで
             * あった DialogBox 呼び出し側の文脈を
             * 取り出して結果 (EndDialog の値) で
             * 再開する。 */
            uint64_t res = 0;
            int have = 0;
            int again = 0;
            while (!g_pe_interrupted) {
                if (pe_gui_dialog_take(&res)) {
                    have = 1;
                    break;
                }
                if (pe_gui_pending() != PE_GUI_Y_DIALOGBOX) {
                    again = 1;
                    break;
                }
                if (pe_poll_input_once()) {
                    /* 入力でマウスが動いたかもしれない:
                     * カーソルを出し直す。 */
                    pe_cursor_hide();
                    pe_cursor_show();
                } else {
                    for (volatile int i = 0; i < 20000; i++) {
                        __asm__ volatile("pause");
                    }
                }
            }
            if (!again) {
                if (!have) {
                    break;
                }
                if (g_pe_fdepth <= 0) {
                    code = COMPAT_KILL_FAULT;
                    break;
                }
                g_pe_fdepth--;
                memcpy(frame, g_pe_frames[g_pe_fdepth],
                       sizeof(frame));
                frame[0] = res;
                pe_gui_clear_pending();
                code = pe_resume_segment(frame);
            }
        } else {
            code = COMPAT_KILL_FAULT;
            break;
        }
    }
    /* 段階 C5: 正常終了なら DLL の DETACH を逆順に
     * 呼ぶ (結果は捨てる。フォルトしたら打ち切る)。 */
    if (compat_exit_pending && !g_pe_interrupted) {
        pe_dllsvc_begin_detach_all();
        while (pe_dllsvc_active()) {
            uint64_t dfn = 0;
            uint64_t dargs[4] = {0, 0, 0, 0};
            int dact = pe_dllsvc_poll(&dfn, dargs);
            if (dact != PE_DLLSVC_CALL) {
                break;
            }
            uint64_t wf[20];
            memset(wf, 0, sizeof(wf));
            wf[1] = dargs[0];
            wf[2] = dargs[1];
            wf[7] = dargs[2];
            wf[8] = dargs[3];
            wf[15] = dfn;
            wf[16] = 0x43;
            wf[17] = 0x202;
            wf[19] = 0x3B;
            uint64_t dsp = PE_DISPATCH_STACK_TOP(0);
            wf[18] = dsp;
            uint64_t retva = PE_WNDPROC_RET_VA;
            pe_gui_clear_pending();
            if (guest_copy_in(pml4, dsp,
                              (const uint8_t *)&retva,
                              8) != 0) {
                break;
            }
            int c2 = pe_resume_segment(wf);
            if (c2 != COMPAT_YIELD) {
                break;
            }
        }
        pe_gui_clear_pending();
    }
    compat_seh_armed = 0;
    g_rundll_ranges_live = 0;
    /* カーソルの残像を消してから戻る。最後の画面は
     * サーフェスから出し (直接描画時は従来通り全体
     * flush)、サーフェスを解放する。 */
    pe_cursor_hide();
    if (g_pe_surf_on) {
        pe_surf_present();
    } else if (fb_ready()) {
        fb_flush();
    }
    if (g_pe_surf_phys != 0) {
        pmm_free_pages(g_pe_surf_phys, g_pe_surf_pages);
        g_pe_surf_phys = 0;
        g_pe_surf = NULL;
        g_pe_surf_on = 0;
    }
    compat_guest_cr3 = 0;
    g_pe_teb_va = 0;
    pe_clear_context();
    compat_clear_ranges();
    compat_set_context(NULL, NULL, NULL, NULL);
    sandbox_destroy(pml4);
    if (thr_all_done) {
        /* 段階 C4: 全スレッドが正常に終わった。 */
        if (exit_code != NULL) {
            *exit_code = thr_exit_code;
        }
        return 0;
    }
    if (g_pe_interrupted) {
        serial_write("run: ");
        serial_write(name);
        serial_write_line(
            ": guest interrupted (Ctrl+C while waiting)");
        if (exit_code != NULL) {
            *exit_code = COMPAT_KILL_WATCHDOG;
        }
        return -4;
    }
    if (!compat_exit_pending) {
        if (code == COMPAT_KILL_WATCHDOG) {
            serial_write("run: ");
            serial_write(name);
            serial_write_line(
                ": guest killed (time limit, sandbox)");
        } else {
            serial_write("run: ");
            serial_write(name);
            serial_write_line(": guest killed (fault, sandbox)");
        }
        if (exit_code != NULL) {
            *exit_code = code;
        }
        return -4;
    }
    if (exit_code != NULL) {
        *exit_code = compat_exit_code;
    }
    return 0;
}

/* ---- Mach-O ゲスト ----
 *
 * ELF と同じサンドボックスに Mach-O を載せる。セグメントを
 * その vmaddr に張り、LC_MAIN (無ければ LC_UNIXTHREAD) の
 * 入口から走らせる。ゲストは PrismOS の互換呼び出し
 * (int $0x80) を直接使う。dyld を要するものは macho_parse
 * の時点で断ってある。 */
static int run_macho(const char *name, const uint8_t *data,
                     size_t len, const char *const *args,
                     int nargs, int *exit_code) {
    (void)args;
    (void)nargs;
    macho_info info;
    int rc = macho_parse(data, len, &info);
    if (rc != 0) {
        serial_write("run: ");
        serial_write(name);
        serial_write(": ");
        serial_write_line(macho_error(rc));
        return -2;
    }
    /* セグメントはユーザー空間の低い方に収まること。 */
    uint64_t top = 0;
    for (int i = 0; i < info.seg_count; i++) {
        const macho_segment *s = &info.segs[i];
        if (s->vmaddr < 0x10000 ||
            s->vmaddr + s->vmsize > GUEST_STUB_VA ||
            s->vmaddr + s->vmsize < s->vmaddr) {
            serial_write_line(
                "run: Mach-O segment outside user space");
            return -2;
        }
        if (s->vmaddr + s->vmsize > top) {
            top = s->vmaddr + s->vmsize;
        }
    }
    uint64_t pml4 = sandbox_create();
    if (pml4 == 0) {
        return -3;
    }
    compat_image img;
    img_init(&img);
    img.base = info.image_base;
    img.entry = info.entry;
    int fail = 0;
    for (int i = 0; i < info.seg_count && !fail; i++) {
        const macho_segment *s = &info.segs[i];
        uint64_t first = s->vmaddr & ~0xFFFULL;
        uint64_t last =
            (s->vmaddr + s->vmsize + 0xFFFULL) & ~0xFFFULL;
        int writable = (s->initprot & 2) != 0;
        int executable = (s->initprot & 4) != 0;
        for (uint64_t p = first; p < last && !fail; p += 4096) {
            fail = sandbox_map_new(pml4, p, writable, executable,
                                   NULL) != 0;
        }
        if (!fail && s->filesize > 0) {
            fail = guest_copy_in(pml4, s->vmaddr,
                                 data + s->fileoff,
                                 (size_t)s->filesize) != 0;
        }
        if (!fail && img.seg_count < COMPAT_MAX_SEGMENTS) {
            int slot = img.seg_count++;
            img.seg_base[slot] = (uint8_t *)(uintptr_t)s->vmaddr;
            img.seg_vaddr[slot] = s->vmaddr;
            img.seg_memsz[slot] = last - first;
        }
    }
    /* brk 領域 (ヒープ用)。 */
    uint64_t brk_va = (top + 0xFFFULL) & ~0xFFFULL;
    if (!fail && brk_va + COMPAT_BRK_SIZE > GUEST_STUB_VA) {
        serial_write_line("run: image collides with the stub area");
        fail = 1;
    }
    for (uint64_t p = 0; p < COMPAT_BRK_SIZE && !fail; p += 4096) {
        fail = sandbox_map_new(pml4, brk_va + p, 1, 0, NULL) != 0;
    }
    if (!fail) {
        img.brk_base = (uint8_t *)(uintptr_t)brk_va;
        img.brk_cur = brk_va;
    }
    /* 終了スタブ (入口が ret したら exit する)。 */
    if (!fail) {
        static const uint8_t exit_stub[] = {
            0xB8, 0x00, 0x00, 0x00, 0x00, /* mov eax, 0 (exit) */
            0x31, 0xFF,                   /* xor edi, edi */
            0xCD, 0x80,                   /* int 0x80 */
            0xF4                          /* hlt */
        };
        fail = sandbox_map_new(pml4, GUEST_STUB_VA, 0, 1,
                               NULL) != 0 ||
               guest_copy_in(pml4, GUEST_STUB_VA, exit_stub,
                             sizeof(exit_stub)) != 0;
    }
    /* スタック。 */
    uint64_t stack_phys = 0;
    if (!fail) {
        stack_phys = pmm_alloc_pages(COMPAT_STACK_SIZE / 4096);
        if (stack_phys == 0) {
            fail = 1;
        }
    }
    for (uint64_t p = 0; p < COMPAT_STACK_SIZE && !fail;
         p += 4096) {
        fail = sandbox_map(pml4, GUEST_STACK_VA + p,
                           stack_phys + p, 1, 0) != 0;
    }
    if (fail) {
        sandbox_destroy(pml4);
        serial_write_line("run: out of memory");
        return -3;
    }
    uint8_t *stack_alias =
        (uint8_t *)(uintptr_t)(stack_phys + g_hhdm_offset);
    /* 戻り先 = 終了スタブ (入口が ret したら exit する)。 */
    uint64_t stub_va = GUEST_STUB_VA;
    memcpy(stack_alias + COMPAT_STACK_SIZE - 8, &stub_va, 8);
    uint64_t sp_guest = GUEST_STACK_VA + COMPAT_STACK_SIZE - 8;
    compat_set_context(&g_kernel_io, &img, kmalloc, kfree);
    compat_set_ranges(&img, (const uint8_t *)(uintptr_t)GUEST_STACK_VA,
                      COMPAT_STACK_SIZE);
    compat_reset_state();
    compat_ext_reset();
    compat_guest_cr3 = pml4;
    compat_guest_active = 1;
    sandbox_watchdog_start();
    int code = compat_call_entry(img.entry, sp_guest);
    sandbox_watchdog_stop();
    compat_guest_active = 0;
    compat_guest_cr3 = 0;
    compat_clear_ranges();
    compat_set_context(NULL, NULL, NULL, NULL);
    sandbox_destroy(pml4);
    if (!compat_exit_pending) {
        if (code == COMPAT_KILL_WATCHDOG) {
            serial_write("run: ");
            serial_write(name);
            serial_write_line(
                ": guest killed (time limit, sandbox)");
        } else {
            serial_write("run: ");
            serial_write(name);
            serial_write_line(": guest killed (fault, sandbox)");
        }
        if (exit_code != NULL) {
            *exit_code = code;
        }
        return -4;
    }
    if (exit_code != NULL) {
        *exit_code = compat_exit_code;
    }
    return 0;
}

int compat_run_file(const char *name, const char *const *args, int nargs,
                    int *exit_code) {
    size_t len = 0;
    const char *data = vfs_read_ptr(name, &len);
    if (data == NULL) {
        /* .app バンドル: 中の実行ファイルを探す。 */
        size_t nlen = strlen(name);
        if (nlen > 4 && strcmp(name + nlen - 4, ".app") == 0) {
            char inner[128];
            size_t base_len = nlen - 4;
            if (nlen + 32 < sizeof(inner)) {
                size_t p = 0;
                for (size_t i = 0; i < nlen; i++) {
                    inner[p++] = name[i];
                }
                const char *tail = "/Contents/MacOS/";
                for (size_t i = 0; tail[i] != '\0'; i++) {
                    inner[p++] = tail[i];
                }
                for (size_t i = 0; i < base_len; i++) {
                    inner[p++] = name[i];
                }
                inner[p] = '\0';
                data = vfs_read_ptr(inner, &len);
                if (data != NULL) {
                    return compat_run_file(inner, args, nargs,
                                           exit_code);
                }
            }
        }
        serial_write("run: ");
        serial_write(name);
        serial_write_line(": No such file");
        return -1;
    }
    if (len >= 2 && data[0] == 'M' && data[1] == 'Z') {
        return run_pe(name, (const uint8_t *)data, len, args,
                      nargs, exit_code);
    }
    if (len >= 4 && (uint8_t)data[0] == 0xCF &&
        (uint8_t)data[1] == 0xFA && (uint8_t)data[2] == 0xED &&
        (uint8_t)data[3] == 0xFE) {
        return run_macho(name, (const uint8_t *)data, len, args,
                         nargs, exit_code);
    }
    compat_elf_info info;
    int rc = compat_elf_parse((const uint8_t *)data, len, &info);
    if (rc != 0) {
        serial_write("run: ");
        serial_write(name);
        serial_write(": ");
        serial_write_line(compat_elf_error(rc));
        return -2;
    }
    compat_image img;
    uint64_t pml4 = 0;
    uint64_t stack_phys = 0;
    if (info.dyn.present) {
        if (sandbox_load_dynamic(&info, (const uint8_t *)data, name,
                                 &pml4, &stack_phys, &img) != 0) {
            return -3;
        }
    } else if (sandbox_load(&info, (const uint8_t *)data, &pml4,
                            &stack_phys, &img) != 0) {
        serial_write_line("run: out of memory");
        return -3;
    }
    uint8_t *stack_alias =
        (uint8_t *)(uintptr_t)(stack_phys + g_hhdm_offset);
    compat_set_context(&g_kernel_io, &img, kmalloc, kfree);
    compat_set_ranges(&img, (const uint8_t *)(uintptr_t)GUEST_STACK_VA,
                      COMPAT_STACK_SIZE);
    compat_reset_state();
    compat_ext_reset();
    if (info.dyn.present &&
        dyn_run_inits(pml4, stack_phys) != 0) {
        compat_guest_active = 0;
        compat_guest_cr3 = 0;
        compat_clear_ranges();
        compat_set_context(NULL, NULL, NULL, NULL);
        sandbox_destroy(pml4);
        return -3;
    }
    uint64_t sp_guest = build_stack(
        name, args, nargs, stack_alias, COMPAT_STACK_SIZE,
        GUEST_STACK_VA - (uint64_t)(uintptr_t)stack_alias);
    compat_guest_cr3 = pml4;
    compat_guest_active = 1;
    sandbox_watchdog_start();
    int code = compat_call_entry(img.entry, sp_guest);
    sandbox_watchdog_stop();
    compat_guest_active = 0;
    compat_guest_cr3 = 0;
    compat_clear_ranges();
    compat_set_context(NULL, NULL, NULL, NULL);
    /* スタックのページもゲストのテーブル経由で解放される。 */
    sandbox_destroy(pml4);
    if (!compat_exit_pending) {
        /* exit を呼ばずに戻ってきた = フォルトかウォッチ
         * ドッグで止められた。理由を表示する。 */
        if (code == COMPAT_KILL_WATCHDOG) {
            serial_write("run: ");
            serial_write(name);
            serial_write_line(
                ": guest killed (time limit, sandbox)");
        } else {
            serial_write("run: ");
            serial_write(name);
            serial_write_line(": guest killed (fault, sandbox)");
        }
        if (exit_code != NULL) {
            *exit_code = code;
        }
        return -4;
    }
    if (exit_code != NULL) {
        *exit_code = code;
    }
    return 0;
}

int compat_info_file(const char *name, char *out, size_t out_cap) {
    if (out == NULL || out_cap == 0) {
        return -1;
    }
    out[0] = '\0';
    size_t len = 0;
    const char *data = vfs_read_ptr(name, &len);
    if (data == NULL) {
        return -1;
    }
    if (len >= 4 && (uint8_t)data[0] == 0xCF &&
        (uint8_t)data[1] == 0xFA && (uint8_t)data[2] == 0xED &&
        (uint8_t)data[3] == 0xFE) {
        macho_info minfo;
        if (macho_parse((const uint8_t *)data, len, &minfo) != 0) {
            return -2;
        }
        size_t pos = 0;
        const char *head = "Mach-O 64-bit x86-64, type EXECUTE, "
                           "entry 0x";
        while (*head != '\0' && pos + 1 < out_cap) {
            out[pos++] = *head++;
        }
        char hex[17];
        int n = 0;
        uint64_t v = minfo.entry;
        if (v == 0) {
            hex[n++] = '0';
        } else {
            char rev[16];
            int r = 0;
            while (v > 0) {
                rev[r++] = "0123456789abcdef"[v & 0xF];
                v >>= 4;
            }
            while (r > 0) {
                hex[n++] = rev[--r];
            }
        }
        hex[n] = '\0';
        for (int i = 0; hex[i] != '\0' && pos + 1 < out_cap; i++) {
            out[pos++] = hex[i];
        }
        const char *tail = ", segments: ";
        while (*tail != '\0' && pos + 1 < out_cap) {
            out[pos++] = *tail++;
        }
        char num[4];
        n = 0;
        int sv = minfo.seg_count;
        if (sv == 0) {
            num[n++] = '0';
        } else {
            char rev[4];
            int r = 0;
            while (sv > 0) {
                rev[r++] = (char)('0' + (sv % 10));
                sv /= 10;
            }
            while (r > 0) {
                num[n++] = rev[--r];
            }
        }
        num[n] = '\0';
        for (int i = 0; num[i] != '\0' && pos + 1 < out_cap; i++) {
            out[pos++] = num[i];
        }
        out[pos] = '\0';
        return 0;
    }
    compat_elf_info info;
    int rc = compat_elf_parse((const uint8_t *)data, len, &info);
    if (rc != 0) {
        return -2;
    }
    size_t pos = 0;
    /* 小さな追記ヘルパー (snprintf は無いため自前で)。 */
    const char *parts[] = {
        "ELF 64-bit x86-64, type ",
        info.is_exec ? "EXEC" : "DYN",
        ", entry 0x",
        NULL,
    };
    for (int i = 0; parts[i] != NULL; i++) {
        const char *s = parts[i];
        while (*s != '\0' && pos + 1 < out_cap) {
            out[pos++] = *s++;
        }
    }
    /* 入口を 16 進で書く。 */
    {
        char hex[17];
        int n = 0;
        uint64_t v = info.entry;
        if (v == 0) {
            hex[n++] = '0';
        } else {
            char rev[16];
            int r = 0;
            while (v > 0) {
                rev[r++] = "0123456789abcdef"[v & 0xF];
                v >>= 4;
            }
            while (r > 0) {
                hex[n++] = rev[--r];
            }
        }
        hex[n] = '\0';
        for (int i = 0; hex[i] != '\0' && pos + 1 < out_cap; i++) {
            out[pos++] = hex[i];
        }
    }
    {
        const char *tail = ", segments: ";
        while (*tail != '\0' && pos + 1 < out_cap) {
            out[pos++] = *tail++;
        }
    }
    {
        char num[4];
        int n = 0;
        int v = info.seg_count;
        if (v == 0) {
            num[n++] = '0';
        } else {
            char rev[4];
            int r = 0;
            while (v > 0) {
                rev[r++] = (char)('0' + (v % 10));
                v /= 10;
            }
            while (r > 0) {
                num[n++] = rev[--r];
            }
        }
        num[n] = '\0';
        for (int i = 0; num[i] != '\0' && pos + 1 < out_cap; i++) {
            out[pos++] = num[i];
        }
    }
    for (int i = 0; i < info.seg_count; i++) {
        const char *sep = (i == 0) ? " [" : ", ";
        while (*sep != '\0' && pos + 1 < out_cap) {
            out[pos++] = *sep++;
        }
        /* "vaddr+memsz bytes" を 10 進で書く。 */
        char num[21];
        int n = 0;
        uint64_t v = info.segs[i].vaddr;
        if (v == 0) {
            num[n++] = '0';
        } else {
            char rev[21];
            int r = 0;
            while (v > 0) {
                rev[r++] = (char)('0' + (v % 10));
                v /= 10;
            }
            while (r > 0) {
                num[n++] = rev[--r];
            }
        }
        num[n] = '\0';
        for (int j = 0; num[j] != '\0' && pos + 1 < out_cap; j++) {
            out[pos++] = num[j];
        }
        const char *plus = "+";
        while (*plus != '\0' && pos + 1 < out_cap) {
            out[pos++] = *plus++;
        }
        n = 0;
        v = info.segs[i].memsz;
        if (v == 0) {
            num[n++] = '0';
        } else {
            char rev[21];
            int r = 0;
            while (v > 0) {
                rev[r++] = (char)('0' + (v % 10));
                v /= 10;
            }
            while (r > 0) {
                num[n++] = rev[--r];
            }
        }
        num[n] = '\0';
        for (int j = 0; num[j] != '\0' && pos + 1 < out_cap; j++) {
            out[pos++] = num[j];
        }
    }
    if (info.seg_count > 0 && pos + 1 < out_cap) {
        out[pos++] = ']';
    }
    out[pos] = '\0';
    return 0;
}

int compat_is_app(const char *name) {
    if (name == NULL) {
        return 0;
    }
    size_t n = strlen(name);
    if (n < 4) {
        return 0;
    }
    if (strcmp(name + n - 4, ".elf") == 0 ||
        strcmp(name + n - 4, ".exe") == 0 ||
        strcmp(name + n - 4, ".app") == 0) {
        return 1;
    }
    if (n >= 6 && strcmp(name + n - 6, ".macho") == 0) {
        return 1;
    }
    return 0;
}
